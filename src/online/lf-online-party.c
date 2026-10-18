/*
 * lf-online-party.c - the group rules shared by server and client, the
 * group messages' content checks, and the client's view of its group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  The view (#LfOnlineParty) only mirrors what the
 * server says: every decision (who is in, who leads, who gets an item)
 * is the server's (lf-server-groups.c).  The view keeps the last state,
 * the open invitations and rolls, and the member the player targeted on
 * the party frames, and turns the server's messages into signals.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfPartyKind, lf_party_kind,
	G_DEFINE_ENUM_VALUE(LF_PARTY_KIND_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_KIND_RAID, "raid"))

G_DEFINE_ENUM_TYPE(LfPartyLootRule, lf_party_loot_rule,
	G_DEFINE_ENUM_VALUE(LF_PARTY_LOOT_FREE_FOR_ALL, "free-for-all"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_LOOT_ROUND_ROBIN, "round-robin"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_LOOT_MASTER_LOOTER, "master-looter"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_LOOT_NEED_GREED, "need-greed"))

G_DEFINE_ENUM_TYPE(LfPartyRollChoice, lf_party_roll_choice,
	G_DEFINE_ENUM_VALUE(LF_PARTY_ROLL_PASS, "pass"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_ROLL_GREED, "greed"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_ROLL_NEED, "need"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_ROLL_ASSIGNED, "assigned"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_ROLL_KEPT, "kept"))

G_DEFINE_ENUM_TYPE(LfPartyReady, lf_party_ready,
	G_DEFINE_ENUM_VALUE(LF_PARTY_READY_UNKNOWN, "unknown"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_READY_YES, "yes"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_READY_NO, "no"))

G_DEFINE_ENUM_TYPE(LfPartyCommand, lf_party_command,
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_INVITE, "invite"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_ACCEPT, "accept"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_DECLINE, "decline"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_LEAVE, "leave"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_KICK, "kick"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_PROMOTE, "promote"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_RAID, "raid"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_MOVE, "move"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_LOOT_RULE, "loot-rule"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_READY_CHECK, "ready-check"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_READY, "ready"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_ROLL, "roll"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_ASSIGN, "assign"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_COMMAND_PORTAL, "portal"))

G_DEFINE_ENUM_TYPE(LfPartyEventKind, lf_party_event_kind,
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_INVITED, "invited"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_DECLINED, "declined"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_LAPSED, "lapsed"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_JOINED, "joined"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_KICKED, "kicked"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_PROMOTED, "promoted"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_DISBANDED, "disbanded"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_RAID, "raid"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_PARTY, "party"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_MOVED, "moved"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_LOOT_RULE, "loot-rule"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_READY_CHECK, "ready-check"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_READY_DONE, "ready-done"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_ONLINE, "online"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_OFFLINE, "offline"),
	G_DEFINE_ENUM_VALUE(LF_PARTY_EVENT_PORTAL, "portal"))

/* the object data key of the client's view */
#define PARTY_KEY "lf-online-party"

/* the largest coordinate a group message may carry (as the protocol's) */
#define COORD_LIMIT (1.0e7)

/* ------------------------------------------------------------------ */
/* Content checks                                                     */

static gboolean
text_ok(
	const gchar *text,
	gsize        limit
){
	return text != NULL && strlen(text) <= limit && g_utf8_validate(text, -1, NULL);
}

/* empty, or a well formed account */
static gboolean
account_or_empty(const gchar *account)
{
	return account[0] == '\0' || lf_online_account_is_valid(account);
}

static gboolean
coord_ok(gdouble value)
{
	return isfinite(value) && fabs(value) <= COORD_LIMIT;
}

static gboolean
validate_members(GVariant *members)
{
	GVariantIter iter;
	const gchar *account;
	const gchar *display;
	guint8 subgroup;
	gboolean online;
	guint8 ready;
	guint32 v[7];
	const gchar *room;
	gdouble x;
	gdouble y;
	gdouble z;
	guint count;

	count = 0;
	g_variant_iter_init(&iter, members);
	while (g_variant_iter_next(&iter, "(&s&sybyuuuuuuu&sddd)", &account, &display, &subgroup,
	                           &online, &ready, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
	                           &room, &x, &y, &z)) {
		(void)online;
		if (++count > LF_RAID_MAX_MEMBERS || !lf_online_account_is_valid(account) ||
		    !text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) ||
		    subgroup > LF_RAID_MAX_MEMBERS / LF_RAID_SUBGROUP_SIZE ||
		    ready > LF_PARTY_READY_NO ||
		    v[0] > v[1] || v[2] > v[3] || v[4] > v[5] || v[1] > LF_PARTY_MAX_VITAL ||
		    v[3] > LF_PARTY_MAX_VITAL || v[5] > LF_PARTY_MAX_VITAL || v[6] > 1000 ||
		    (room[0] != '\0' && !lf_online_room_key_parse(room, NULL, NULL, NULL)) ||
		    !coord_ok(x) || !coord_ok(y) || !coord_ok(z))
			return FALSE;
	}
	return TRUE;
}

