/*
 * lf-online-finder.c - the group finder's shared rules and the client's
 * view
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  The client keeps the last finder state the server
 * sent (the server is the authority on queues, proposals and
 * instances), the quests group members offered, and re-emits the
 * server's events.  Every message was checked by lf_online_decode()
 * (lf_finder_validate_payload() below) before it gets here.
 */

#include "librefall.h"

#include <stdio.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfFinderKind, lf_finder_kind,
	G_DEFINE_ENUM_VALUE(LF_FINDER_KIND_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_KIND_DELVE, "delve"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_KIND_RAID, "raid"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_KIND_RANDOM, "random"))

G_DEFINE_ENUM_TYPE(LfFinderCommand, lf_finder_command,
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_QUEUE, "queue"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_LEAVE, "leave"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_ACCEPT, "accept"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_DECLINE, "decline"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_ROLES, "roles"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_QUIT, "quit"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_STATUS, "status"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_SHARE, "share"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_COMMAND_TAKE, "take"))

G_DEFINE_ENUM_TYPE(LfFinderStatus, lf_finder_status,
	G_DEFINE_ENUM_VALUE(LF_FINDER_STATUS_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_STATUS_QUEUED, "queued"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_STATUS_PROPOSED, "proposed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_STATUS_INSTANCE, "instance"))

G_DEFINE_ENUM_TYPE(LfFinderMemberState, lf_finder_member_state,
	G_DEFINE_ENUM_VALUE(LF_FINDER_MEMBER_PENDING, "pending"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_MEMBER_ACCEPTED, "accepted"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_MEMBER_OUTSIDE, "outside"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_MEMBER_INSIDE, "inside"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_MEMBER_OFFLINE, "offline"))

G_DEFINE_ENUM_TYPE(LfFinderEventKind, lf_finder_event_kind,
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_QUEUED, "queued"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_EXPIRED, "expired"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_PROPOSED, "proposed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_DECLINED, "declined"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_FORMED, "formed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_PROGRESS, "progress"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_COMPLETED, "completed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_JOINED, "joined"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_DEPARTED, "departed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_CLOSED, "closed"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_ROLES, "roles"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_QUEST_OFFER, "quest-offer"),
	G_DEFINE_ENUM_VALUE(LF_FINDER_EVENT_QUEST_TAKEN, "quest-taken"))

/* Daggerfall's map (the room keys' bounds) */
#define MAP_WIDTH  (1000)
#define MAP_HEIGHT (500)

/* offers a client keeps */
#define MAX_OFFERS (16)

/* ------------------------------------------------------------------ */
/* Shared rules                                                       */

guint
lf_finder_get_slots(
	LfFinderKind  kind,
	guint         raid_size,
	guint        *out_slots
){
	guint healers;

	g_return_val_if_fail(out_slots != NULL, 0);

	if (kind != LF_FINDER_KIND_RAID) {
		out_slots[LF_BOT_ROLE_TANK] = 1;
		out_slots[LF_BOT_ROLE_HEALER] = 1;
		out_slots[LF_BOT_ROLE_DAMAGE] = LF_FINDER_GROUP_SIZE - 2;
		return LF_FINDER_GROUP_SIZE;
	}
	raid_size = CLAMP(raid_size, 6u, (guint)LF_RAID_MAX_MEMBERS);
	healers = MAX(raid_size / 5, 2u);
	out_slots[LF_BOT_ROLE_TANK] = 2;
	out_slots[LF_BOT_ROLE_HEALER] = healers;
	out_slots[LF_BOT_ROLE_DAMAGE] = raid_size - 2 - healers;
	return raid_size;
}

gboolean
lf_finder_roles_from_string(
	const gchar *text,
	guint       *out_mask
){
	g_auto(GStrv) words = NULL;
	guint mask;
	guint i;

	g_return_val_if_fail(out_mask != NULL, FALSE);

	mask = 0;
	words = g_strsplit_set(text != NULL ? text : "", " ,", -1);
	for (i = 0; words[i] != NULL; i++) {
		gint role;

		if (words[i][0] == '\0')
			continue;
		if (g_ascii_strcasecmp(words[i], "any") == 0 || g_ascii_strcasecmp(words[i], "all") == 0) {
			mask |= LF_FINDER_ROLES_ALL;
			continue;
		}
		/* "dps" is the common word for damage */
		if (g_ascii_strcasecmp(words[i], "dps") == 0) {
			mask |= 1u << LF_BOT_ROLE_DAMAGE;
			continue;
		}
		if (!lf_enum_from_nick(LF_TYPE_BOT_ROLE, words[i], &role))
			return FALSE;
		mask |= 1u << (guint)role;
	}
	*out_mask = mask;
	return TRUE;
}

gchar *
lf_finder_roles_to_string(guint mask)
{
	GString *out;
	guint role;

	out = g_string_new(NULL);
	for (role = LF_BOT_ROLE_TANK; role <= LF_BOT_ROLE_DAMAGE; role++) {
		if ((mask & (1u << role)) == 0)
			continue;
		if (out->len > 0)
			g_string_append_c(out, ' ');
		g_string_append(out, lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)role));
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_finder_delve_tag(
	guint64 instance,
	guint   tier,
	guint   party,
	guint32 seed,
	guint   size
){
	return g_strdup_printf("f%" G_GUINT64_FORMAT "-t%u-p%u-s%u-n%u", instance, tier, party, seed, size);
}

gboolean
lf_finder_tag_is_finder(const gchar *tag)
{
	gsize digits;

	if (tag == NULL || tag[0] != 'f')
		return FALSE;
	digits = strspn(tag + 1, "0123456789");
	return digits > 0 && (tag[1 + digits] == '\0' || tag[1 + digits] == '-');
}

gboolean
lf_finder_parse_delve_tag(
	const gchar *tag,
	guint       *out_tier,
	guint       *out_party,
	guint32     *out_seed,
	guint       *out_size
){
	guint64 id;
	guint tier;
	guint party;
	guint seed;
	guint size;
	gint used;

	if (!lf_finder_tag_is_finder(tag))
		return FALSE;
	used = 0;
	if (sscanf(tag, "f%" G_GUINT64_FORMAT "-t%u-p%u-s%u-n%u%n", &id, &tier, &party, &seed, &size, &used) != 5 ||
	    tag[used] != '\0' || tier < 1 || tier > LF_FINDER_DELVE_TIERS || party < 1 ||
	    party > LF_FINDER_GROUP_SIZE || size < 1 || size > 4)
		return FALSE;
	if (out_tier != NULL)
		*out_tier = tier;
	if (out_party != NULL)
		*out_party = party;
	if (out_seed != NULL)
		*out_seed = (guint32)seed;
	if (out_size != NULL)
		*out_size = size;
	return TRUE;
}

static gboolean
text_ok(
	const gchar *text,
	gsize        limit
){
	return text != NULL && strlen(text) <= limit && g_utf8_validate(text, -1, NULL);
}

/* a quest name: letters, digits and '_' (QBN names such as "A0C00Y00") */
static gboolean
quest_ok(const gchar *name)
{
	gsize i;

	if (name == NULL || name[0] == '\0' || strlen(name) > LF_FINDER_MAX_QUEST)
		return FALSE;
	for (i = 0; name[i] != '\0'; i++)
		if (!g_ascii_isalnum(name[i]) && name[i] != '_')
			return FALSE;
	return TRUE;
}

static gboolean
pixel_ok(
	gint x,
	gint y
){
	return x >= 0 && x < MAP_WIDTH && y >= 0 && y < MAP_HEIGHT;
}

static gboolean
members_ok(GVariant *members)
{
	GVariantIter iter;
	const gchar *account;
	const gchar *display;
	guint8 role;
	guint8 state;
	gboolean bot;

	if (g_variant_n_children(members) > LF_RAID_MAX_MEMBERS)
		return FALSE;
	g_variant_iter_init(&iter, members);
	while (g_variant_iter_next(&iter, "(&s&syyb)", &account, &display, &role, &state, &bot)) {
		if (!lf_online_account_is_valid(account) || !text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME * 2) ||
		    role > LF_BOT_ROLE_DAMAGE || state > LF_FINDER_MEMBER_OFFLINE)
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_finder_validate_payload(
	guint     opcode,
	GVariant *payload
){
	g_return_val_if_fail(payload != NULL, FALSE);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_FINDER: {
		guint8 command;
		guint8 kind;
		gint32 x;
		gint32 y;
		guint32 tier;
		guint32 roles;
		const gchar *text;

		g_variant_get(payload, "(yyiiuu&s)", &command, &kind, &x, &y, &tier, &roles, &text);
		if (command > LF_FINDER_COMMAND_TAKE || kind > LF_FINDER_KIND_RANDOM ||
		    roles > LF_FINDER_ROLES_ALL || !text_ok(text, LF_FINDER_MAX_NAME))
			return FALSE;
		switch ((LfFinderCommand)command) {
		case LF_FINDER_COMMAND_QUEUE:
			/* a delve has a tier, nothing else has one */
			if (!pixel_ok(x, y) || roles == 0)
				return FALSE;
			return kind == LF_FINDER_KIND_DELVE ? tier >= 1 && tier <= LF_FINDER_DELVE_TIERS : tier == 0;
		case LF_FINDER_COMMAND_ROLES:
			return roles != 0;
		case LF_FINDER_COMMAND_SHARE:
		case LF_FINDER_COMMAND_TAKE:
			return quest_ok(text);
		case LF_FINDER_COMMAND_LEAVE:
		case LF_FINDER_COMMAND_ACCEPT:
		case LF_FINDER_COMMAND_DECLINE:
		case LF_FINDER_COMMAND_QUIT:
		case LF_FINDER_COMMAND_STATUS:
		default:
			return TRUE;
		}
	}
	case LF_ONLINE_OPCODE_FINDER_STATE: {
		guint8 status;
		guint8 kind;
		gint32 x;
		gint32 y;
		guint32 tier;
		guint32 roles;
		gint64 waited;
		guint32 queued;
		guint32 proposal;
		guint32 seconds;
		guint8 role;
		const gchar *name;
		g_autoptr(GVariant) members = NULL;
		guint64 instance;
		const gchar *room;
		guint32 progress;
		guint32 objective;
		gboolean completed;

		g_variant_get(payload, "(yyiiuuxuuuy&s@a(ssyyb)t&suub)", &status, &kind, &x, &y, &tier,
		              &roles, &waited, &queued, &proposal, &seconds, &role, &name, &members,
		              &instance, &room, &progress, &objective, &completed);
		(void)queued;
		(void)seconds;
		(void)completed;
		if (status > LF_FINDER_STATUS_INSTANCE || kind > LF_FINDER_KIND_RANDOM ||
		    tier > LF_FINDER_DELVE_TIERS || roles > LF_FINDER_ROLES_ALL || waited < 0 ||
		    role > LF_BOT_ROLE_DAMAGE || !text_ok(name, LF_FINDER_MAX_NAME) || !members_ok(members) ||
		    progress > 100000 || objective > 100000)
			return FALSE;
		if (status == LF_FINDER_STATUS_IDLE)
			return TRUE;
		if (!pixel_ok(x, y))
			return FALSE;
		if (status == LF_FINDER_STATUS_PROPOSED && proposal == 0)
			return FALSE;
		if (status == LF_FINDER_STATUS_INSTANCE)
			return instance != 0 && lf_online_room_key_get_instance(room) != NULL;
		return room[0] == '\0';
	}
	case LF_ONLINE_OPCODE_FINDER_EVENT: {
		guint8 kind;
		const gchar *name;
		const gchar *activity;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&s&su)", &kind, &name, &activity, &text, &number);
		(void)number;
		return kind <= LF_FINDER_EVENT_QUEST_TAKEN && text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME * 2) &&
		       text_ok(activity, LF_FINDER_MAX_NAME) && text_ok(text, 256) &&
		       (kind != LF_FINDER_EVENT_QUEST_OFFER || quest_ok(text));
	}
	default:
		return FALSE;
	}
}

