/*
 * lf-multibox.c - multiboxing: several of the player's own clients on
 *                 one machine, /follow, /assist, /target and the key
 *                 broadcast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  An #LfMultibox lives with its session (object data)
 * and leans on the pieces around it:
 *
 *   - the client's group view (#LfOnlineParty) for the members, their
 *     rooms and positions, and the party target;
 *   - the client's replicated bodies (the member's body in the player's
 *     room gives the freshest position for /follow);
 *   - the session's #LfAgent, which does the walking (it never
 *     teleports);
 *   - the session's #LfMacroRunner: the slash commands, the group's
 *     conditions and named units (lf_macro_runner_set_units());
 *   - %LF_HOOK_INPUT_ACTION: a press of the player's own stops /follow,
 *     and a leader's presses of the broadcast actions go out on the
 *     #LfMultiboxLink (lf_input_trigger(), which replays them on the
 *     members, never fires the hook, so a replay neither echoes nor
 *     stops a member's /follow);
 *   - %LF_ONLINE_OPCODE_TARGET / %LF_ONLINE_OPCODE_MEMBER_TARGET: every
 *     client tells its group what it targets (a foe of its own world by
 *     name and position in the room's frame, or a member by account),
 *     which /assist reads;
 *   - a foe of a realm-run room goes by its realm id on tab targeting's
 *     %LF_ONLINE_OPCODE_TARGET_UNIT / %LF_ONLINE_OPCODE_UNIT_TARGET only
 *     (lf-targeting-online.c sends the classic target too): one path for
 *     an id on the wire (the gaps pass, batch 3); /assist reads what the
 *     room heard of the member's body first.
 */

#include "librefall.h"
#include "online/lf-world-game-private.h"
#include "online/lf-targeting-online-private.h"

#include <math.h>
#include <string.h>

/* a new walk goal when the member moved this far from the last one */
#define REGOAL_DISTANCE (1.0)
/* at most this often */
#define REGOAL_SECONDS (0.25)
/* farther behind than this, the agent runs */
#define RUN_DISTANCE (8.0)
/* the player's target goes out at most this often, and again when the
 * foe moved this far */
#define TARGET_SECONDS (0.5)
#define TARGET_MOVED (2.0)

G_DEFINE_ENUM_TYPE(LfMultiboxTargetKind, lf_multibox_target_kind,
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_TARGET_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_TARGET_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_TARGET_MEMBER, "member"))

/* the actions that act on the client, not the character: never sent */
/* the gaps unit: how often a leader repeats a held key, and how long a
 * member keeps one it hears nothing more about (seconds) */
#define MULTIBOX_HOLD_REPEAT (0.5)
#define MULTIBOX_HOLD_EXPIRY (1.5)

static const gchar * const never_broadcast[] = {
	"console", "quicksave", "quickload", "pause", "screenshot", "keybindings", "macros",
	"online", "multibox-broadcast", "ui-*", NULL
};

/* actions that only move the view: they do not stop /follow */
static const gchar * const view_actions[] = {
	"toggle-camera", "toggle-free-camera", "camera-zoom-in", "camera-zoom-out", "center-view",
	"look-up", "look-down", "screenshot", NULL
};

/* what a member last told its group it targets */
typedef struct {
	LfMultiboxTargetKind  kind;
	gchar                *name;
	gchar                *account;
	gchar                *room;
	gdouble               position[3];
} MemberTarget;

struct _LfMultibox {
	GObject          parent_instance;

	LfSession       *session;       /* weak pointer: the session owns us */
	LfOnlineClient  *client;        /* owned */
	LfOnlineParty   *party;         /* borrowed: the client's */
	LfMacroRunner   *runner;        /* weak pointer */
	LfInput         *input;         /* owned, nullable */
	LfMultiboxLink  *link;          /* owned, nullable */
	LfHookBus       *hooks;         /* owned: the session's */
	guint            input_id;
	gulong           message_id;
	gulong           state_id;
	gulong           target_id;
	gulong           link_id;
	GHashTable      *targets;       /* account -> MemberTarget */
	gchar          **patterns;      /* multibox.actions */
	gboolean         broadcasting;
	/* the gaps unit: held keys.  A leader's keys held down (name ->
	 * seconds since the last "hold" sent), a member's keys the leader
	 * holds (name -> seconds since its last "hold") */
	GHashTable      *leader_held;
	GHashTable      *member_held;
	gulong           hold_id;
	guint            sent;
	guint            replayed;
	gdouble          follow_distance;

	/* /follow */
	gchar           *following;     /* account */
	gchar           *stop_reason;
	gboolean         walking;       /* the agent's goal is ours */
	gfloat           goal[3];
	gdouble          since_goal;
	gdouble          lost;

	/* what the player last told its group */
	LfMultiboxTargetKind sent_kind;
	gchar           *sent_name;
	gchar           *sent_account;
	gdouble          sent_position[3];
	guint            sent_members;
	gdouble          since_target;

	/* tab targeting on the realm (lf-targeting-online.c) */
	LfTargetingOnline *tab;

	/* M22 (U22.3): who sends, the key groups, round robin */
	LfMultiboxSource source;
	GHashTable      *groups;        /* name -> GStrv of patterns */
	GHashTable      *disabled;      /* names of groups switched off */
	gboolean         round_robin;
};

G_DEFINE_FINAL_TYPE(LfMultibox, lf_multibox, G_TYPE_OBJECT)

enum {
	SIGNAL_FOLLOW_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_ENUM_TYPE(LfMultiboxSource, lf_multibox_source,
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_SOURCE_LEADER, "leader"),
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_SOURCE_THIS, "this"),
	G_DEFINE_ENUM_VALUE(LF_MULTIBOX_SOURCE_OTHER, "other"))

#define SESSION_KEY "lf-multibox"

/* ------------------------------------------------------------------ */
/* The wire                                                           */

static gboolean
text_ok(
	const gchar *text,
	gsize        limit
){
	const gchar *p;

	if (text == NULL || strlen(text) > limit || !g_utf8_validate(text, -1, NULL))
		return FALSE;
	for (p = text; *p != '\0'; p++) {
		if ((guchar)*p < 0x20)
			return FALSE;
	}
	return TRUE;
}

static gboolean
coord_ok(gdouble value)
{
	return isfinite(value) && fabs(value) <= 1.0e7;
}

/* a kind with exactly the fields it uses (a foe of a realm-run room goes
 * by its id on target-unit, not here: a foe's account field is empty) */
static gboolean
target_ok(
	guint8       kind,
	const gchar *name,
	const gchar *account,
	gdouble      x,
	gdouble      y,
	gdouble      z
){
	if (!text_ok(name, LF_MULTIBOX_TARGET_NAME_MAX) || !text_ok(account, LF_ONLINE_MAX_ACCOUNT) ||
	    !coord_ok(x) || !coord_ok(y) || !coord_ok(z))
		return FALSE;
	switch (kind) {
	case LF_MULTIBOX_TARGET_NONE:
		return name[0] == '\0' && account[0] == '\0';
	case LF_MULTIBOX_TARGET_FOE:
		return name[0] != '\0' && account[0] == '\0';
	case LF_MULTIBOX_TARGET_MEMBER:
		return name[0] == '\0' && lf_online_account_is_valid(account);
	default:
		return FALSE;
	}
}