static gboolean
validate_items(GVariant *items)
{
	GVariantIter iter;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state;
	guint count;

	count = 0;
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&syu@ay)", &name, &tier, &value, &state)) {
		gboolean ok;

		(void)value;
		ok = ++count <= LF_PARTY_LOOT_ITEMS && text_ok(name, 64) && name[0] != '\0' &&
		     tier <= LF_ITEM_TIER_ARTIFACT && g_variant_get_size(state) > 0 &&
		     g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT;
		g_variant_unref(state);
		if (!ok)
			return FALSE;
	}
	return count > 0;
}

gboolean
lf_party_validate_payload(
	guint     opcode,
	GVariant *payload
){
	g_return_val_if_fail(payload != NULL, FALSE);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_PARTY: {
		guint8 command;
		const gchar *target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&su)", &command, &target, &text, &number);
		/* the target may be a display name: free text within the limit */
		return command <= LF_PARTY_COMMAND_PORTAL && text_ok(target, LF_ONLINE_MAX_DISPLAY_NAME * 2) &&
		       text_ok(text, 64) &&
		       (command != LF_PARTY_COMMAND_PORTAL || number < 1000u * 500u);
	}
	case LF_ONLINE_OPCODE_VITALS: {
		guint32 v[7];

		g_variant_get(payload, "(uuuuuuu)", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
		return v[0] <= v[1] && v[2] <= v[3] && v[4] <= v[5] && v[1] <= LF_PARTY_MAX_VITAL &&
		       v[3] <= LF_PARTY_MAX_VITAL && v[5] <= LF_PARTY_MAX_VITAL && v[6] >= 1 &&
		       v[6] <= 1000;
	}
	case LF_ONLINE_OPCODE_KILL: {
		gint32 mobile;
		const gchar *name;

		g_variant_get(payload, "(i&s)", &mobile, &name);
		return mobile >= -1 && mobile < 1000000 && text_ok(name, 64);
	}
	case LF_ONLINE_OPCODE_LOOT: {
		const gchar *source;
		g_autoptr(GVariant) items = NULL;

		g_variant_get(payload, "(&s@a(syuay))", &source, &items);
		return text_ok(source, 64) && validate_items(items);
	}
	case LF_ONLINE_OPCODE_PARTY_STATE: {
		guint64 id;
		guint8 kind;
		const gchar *leader;
		const gchar *master;
		guint8 rule;
		guint8 threshold;
		guint32 ready;
		g_autoptr(GVariant) members = NULL;

		g_variant_get(payload, "(ty&s&syyu@a(ssybyuuuuuuusddd))", &id, &kind, &leader, &master,
		              &rule, &threshold, &ready, &members);
		(void)ready;
		if (id == 0)
			return leader[0] == '\0' && g_variant_n_children(members) == 0;
		return kind <= LF_PARTY_KIND_RAID && lf_online_account_is_valid(leader) &&
		       account_or_empty(master) && rule <= LF_PARTY_LOOT_NEED_GREED &&
		       threshold <= LF_ITEM_TIER_ARTIFACT && validate_members(members);
	}
	case LF_ONLINE_OPCODE_PARTY_EVENT: {
		guint8 kind;
		const gchar *account;
		const gchar *display;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&s&su)", &kind, &account, &display, &text, &number);
		return kind <= LF_PARTY_EVENT_PORTAL && account_or_empty(account) &&
		       text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) && text_ok(text, 1024) &&
		       (kind != LF_PARTY_EVENT_PORTAL || number < 1000u * 500u);
	}
	case LF_ONLINE_OPCODE_LOOT_ROLL: {
		guint32 roll;
		const gchar *item;
		const gchar *looter;
		guint8 tier;
		guint32 value;
		guint8 mode;
		guint32 seconds;

		g_variant_get(payload, "(u&s&syuyu)", &roll, &item, &looter, &tier, &value, &mode,
		              &seconds);
		(void)value;
		return roll != 0 && text_ok(item, 64) && text_ok(looter, LF_ONLINE_MAX_DISPLAY_NAME) &&
		       tier <= LF_ITEM_TIER_ARTIFACT && mode <= 1 && seconds <= 3600;
	}
	case LF_ONLINE_OPCODE_LOOT_AWARD: {
		guint32 roll;
		const gchar *item;
		const gchar *winner;
		const gchar *display;
		guint8 choice;
		guint32 value;
		g_autoptr(GVariant) state = NULL;

		g_variant_get(payload, "(u&s&s&syu@ay)", &roll, &item, &winner, &display, &choice, &value,
		              &state);
		(void)roll;
		return text_ok(item, 64) && lf_online_account_is_valid(winner) &&
		       text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) && choice <= LF_PARTY_ROLL_KEPT &&
		       value <= 100 && g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT;
	}
	case LF_ONLINE_OPCODE_CREDIT: {
		const gchar *account;
		const gchar *display;
		gint32 mobile;
		const gchar *name;

		g_variant_get(payload, "(&s&si&s)", &account, &display, &mobile, &name);
		return lf_online_account_is_valid(account) &&
		       text_ok(display, LF_ONLINE_MAX_DISPLAY_NAME) && mobile >= -1 &&
		       mobile < 1000000 && text_ok(name, 64);
	}
	default:
		return FALSE;
	}
}