/* ------------------------------------------------------------------ */
/* LfOnlineFinder                                                     */

#define FINDER_KEY "lf-online-finder"

struct _LfOnlineFinder {
	GObject          parent_instance;
	LfOnlineClient  *client;      /* weak: the client owns its view */
	gulong           message_id;
	gulong           state_id;
	LfFinderStatus   status;
	LfFinderKind     kind;
	gint             map_x;
	gint             map_y;
	guint            tier;
	guint            roles;
	gint64           waited;
	guint            queued;
	guint            proposal;
	guint            seconds;
	gint             role;
	gchar           *name;
	GVariant        *members;     /* a(ssyyb) */
	guint64          instance;
	gchar           *room;
	guint            progress;
	guint            objective;
	gboolean         completed;
	GPtrArray       *offers;      /* GVariant* (ss), newest last */
	GVariant        *offers_cache;
};

G_DEFINE_FINAL_TYPE(LfOnlineFinder, lf_online_finder, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_EVENT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static GVariant *
no_members(void)
{
	return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(ssyyb)"), NULL, 0));
}

/* back to "nothing known": offline, or a fresh connection */
static void
reset(LfOnlineFinder *self)
{
	self->status = LF_FINDER_STATUS_IDLE;
	self->kind = LF_FINDER_KIND_DUNGEON;
	self->map_x = self->map_y = 0;
	self->tier = 0;
	self->waited = 0;
	self->queued = 0;
	self->proposal = 0;
	self->seconds = 0;
	self->role = LF_BOT_ROLE_DAMAGE;
	g_clear_pointer(&self->name, g_free);
	g_clear_pointer(&self->members, g_variant_unref);
	self->members = no_members();
	self->instance = 0;
	g_clear_pointer(&self->room, g_free);
	self->progress = 0;
	self->objective = 0;
	self->completed = FALSE;
}

static void
add_offer(
	LfOnlineFinder *self,
	const gchar    *from,
	const gchar    *quest
){
	guint i;

	/* one offer per quest: the newest sharer */
	lf_online_finder_forget_offer(self, quest);
	for (i = self->offers->len; i >= MAX_OFFERS; i--)
		g_ptr_array_remove_index(self->offers, 0);
	g_ptr_array_add(self->offers, g_variant_ref_sink(g_variant_new("(ss)", from, quest)));
	g_clear_pointer(&self->offers_cache, g_variant_unref);
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlineFinder *self;

	(void)client;
	self = LF_ONLINE_FINDER(user_data);
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_FINDER_STATE: {
		guint8 status;
		guint8 kind;
		guint8 role;
		const gchar *name;
		const gchar *room;
		GVariant *members;

		g_variant_get(payload, "(yyiiuuxuuuy&s@a(ssyyb)t&suub)", &status, &kind, &self->map_x,
		              &self->map_y, &self->tier, &self->roles, &self->waited, &self->queued,
		              &self->proposal, &self->seconds, &role, &name, &members, &self->instance,
		              &room, &self->progress, &self->objective, &self->completed);
		self->status = (LfFinderStatus)status;
		self->kind = (LfFinderKind)kind;
		self->role = role;
		g_free(self->name);
		self->name = status != LF_FINDER_STATUS_IDLE ? g_strdup(name) : NULL;
		g_free(self->room);
		self->room = room[0] != '\0' ? g_strdup(room) : NULL;
		g_clear_pointer(&self->members, g_variant_unref);
		self->members = members;
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
		break;
	}
	case LF_ONLINE_OPCODE_FINDER_EVENT: {
		guint8 kind;
		const gchar *name;
		const gchar *activity;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&s&su)", &kind, &name, &activity, &text, &number);
		if (kind == LF_FINDER_EVENT_QUEST_OFFER)
			add_offer(self, name, text);
		g_signal_emit(self, signals[SIGNAL_EVENT], 0, (gint)kind, name, activity, text, (guint)number);
		break;
	}
	default:
		break;
	}
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineFinder *self;

	(void)client;
	self = LF_ONLINE_FINDER(user_data);
	if (state == LF_ONLINE_STATE_ONLINE)
		return;
	reset(self);
	g_ptr_array_set_size(self->offers, 0);
	g_clear_pointer(&self->offers_cache, g_variant_unref);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