gboolean
lf_multibox_validate_payload(
	guint     opcode,
	GVariant *payload
){
	const gchar *member;
	const gchar *room;
	const gchar *name;
	const gchar *account;
	guint8 kind;
	gdouble x;
	gdouble y;
	gdouble z;

	g_return_val_if_fail(payload != NULL, FALSE);

	switch (opcode) {
	case LF_ONLINE_OPCODE_TARGET:
		if (!g_variant_is_of_type(payload, G_VARIANT_TYPE("(yssddd)")))
			return FALSE;
		g_variant_get(payload, "(y&s&sddd)", &kind, &name, &account, &x, &y, &z);
		return target_ok(kind, name, account, x, y, z);
	case LF_ONLINE_OPCODE_MEMBER_TARGET:
		if (!g_variant_is_of_type(payload, G_VARIANT_TYPE("(ssyssddd)")))
			return FALSE;
		g_variant_get(payload, "(&s&sy&s&sddd)", &member, &room, &kind, &name, &account, &x, &y, &z);
		return lf_online_account_is_valid(member) &&
		       (room[0] == '\0' || (strlen(room) <= LF_ONLINE_MAX_ROOM_KEY &&
		                            lf_online_room_key_parse(room, NULL, NULL, NULL))) &&
		       target_ok(kind, name, account, x, y, z);
	default:
		return FALSE;
	}
}

/* ------------------------------------------------------------------ */
/* The launcher                                                       */

gchar *
lf_multibox_profile_name(
	const gchar *base,
	guint        index
){
	return g_strdup_printf("%s-%u", base != NULL ? base : "box", index);
}

GPtrArray *
lf_multibox_plan_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	gint                 width,
	gint                 height,
	const gchar * const *extra,
	GError             **error
){
	g_autoptr(GPtrArray) plan = NULL;
	g_autoptr(GError) bad = NULL;
	g_autofree gchar *last = NULL;
	guint columns;
	guint i;

	g_return_val_if_fail(program != NULL, NULL);

	if (base == NULL)
		base = "box";
	if (count < 2 || count > LF_MULTIBOX_MAX_CLIENTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox takes 2 .. %d clients", LF_MULTIBOX_MAX_CLIENTS);
		return NULL;
	}
	/* the longest profile name must be valid, and the group too */
	last = lf_multibox_profile_name(base, count);
	if (!lf_profile_name_is_valid(last, &bad) || !lf_multibox_group_is_valid(base)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox: '%s' cannot name the profiles (%s)", base,
		            bad != NULL ? bad->message : "a bad group name");
		return NULL;
	}
	if (width < 320 || height < 200 || width > 16384 || height > 16384) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox: windows of %d x %d are not playable", width, height);
		return NULL;
	}

	/* a grid as square as it gets: 2 side by side, 3 .. 4 in two rows */
	columns = (guint)ceil(sqrt((gdouble)count));
	plan = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
	for (i = 1; i <= count; i++) {
		GPtrArray *argv;
		guint column;
		guint row;
		guint k;

		column = (i - 1) % columns;
		row = (i - 1) / columns;
		argv = g_ptr_array_new();
		g_ptr_array_add(argv, g_strdup(program));
		g_ptr_array_add(argv, g_strdup("--profile"));
		g_ptr_array_add(argv, lf_multibox_profile_name(base, i));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup("multibox.broadcast=true"));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.group=%s", base));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.leader=%s", i == 1 ? "true" : "false"));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.window-x=%u", column * (guint)width));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.window-y=%u", row * (guint)height));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("video.width=%d", width));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("video.height=%d", height));
		for (k = 0; extra != NULL && extra[k] != NULL; k++)
			g_ptr_array_add(argv, g_strdup(extra[k]));
		g_ptr_array_add(argv, NULL);
		g_ptr_array_add(plan, g_ptr_array_free(argv, FALSE));
	}
	return g_steal_pointer(&plan);
}

gboolean
lf_multibox_prepare_profiles(
	guint         count,
	const gchar  *base,
	GError      **error
){
	guint i;

	for (i = 1; i <= count; i++) {
		g_autofree gchar *name = NULL;
		g_autoptr(LfProfile) profile = NULL;
		g_autoptr(LfProfile) created = NULL;

		name = lf_multibox_profile_name(base, i);
		profile = lf_profile_new(name, error);
		if (profile == NULL)
			return FALSE;
		if (lf_profile_exists(profile))
			continue;
		created = lf_profile_create(name, error);
		if (created == NULL)
			return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static void
member_target_free(gpointer data)
{
	MemberTarget *t;

	t = (MemberTarget *)data;
	g_free(t->name);
	g_free(t->account);
	g_free(t->room);
	g_free(t);
}

static gboolean
online(LfMultibox *self)
{
	return self->client != NULL && lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
in_group(LfMultibox *self)
{
	return online(self) && self->party != NULL && lf_online_party_in_group(self->party);
}

static void
post(
	LfMultibox  *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* the offset from engine positions to a room's frame (as the online
 * feature reports the player's own position) */
static gboolean
room_origin(
	LfMultibox  *self,
	const gchar *room,
	gfloat      *origin
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gint x;
	gint y;

	memset(origin, 0, 3 * sizeof(gfloat));
	if (room == NULL || self->session == NULL || !lf_online_room_key_parse(room, &kind, &x, &y))
		return FALSE;
	if (kind != LF_ONLINE_SPACE_EXTERIOR)
		return TRUE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_overworld(world) != NULL &&
	       lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin);
}

/* the room the player is in, as the client entered it */
static const gchar *
current_room(LfMultibox *self)
{
	return online(self) ? lf_online_client_get_room(self->client) : NULL;
}

static gboolean
names_equal(
	const gchar *a,
	const gchar *b
){
	g_autofree gchar *fa = NULL;
	g_autofree gchar *fb = NULL;

	if (a == NULL || b == NULL)
		return FALSE;
	fa = g_utf8_casefold(a, -1);
	fb = g_utf8_casefold(b, -1);
	return strcmp(fa, fb) == 0;
}

LfPartyMember *
lf_multibox_find_member(
	LfMultibox  *self,
	const gchar *name
){
	g_autoptr(GPtrArray) members = NULL;
	const gchar *mine;
	guint64 nth;
	guint other;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), NULL);
	if (self->party == NULL || !lf_online_party_in_group(self->party))
		return NULL;
	if (name == NULL || *name == '\0') {
		name = lf_online_party_get_target(self->party);
		return name != NULL ? lf_online_party_get_member(self->party, name) : NULL;
	}
	members = lf_online_party_get_members(self->party);
	mine = self->client != NULL ? lf_online_client_get_account(self->client) : NULL;

	/* "partyN": the Nth member other than the player, in the group's order */
	if (g_ascii_strncasecmp(name, "party", 5) == 0 &&
	    g_ascii_string_to_unsigned(name + 5, 10, 1, LF_RAID_MAX_MEMBERS, &nth, NULL)) {
		other = 0;
		for (i = 0; i < members->len; i++) {
			LfPartyMember *m;

			m = (LfPartyMember *)g_ptr_array_index(members, i);
			if (g_strcmp0(m->account, mine) == 0)
				continue;
			if (++other == (guint)nth)
				return m;
		}
		return NULL;
	}
	for (i = 0; i < members->len; i++) {
		LfPartyMember *m;

		m = (LfPartyMember *)g_ptr_array_index(members, i);
		if (names_equal(m->display_name, name) || names_equal(m->account, name))
			return m;
	}
	return NULL;
}

/*
 * member_position:
 * Where a member is in the player's room's frame: its replicated body
 * when the client has it (the freshest), else the group's last report
 * when the member is in the same room.
 */
static gboolean
member_position(
	LfMultibox    *self,
	LfPartyMember *member,
	gdouble       *out
){
	g_autoptr(GArray) ids = NULL;
	const gchar *room;
	guint i;

	room = current_room(self);
	if (room == NULL)
		return FALSE;
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble where[3];

		if (!lf_online_client_get_entity(self->client, g_array_index(ids, guint64, i), &kind, &name,
		                                 where, NULL, NULL))
			continue;
		if (kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, member->display_name) == 0) {
			memcpy(out, where, sizeof(where));
			return TRUE;
		}
	}
	if (member->online && g_strcmp0(member->room, room) == 0) {
		memcpy(out, member->position, 3 * sizeof(gdouble));
		return TRUE;
	}
	return FALSE;
}