/* ------------------------------------------------------------------ */
/* Rules                                                              */

gboolean
lf_party_item_is_rollable(
	LfItemTier tier,
	guint      value,
	LfItemTier threshold
){
	/* classic items (no tier rolled) are rolled for by their worth */
	if (tier == LF_ITEM_TIER_NONE)
		return value >= LF_PARTY_ROLL_VALUE;
	return tier >= threshold;
}

gint
lf_party_roll_winner(
	const LfPartyRollChoice *choices,
	const guint             *rolls,
	guint                    n
){
	gint best;
	guint i;

	best = -1;
	for (i = 0; i < n; i++) {
		if (choices[i] != LF_PARTY_ROLL_NEED && choices[i] != LF_PARTY_ROLL_GREED)
			continue;
		if (best < 0 ||
		    /* need beats greed */
		    (choices[i] == LF_PARTY_ROLL_NEED && choices[best] == LF_PARTY_ROLL_GREED) ||
		    /* the same choice: the higher roll; the first of equals stays */
		    (choices[i] == choices[best] && rolls[i] > rolls[best]))
			best = (gint)i;
	}
	return best;
}

gint
lf_party_round_robin_next(
	const gchar * const *members,
	const gchar * const *eligible,
	guint               *cursor
){
	guint n;
	guint i;

	g_return_val_if_fail(members != NULL && eligible != NULL && cursor != NULL, -1);

	n = g_strv_length((gchar **)members);
	for (i = 0; i < n; i++) {
		guint index;

		index = (*cursor + i) % n;
		if (g_strv_contains(eligible, members[index])) {
			*cursor = (index + 1) % n;
			return (gint)index;
		}
	}
	return -1;
}

/* ------------------------------------------------------------------ */
/* LfPartyMember                                                      */

G_DEFINE_BOXED_TYPE(LfPartyMember, lf_party_member, lf_party_member_ref, lf_party_member_unref)

static LfPartyMember *
member_new(void)
{
	LfPartyMember *self;

	self = g_new0(LfPartyMember, 1);
	self->ref_count = 1;
	return self;
}

LfPartyMember *
lf_party_member_ref(LfPartyMember *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_party_member_unref(LfPartyMember *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->account);
	g_free(self->display_name);
	g_free(self->room);
	g_free(self);
}

/* ------------------------------------------------------------------ */
/* LfOnlineParty                                                      */

typedef struct {
	guint       id;
	gchar      *item;
	LfItemTier  tier;
	gboolean    assign;
} OpenRoll;

struct _LfOnlineParty {
	GObject          parent_instance;
	LfOnlineClient  *client;       /* weak: the client owns its view */
	gulong           message_id;
	gulong           state_id;
	guint64          group_id;
	LfPartyKind      kind;
	gchar           *leader;
	gchar           *master;
	LfPartyLootRule  rule;
	LfItemTier       threshold;
	guint            ready_check;
	GPtrArray       *members;      /* LfPartyMember */
	GPtrArray       *invites;      /* gchar*: inviters, the latest last */
	GArray          *rolls;        /* OpenRoll */
	gchar           *target;
	guint32          vitals[7];
	gboolean         vitals_sent;
	guint            serial;
	/* the latest portal a member near opened */
	gint             portal_x;
	gint             portal_y;
	gchar           *portal_place;
	gchar           *portal_opener;
	gint64           portal_until;
};