lf_online_finder_dispose(GObject *object)
{
	LfOnlineFinder *self;

	self = LF_ONLINE_FINDER(object);
	if (self->client != NULL) {
		g_clear_signal_handler(&self->message_id, self->client);
		g_clear_signal_handler(&self->state_id, self->client);
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
		self->client = NULL;
	}
	G_OBJECT_CLASS(lf_online_finder_parent_class)->dispose(object);
}

static void
lf_online_finder_finalize(GObject *object)
{
	LfOnlineFinder *self;

	self = LF_ONLINE_FINDER(object);
	g_free(self->name);
	g_free(self->room);
	g_clear_pointer(&self->members, g_variant_unref);
	g_clear_pointer(&self->offers, g_ptr_array_unref);
	g_clear_pointer(&self->offers_cache, g_variant_unref);
	G_OBJECT_CLASS(lf_online_finder_parent_class)->finalize(object);
}

static void
lf_online_finder_class_init(LfOnlineFinderClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_finder_dispose;
	object_class->finalize = lf_online_finder_finalize;

	/**
	 * LfOnlineFinder::changed:
	 * @self: the view
	 *
	 * A new state arrived from the server (or the connection ended).
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LfOnlineFinder::event:
	 * @self: the view
	 * @kind: an #LfFinderEventKind
	 * @name: who
	 * @activity: the activity's name
	 * @text: more (a reason, a room key, a quest)
	 * @number: a count (seconds, foes, gold, a role mask)
	 *
	 * Something happened in the group finder.
	 */
	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
		G_TYPE_UINT);
}