/*
 * member_body:
 * The realm's entity id of @member's body among the client's replicated
 * bodies (the member is in the player's room), 0 when it is not here.
 */
static guint64
member_body(
	LfMultibox    *self,
	LfPartyMember *member
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(self->client, id, &kind, &name, NULL, NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, member->display_name) == 0)
			return id;
	}
	return 0;
}

static LfEntity *
player_entity(LfMultibox *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/*
 * nearest_named:
 * The living entity (not the player) whose name holds @name (or equals
 * it with @exact), nearest to @at within @radius metres.
 */
static LfEntity *
nearest_named(
	LfMultibox   *self,
	const gchar  *name,
	gboolean      exact,
	const gfloat *at,
	gdouble       radius
){
	g_autofree gchar *wanted = NULL;
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *best;
	gdouble best_distance;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (entities == NULL || name == NULL || *name == '\0')
		return NULL;
	player = player_entity(self);
	wanted = g_utf8_casefold(name, -1);
	best = NULL;
	best_distance = radius;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		g_autofree gchar *folded = NULL;
		LfEntity *entity;
		const gchar *entity_name;
		gfloat where[3];
		gdouble distance;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || entity == player || lf_entity_get_health(entity) <= 0)
			continue;
		entity_name = lf_entity_get_name(entity);
		if (entity_name == NULL)
			continue;
		folded = g_utf8_casefold(entity_name, -1);
		if (exact ? strcmp(folded, wanted) != 0 : strstr(folded, wanted) == NULL)
			continue;
		lf_entity_get_position(entity, where);
		distance = sqrt((gdouble)((where[0] - at[0]) * (where[0] - at[0]) +
		                          (where[1] - at[1]) * (where[1] - at[1]) +
		                          (where[2] - at[2]) * (where[2] - at[2])));
		if (distance <= best_distance) {
			best_distance = distance;
			best = entity;
		}
	}
	return best;
}

/* ------------------------------------------------------------------ */
/* /follow                                                            */

static gboolean
agent_ready(LfMultibox *self)
{
	return self->session != NULL && lf_session_get_world(self->session) != NULL;
}

gboolean
lf_multibox_follow(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
){
	LfPartyMember *member;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);

	if (!in_group(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    "/follow: you are in no group on a realm");
		return FALSE;
	}
	member = lf_multibox_find_member(self, name);
	if (member == NULL && name != NULL && *name != '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/follow: %s is not in your group", name);
		return FALSE;
	}
	if (member == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "/follow: target a member first, or name one");
		return FALSE;
	}
	if (g_strcmp0(member->account, lf_online_client_get_account(self->client)) == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/follow: you cannot follow yourself");
		return FALSE;
	}
	if (!agent_ready(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "/follow: no world to walk in");
		return FALSE;
	}
	if (g_strcmp0(self->following, member->account) != 0) {
		lf_multibox_stop_follow(self, "replaced");
		self->following = g_strdup(member->account);
		g_clear_pointer(&self->stop_reason, g_free);
		self->lost = 0.0;
		self->since_goal = REGOAL_SECONDS;
		{
			g_autofree gchar *note = g_strdup_printf(LF_TR("Following %s."), member->display_name);

			post(self, note);
		}
		g_signal_emit(self, signals[SIGNAL_FOLLOW_CHANGED], 0, self->following);
	}
	return TRUE;
}

void
lf_multibox_stop_follow(
	LfMultibox  *self,
	const gchar *reason
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	if (self->following == NULL)
		return;
	if (self->walking && self->session != NULL && lf_agent_get_for_session(self->session) != NULL)
		lf_agent_stop(lf_agent_get_for_session(self->session));
	self->walking = FALSE;
	g_clear_pointer(&self->following, g_free);
	g_free(self->stop_reason);
	self->stop_reason = g_strdup(reason != NULL ? reason : "stopped");
	if (g_strcmp0(reason, "replaced") != 0) {
		g_autofree gchar *note = NULL;

		note = g_strcmp0(reason, "lost") == 0 ? g_strdup(LF_TR("You lost the one you followed."))
		       : g_strcmp0(reason, "left") == 0 ? g_strdup(LF_TR("The one you followed left your group."))
		       : g_strdup(LF_TR("You stop following."));
		post(self, note);
	}
	g_signal_emit(self, signals[SIGNAL_FOLLOW_CHANGED], 0, NULL);
}

const gchar *
lf_multibox_get_following(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), NULL);
	return self->following;
}

const gchar *
lf_multibox_get_stop_reason(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), NULL);
	return self->stop_reason;
}