G_DEFINE_FINAL_TYPE(LfOnlineParty, lf_online_party, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_EVENT,
	SIGNAL_ROLL,
	SIGNAL_AWARD,
	SIGNAL_CREDIT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
open_roll_clear(gpointer data)
{
	g_free(((OpenRoll *)data)->item);
}

/* the group is gone (left, kicked, disbanded, offline): forget it all */
static void
forget_group(LfOnlineParty *self)
{
	self->group_id = 0;
	self->kind = LF_PARTY_KIND_PARTY;
	g_clear_pointer(&self->leader, g_free);
	g_clear_pointer(&self->master, g_free);
	self->rule = LF_PARTY_LOOT_FREE_FOR_ALL;
	self->threshold = LF_ITEM_TIER_UNCOMMON;
	self->ready_check = 0;
	g_ptr_array_set_size(self->members, 0);
	g_array_set_size(self->rolls, 0);
	g_clear_pointer(&self->target, g_free);
	self->vitals_sent = FALSE;
	lf_online_party_close_portal(self);
}

static void
remove_roll(
	LfOnlineParty *self,
	guint          id
){
	guint i;

	for (i = 0; i < self->rolls->len; i++) {
		if (g_array_index(self->rolls, OpenRoll, i).id == id) {
			g_array_remove_index(self->rolls, i);
			return;
		}
	}
}

static void
remove_invite(
	LfOnlineParty *self,
	const gchar   *inviter
){
	guint i;

	for (i = 0; i < self->invites->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(self->invites, i), inviter) == 0) {
			g_ptr_array_remove_index(self->invites, i);
			return;
		}
	}
}