static void
lf_online_finder_init(LfOnlineFinder *self)
{
	self->offers = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	self->members = no_members();
	self->role = LF_BOT_ROLE_DAMAGE;
}

LfOnlineFinder *
lf_online_finder_get_for_client(LfOnlineClient *client)
{
	LfOnlineFinder *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineFinder *)g_object_get_data(G_OBJECT(client), FINDER_KEY);
	if (self != NULL)
		return self;
	self = (LfOnlineFinder *)g_object_new(LF_TYPE_ONLINE_FINDER, NULL);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	/* the client owns its view: it goes when the client goes */
	g_object_set_data_full(G_OBJECT(client), FINDER_KEY, self, g_object_unref);
	return self;
}

LfOnlineClient *
lf_online_finder_get_client(LfOnlineFinder *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), NULL);
	return self->client;
}

gboolean
lf_online_finder_request(
	LfOnlineFinder  *self,
	LfFinderCommand  command,
	LfFinderKind     kind,
	gint             map_x,
	gint             map_y,
	guint            tier,
	guint            roles,
	const gchar     *text
){
	g_autoptr(GVariant) payload = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), FALSE);

	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	payload = g_variant_ref_sink(g_variant_new("(yyiiuus)", (guint8)command, (guint8)kind, (gint32)map_x,
	                                           (gint32)map_y, (guint32)tier, (guint32)roles,
	                                           text != NULL ? text : ""));
	/* a request the server would refuse as malformed never leaves */
	if (!lf_finder_validate_payload(LF_ONLINE_OPCODE_FINDER, payload))
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_FINDER, g_variant_ref(payload));
}