/* one frame of /follow */
static void
follow_step(
	LfMultibox *self,
	gdouble     delta
){
	g_autoptr(GError) error = NULL;
	LfPartyMember *member;
	LfAgent *agent;
	gdouble where[3];
	gfloat origin[3];
	gfloat feet[3];
	gfloat to[3];
	gdouble distance;

	if (self->following == NULL)
		return;
	if (!in_group(self)) {
		lf_multibox_stop_follow(self, "left");
		return;
	}
	member = lf_online_party_get_member(self->party, self->following);
	if (member == NULL) {
		lf_multibox_stop_follow(self, "left");
		return;
	}

	/* --- where the member is: out of sight for long, it is lost --- */
	if (!member_position(self, member, where) || !room_origin(self, current_room(self), origin)) {
		self->lost += delta;
		if (self->lost >= LF_MULTIBOX_LOST_SECONDS)
			lf_multibox_stop_follow(self, "lost");
		return;
	}
	self->lost = 0.0;
	to[0] = (gfloat)where[0] + origin[0];
	to[1] = (gfloat)where[1] + origin[1];
	to[2] = (gfloat)where[2] + origin[2];
	lf_session_get_player_position(self->session, feet);
	distance = hypot((gdouble)(to[0] - feet[0]), (gdouble)(to[2] - feet[2]));
	if (distance > LF_MULTIBOX_FOLLOW_RANGE) {
		lf_multibox_stop_follow(self, "lost");
		return;
	}

	/* --- close enough: let the agent finish; else a fresh goal when the
	 * member moved (at most four times a second) --- */
	self->since_goal += delta;
	agent = lf_agent_ensure_for_session(self->session);
	if (distance <= self->follow_distance + 0.5) {
		if (self->walking && lf_agent_is_busy(agent))
			lf_agent_stop(agent);
		self->walking = FALSE;
		return;
	}
	if (self->walking && lf_agent_is_busy(agent) &&
	    (hypot((gdouble)(to[0] - self->goal[0]), (gdouble)(to[2] - self->goal[2])) < REGOAL_DISTANCE ||
	     self->since_goal < REGOAL_SECONDS))
		return;
	/* an agent that gave up (blocked, timed out) is tried again only
	 * after the re-goal interval, so a wall does not spin it */
	if (self->walking && !lf_agent_is_busy(agent) && self->since_goal < REGOAL_SECONDS)
		return;
	lf_agent_set_running(agent, distance > RUN_DISTANCE);
	if (!lf_agent_goto(agent, to, (gfloat)self->follow_distance, &error)) {
		g_debug("multibox: /follow cannot walk: %s", error->message);
		return;
	}
	memcpy(self->goal, to, sizeof(to));
	self->walking = TRUE;
	self->since_goal = 0.0;
}

/* ------------------------------------------------------------------ */
/* /assist and /target                                                */

gboolean
lf_multibox_get_member_target(
	LfMultibox            *self,
	const gchar           *account,
	LfMultiboxTargetKind  *kind,
	const gchar          **name,
	const gchar          **target_account,
	const gchar          **room,
	gdouble               *position
){
	MemberTarget *t;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	t = account != NULL ? (MemberTarget *)g_hash_table_lookup(self->targets, account) : NULL;
	if (kind != NULL)
		*kind = t != NULL ? t->kind : LF_MULTIBOX_TARGET_NONE;
	if (name != NULL)
		*name = t != NULL ? t->name : NULL;
	if (target_account != NULL)
		*target_account = t != NULL ? t->account : NULL;
	if (room != NULL)
		*room = t != NULL ? t->room : NULL;
	if (position != NULL) {
		if (t != NULL)
			memcpy(position, t->position, sizeof(t->position));
		else
			memset(position, 0, 3 * sizeof(gdouble));
	}
	return t != NULL;
}

/* the party target, after the macro target was cleared (that clears it) */
static void
target_member(
	LfMultibox  *self,
	const gchar *account
){
	if (self->runner != NULL)
		lf_macro_runner_set_target(self->runner, NULL);
	lf_online_party_set_target(self->party, account);
}

gboolean
lf_multibox_assist(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
){
	LfPartyMember *member;
	MemberTarget *t;
	LfEntity *found;
	gfloat origin[3];
	gfloat at[3];

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);

	if (!in_group(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "/assist: you are in no group on a realm");
		return FALSE;
	}
	member = lf_multibox_find_member(self, name);
	if (member == NULL || g_strcmp0(member->account, lf_online_client_get_account(self->client)) == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    member == NULL ? "/assist: no such member (target one, or name one)"
		                                   : "/assist: you cannot assist yourself");
		return FALSE;
	}

	/* --- a foe of a realm-run room: the very foe, by the id the room
	 * heard on target-unit (the one path a realm id travels) --- */
	if (self->tab != NULL && self->session != NULL) {
		guint64 body;
		guint64 id;
		guint8 kind;

		body = member_body(self, member);
		if (body != 0 && lf_targeting_online_get_unit_target(self->tab, body, &kind, &id) &&
		    kind == LF_ONLINE_UNIT_TARGET_FOE) {
			found = lf_world_game_find_body(self->session, id);
			if (found != NULL && lf_entity_get_health(found) > 0) {
				if (self->runner != NULL)
					lf_macro_runner_set_target(self->runner, found);
				return TRUE;
			}
		}
	}

	t = (MemberTarget *)g_hash_table_lookup(self->targets, member->account);
	if (t == NULL || t->kind == LF_MULTIBOX_TARGET_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: %s has no target", member->display_name);
		return FALSE;
	}

	/* --- a member: the party target --- */
	if (t->kind == LF_MULTIBOX_TARGET_MEMBER) {
		if (lf_online_party_get_member(self->party, t->account) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: %s targets someone gone",
			            member->display_name);
			return FALSE;
		}
		target_member(self, t->account);
		return TRUE;
	}

	/* --- a foe of the member's world: the one of that name here, nearest
	 * to where the member sees it --- */
	if (g_strcmp0(t->room, current_room(self)) != 0 || !room_origin(self, t->room, origin)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: %s's target is not here",
		            member->display_name);
		return FALSE;
	}
	/* the one of that name, nearest where the member sees it */
	found = NULL;
	at[0] = (gfloat)t->position[0] + origin[0];
	at[1] = (gfloat)t->position[1] + origin[1];
	at[2] = (gfloat)t->position[2] + origin[2];
	if (found == NULL)
		found = nearest_named(self, t->name, TRUE, at, LF_MULTIBOX_ASSIST_RADIUS);
	if (found == NULL && player_entity(self) != NULL) {
		gfloat feet[3];

		lf_session_get_player_position(self->session, feet);
		found = nearest_named(self, t->name, TRUE, feet, LF_MACRO_RUNNER_TARGET_RANGE);
	}
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: you do not see %s's %s",
		            member->display_name, t->name);
		return FALSE;
	}
	if (self->runner != NULL)
		lf_macro_runner_set_target(self->runner, found);
	return TRUE;
}

gboolean
lf_multibox_target(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
){
	LfPartyMember *member;
	LfEntity *found;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	member = *name != '\0' ? lf_multibox_find_member(self, name) : NULL;
	if (member != NULL) {
		target_member(self, member->account);
		return TRUE;
	}
	found = NULL;
	if (*name != '\0' && player_entity(self) != NULL) {
		lf_session_get_player_position(self->session, feet);
		found = nearest_named(self, name, FALSE, feet, LF_MACRO_RUNNER_TARGET_RANGE);
	}
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/target: there is no '%s' here", name);
		return FALSE;
	}
	if (self->runner != NULL)
		lf_macro_runner_set_target(self->runner, found);
	return TRUE;
}