static void
handle_state(
	LfOnlineParty *self,
	GVariant      *payload
){
	g_autoptr(GVariant) members = NULL;
	GVariantIter iter;
	guint64 id;
	guint8 kind;
	const gchar *leader;
	const gchar *master;
	guint8 rule;
	guint8 threshold;
	guint32 ready;
	const gchar *account;
	const gchar *display;
	guint8 subgroup;
	gboolean online;
	guint8 answer;
	guint32 v[7];
	const gchar *room;
	gdouble x;
	gdouble y;
	gdouble z;

	g_variant_get(payload, "(ty&s&syyu@a(ssybyuuuuuuusddd))", &id, &kind, &leader, &master, &rule,
	              &threshold, &ready, &members);
	if (id == 0) {
		forget_group(self);
	} else {
		/* a new group: the last one's rolls and target do not carry over */
		if (id != self->group_id) {
			g_array_set_size(self->rolls, 0);
			g_clear_pointer(&self->target, g_free);
			self->vitals_sent = FALSE;
		}
		self->group_id = id;
		self->kind = (LfPartyKind)kind;
		g_free(self->leader);
		self->leader = g_strdup(leader);
		g_free(self->master);
		self->master = master[0] != '\0' ? g_strdup(master) : NULL;
		self->rule = (LfPartyLootRule)rule;
		self->threshold = (LfItemTier)threshold;
		self->ready_check = ready;
		g_ptr_array_set_size(self->members, 0);
		g_variant_iter_init(&iter, members);
		while (g_variant_iter_next(&iter, "(&s&sybyuuuuuuu&sddd)", &account, &display, &subgroup,
		                           &online, &answer, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
		                           &v[6], &room, &x, &y, &z)) {
			LfPartyMember *member;

			member = member_new();
			member->account = g_strdup(account);
			member->display_name = g_strdup(display);
			member->subgroup = subgroup;
			member->online = online;
			member->ready = (LfPartyReady)answer;
			member->health = v[0];
			member->max_health = v[1];
			member->magicka = v[2];
			member->max_magicka = v[3];
			member->fatigue = v[4];
			member->max_fatigue = v[5];
			member->level = v[6];
			member->room = g_strdup(room);
			member->position[0] = x;
			member->position[1] = y;
			member->position[2] = z;
			g_ptr_array_add(self->members, member);
		}
		/* a target who left is forgotten */
		if (self->target != NULL && lf_online_party_get_member(self, self->target) == NULL)
			g_clear_pointer(&self->target, g_free);
	}
	self->serial++;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
handle_event(
	LfOnlineParty *self,
	GVariant      *payload
){
	guint8 kind;
	const gchar *account;
	const gchar *display;
	const gchar *text;
	guint32 number;

	g_variant_get(payload, "(y&s&s&su)", &kind, &account, &display, &text, &number);
	switch ((LfPartyEventKind)kind) {
	case LF_PARTY_EVENT_INVITED:
		/* the latest invitation is answered first */
		remove_invite(self, account);
		if (self->invites->len >= 16)
			g_ptr_array_remove_index(self->invites, 0);
		g_ptr_array_add(self->invites, g_strdup(account));
		break;
	case LF_PARTY_EVENT_LAPSED:
		remove_invite(self, account);
		break;
	case LF_PARTY_EVENT_JOINED:
		/* joining one group drops the other invitations' view */
		if (g_strcmp0(account, lf_online_client_get_account(self->client)) == 0)
			g_ptr_array_set_size(self->invites, 0);
		break;
	case LF_PARTY_EVENT_DISBANDED:
		forget_group(self);
		self->serial++;
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
		break;
	case LF_PARTY_EVENT_PORTAL:
		g_free(self->portal_place);
		g_free(self->portal_opener);
		self->portal_place = g_strdup(text);
		self->portal_opener = g_strdup(display);
		self->portal_x = (gint)(number % 1000u);
		self->portal_y = (gint)(number / 1000u);
		self->portal_until = g_get_monotonic_time() + LF_PARTY_PORTAL_SECONDS * G_USEC_PER_SEC;
		break;
	case LF_PARTY_EVENT_DECLINED:
	case LF_PARTY_EVENT_LEFT:
	case LF_PARTY_EVENT_KICKED:
	case LF_PARTY_EVENT_PROMOTED:
	case LF_PARTY_EVENT_RAID:
	case LF_PARTY_EVENT_PARTY:
	case LF_PARTY_EVENT_MOVED:
	case LF_PARTY_EVENT_LOOT_RULE:
	case LF_PARTY_EVENT_READY_CHECK:
	case LF_PARTY_EVENT_READY_DONE:
	case LF_PARTY_EVENT_REFUSED:
	case LF_PARTY_EVENT_ONLINE:
	case LF_PARTY_EVENT_OFFLINE:
	default:
		break;
	}
	g_signal_emit(self, signals[SIGNAL_EVENT], 0, (gint)kind, account, display, text, number);
}

static void
handle_roll(
	LfOnlineParty *self,
	GVariant      *payload
){
	OpenRoll roll;
	guint32 id;
	const gchar *item;
	const gchar *looter;
	guint8 tier;
	guint32 value;
	guint8 mode;
	guint32 seconds;

	g_variant_get(payload, "(u&s&syuyu)", &id, &item, &looter, &tier, &value, &mode, &seconds);
	(void)value;
	(void)seconds;
	remove_roll(self, id);
	roll.id = id;
	roll.item = g_strdup(item);
	roll.tier = (LfItemTier)tier;
	roll.assign = mode == 1;
	g_array_append_val(self->rolls, roll);
	g_signal_emit(self, signals[SIGNAL_ROLL], 0, (guint)id, item, looter, (gboolean)(mode == 1));
}

static void
handle_award(
	LfOnlineParty *self,
	GVariant      *payload
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GBytes) bytes = NULL;
	guint32 id;
	const gchar *item;
	const gchar *winner;
	const gchar *display;
	guint8 choice;
	guint32 value;

	g_variant_get(payload, "(u&s&s&syu@ay)", &id, &item, &winner, &display, &choice, &value, &state);
	if (id != 0)
		remove_roll(self, id);
	if (g_variant_get_size(state) > 0)
		bytes = g_variant_get_data_as_bytes(state);
	g_signal_emit(self, signals[SIGNAL_AWARD], 0, (guint)id, item, winner, display, (gint)choice,
	              (guint)value, bytes);
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlineParty *self;

	(void)client;
	self = LF_ONLINE_PARTY(user_data);
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_PARTY_STATE:
		handle_state(self, payload);
		break;
	case LF_ONLINE_OPCODE_PARTY_EVENT:
		handle_event(self, payload);
		break;
	case LF_ONLINE_OPCODE_LOOT_ROLL:
		handle_roll(self, payload);
		break;
	case LF_ONLINE_OPCODE_LOOT_AWARD:
		handle_award(self, payload);
		break;
	case LF_ONLINE_OPCODE_CREDIT: {
		const gchar *account;
		const gchar *display;
		gint32 mobile;
		const gchar *name;

		g_variant_get(payload, "(&s&si&s)", &account, &display, &mobile, &name);
		g_signal_emit(self, signals[SIGNAL_CREDIT], 0, account, display, (gint)mobile, name);
		break;
	}
	default:
		break;
	}
}