LfFinderStatus
lf_online_finder_get_status(LfOnlineFinder *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), LF_FINDER_STATUS_IDLE);
	return self->status;
}

const gchar *
lf_online_finder_get_activity(
	LfOnlineFinder *self,
	LfFinderKind   *out_kind,
	gint           *out_map_x,
	gint           *out_map_y,
	guint          *out_tier
){
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), NULL);

	if (out_kind != NULL)
		*out_kind = self->kind;
	if (out_map_x != NULL)
		*out_map_x = self->map_x;
	if (out_map_y != NULL)
		*out_map_y = self->map_y;
	if (out_tier != NULL)
		*out_tier = self->tier;
	return self->name;
}

guint
lf_online_finder_get_roles(LfOnlineFinder *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), 0);
	return self->roles;
}

gint
lf_online_finder_get_role(LfOnlineFinder *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), LF_BOT_ROLE_DAMAGE);
	return self->role;
}

gint64
lf_online_finder_get_wait(
	LfOnlineFinder *self,
	guint          *out_queued
){
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), 0);

	if (out_queued != NULL)
		*out_queued = self->queued;
	return self->waited;
}

guint
lf_online_finder_get_proposal(
	LfOnlineFinder *self,
	guint          *out_seconds
){
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), 0);

	if (out_seconds != NULL)
		*out_seconds = self->seconds;
	return self->status == LF_FINDER_STATUS_PROPOSED ? self->proposal : 0;
}

GVariant *
lf_online_finder_get_members(LfOnlineFinder *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), NULL);
	return self->members;
}

guint64
lf_online_finder_get_instance(
	LfOnlineFinder  *self,
	const gchar    **out_room
){
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), 0);

	if (out_room != NULL)
		*out_room = self->room;
	return self->instance;
}

guint
lf_online_finder_get_progress(
	LfOnlineFinder *self,
	guint          *out_objective,
	gboolean       *out_completed
){
	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), 0);

	if (out_objective != NULL)
		*out_objective = self->objective;
	if (out_completed != NULL)
		*out_completed = self->completed;
	return self->progress;
}

GVariant *
lf_online_finder_get_offers(LfOnlineFinder *self)
{
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), NULL);

	if (self->offers_cache == NULL) {
		g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ss)"));
		for (i = 0; i < self->offers->len; i++)
			g_variant_builder_add_value(&builder, (GVariant *)g_ptr_array_index(self->offers, i));
		self->offers_cache = g_variant_ref_sink(g_variant_builder_end(&builder));
	}
	return self->offers_cache;
}

gboolean
lf_online_finder_forget_offer(
	LfOnlineFinder *self,
	const gchar    *quest
){
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_FINDER(self), FALSE);

	for (i = 0; i < self->offers->len; i++) {
		const gchar *name;

		g_variant_get_child((GVariant *)g_ptr_array_index(self->offers, i), 1, "&s", &name);
		if (g_strcmp0(name, quest) == 0) {
			g_ptr_array_remove_index(self->offers, i);
			g_clear_pointer(&self->offers_cache, g_variant_unref);
			return TRUE;
		}
	}
	return FALSE;
}