/* what the player targets now, as the group should hear it */
static void
current_target(
	LfMultibox            *self,
	LfMultiboxTargetKind  *kind,
	const gchar          **name,
	const gchar          **account,
	gdouble               *position
){
	LfEntity *target;
	const gchar *member;
	guint64 entity;

	*kind = LF_MULTIBOX_TARGET_NONE;
	*name = "";
	*account = "";
	memset(position, 0, 3 * sizeof(gdouble));
	target = self->runner != NULL ? lf_macro_runner_get_target(self->runner) : NULL;
	if (target != NULL && lf_entity_get_health(target) > 0 && lf_entity_get_name(target) != NULL &&
	    text_ok(lf_entity_get_name(target), LF_MULTIBOX_TARGET_NAME_MAX) &&
	    *lf_entity_get_name(target) != '\0') {
		gfloat origin[3];
		gfloat where[3];

		if (!room_origin(self, current_room(self), origin))
			return;
		/* a foe of a realm-run room goes by its id on target-unit
		 * (lf-targeting-online.c), never here as well */
		entity = self->session != NULL ? lf_world_game_find_entity(self->session, target) : 0;
		if (entity != 0)
			return;
		lf_entity_get_position(target, where);
		*kind = LF_MULTIBOX_TARGET_FOE;
		*name = lf_entity_get_name(target);
		position[0] = (gdouble)(where[0] - origin[0]);
		position[1] = (gdouble)(where[1] - origin[1]);
		position[2] = (gdouble)(where[2] - origin[2]);
		return;
	}
	member = lf_online_party_get_target(self->party);
	if (member != NULL && lf_online_account_is_valid(member)) {
		*kind = LF_MULTIBOX_TARGET_MEMBER;
		*account = member;
	}
}

/* tells the group what the player targets, when that changed */
static void
report_target(
	LfMultibox *self,
	gdouble     delta
){
	g_autoptr(GPtrArray) members = NULL;
	LfMultiboxTargetKind kind;
	const gchar *name;
	const gchar *account;
	gdouble position[3];
	gboolean changed;

	self->since_target += delta;
	if (!in_group(self)) {
		self->sent_kind = LF_MULTIBOX_TARGET_NONE;
		self->sent_members = 0;
		return;
	}
	current_target(self, &kind, &name, &account, position);
	members = lf_online_party_get_members(self->party);
	changed = kind != self->sent_kind || g_strcmp0(name, self->sent_name) != 0 ||
	          g_strcmp0(account, self->sent_account) != 0 || members->len != self->sent_members ||
	          (kind == LF_MULTIBOX_TARGET_FOE &&
	           hypot(position[0] - self->sent_position[0], position[2] - self->sent_position[2]) > TARGET_MOVED);
	if (!changed || self->since_target < TARGET_SECONDS)
		return;
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_TARGET,
	                           g_variant_new("(yssddd)", (guint8)kind, name, account,
	                                         position[0], position[1], position[2])))
		return;
	self->sent_kind = kind;
	g_free(self->sent_name);
	self->sent_name = g_strdup(name);
	g_free(self->sent_account);
	self->sent_account = g_strdup(account);
	memcpy(self->sent_position, position, sizeof(position));
	self->sent_members = members->len;
	self->since_target = 0.0;
}

/* the client's server messages: the members' targets */
static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfMultibox *self;
	MemberTarget *t;
	const gchar *member;
	const gchar *room;
	const gchar *name;
	const gchar *account;
	guint8 kind;

	(void)client;
	self = LF_MULTIBOX(user_data);
	if (opcode != LF_ONLINE_OPCODE_MEMBER_TARGET)
		return;
	t = g_new0(MemberTarget, 1);
	g_variant_get(payload, "(&s&sy&s&sddd)", &member, &room, &kind, &name, &account,
	              &t->position[0], &t->position[1], &t->position[2]);
	t->kind = (LfMultiboxTargetKind)kind;
	t->name = g_strdup(name);
	t->account = g_strdup(account);
	t->room = g_strdup(room);
	g_hash_table_replace(self->targets, g_strdup(member), t);
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfMultibox *self;

	(void)client;
	self = LF_MULTIBOX(user_data);
	if (state == LF_ONLINE_STATE_ONLINE)
		return;
	g_hash_table_remove_all(self->targets);
	self->sent_kind = LF_MULTIBOX_TARGET_NONE;
	self->sent_members = 0;
	lf_multibox_stop_follow(self, "left");
}

/* any macro target replaces the party target (a member is targeted again
 * after it, by /target and /assist) */
static void
on_runner_target(
	LfMacroRunner *runner,
	LfEntity      *target,
	gpointer       user_data
){
	LfMultibox *self;

	(void)runner;
	(void)target;
	self = LF_MULTIBOX(user_data);
	if (self->party != NULL)
		lf_online_party_set_target(self->party, NULL);
}

/* ------------------------------------------------------------------ */
/* The macro runner: conditions, named units, commands                */

static void
units_state(
	LfMacroState *state,
	gpointer      user_data
){
	LfMultibox *self;
	LfPartyMember *member;

	self = LF_MULTIBOX(user_data);
	state->following = self->following != NULL;
	if (!in_group(self))
		return;
	state->in_group = TRUE;
	state->in_raid = lf_online_party_get_kind(self->party) == LF_PARTY_KIND_RAID;
	state->group_leader = lf_online_party_is_leader(self->party);
	/* the party target stands in when no entity is targeted */
	member = lf_multibox_find_member(self, NULL);
	if (!state->target_exists && member != NULL) {
		state->target_exists = member->online;
		state->target_dead = member->max_health > 0 && member->health == 0;
		state->target_hostile = FALSE;
		state->target_member = TRUE;
	}
}

static gboolean
units_resolve(
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state,
	gpointer          user_data
){
	LfMultibox *self;
	LfPartyMember *member;

	self = LF_MULTIBOX(user_data);
	member = in_group(self) ? lf_multibox_find_member(self, unit) : NULL;
	if (member == NULL || unit == NULL || *unit == '\0')
		return FALSE;
	out_state->exists = member->online;
	out_state->dead = member->max_health > 0 && member->health == 0;
	out_state->hostile = FALSE;
	out_state->member = TRUE;
	if (select)
		lf_online_party_set_target(self->party, member->account);
	return TRUE;
}

static gboolean
cmd_follow(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfMultibox *self;

	(void)runner;
	(void)command;
	self = LF_MULTIBOX(user_data);
	if (g_ascii_strcasecmp(argument, "off") == 0 || g_ascii_strcasecmp(argument, "stop") == 0) {
		lf_multibox_stop_follow(self, "stopped");
		return TRUE;
	}
	return lf_multibox_follow(self, argument, error);
}

static gboolean
cmd_stopfollow(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	lf_multibox_stop_follow(LF_MULTIBOX(user_data), "stopped");
	return TRUE;
}

/* /assist is the targeting's (lf_targeting_assist()): a unit's own
 * target by id first, then lf_multibox_assist() for a member's */