/* offline, refused or failed: the server keeps the group, the view not */
static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineParty *self;

	(void)client;
	self = LF_ONLINE_PARTY(user_data);
	if (state == LF_ONLINE_STATE_ONLINE)
		return;
	if (self->group_id != 0 || self->invites->len > 0) {
		forget_group(self);
		g_ptr_array_set_size(self->invites, 0);
		self->serial++;
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	}
}

static void
lf_online_party_dispose(GObject *object)
{
	LfOnlineParty *self;

	self = LF_ONLINE_PARTY(object);
	if (self->client != NULL) {
		g_signal_handler_disconnect(self->client, self->message_id);
		g_signal_handler_disconnect(self->client, self->state_id);
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
		self->client = NULL;
	}
	G_OBJECT_CLASS(lf_online_party_parent_class)->dispose(object);
}

static void
lf_online_party_finalize(GObject *object)
{
	LfOnlineParty *self;

	self = LF_ONLINE_PARTY(object);
	g_free(self->leader);
	g_free(self->master);
	g_free(self->target);
	g_free(self->portal_place);
	g_free(self->portal_opener);
	g_ptr_array_unref(self->members);
	g_ptr_array_unref(self->invites);
	g_array_unref(self->rolls);
	G_OBJECT_CLASS(lf_online_party_parent_class)->finalize(object);
}

static void
lf_online_party_class_init(LfOnlinePartyClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_party_dispose;
	object_class->finalize = lf_online_party_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_STRING,
		G_TYPE_STRING, G_TYPE_STRING, G_TYPE_UINT);
	signals[SIGNAL_ROLL] = g_signal_new("roll", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_UINT, G_TYPE_STRING,
		G_TYPE_STRING, G_TYPE_BOOLEAN);
	signals[SIGNAL_AWARD] = g_signal_new("award", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 7, G_TYPE_UINT, G_TYPE_STRING,
		G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_UINT, G_TYPE_BYTES);
	signals[SIGNAL_CREDIT] = g_signal_new("credit", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_STRING, G_TYPE_STRING,
		G_TYPE_INT, G_TYPE_STRING);
}

static void
lf_online_party_init(LfOnlineParty *self)
{
	self->members = g_ptr_array_new_with_free_func((GDestroyNotify)lf_party_member_unref);
	self->invites = g_ptr_array_new_with_free_func(g_free);
	self->rolls = g_array_new(FALSE, FALSE, sizeof(OpenRoll));
	g_array_set_clear_func(self->rolls, open_roll_clear);
	self->threshold = LF_ITEM_TIER_UNCOMMON;
}

LfOnlineParty *
lf_online_party_get_for_client(LfOnlineClient *client)
{
	LfOnlineParty *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineParty *)g_object_get_data(G_OBJECT(client), PARTY_KEY);
	if (self != NULL)
		return self;
	self = (LfOnlineParty *)g_object_new(LF_TYPE_ONLINE_PARTY, NULL);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	/* the client owns its view: it goes when the client goes */
	g_object_set_data_full(G_OBJECT(client), PARTY_KEY, self, g_object_unref);
	return self;
}

LfOnlineClient *
lf_online_party_get_client(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	return self->client;
}

static gboolean
online(LfOnlineParty *self)
{
	return self->client != NULL &&
	       lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE;
}

gboolean
lf_online_party_send(
	LfOnlineParty  *self,
	LfPartyCommand  command,
	const gchar    *target,
	const gchar    *text,
	guint           number
){
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (!online(self))
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_PARTY,
	                             g_variant_new("(yssu)", (guint8)command,
	                                           target != NULL ? target : "",
	                                           text != NULL ? text : "", (guint32)number));
}

gboolean
lf_online_party_invite(
	LfOnlineParty *self,
	const gchar   *name
){
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);
	return lf_online_party_send(self, LF_PARTY_COMMAND_INVITE, name, NULL, 0);
}

gboolean
lf_online_party_answer_invite(
	LfOnlineParty *self,
	const gchar   *inviter,
	gboolean       accept
){
	const gchar *who;
	gboolean sent;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	who = inviter;
	if (who == NULL && self->invites->len > 0)
		who = (const gchar *)g_ptr_array_index(self->invites, self->invites->len - 1);
	sent = lf_online_party_send(self, accept ? LF_PARTY_COMMAND_ACCEPT : LF_PARTY_COMMAND_DECLINE,
	                            who, NULL, 0);
	if (sent && who != NULL) {
		g_autofree gchar *copy = NULL;

		copy = g_strdup(who);
		remove_invite(self, copy);
	}
	return sent;
}