/* /multibox [on|off|invite]: the broadcast link */
static gboolean
cmd_multibox(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfMultibox *self;
	g_autofree gchar *note = NULL;

	(void)runner;
	(void)command;
	self = LF_MULTIBOX(user_data);
	if (self->link == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    "/multibox: no broadcast group (multibox.broadcast)");
		return FALSE;
	}
	if (g_ascii_strcasecmp(argument, "on") == 0 || g_ascii_strcasecmp(argument, "off") == 0) {
		lf_multibox_set_broadcasting(self, g_ascii_strcasecmp(argument, "on") == 0);
	} else if (g_ascii_strcasecmp(argument, "invite") == 0) {
		guint sent;

		sent = lf_multibox_invite_peers(self);
		note = g_strdup_printf(LF_TR("Invited %u of your clients."), sent);
		post(self, note);
		return TRUE;
	} else if (*argument != '\0') {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "/multibox [on|off|invite]");
		return FALSE;
	}
	if (lf_multibox_link_get_role(self->link) == LF_MULTIBOX_ROLE_LEADER)
		note = g_strdup_printf(LF_TR("Broadcast group %s: leader, %u clients, keys %s."),
		                       lf_multibox_link_get_group(self->link),
		                       lf_multibox_link_get_peer_count(self->link),
		                       self->broadcasting ? LF_TR("on") : LF_TR("off"));
	else
		note = g_strdup_printf(LF_TR("Broadcast group %s: member, %s."),
		                       lf_multibox_link_get_group(self->link),
		                       lf_multibox_link_is_connected(self->link) ? LF_TR("connected")
		                                                                 : LF_TR("waiting for the leader"));
	post(self, note);
	return TRUE;
}

static void
attach_runner(LfMultibox *self)
{
	LfMacroRunner *runner;
	g_autoptr(GError) error = NULL;

	runner = lf_macro_runner_attach(self->session);
	if (runner == self->runner)
		return;
	self->runner = runner;
	g_object_add_weak_pointer(G_OBJECT(runner), (gpointer *)&self->runner);
	lf_macro_runner_set_units(runner, units_state, units_resolve, self, NULL);
	self->target_id = g_signal_connect(runner, "target-changed", G_CALLBACK(on_runner_target), self);
	if (!lf_macro_runner_register_command(runner, "follow",
	                                      "/follow [name|off] - walk after a member of your group",
	                                      LF_MULTIBOX_SLASH_OWNER, cmd_follow, self, NULL, &error) ||
	    !lf_macro_runner_register_command(runner, "stopfollow", "/stopfollow - stop following",
	                                      LF_MULTIBOX_SLASH_OWNER, cmd_stopfollow, self, NULL, &error) ||
	    !lf_macro_runner_register_command(runner, "multibox",
	                                      "/multibox [on|off|invite] - your local broadcast group",
	                                      LF_MULTIBOX_SLASH_OWNER, cmd_multibox, self, NULL, &error))
		g_warning("multibox: slash commands: %s", error->message);
}

static void
detach_runner(LfMultibox *self)
{
	if (self->runner == NULL)
		return;
	if (self->target_id != 0)
		g_signal_handler_disconnect(self->runner, self->target_id);
	self->target_id = 0;
	lf_macro_runner_set_units(self->runner, NULL, NULL, NULL, NULL);
	lf_macro_runner_unregister_owner(self->runner, LF_MULTIBOX_SLASH_OWNER);
	g_object_remove_weak_pointer(G_OBJECT(self->runner), (gpointer *)&self->runner);
	self->runner = NULL;
}

/* ------------------------------------------------------------------ */
/* The broadcast                                                      */

static gboolean
matches_any(
	const gchar * const *patterns,
	const gchar         *action
){
	guint i;

	for (i = 0; patterns != NULL && patterns[i] != NULL; i++) {
		if (patterns[i][0] != '\0' && g_pattern_match_simple(patterns[i], action))
			return TRUE;
	}
	return FALSE;
}

void
lf_multibox_set_broadcast_actions(
	LfMultibox  *self,
	const gchar *patterns
){
	gchar **parts;
	guint i;

	g_return_if_fail(LF_IS_MULTIBOX(self));
	g_strfreev(self->patterns);
	parts = g_strsplit(patterns != NULL ? patterns : "", ",", -1);
	for (i = 0; parts[i] != NULL; i++)
		g_strstrip(parts[i]);
	self->patterns = parts;
}

gboolean
lf_multibox_action_is_broadcast(
	LfMultibox  *self,
	const gchar *action
){
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	if (!lf_multibox_action_is_valid(action) || matches_any(never_broadcast, action) ||
	    !matches_any((const gchar * const *)self->patterns, action))
		return FALSE;
	/* M22 (U22.3): a key group switched off holds its actions back */
	g_hash_table_iter_init(&iter, self->disabled);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		const gchar * const *patterns;

		patterns = (const gchar * const *)g_hash_table_lookup(self->groups, key);
		if (patterns != NULL && matches_any(patterns, action))
			return FALSE;
	}
	return TRUE;
}

/* whether this client's presses are the ones broadcast */
static gboolean
is_source(LfMultibox *self)
{
	if (self->link == NULL)
		return FALSE;
	switch (self->source) {
	case LF_MULTIBOX_SOURCE_THIS:
		return TRUE;
	case LF_MULTIBOX_SOURCE_OTHER:
		return FALSE;
	case LF_MULTIBOX_SOURCE_LEADER:
	default:
		return lf_multibox_link_get_role(self->link) == LF_MULTIBOX_ROLE_LEADER;
	}
}

/* a held key of the source out: to every box, or with round robin to one
 * in turn unless it is in the "movement" key group (walking goes to all) */
static guint
send_hold(
	LfMultibox  *self,
	const gchar *action,
	gboolean     down
){
	const gchar * const *movement;
	gboolean everyone;

	if (self->link == NULL)
		return 0;
	movement = (const gchar * const *)g_hash_table_lookup(self->groups, "movement");
	everyone = !self->round_robin || (movement != NULL && matches_any(movement, action));
	return lf_multibox_link_send_hold(self->link, action, down, everyone);
}

gboolean
lf_multibox_set_key_groups(
	LfMultibox   *self,
	const gchar  *spec,
	GError      **error
){
	g_autoptr(GHashTable) staged = NULL;
	g_auto(GStrv) parts = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);

	staged = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	parts = g_strsplit(spec != NULL ? spec : "", ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		g_auto(GStrv) halves = NULL;
		gchar **patterns;
		gchar *name;
		guint k;

		if (*g_strstrip(parts[i]) == '\0')
			continue;
		halves = g_strsplit(parts[i], "=", 2);
		name = g_strstrip(halves[0]);
		if (g_strv_length(halves) != 2 || !lf_multibox_group_is_valid(name)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "multibox.key-groups: '%s' is not NAME=pattern,pattern", parts[i]);
			return FALSE;
		}
		patterns = g_strsplit(halves[1], ",", -1);
		for (k = 0; patterns[k] != NULL; k++)
			g_strstrip(patterns[k]);
		g_hash_table_replace(staged, g_strdup(name), patterns);
	}
	g_hash_table_remove_all(self->groups);
	{
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_hash_table_iter_init(&iter, staged);
		while (g_hash_table_iter_next(&iter, &key, &value)) {
			g_hash_table_iter_steal(&iter);
			g_hash_table_replace(self->groups, key, value);
		}
	}
	return TRUE;
}

gboolean
lf_multibox_has_key_group(
	LfMultibox  *self,
	const gchar *group
){
	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	return group != NULL && g_hash_table_contains(self->groups, group);
}

void
lf_multibox_set_group_enabled(
	LfMultibox  *self,
	const gchar *group,
	gboolean     on
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	g_return_if_fail(group != NULL);
	if (on)
		g_hash_table_remove(self->disabled, group);
	else
		g_hash_table_add(self->disabled, g_strdup(group));
}

void
lf_multibox_set_disabled_groups(
	LfMultibox          *self,
	const gchar * const *groups
){
	guint i;

	g_return_if_fail(LF_IS_MULTIBOX(self));
	g_hash_table_remove_all(self->disabled);
	for (i = 0; groups != NULL && groups[i] != NULL; i++)
		g_hash_table_add(self->disabled, g_strdup(groups[i]));
}

gboolean
lf_multibox_get_group_enabled(
	LfMultibox  *self,
	const gchar *group
){
	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	return group != NULL && !g_hash_table_contains(self->disabled, group);
}

void
lf_multibox_set_source(
	LfMultibox       *self,
	LfMultiboxSource  source
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	self->source = source;
}

LfMultiboxSource
lf_multibox_get_source(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), LF_MULTIBOX_SOURCE_LEADER);
	return self->source;
}

void
lf_multibox_set_round_robin(
	LfMultibox *self,
	gboolean    on
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	self->round_robin = on;
	if (self->link != NULL)
		lf_multibox_link_set_round_robin(self->link, on);
}

gboolean
lf_multibox_get_round_robin(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	return self->round_robin;
}

void
lf_multibox_set_broadcasting(
	LfMultibox *self,
	gboolean    on
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	if (self->broadcasting == on)
		return;
	self->broadcasting = on;
	if (is_source(self))
		post(self, on ? LF_TR("Key broadcast on.") : LF_TR("Key broadcast off."));
}

gboolean
lf_multibox_get_broadcasting(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), FALSE);
	return self->broadcasting && is_source(self);
}

guint
lf_multibox_get_replayed_count(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), 0);
	return self->replayed;
}

guint
lf_multibox_get_sent_count(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), 0);
	return self->sent;
}

/* a member: the leader pressed @action */
static void
on_link_action(
	LfMultiboxLink *link,
	const gchar    *action,
	gpointer        user_data
){
	LfMultibox *self;

	(void)link;
	self = LF_MULTIBOX(user_data);
	/* the member's own list decides too: a leader cannot make it press
	 * what its player did not choose */
	if (!lf_multibox_action_is_broadcast(self, action) || self->input == NULL ||
	    !lf_input_has_action(self->input, action))
		return;
	if (lf_input_trigger(self->input, action))
		self->replayed++;
}

/* the gaps unit: lets go of every key the leader held here */
static void
release_member_held(LfMultibox *self)
{
	GHashTableIter iter;
	gpointer key;

	if (self->input != NULL) {
		g_hash_table_iter_init(&iter, self->member_held);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			(void)lf_input_set_held(self->input, (const gchar *)key, FALSE);
	}
	g_hash_table_remove_all(self->member_held);
}

/* a member: the leader holds @action down, or let go of it */
static void
on_link_hold(
	LfMultiboxLink *link,
	const gchar    *action,
	gboolean        down,
	gpointer        user_data
){
	LfMultibox *self;

	(void)link;
	self = LF_MULTIBOX(user_data);
	if (!lf_multibox_action_is_broadcast(self, action) || self->input == NULL ||
	    !lf_input_has_action(self->input, action))
		return;
	if (down) {
		gdouble *since;

		if (!g_hash_table_contains(self->member_held, action)) {
			(void)lf_input_set_held(self->input, action, TRUE);
			self->replayed++;
		}
		since = g_new0(gdouble, 1);
		g_hash_table_replace(self->member_held, g_strdup(action), since);
	} else if (g_hash_table_remove(self->member_held, action)) {
		(void)lf_input_set_held(self->input, action, FALSE);
	}
}

void
lf_multibox_set_link(
	LfMultibox     *self,
	LfMultiboxLink *link
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	g_return_if_fail(link == NULL || LF_IS_MULTIBOX_LINK(link));
	if (self->link == link)
		return;
	if (self->link != NULL && self->link_id != 0)
		g_signal_handler_disconnect(self->link, self->link_id);
	if (self->link != NULL && self->hold_id != 0)
		g_signal_handler_disconnect(self->link, self->hold_id);
	self->link_id = 0;
	self->hold_id = 0;
	g_clear_object(&self->link);
	/* the gaps unit: nothing stays held across links */
	release_member_held(self);
	g_hash_table_remove_all(self->leader_held);
	if (link == NULL)
		return;
	self->link = (LfMultiboxLink *)g_object_ref(link);
	if (lf_multibox_link_get_role(link) == LF_MULTIBOX_ROLE_MEMBER)
		self->link_id = g_signal_connect(link, "action", G_CALLBACK(on_link_action), self);
	/* M22 (U22.3): a leader replays the held keys of a member that is the
	 * broadcast source (the main box of a --multibox launch) */
	self->hold_id = g_signal_connect(link, "hold", G_CALLBACK(on_link_hold), self);
	lf_multibox_link_set_round_robin(link, self->round_robin);
	self->broadcasting = TRUE;
}

LfMultiboxLink *
lf_multibox_get_link(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), NULL);
	return self->link;
}

guint
lf_multibox_invite_peers(LfMultibox *self)
{
	g_auto(GStrv) names = NULL;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_MULTIBOX(self), 0);
	if (self->link == NULL || !online(self))
		return 0;
	names = lf_multibox_link_list_peer_names(self->link);
	sent = 0;
	for (i = 0; names[i] != NULL; i++) {
		LfPartyMember *already;

		already = lf_multibox_find_member(self, names[i]);
		if (already != NULL)
			continue;
		if (lf_online_party_invite(self->party, names[i]))
			sent++;
	}
	return sent;
}

/* the player's own presses: /follow stops, a leader broadcasts */
static gboolean
on_input(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMultibox *self;
	const gchar *action;

	self = LF_MULTIBOX(user_data);
	action = lf_hook_event_get_string(event, "action");
	if (action == NULL)
		return FALSE;
	/* the gaps unit: a key the leader holds is held on the members as long
	 * as it is (the edges come back from the member's own input as the
	 * hook too: those are the leader's, not the player's) */
	if (self->input != NULL && lf_input_is_held(self->input, action))
		return FALSE;
	if (!lf_hook_event_get_boolean(event, "pressed", FALSE)) {
		if (g_hash_table_remove(self->leader_held, action) && self->link != NULL)
			(void)send_hold(self, action, FALSE);
		return FALSE;
	}
	if (self->following != NULL && !matches_any(view_actions, action))
		lf_multibox_stop_follow(self, "input");
	if (lf_multibox_get_broadcasting(self) && lf_multibox_action_is_broadcast(self, action) &&
	    send_hold(self, action, TRUE) > 0) {
		self->sent++;
		g_hash_table_replace(self->leader_held, g_strdup(action), g_new0(gdouble, 1));
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* The frame                                                          */

/*
 * held_step:
 * The gaps unit: a leader repeats each held key's "hold" every
 * MULTIBOX_HOLD_REPEAT seconds (a member that missed the first, or joined
 * since, picks it up); a member lets go of a key it has not heard about
 * for MULTIBOX_HOLD_EXPIRY seconds (a lost "let", a leader gone), and of
 * every key when the link to its leader is down.
 */
static void
held_step(
	LfMultibox *self,
	gdouble     delta
){
	g_autoptr(GPtrArray) expired = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	/* the broadcast went off with keys held: the members let go */
	if (g_hash_table_size(self->leader_held) > 0 && !lf_multibox_get_broadcasting(self)) {
		g_hash_table_iter_init(&iter, self->leader_held);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			if (self->link != NULL)
				(void)send_hold(self, (const gchar *)key, FALSE);
		g_hash_table_remove_all(self->leader_held);
	}
	g_hash_table_iter_init(&iter, self->leader_held);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gdouble *since;

		since = (gdouble *)value;
		*since += delta;
		if (*since >= MULTIBOX_HOLD_REPEAT && self->link != NULL) {
			*since = 0.0;
			(void)send_hold(self, (const gchar *)key, TRUE);
		}
	}
	if (self->link == NULL || !lf_multibox_link_is_connected(self->link)) {
		release_member_held(self);
		return;
	}
	expired = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->member_held);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gdouble *since;

		since = (gdouble *)value;
		*since += delta;
		if (*since >= MULTIBOX_HOLD_EXPIRY)
			g_ptr_array_add(expired, g_strdup((const gchar *)key));
	}
	for (i = 0; i < expired->len; i++) {
		const gchar *action;

		action = (const gchar *)g_ptr_array_index(expired, i);
		g_hash_table_remove(self->member_held, action);
		if (self->input != NULL)
			(void)lf_input_set_held(self->input, action, FALSE);
	}
}