gboolean
lf_online_party_roll(
	LfOnlineParty     *self,
	guint              roll,
	LfPartyRollChoice  choice
){
	guint id;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (choice != LF_PARTY_ROLL_NEED && choice != LF_PARTY_ROLL_GREED &&
	    choice != LF_PARTY_ROLL_PASS)
		return FALSE;
	id = roll;
	if (id == 0) {
		guint i;

		/* the oldest roll the player rolls for (not an assignment) */
		for (i = 0; i < self->rolls->len && id == 0; i++) {
			if (!g_array_index(self->rolls, OpenRoll, i).assign)
				id = g_array_index(self->rolls, OpenRoll, i).id;
		}
	}
	if (id == 0 || !lf_online_party_get_roll(self, id, NULL, NULL, NULL))
		return FALSE;
	if (!lf_online_party_send(self, LF_PARTY_COMMAND_ROLL, NULL,
	                          lf_enum_to_nick(LF_TYPE_PARTY_ROLL_CHOICE, (gint)choice), id))
		return FALSE;
	remove_roll(self, id);
	return TRUE;
}

gboolean
lf_online_party_report_vitals(
	LfOnlineParty *self,
	gint           health,
	gint           max_health,
	gint           magicka,
	gint           max_magicka,
	gint           fatigue,
	gint           max_fatigue,
	gint           level
){
	guint32 v[7];

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (!online(self) || self->group_id == 0)
		return FALSE;
	/* the wire takes only what the server would accept */
	v[1] = (guint32)CLAMP(max_health, 0, LF_PARTY_MAX_VITAL);
	v[0] = (guint32)CLAMP(health, 0, (gint)v[1]);
	v[3] = (guint32)CLAMP(max_magicka, 0, LF_PARTY_MAX_VITAL);
	v[2] = (guint32)CLAMP(magicka, 0, (gint)v[3]);
	v[5] = (guint32)CLAMP(max_fatigue, 0, LF_PARTY_MAX_VITAL);
	v[4] = (guint32)CLAMP(fatigue, 0, (gint)v[5]);
	v[6] = (guint32)CLAMP(level, 1, 1000);
	if (self->vitals_sent && memcmp(v, self->vitals, sizeof(v)) == 0)
		return FALSE;
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_VITALS,
	                           g_variant_new("(uuuuuuu)", v[0], v[1], v[2], v[3], v[4], v[5], v[6])))
		return FALSE;
	memcpy(self->vitals, v, sizeof(v));
	self->vitals_sent = TRUE;
	return TRUE;
}

gboolean
lf_online_party_report_kill(
	LfOnlineParty *self,
	gint           mobile_id,
	const gchar   *name
){
	g_autofree gchar *cut = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (!online(self) || self->group_id == 0)
		return FALSE;
	cut = name != NULL && g_utf8_validate(name, -1, NULL) ? g_utf8_substring(name, 0, 32)
	                                                       : g_strdup("");
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_KILL,
	                             g_variant_new("(is)", (gint32)CLAMP(mobile_id, -1, 999999), cut));
}

gboolean
lf_online_party_offer_loot(
	LfOnlineParty *self,
	const gchar   *source,
	GPtrArray     *items
){
	GVariantBuilder builder;
	g_autofree gchar *cut = NULL;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);

	if (!online(self) || self->group_id == 0 || self->rule == LF_PARTY_LOOT_FREE_FOR_ALL)
		return FALSE;
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(syuay)"));
	count = 0;
	for (i = 0; i < items->len && count < LF_PARTY_LOOT_ITEMS; i++) {
		LfItem *item;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) normal = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *full = NULL;

		item = (LfItem *)g_ptr_array_index(items, i);
		/* transfer full (already sunk): no second reference */
		state = lf_item_save_state(item);
		normal = g_variant_get_normal_form(state);
		if (g_variant_get_size(normal) == 0 || g_variant_get_size(normal) > LF_PARTY_ITEM_STATE_LIMIT)
			continue;
		full = lf_item_get_name(item);
		name = full != NULL && full[0] != '\0' && g_utf8_validate(full, -1, NULL)
		       ? g_utf8_substring(full, 0, 48) : g_strdup("item");
		g_variant_builder_add(&builder, "(syu@ay)", name, (guint8)lf_item_get_tier(item),
		                      (guint32)MAX(lf_item_get_value(item), 0),
		                      g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING,
		                                              g_variant_get_data(normal),
		                                              g_variant_get_size(normal), TRUE,
		                                              (GDestroyNotify)g_variant_unref,
		                                              g_variant_ref(normal)));
		count++;
	}
	if (count == 0) {
		g_variant_builder_clear(&builder);
		return FALSE;
	}
	cut = source != NULL && g_utf8_validate(source, -1, NULL) ? g_utf8_substring(source, 0, 32)
	                                                           : g_strdup("");
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_LOOT,
	                             g_variant_new("(s@a(syuay))", cut, g_variant_builder_end(&builder)));
}