void
lf_multibox_update(
	LfMultibox *self,
	gdouble     delta
){
	g_return_if_fail(LF_IS_MULTIBOX(self));

	if (self->session == NULL)
		return;
	if (self->link != NULL) {
		lf_multibox_link_iterate(self->link);
		/* a member tells its leader who it plays as, for /multibox invite */
		if (lf_multibox_link_get_role(self->link) == LF_MULTIBOX_ROLE_MEMBER)
			lf_multibox_link_set_name(self->link, online(self)
			                          ? lf_online_client_get_display_name(self->client) : NULL);
	}

	/* the actions of this unit (unbound by default) */
	if (self->input != NULL) {
		g_autoptr(GError) error = NULL;

		if (lf_input_was_pressed(self->input, "follow") && !lf_multibox_follow(self, NULL, &error))
			post(self, error->message);
		g_clear_error(&error);
		/* the key does what /assist does: the targeting's (a unit's own
		 * target by the realm's id first), else the group's */
		if (lf_input_was_pressed(self->input, "assist")) {
			LfTargeting *targeting;
			gboolean done;

			targeting = self->session != NULL ? lf_targeting_get_for_session(self->session) : NULL;
			done = targeting != NULL ? lf_targeting_assist(targeting, NULL, &error)
			                         : lf_multibox_assist(self, NULL, &error);
			if (!done)
				post(self, error->message);
		}
		if (lf_input_was_pressed(self->input, "multibox-broadcast") && self->link != NULL)
			lf_multibox_set_broadcasting(self, !self->broadcasting);
	}

	held_step(self, delta);
	follow_step(self, delta);
	report_target(self, delta);
	if (self->tab != NULL)
		lf_targeting_online_update(self->tab, delta);
}

void
lf_multibox_set_input(
	LfMultibox *self,
	LfInput    *input
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	g_return_if_fail(input == NULL || LF_IS_INPUT(input));
	if (self->input == input)
		return;
	g_clear_object(&self->input);
	if (input != NULL)
		self->input = (LfInput *)g_object_ref(input);
}

void
lf_multibox_set_follow_distance(
	LfMultibox *self,
	gdouble     metres
){
	g_return_if_fail(LF_IS_MULTIBOX(self));
	self->follow_distance = CLAMP(isfinite(metres) ? metres : 3.0, 1.0, 20.0);
}

/* ------------------------------------------------------------------ */
/* Attaching                                                          */

static void
set_client(
	LfMultibox     *self,
	LfOnlineClient *client
){
	if (self->client == client)
		return;
	if (self->client != NULL) {
		g_signal_handler_disconnect(self->client, self->message_id);
		g_signal_handler_disconnect(self->client, self->state_id);
		lf_multibox_stop_follow(self, "left");
		g_hash_table_remove_all(self->targets);
		g_clear_pointer(&self->tab, lf_targeting_online_free);
		g_clear_object(&self->client);
		self->party = NULL;
	}
	if (client == NULL)
		return;
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->party = lf_online_party_get_for_client(client);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	/* tab targeting: the other players as units, the target by id */
	if (self->session != NULL)
		self->tab = lf_targeting_online_new(self->session, client);
}

LfMultibox *
lf_multibox_attach(
	LfSession      *session,
	LfOnlineClient *client
){
	LfMultibox *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = lf_multibox_get_for_session(session);
	if (self != NULL) {
		set_client(self, client);
		attach_runner(self);
		return self;
	}
	self = (LfMultibox *)g_object_new(LF_TYPE_MULTIBOX, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	set_client(self, client);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	self->input_id = lf_hook_bus_connect(self->hooks, LF_HOOK_INPUT_ACTION, on_input, self, NULL,
	                                     LF_HOOK_PRIORITY_DEFAULT);
	attach_runner(self);
	g_object_set_data_full(G_OBJECT(session), SESSION_KEY, self, g_object_unref);
	return self;
}

LfMultibox *
lf_multibox_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfMultibox *)g_object_get_data(G_OBJECT(session), SESSION_KEY);
}

LfOnlineClient *
lf_multibox_get_client(LfMultibox *self)
{
	g_return_val_if_fail(LF_IS_MULTIBOX(self), NULL);
	return self->client;
}

static void
lf_multibox_dispose(GObject *object)
{
	LfMultibox *self;

	self = LF_MULTIBOX(object);
	detach_runner(self);
	if (self->hooks != NULL && self->input_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->input_id);
	self->input_id = 0;
	g_clear_object(&self->hooks);
	lf_multibox_set_link(self, NULL);
	g_clear_pointer(&self->following, g_free);
	set_client(self, NULL);
	g_clear_object(&self->input);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_multibox_parent_class)->dispose(object);
}

static void
lf_multibox_finalize(GObject *object)
{
	LfMultibox *self;

	self = LF_MULTIBOX(object);
	g_hash_table_unref(self->targets);
	g_hash_table_unref(self->leader_held);
	g_hash_table_unref(self->member_held);
	g_strfreev(self->patterns);
	g_hash_table_unref(self->groups);
	g_hash_table_unref(self->disabled);
	g_free(self->stop_reason);
	g_free(self->sent_name);
	g_free(self->sent_account);
	G_OBJECT_CLASS(lf_multibox_parent_class)->finalize(object);
}

static void
lf_multibox_class_init(LfMultiboxClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_multibox_dispose;
	object_class->finalize = lf_multibox_finalize;

	signals[SIGNAL_FOLLOW_CHANGED] = g_signal_new("follow-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_multibox_init(LfMultibox *self)
{
	self->targets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, member_target_free);
	self->leader_held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->member_held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->patterns = g_new0(gchar *, 1);
	self->follow_distance = 3.0;
	self->source = LF_MULTIBOX_SOURCE_LEADER;
	self->groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	self->disabled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}