gboolean
lf_online_party_in_group(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);
	return self->group_id != 0;
}

LfPartyKind
lf_online_party_get_kind(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), LF_PARTY_KIND_PARTY);
	return self->kind;
}

const gchar *
lf_online_party_get_leader(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	return self->leader;
}

gboolean
lf_online_party_is_leader(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);
	return self->leader != NULL && self->client != NULL &&
	       g_strcmp0(self->leader, lf_online_client_get_account(self->client)) == 0;
}

LfPartyLootRule
lf_online_party_get_loot_rule(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), LF_PARTY_LOOT_FREE_FOR_ALL);
	return self->rule;
}

const gchar *
lf_online_party_get_master_looter(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	return self->master;
}

LfItemTier
lf_online_party_get_threshold(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), LF_ITEM_TIER_UNCOMMON);
	return self->threshold;
}

guint
lf_online_party_get_ready_check(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), 0);
	return self->ready_check;
}

GPtrArray *
lf_online_party_get_members(LfOnlineParty *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	out = g_ptr_array_new_full(self->members->len, (GDestroyNotify)lf_party_member_unref);
	for (i = 0; i < self->members->len; i++)
		g_ptr_array_add(out, lf_party_member_ref((LfPartyMember *)g_ptr_array_index(self->members, i)));
	return out;
}

LfPartyMember *
lf_online_party_get_member(
	LfOnlineParty *self,
	const gchar   *account
){
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	for (i = 0; account != NULL && i < self->members->len; i++) {
		LfPartyMember *member;

		member = (LfPartyMember *)g_ptr_array_index(self->members, i);
		if (g_strcmp0(member->account, account) == 0)
			return member;
	}
	return NULL;
}

gchar **
lf_online_party_get_invites(LfOnlineParty *self)
{
	GStrvBuilder *builder;
	gchar **out;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	builder = g_strv_builder_new();
	for (i = self->invites->len; i > 0; i--)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(self->invites, i - 1));
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

GArray *
lf_online_party_get_rolls(LfOnlineParty *self)
{
	GArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	out = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < self->rolls->len; i++)
		g_array_append_val(out, g_array_index(self->rolls, OpenRoll, i).id);
	return out;
}

gboolean
lf_online_party_get_roll(
	LfOnlineParty  *self,
	guint           roll,
	const gchar   **item,
	LfItemTier     *tier,
	gboolean       *assign
){
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);
	for (i = 0; i < self->rolls->len; i++) {
		OpenRoll *open;

		open = &g_array_index(self->rolls, OpenRoll, i);
		if (open->id != roll)
			continue;
		if (item != NULL)
			*item = open->item;
		if (tier != NULL)
			*tier = open->tier;
		if (assign != NULL)
			*assign = open->assign;
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_online_party_get_portal(
	LfOnlineParty  *self,
	gint           *map_x,
	gint           *map_y,
	const gchar   **place,
	const gchar   **opener
){
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (self->portal_place == NULL || g_get_monotonic_time() >= self->portal_until)
		return FALSE;
	if (map_x != NULL)
		*map_x = self->portal_x;
	if (map_y != NULL)
		*map_y = self->portal_y;
	if (place != NULL)
		*place = self->portal_place;
	if (opener != NULL)
		*opener = self->portal_opener;
	return TRUE;
}

void
lf_online_party_close_portal(LfOnlineParty *self)
{
	g_return_if_fail(LF_IS_ONLINE_PARTY(self));
	g_clear_pointer(&self->portal_place, g_free);
	g_clear_pointer(&self->portal_opener, g_free);
	self->portal_until = 0;
}

gboolean
lf_online_party_set_target(
	LfOnlineParty *self,
	const gchar   *account
){
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), FALSE);

	if (account != NULL && lf_online_party_get_member(self, account) == NULL)
		return FALSE;
	g_free(self->target);
	self->target = g_strdup(account);
	return TRUE;
}

const gchar *
lf_online_party_get_target(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), NULL);
	return self->target;
}

guint
lf_online_party_get_serial(LfOnlineParty *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PARTY(self), 0);
	return self->serial;
}
