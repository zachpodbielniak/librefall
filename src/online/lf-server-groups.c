/*
 * lf-server-groups.c - the realm server's parties and raid groups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  Everything here runs on the server's main context.
 *
 *   membership   libregnum's LrgMmoGroup per group: the leader admits,
 *                invites (with a deadline), removes, promotes, resizes
 *                (party <-> raid) and moves members between subgroups.
 *                Accounts map to the group's numeric ids here.
 *   presence     a member who logs out stays in the group, offline, for
 *                group-offline-timeout; logging in again restores the
 *                member (and the store keeps the groups across restarts)
 *   state        each change marks the group; the tick sends it to the
 *                online members (with their vitals and the server's
 *                positions; at least once a second while anybody plays)
 *   ready checks the leader asks; answers or the deadline end it
 *   loot         a member hands in a body's items; the group's rule
 *                gives each to a member near the looter (round robin),
 *                to the master looter's choice, or to the winner of a
 *                need / greed roll (seeded GRand, rollers in account
 *                order); the item's state travels to its winner only
 *   credit       a member's kill is told to the members in the same room
 *                within group-range (positions are the server's)
 *
 * Every command is checked against the sender's authority; a refused
 * one is answered with a "refused" event and changes nothing.
 */

#include "librefall.h"
#include "online/lf-server-groups-private.h"
#include "online/lf-server-world-private.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the state of a group goes out at least this often while it plays */
#define STATE_REFRESH_US (G_TIME_SPAN_SECOND)

/* vitals and positions alone go out at most this often */
#define VITALS_INTERVAL_US (500 * G_TIME_SPAN_MILLISECOND)

/* the store is written at most this often after a change */
#define SAVE_INTERVAL_US (G_TIME_SPAN_SECOND)

/* invitations one player may hold at once */
#define MAX_INVITES (8)

/* open rolls of the whole realm */
#define MAX_ROLLS (4096)

typedef struct _Group Group;

typedef struct {
	gchar        *account;
	gchar        *display;
	guint64       id;             /* the LrgMmoGroup id */
	Group        *group;          /* borrowed; NULL in none */
	gboolean      online;
	gint64        offline_since;  /* groups clock */
	guint32       vitals[7];
	LfPartyReady  ready;
} Member;

struct _Group {
	guint64          id;
	LrgMmoGroup     *mmo;
	LfPartyKind      kind;
	LfPartyLootRule  rule;
	LfItemTier       threshold;
	gchar           *master;      /* account, NULL: the leader */
	guint            cursor;      /* round robin */
	guint            ready_id;    /* 0: no check running */
	gint64           ready_deadline;
	gboolean         dirty;       /* membership or settings changed */
	gboolean         vitals_dirty;
	gint64           last_sent;
};

typedef struct {
	guint64  group;
	gchar   *invitee;
	gchar   *inviter;
	gint64   deadline;
} Invite;

typedef struct {
	guint       id;
	guint64     group;
	gchar      *item;
	LfItemTier  tier;
	guint       value;
	GBytes     *state;
	gchar      *looter;
	GPtrArray  *eligible;    /* gchar*, sorted */
	GHashTable *choices;     /* account -> LfPartyRollChoice + 1 */
	gint64      deadline;
	gboolean    assign;      /* the master looter hands it out */
	gchar      *master;      /* assign: the master looter's account */
	gboolean    server_loot; /* U17.1: from a server-run room's body */
} Roll;

struct _LfServerGroups {
	GObject     parent_instance;
	LfServer   *server;       /* borrowed: the server owns its groups */
	GHashTable *members;      /* account -> Member* */
	GHashTable *by_id;        /* guint64* id -> Member* (borrowed) */
	GHashTable *groups;       /* guint64* id -> Group* */
	GPtrArray  *invites;      /* Invite*, oldest first */
	GHashTable *rolls;        /* GUINT id -> Roll* */
	GRand      *rand;
	guint64     next_group;
	guint64     next_member;
	guint       next_roll;
	guint       next_ready;
	gint64      offset;       /* test clock */
	gboolean    store_dirty;
	gint64      last_save;
	gboolean    sharing;      /* U17.1: handing out a server-run room's loot */
};

G_DEFINE_FINAL_TYPE(LfServerGroups, lf_server_groups, G_TYPE_OBJECT)

enum {
	SIGNAL_ITEM_AWARDED,
	N_GROUP_SIGNALS
};

static guint group_signals[N_GROUP_SIGNALS];

static gint64
now_us(LfServerGroups *self)
{
	return g_get_monotonic_time() + self->offset;
}

/* ------------------------------------------------------------------ */
/* Records                                                            */

static void
member_free(gpointer data)
{
	Member *member;

	member = (Member *)data;
	g_free(member->account);
	g_free(member->display);
	g_free(member);
}

static void
group_free(gpointer data)
{
	Group *group;

	group = (Group *)data;
	g_clear_object(&group->mmo);
	g_free(group->master);
	g_free(group);
}

static void
invite_free(gpointer data)
{
	Invite *invite;

	invite = (Invite *)data;
	g_free(invite->invitee);
	g_free(invite->inviter);
	g_free(invite);
}

static void
roll_free(gpointer data)
{
	Roll *roll;

	roll = (Roll *)data;
	g_free(roll->item);
	g_bytes_unref(roll->state);
	g_free(roll->looter);
	g_free(roll->master);
	g_ptr_array_unref(roll->eligible);
	g_hash_table_unref(roll->choices);
	g_free(roll);
}

/* the member record of @account, made on first sight */
static Member *
member_get(
	LfServerGroups *self,
	const gchar    *account
){
	Member *member;
	guint64 *key;

	member = (Member *)g_hash_table_lookup(self->members, account);
	if (member != NULL)
		return member;
	member = g_new0(Member, 1);
	member->account = g_strdup(account);
	member->display = g_strdup(account);
	member->id = ++self->next_member;
	member->offline_since = now_us(self);
	/* until the first vitals: a living level 1 character */
	member->vitals[0] = member->vitals[1] = 1;
	member->vitals[6] = 1;
	g_hash_table_replace(self->members, member->account, member);
	key = g_new(guint64, 1);
	*key = member->id;
	g_hash_table_replace(self->by_id, key, member);
	return member;
}

/* forgets a record nothing refers to any more (offline, no group, no invitation) */
static void
member_release(
	LfServerGroups *self,
	Member         *member
){
	guint i;

	if (member->online || member->group != NULL)
		return;
	for (i = 0; i < self->invites->len; i++) {
		Invite *invite;

		invite = (Invite *)g_ptr_array_index(self->invites, i);
		if (g_strcmp0(invite->invitee, member->account) == 0 ||
		    g_strcmp0(invite->inviter, member->account) == 0)
			return;
	}
	g_hash_table_remove(self->by_id, &member->id);
	g_hash_table_remove(self->members, member->account);
}

static Member *
member_by_id(
	LfServerGroups *self,
	guint64         id
){
	return (Member *)g_hash_table_lookup(self->by_id, &id);
}

static Group *
group_get(
	LfServerGroups *self,
	guint64         id
){
	return (Group *)g_hash_table_lookup(self->groups, &id);
}

/* the members of a group in its order (ascending ids), borrowed */
static GPtrArray *
group_members(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GArray) ids = NULL;
	GPtrArray *out;
	guint i;

	ids = lrg_mmo_group_get_members(group->mmo);
	out = g_ptr_array_new();
	for (i = 0; i < ids->len; i++) {
		Member *member;

		member = member_by_id(self, g_array_index(ids, guint64, i));
		if (member != NULL)
			g_ptr_array_add(out, member);
	}
	return out;
}

static Member *
group_leader(
	LfServerGroups *self,
	Group          *group
){
	return member_by_id(self, lrg_mmo_group_get_leader(group->mmo));
}

/* a member of @group named by account or display name (offline ones too) */
static Member *
group_find(
	LfServerGroups *self,
	Group          *group,
	const gchar    *name
){
	g_autoptr(GPtrArray) members = NULL;
	g_autofree gchar *folded = NULL;
	guint i;

	if (name == NULL || name[0] == '\0')
		return NULL;
	members = group_members(self, group);
	folded = g_utf8_casefold(name, -1);
	for (i = 0; i < members->len; i++) {
		Member *member;
		g_autofree gchar *display = NULL;

		member = (Member *)g_ptr_array_index(members, i);
		display = g_utf8_casefold(member->display, -1);
		if (g_strcmp0(member->account, name) == 0 || g_strcmp0(display, folded) == 0)
			return member;
	}
	return NULL;
}

static void
mark(
	LfServerGroups *self,
	Group          *group
){
	group->dirty = TRUE;
	self->store_dirty = TRUE;
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

static void
send_event(
	LfServerGroups   *self,
	const gchar      *to,
	LfPartyEventKind  kind,
	Member           *about,
	const gchar      *text,
	guint             number
){
	lf_server_send_to(self->server, to, LF_ONLINE_OPCODE_PARTY_EVENT,
	                  g_variant_new("(ysssu)", (guint8)kind, about != NULL ? about->account : "",
	                                about != NULL ? about->display : "", text != NULL ? text : "",
	                                (guint32)number));
}

static void
broadcast_event(
	LfServerGroups   *self,
	Group            *group,
	LfPartyEventKind  kind,
	Member           *about,
	const gchar      *text,
	guint             number
){
	g_autoptr(GPtrArray) members = NULL;
	guint i;

	members = group_members(self, group);
	for (i = 0; i < members->len; i++) {
		Member *member;

		member = (Member *)g_ptr_array_index(members, i);
		if (member->online)
			send_event(self, member->account, kind, about, text, number);
	}
}

static void
refuse(
	LfServerGroups *self,
	const gchar    *account,
	const gchar    *why
){
	send_event(self, account, LF_PARTY_EVENT_REFUSED, NULL, why, 0);
}

static GVariant *
build_state(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GPtrArray) members = NULL;
	GVariantBuilder builder;
	Member *leader;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssybyuuuuuuusddd)"));
	if (group == NULL)
		return g_variant_new("(tyssyyu@a(ssybyuuuuuuusddd))", (guint64)0, (guint8)0, "", "",
		                     (guint8)0, (guint8)0, (guint32)0, g_variant_builder_end(&builder));
	members = group_members(self, group);
	for (i = 0; i < members->len; i++) {
		Member *member;
		const gchar *room;
		gdouble position[3];

		member = (Member *)g_ptr_array_index(members, i);
		room = member->online ? lf_server_get_player_room(self->server, member->account) : NULL;
		memset(position, 0, sizeof(position));
		if (room == NULL || !lf_server_get_player_position(self->server, member->account, position))
			room = "";
		g_variant_builder_add(&builder, "(ssybyuuuuuuusddd)", member->account, member->display,
		                      (guint8)lrg_mmo_group_get_subgroup(group->mmo, member->id),
		                      member->online, (guint8)(group->ready_id != 0 ? member->ready
		                                                                   : LF_PARTY_READY_UNKNOWN),
		                      member->vitals[0], member->vitals[1], member->vitals[2],
		                      member->vitals[3], member->vitals[4], member->vitals[5],
		                      member->vitals[6], room, position[0], position[1], position[2]);
	}
	leader = group_leader(self, group);
	return g_variant_new("(tyssyyu@a(ssybyuuuuuuusddd))", group->id, (guint8)group->kind,
	                     leader != NULL ? leader->account : "",
	                     group->master != NULL ? group->master : "", (guint8)group->rule,
	                     (guint8)group->threshold, (guint32)group->ready_id,
	                     g_variant_builder_end(&builder));
}

static void
send_state_to(
	LfServerGroups *self,
	const gchar    *account,
	Group          *group
){
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_PARTY_STATE, build_state(self, group));
}

static void
send_group_state(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GPtrArray) members = NULL;
	guint i;

	state = g_variant_ref_sink(build_state(self, group));
	members = group_members(self, group);
	for (i = 0; i < members->len; i++) {
		Member *member;

		member = (Member *)g_ptr_array_index(members, i);
		if (member->online)
			lf_server_send_to(self->server, member->account, LF_ONLINE_OPCODE_PARTY_STATE, state);
	}
	group->dirty = FALSE;
	group->vitals_dirty = FALSE;
	group->last_sent = now_us(self);
}

/* ------------------------------------------------------------------ */
/* Groups                                                             */

static Group *
group_new(
	LfServerGroups *self,
	Member         *leader
){
	Group *group;
	guint64 *key;

	group = g_new0(Group, 1);
	group->id = ++self->next_group;
	group->mmo = lrg_mmo_group_new(leader->id, LF_PARTY_MAX_MEMBERS);
	group->kind = LF_PARTY_KIND_PARTY;
	group->rule = LF_PARTY_LOOT_FREE_FOR_ALL;
	group->threshold = LF_ITEM_TIER_UNCOMMON;
	key = g_new(guint64, 1);
	*key = group->id;
	g_hash_table_replace(self->groups, key, group);
	leader->group = group;
	mark(self, group);
	return group;
}

static guint
group_invite_count(
	LfServerGroups *self,
	Group          *group
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->invites->len; i++) {
		if (((Invite *)g_ptr_array_index(self->invites, i))->group == group->id)
			count++;
	}
	return count;
}

static void
drop_invites_of_group(
	LfServerGroups *self,
	Group          *group
){
	guint i;

	for (i = self->invites->len; i > 0; i--) {
		Invite *invite;

		invite = (Invite *)g_ptr_array_index(self->invites, i - 1);
		if (invite->group != group->id)
			continue;
		send_event(self, invite->invitee, LF_PARTY_EVENT_LAPSED,
		           (Member *)g_hash_table_lookup(self->members, invite->inviter), NULL, 0);
		g_ptr_array_remove_index(self->invites, i - 1);
	}
}

/* the group is gone: everyone in it is told and has none */
static void
group_disband(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GPtrArray) members = NULL;
	g_autoptr(GPtrArray) release = NULL;
	guint64 id;
	guint i;

	drop_invites_of_group(self, group);
	members = group_members(self, group);
	release = g_ptr_array_new();
	for (i = 0; i < members->len; i++) {
		Member *member;

		member = (Member *)g_ptr_array_index(members, i);
		member->group = NULL;
		member->ready = LF_PARTY_READY_UNKNOWN;
		if (member->online) {
			send_event(self, member->account, LF_PARTY_EVENT_DISBANDED, NULL, NULL, 0);
			send_state_to(self, member->account, NULL);
		}
		g_ptr_array_add(release, member);
	}
	id = group->id;
	g_hash_table_remove(self->groups, &id);
	for (i = 0; i < release->len; i++)
		member_release(self, (Member *)g_ptr_array_index(release, i));
	self->store_dirty = TRUE;
}

/* a group of one without invitations is no group */
static gboolean
group_settle(
	LfServerGroups *self,
	Group          *group
){
	if (lrg_mmo_group_get_size(group->mmo) >= 2 || group_invite_count(self, group) > 0)
		return FALSE;
	group_disband(self, group);
	return TRUE;
}

/* a member leaves (itself, kicked or offline too long) */
static void
group_remove(
	LfServerGroups   *self,
	Group            *group,
	Member           *member,
	LfPartyEventKind  why
){
	g_autoptr(GError) error = NULL;
	guint64 leader_before;
	Member *leader;

	leader_before = lrg_mmo_group_get_leader(group->mmo);
	if (!lrg_mmo_group_remove(group->mmo, member->id, member->id, &error)) {
		g_warning("online server: group %" G_GUINT64_FORMAT ": %s", group->id, error->message);
		return;
	}
	member->group = NULL;
	member->ready = LF_PARTY_READY_UNKNOWN;
	if (member->online) {
		send_event(self, member->account, why, member, NULL, 0);
		send_state_to(self, member->account, NULL);
	}
	if (group->master != NULL && g_strcmp0(group->master, member->account) == 0)
		g_clear_pointer(&group->master, g_free);
	mark(self, group);
	if (lrg_mmo_group_get_size(group->mmo) == 0) {
		group_disband(self, group);
	} else {
		broadcast_event(self, group, why, member, NULL, 0);
		leader = group_leader(self, group);
		if (lrg_mmo_group_get_leader(group->mmo) != leader_before && leader != NULL)
			broadcast_event(self, group, LF_PARTY_EVENT_PROMOTED, leader, NULL, 0);
		group_settle(self, group);
	}
	member_release(self, member);
}

/* ------------------------------------------------------------------ */
/* Invitations                                                        */

static Invite *
find_invite(
	LfServerGroups *self,
	const gchar    *invitee,
	const gchar    *inviter
){
	guint i;

	/* the latest first */
	for (i = self->invites->len; i > 0; i--) {
		Invite *invite;

		invite = (Invite *)g_ptr_array_index(self->invites, i - 1);
		if (g_strcmp0(invite->invitee, invitee) == 0 &&
		    (inviter == NULL || inviter[0] == '\0' || g_strcmp0(invite->inviter, inviter) == 0))
			return invite;
	}
	return NULL;
}

static void
remove_invite(
	LfServerGroups *self,
	Invite         *invite
){
	g_ptr_array_remove(self->invites, invite);
}

static void
cmd_invite(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *name
){
	g_autoptr(GError) error = NULL;
	const gchar *account;
	Member *target;
	Group *group;
	Invite *invite;
	guint held;
	guint i;

	account = lf_server_find_player(self->server, name);
	if (account == NULL) {
		refuse(self, sender->account, "nobody of that name is playing");
		return;
	}
	if (g_strcmp0(account, sender->account) == 0) {
		refuse(self, sender->account, "you cannot invite yourself");
		return;
	}
	target = member_get(self, account);
	if (target->group != NULL) {
		refuse(self, sender->account, "they are in a group already");
		return;
	}
	held = 0;
	for (i = 0; i < self->invites->len; i++) {
		if (g_strcmp0(((Invite *)g_ptr_array_index(self->invites, i))->invitee, account) == 0)
			held++;
	}
	if (held >= MAX_INVITES) {
		refuse(self, sender->account, "they have too many invitations open");
		return;
	}

	group = sender->group;
	if (group == NULL) {
		group = group_new(self, sender);
	} else if (lrg_mmo_group_get_leader(group->mmo) != sender->id) {
		refuse(self, sender->account, "only the leader invites");
		return;
	}
	if (!lrg_mmo_group_invite(group->mmo, sender->id, target->id,
	                          now_us(self) + LF_PARTY_INVITE_SECONDS * G_USEC_PER_SEC, &error)) {
		refuse(self, sender->account,
		       g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE) ? "the group is full"
		       : g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS) ? "they are invited already"
		       : error->message);
		group_settle(self, group);
		return;
	}
	invite = g_new0(Invite, 1);
	invite->group = group->id;
	invite->invitee = g_strdup(account);
	invite->inviter = g_strdup(sender->account);
	invite->deadline = now_us(self) + LF_PARTY_INVITE_SECONDS * G_USEC_PER_SEC;
	g_ptr_array_add(self->invites, invite);
	send_event(self, account, LF_PARTY_EVENT_INVITED, sender, NULL, LF_PARTY_INVITE_SECONDS);
	mark(self, group);
}

static void
cmd_accept(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *inviter
){
	g_autoptr(GError) error = NULL;
	Invite *invite;
	Group *group;
	guint i;

	invite = find_invite(self, sender->account, inviter);
	if (invite == NULL) {
		refuse(self, sender->account, "nobody invited you");
		return;
	}
	if (sender->group != NULL) {
		refuse(self, sender->account, "leave your group first");
		return;
	}
	group = group_get(self, invite->group);
	if (group == NULL || !lrg_mmo_group_accept(group->mmo, sender->id, now_us(self), &error)) {
		send_event(self, sender->account, LF_PARTY_EVENT_LAPSED,
		           (Member *)g_hash_table_lookup(self->members, invite->inviter), NULL, 0);
		remove_invite(self, invite);
		if (group != NULL)
			group_settle(self, group);
		return;
	}
	remove_invite(self, invite);
	sender->group = group;
	sender->ready = LF_PARTY_READY_UNKNOWN;

	/* the other invitations of the newcomer lapse */
	for (i = self->invites->len; i > 0; i--) {
		Invite *other;
		Group *other_group;

		other = (Invite *)g_ptr_array_index(self->invites, i - 1);
		if (g_strcmp0(other->invitee, sender->account) != 0)
			continue;
		other_group = group_get(self, other->group);
		send_event(self, other->inviter, LF_PARTY_EVENT_LAPSED, sender, NULL, 0);
		g_ptr_array_remove_index(self->invites, i - 1);
		if (other_group != NULL) {
			lrg_mmo_group_decline(other_group->mmo, sender->id);
			group_settle(self, other_group);
		}
	}
	broadcast_event(self, group, LF_PARTY_EVENT_JOINED, sender, NULL, 0);
	mark(self, group);
}

static void
cmd_decline(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *inviter
){
	Invite *invite;
	Group *group;

	invite = find_invite(self, sender->account, inviter);
	if (invite == NULL) {
		refuse(self, sender->account, "nobody invited you");
		return;
	}
	group = group_get(self, invite->group);
	send_event(self, invite->inviter, LF_PARTY_EVENT_DECLINED, sender, NULL, 0);
	remove_invite(self, invite);
	if (group != NULL) {
		lrg_mmo_group_decline(group->mmo, sender->id);
		mark(self, group);
		group_settle(self, group);
	}
	member_release(self, sender);
}

/* the sender's group when the sender leads it, else a refusal */
static Group *
led_group(
	LfServerGroups *self,
	Member         *sender
){
	if (sender->group == NULL) {
		refuse(self, sender->account, "you are not in a group");
		return NULL;
	}
	if (lrg_mmo_group_get_leader(sender->group->mmo) != sender->id) {
		refuse(self, sender->account, "only the leader may do that");
		return NULL;
	}
	return sender->group;
}

static void
cmd_kick(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *name
){
	Group *group;
	Member *target;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	target = group_find(self, group, name);
	if (target == NULL) {
		refuse(self, sender->account, "nobody of that name is in your group");
		return;
	}
	if (target == sender) {
		refuse(self, sender->account, "leave instead");
		return;
	}
	group_remove(self, group, target, LF_PARTY_EVENT_KICKED);
}

static void
cmd_promote(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *name
){
	g_autoptr(GError) error = NULL;
	Group *group;
	Member *target;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	target = group_find(self, group, name);
	if (target == NULL || !lrg_mmo_group_promote(group->mmo, sender->id, target->id, &error)) {
		refuse(self, sender->account, "nobody of that name is in your group");
		return;
	}
	broadcast_event(self, group, LF_PARTY_EVENT_PROMOTED, target, NULL, 0);
	mark(self, group);
}

static void
cmd_kind(
	LfServerGroups *self,
	Member         *sender,
	LfPartyKind     kind
){
	g_autoptr(GError) error = NULL;
	Group *group;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	if (group->kind == kind) {
		refuse(self, sender->account, kind == LF_PARTY_KIND_RAID ? "this is a raid group already"
		                                                         : "this is a party already");
		return;
	}
	if (kind == LF_PARTY_KIND_RAID) {
		if (!lrg_mmo_group_set_capacity(group->mmo, sender->id, LF_RAID_MAX_MEMBERS, &error) ||
		    !lrg_mmo_group_set_subgroup_size(group->mmo, sender->id, LF_RAID_SUBGROUP_SIZE, &error)) {
			refuse(self, sender->account, error->message);
			return;
		}
	} else {
		/* back to a party: everyone must fit */
		if (!lrg_mmo_group_set_capacity(group->mmo, sender->id, LF_PARTY_MAX_MEMBERS, &error)) {
			refuse(self, sender->account, "a party holds five: remove members first");
			return;
		}
		lrg_mmo_group_set_subgroup_size(group->mmo, sender->id, 0, NULL);
	}
	group->kind = kind;
	broadcast_event(self, group, kind == LF_PARTY_KIND_RAID ? LF_PARTY_EVENT_RAID : LF_PARTY_EVENT_PARTY,
	                sender, NULL, 0);
	mark(self, group);
}

static void
cmd_move(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *name,
	guint           subgroup
){
	g_autoptr(GError) error = NULL;
	Group *group;
	Member *target;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	if (group->kind != LF_PARTY_KIND_RAID) {
		refuse(self, sender->account, "only a raid group has subgroups");
		return;
	}
	target = group_find(self, group, name);
	if (target == NULL) {
		refuse(self, sender->account, "nobody of that name is in your group");
		return;
	}
	if (!lrg_mmo_group_move(group->mmo, sender->id, target->id, subgroup, &error)) {
		refuse(self, sender->account,
		       g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE) ? "that subgroup is full"
		                                                               : "there is no such subgroup");
		return;
	}
	broadcast_event(self, group, LF_PARTY_EVENT_MOVED, target, NULL, subgroup);
	mark(self, group);
}

static void
cmd_loot_rule(
	LfServerGroups *self,
	Member         *sender,
	guint           rule,
	const gchar    *master,
	const gchar    *threshold
){
	Group *group;
	Member *looter;
	gint tier;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	if (rule > LF_PARTY_LOOT_NEED_GREED) {
		refuse(self, sender->account, "there is no such loot rule");
		return;
	}
	tier = (gint)group->threshold;
	if (threshold[0] != '\0' &&
	    (!lf_enum_from_nick(LF_TYPE_ITEM_TIER, threshold, &tier) || tier == LF_ITEM_TIER_NONE)) {
		refuse(self, sender->account, "there is no such tier");
		return;
	}
	looter = NULL;
	if (rule == LF_PARTY_LOOT_MASTER_LOOTER) {
		looter = master[0] != '\0' ? group_find(self, group, master) : sender;
		if (looter == NULL) {
			refuse(self, sender->account, "the master looter must be in the group");
			return;
		}
	}
	group->rule = (LfPartyLootRule)rule;
	group->threshold = (LfItemTier)tier;
	g_free(group->master);
	group->master = looter != NULL ? g_strdup(looter->account) : NULL;
	broadcast_event(self, group, LF_PARTY_EVENT_LOOT_RULE, looter != NULL ? looter : sender,
	                lf_enum_to_nick(LF_TYPE_PARTY_LOOT_RULE, (gint)rule), rule);
	mark(self, group);
}

/* ------------------------------------------------------------------ */
/* Ready checks                                                       */

static gboolean
ready_all_answered(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GPtrArray) members = NULL;
	guint i;

	members = group_members(self, group);
	for (i = 0; i < members->len; i++) {
		Member *member;

		member = (Member *)g_ptr_array_index(members, i);
		if (member->online && member->ready == LF_PARTY_READY_UNKNOWN)
			return FALSE;
	}
	return TRUE;
}

static void
ready_finish(
	LfServerGroups *self,
	Group          *group
){
	g_autoptr(GPtrArray) members = NULL;
	GString *missing;
	guint ready;
	guint i;

	members = group_members(self, group);
	missing = g_string_new(NULL);
	ready = 0;
	for (i = 0; i < members->len; i++) {
		Member *member;

		member = (Member *)g_ptr_array_index(members, i);
		if (member->online && member->ready == LF_PARTY_READY_YES) {
			ready++;
		} else {
			if (missing->len > 0)
				g_string_append(missing, ", ");
			g_string_append(missing, member->display);
		}
		member->ready = LF_PARTY_READY_UNKNOWN;
	}
	group->ready_id = 0;
	broadcast_event(self, group, LF_PARTY_EVENT_READY_DONE, group_leader(self, group), missing->str,
	                ready);
	g_string_free(missing, TRUE);
	mark(self, group);
}

static void
cmd_ready_check(
	LfServerGroups *self,
	Member         *sender
){
	g_autoptr(GPtrArray) members = NULL;
	Group *group;
	guint i;

	group = led_group(self, sender);
	if (group == NULL)
		return;
	if (group->ready_id != 0) {
		refuse(self, sender->account, "a ready check is running");
		return;
	}
	group->ready_id = ++self->next_ready;
	group->ready_deadline = now_us(self) + LF_PARTY_READY_SECONDS * G_USEC_PER_SEC;
	members = group_members(self, group);
	for (i = 0; i < members->len; i++)
		((Member *)g_ptr_array_index(members, i))->ready = LF_PARTY_READY_UNKNOWN;
	/* whoever asks is ready */
	sender->ready = LF_PARTY_READY_YES;
	broadcast_event(self, group, LF_PARTY_EVENT_READY_CHECK, sender, NULL, group->ready_id);
	mark(self, group);
	if (ready_all_answered(self, group))
		ready_finish(self, group);
}

static void
cmd_ready(
	LfServerGroups *self,
	Member         *sender,
	guint           answer
){
	Group *group;

	group = sender->group;
	if (group == NULL || group->ready_id == 0) {
		refuse(self, sender->account, "no ready check is running");
		return;
	}
	sender->ready = answer != 0 ? LF_PARTY_READY_YES : LF_PARTY_READY_NO;
	mark(self, group);
	if (ready_all_answered(self, group))
		ready_finish(self, group);
}

/* ------------------------------------------------------------------ */
/* Loot                                                               */

/* the online members in the looter's room within group-range, in account order */
static GPtrArray *
near_members(
	LfServerGroups *self,
	Group          *group,
	Member         *centre
){
	g_autoptr(GPtrArray) members = NULL;
	GPtrArray *out;
	const gchar *room;
	gdouble at[3];
	gdouble range;
	guint i;

	out = g_ptr_array_new_with_free_func(g_free);
	room = lf_server_get_player_room(self->server, centre->account);
	if (room == NULL || !lf_server_get_player_position(self->server, centre->account, at)) {
		g_ptr_array_add(out, g_strdup(centre->account));
		return out;
	}
	range = lf_server_config_get_group_range(lf_server_get_config(self->server));
	members = group_members(self, group);
	for (i = 0; i < members->len; i++) {
		Member *member;
		const gchar *other;
		gdouble pos[3];
		gdouble d;

		member = (Member *)g_ptr_array_index(members, i);
		if (!member->online)
			continue;
		other = lf_server_get_player_room(self->server, member->account);
		if (g_strcmp0(other, room) != 0 ||
		    !lf_server_get_player_position(self->server, member->account, pos))
			continue;
		d = sqrt((pos[0] - at[0]) * (pos[0] - at[0]) + (pos[1] - at[1]) * (pos[1] - at[1]) +
		         (pos[2] - at[2]) * (pos[2] - at[2]));
		if (d <= range)
			g_ptr_array_add(out, g_strdup(member->account));
	}
	g_ptr_array_sort_values(out, (GCompareFunc)g_strcmp0);
	return out;
}

/*
 * keep_for_away:
 * The gaps unit (G4): a winner who went offline before the award keeps
 * the item: a registered account gets it in the market's mailbox (a
 * "loot" delivery, collected like any), a guest in the realm's guest
 * mailbox (the gaps unit G5's lf_server_world_hold_guest_award(): paid at
 * its next log-in with its token, gone when the token ends or the server
 * restarts, as the guest is).
 */
static void
keep_for_away(
	LfServerGroups *self,
	const gchar    *account,
	const gchar    *item,
	GBytes         *state
){
	g_autoptr(GVariant) variant = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *note = NULL;
	LfServerMarket *market;
	LfServerWorld *world;

	variant = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, state, FALSE));
	if (!g_variant_is_normal_form(variant)) {
		g_message("online server: %s won %s while offline: the item is damaged and lost", account, item);
		return;
	}
	note = g_strdup_printf("Your party's loot: %s", item);
	if (g_str_has_prefix(account, "guest-")) {
		GVariantBuilder plan;
		gint32 value;

		world = lf_server_get_world(self->server);
		if (!g_variant_lookup(variant, "value", "i", &value))
			value = 0;
		g_variant_builder_init(&plan, G_VARIANT_TYPE("a(syuay)"));
		g_variant_builder_add(&plan, "(syu@ay)", item, (guint8)0, (guint32)MAX(value, 0),
		                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, state, TRUE));
		if (world == NULL || !lf_server_world_hold_guest_award(world, account, 0, g_variant_builder_end(&plan), note))
			g_message("online server: guest %s won %s while offline: no room to keep it", account, item);
		return;
	}
	market = lf_server_get_market(self->server);
	if (market == NULL ||
	    lf_server_market_deliver_award(market, account, variant, item, LF_MARKET_DELIVERY_LOOT, note, &error) == 0)
		g_message("online server: %s won %s while offline and it could not be kept: %s", account, item,
		          error != NULL ? error->message : "no market");
}

/* tells who got an item: its state to the winner, the name to the rest */
static void
award(
	LfServerGroups    *self,
	guint              roll,
	const gchar       *item,
	GBytes            *state,
	Member            *winner,
	LfPartyRollChoice  choice,
	guint              value,
	GPtrArray         *audience
){
	Roll *pending;
	gboolean server_loot;
	guint i;

	/* U17.1: the items of a server-run room's bodies go into the winner's
	 * realm inventory (LfServerWorld); the award only announces them */
	pending = roll != 0 ? (Roll *)g_hash_table_lookup(self->rolls, GUINT_TO_POINTER(roll)) : NULL;
	server_loot = self->sharing || (pending != NULL && pending->server_loot);
	if (server_loot) {
		g_signal_emit(self, group_signals[SIGNAL_ITEM_AWARDED], 0, winner->account, item, state);
		for (i = 0; audience != NULL && i < audience->len; i++)
			lf_server_send_to(self->server, (const gchar *)g_ptr_array_index(audience, i),
			               LF_ONLINE_OPCODE_LOOT_AWARD,
			               g_variant_new("(usssyu@ay)", (guint32)roll, item, winner->account,
			                             winner->display, (guint8)choice, (guint32)value,
			                             g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, "", 0,
			                                                     TRUE, NULL, NULL)));
		return;
	}
	if (!lf_server_send_to(self->server, winner->account, LF_ONLINE_OPCODE_LOOT_AWARD,
	                    g_variant_new("(usssyu@ay)", (guint32)roll, item, winner->account,
	                                  winner->display, (guint8)choice, (guint32)value,
	                                  g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, state,
	                                                           TRUE))))
		keep_for_away(self, winner->account, item, state);
	for (i = 0; audience != NULL && i < audience->len; i++) {
		const gchar *to;

		to = (const gchar *)g_ptr_array_index(audience, i);
		if (g_strcmp0(to, winner->account) == 0)
			continue;
		lf_server_send_to(self->server, to, LF_ONLINE_OPCODE_LOOT_AWARD,
		                  g_variant_new("(usssyu@ay)", (guint32)roll, item, winner->account,
		                                winner->display, (guint8)choice, (guint32)value,
		                                g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, "", 0, TRUE,
		                                                        NULL, NULL)));
	}
}

/* the roll ends: the winner (or the looter, or the master looter) gets it */
static void
roll_resolve(
	LfServerGroups *self,
	Roll           *roll
){
	g_autofree LfPartyRollChoice *choices = NULL;
	g_autofree guint *values = NULL;
	Member *winner;
	LfPartyRollChoice how;
	guint value;
	gint best;
	guint i;

	winner = NULL;
	how = LF_PARTY_ROLL_KEPT;
	value = 0;
	if (roll->assign) {
		/* the master looter let the time pass: it keeps the item */
		winner = (Member *)g_hash_table_lookup(self->members, roll->master);
	} else {
		choices = g_new0(LfPartyRollChoice, roll->eligible->len);
		values = g_new0(guint, roll->eligible->len);
		/* rollers in account order, each drawing in turn: repeatable with a seed */
		for (i = 0; i < roll->eligible->len; i++) {
			const gchar *account;
			Member *member;
			gpointer choice;

			account = (const gchar *)g_ptr_array_index(roll->eligible, i);
			member = (Member *)g_hash_table_lookup(self->members, account);
			choice = g_hash_table_lookup(roll->choices, account);
			/* silence, or leaving the realm, passes */
			choices[i] = choice != NULL && member != NULL && member->online
			             ? (LfPartyRollChoice)(GPOINTER_TO_UINT(choice) - 1) : LF_PARTY_ROLL_PASS;
			if (choices[i] == LF_PARTY_ROLL_NEED || choices[i] == LF_PARTY_ROLL_GREED)
				values[i] = (guint)g_rand_int_range(self->rand, 1, 101);
		}
		best = lf_party_roll_winner(choices, values, roll->eligible->len);
		if (best >= 0) {
			winner = (Member *)g_hash_table_lookup(self->members,
			                                       g_ptr_array_index(roll->eligible, (guint)best));
			how = choices[best];
			value = values[best];
		}
	}
	if (winner == NULL || !winner->online) {
		/* everybody passed: the looter keeps it */
		winner = (Member *)g_hash_table_lookup(self->members, roll->looter);
		how = LF_PARTY_ROLL_KEPT;
		value = 0;
	}
	if (winner != NULL)
		award(self, roll->id, roll->item, roll->state, winner, how, value, roll->eligible);
	else
		g_message("online server: nobody is left to take %s", roll->item);
	g_hash_table_remove(self->rolls, GUINT_TO_POINTER(roll->id));
}

static void
cmd_roll(
	LfServerGroups *self,
	Member         *sender,
	guint           id,
	const gchar    *answer
){
	Roll *roll;
	gint choice;
	guint i;

	roll = (Roll *)g_hash_table_lookup(self->rolls, GUINT_TO_POINTER(id));
	if (roll == NULL || roll->assign || sender->group == NULL || roll->group != sender->group->id ||
	    !g_ptr_array_find_with_equal_func(roll->eligible, sender->account, g_str_equal, NULL)) {
		refuse(self, sender->account, "there is no such roll for you");
		return;
	}
	if (!lf_enum_from_nick(LF_TYPE_PARTY_ROLL_CHOICE, answer, &choice) ||
	    choice > LF_PARTY_ROLL_NEED) {
		refuse(self, sender->account, "roll need, greed or pass");
		return;
	}
	if (g_hash_table_contains(roll->choices, sender->account)) {
		refuse(self, sender->account, "you rolled already");
		return;
	}
	g_hash_table_replace(roll->choices, g_strdup(sender->account), GUINT_TO_POINTER((guint)choice + 1));

	/* everybody still playing answered: no need to wait */
	for (i = 0; i < roll->eligible->len; i++) {
		const gchar *account;
		Member *member;

		account = (const gchar *)g_ptr_array_index(roll->eligible, i);
		member = (Member *)g_hash_table_lookup(self->members, account);
		if (member != NULL && member->online && !g_hash_table_contains(roll->choices, account))
			return;
	}
	roll_resolve(self, roll);
}

static void
cmd_assign(
	LfServerGroups *self,
	Member         *sender,
	guint           id,
	const gchar    *name
){
	Roll *roll;
	Member *target;
	Group *group;

	roll = (Roll *)g_hash_table_lookup(self->rolls, GUINT_TO_POINTER(id));
	if (roll == NULL || !roll->assign || g_strcmp0(roll->master, sender->account) != 0) {
		refuse(self, sender->account, "there is no such item for you to hand out");
		return;
	}
	group = sender->group;
	target = group != NULL ? group_find(self, group, name) : NULL;
	if (target == NULL || !target->online) {
		refuse(self, sender->account, "give it to a member who is playing");
		return;
	}
	award(self, roll->id, roll->item, roll->state, target, LF_PARTY_ROLL_ASSIGNED, 0,
	      roll->eligible);
	g_hash_table_remove(self->rolls, GUINT_TO_POINTER(roll->id));
}

static Roll *
roll_new(
	LfServerGroups *self,
	Group          *group,
	Member         *looter,
	const gchar    *item,
	LfItemTier      tier,
	guint           value,
	GBytes         *state,
	GPtrArray      *eligible
){
	Roll *roll;
	guint i;

	roll = g_new0(Roll, 1);
	do {
		roll->id = ++self->next_roll;
	} while (roll->id == 0 || g_hash_table_contains(self->rolls, GUINT_TO_POINTER(roll->id)));
	roll->group = group->id;
	roll->item = g_strdup(item);
	roll->tier = tier;
	roll->value = value;
	roll->state = g_bytes_ref(state);
	roll->looter = g_strdup(looter->account);
	roll->eligible = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < eligible->len; i++)
		g_ptr_array_add(roll->eligible, g_strdup((const gchar *)g_ptr_array_index(eligible, i)));
	roll->choices = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	roll->deadline = now_us(self) + LF_PARTY_ROLL_SECONDS * G_USEC_PER_SEC;
	roll->server_loot = self->sharing;
	g_hash_table_replace(self->rolls, GUINT_TO_POINTER(roll->id), roll);
	return roll;
}

static void
handle_loot(
	LfServerGroups *self,
	Member         *sender,
	GVariant       *payload
){
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GPtrArray) eligible = NULL;
	g_autoptr(GPtrArray) order = NULL;
	g_autofree const gchar **accounts = NULL;
	g_autofree const gchar **near = NULL;
	GVariantIter iter;
	const gchar *source;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state_variant;
	Group *group;
	guint i;

	g_variant_get(payload, "(&s@a(syuay))", &source, &items);
	(void)source;
	group = sender->group;
	eligible = group != NULL ? near_members(self, group, sender) : NULL;
	if (group != NULL) {
		order = group_members(self, group);
		accounts = g_new0(const gchar *, order->len + 1);
		for (i = 0; i < order->len; i++)
			accounts[i] = ((Member *)g_ptr_array_index(order, i))->account;
		near = g_new0(const gchar *, eligible->len + 1);
		for (i = 0; i < eligible->len; i++)
			near[i] = (const gchar *)g_ptr_array_index(eligible, i);
	}

	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&syu@ay)", &name, &tier, &value, &state_variant)) {
		g_autoptr(GBytes) state = NULL;
		Member *winner;

		state = g_variant_get_data_as_bytes(state_variant);
		g_variant_unref(state_variant);
		winner = sender;

		/* outside a group, or free-for-all, or nobody near: the looter keeps it */
		if (group == NULL || group->rule == LF_PARTY_LOOT_FREE_FOR_ALL || eligible->len < 2) {
			award(self, 0, name, state, sender, LF_PARTY_ROLL_KEPT, 0, NULL);
			continue;
		}
		switch (group->rule) {
		case LF_PARTY_LOOT_ROUND_ROBIN: {
			gint index;

			index = lf_party_round_robin_next(accounts, near, &group->cursor);
			if (index >= 0)
				winner = (Member *)g_ptr_array_index(order, (guint)index);
			award(self, 0, name, state, winner, LF_PARTY_ROLL_KEPT, 0, eligible);
			self->store_dirty = TRUE;
			break;
		}
		case LF_PARTY_LOOT_MASTER_LOOTER: {
			Member *master;
			Roll *roll;

			master = group->master != NULL
			         ? (Member *)g_hash_table_lookup(self->members, group->master)
			         : group_leader(self, group);
			if (master == NULL || !master->online || g_hash_table_size(self->rolls) >= MAX_ROLLS) {
				award(self, 0, name, state, sender, LF_PARTY_ROLL_KEPT, 0, eligible);
				break;
			}
			roll = roll_new(self, group, sender, name, (LfItemTier)tier, value, state, eligible);
			roll->assign = TRUE;
			roll->master = g_strdup(master->account);
			lf_server_send_to(self->server, master->account, LF_ONLINE_OPCODE_LOOT_ROLL,
			                  g_variant_new("(ussyuyu)", (guint32)roll->id, name, sender->display,
			                                tier, value, (guint8)1, (guint32)LF_PARTY_ROLL_SECONDS));
			break;
		}
		case LF_PARTY_LOOT_NEED_GREED: {
			Roll *roll;

			if (!lf_party_item_is_rollable((LfItemTier)tier, value, group->threshold) ||
			    g_hash_table_size(self->rolls) >= MAX_ROLLS) {
				award(self, 0, name, state, sender, LF_PARTY_ROLL_KEPT, 0, NULL);
				break;
			}
			roll = roll_new(self, group, sender, name, (LfItemTier)tier, value, state, eligible);
			for (i = 0; i < eligible->len; i++)
				lf_server_send_to(self->server, (const gchar *)g_ptr_array_index(eligible, i),
				                  LF_ONLINE_OPCODE_LOOT_ROLL,
				                  g_variant_new("(ussyuyu)", (guint32)roll->id, name, sender->display,
				                                tier, value, (guint8)0,
				                                (guint32)LF_PARTY_ROLL_SECONDS));
			break;
		}
		case LF_PARTY_LOOT_FREE_FOR_ALL:
		default:
			award(self, 0, name, state, sender, LF_PARTY_ROLL_KEPT, 0, NULL);
			break;
		}
	}
}

/* ------------------------------------------------------------------ */
/* Credit, portals and vitals                                         */

/* a member's Portal Stone opened a portal: the members near may follow */
static void
cmd_portal(
	LfServerGroups *self,
	Member         *sender,
	const gchar    *place,
	guint           pixel
){
	g_autoptr(GPtrArray) near = NULL;
	guint told;
	guint i;

	if (sender->group == NULL) {
		refuse(self, sender->account, "you are not in a group");
		return;
	}
	near = near_members(self, sender->group, sender);
	told = 0;
	for (i = 0; i < near->len; i++) {
		const gchar *to;

		to = (const gchar *)g_ptr_array_index(near, i);
		if (g_strcmp0(to, sender->account) == 0)
			continue;
		send_event(self, to, LF_PARTY_EVENT_PORTAL, sender, place, pixel);
		told++;
	}
	if (told == 0)
		refuse(self, sender->account, "nobody of your group is near to follow");
}

static void
handle_kill(
	LfServerGroups *self,
	Member         *sender,
	GVariant       *payload
){
	g_autoptr(GPtrArray) near = NULL;
	gint32 mobile;
	const gchar *name;
	guint i;

	g_variant_get(payload, "(i&s)", &mobile, &name);
	if (sender->group == NULL)
		return;
	near = near_members(self, sender->group, sender);
	for (i = 0; i < near->len; i++) {
		const gchar *to;

		to = (const gchar *)g_ptr_array_index(near, i);
		if (g_strcmp0(to, sender->account) == 0)
			continue;
		lf_server_send_to(self->server, to, LF_ONLINE_OPCODE_CREDIT,
		                  g_variant_new("(ssis)", sender->account, sender->display, mobile, name));
	}
}

static void
handle_vitals(
	LfServerGroups *self,
	Member         *sender,
	GVariant       *payload
){
	guint32 v[7];

	(void)self;
	g_variant_get(payload, "(uuuuuuu)", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
	if (memcmp(v, sender->vitals, sizeof(v)) == 0)
		return;
	memcpy(sender->vitals, v, sizeof(v));
	if (sender->group != NULL)
		sender->group->vitals_dirty = TRUE;
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */

gboolean
lf_server_groups_handle(
	LfServerGroups *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
){
	Member *sender;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), FALSE);
	g_return_val_if_fail(account != NULL && payload != NULL, FALSE);

	if (opcode != LF_ONLINE_OPCODE_PARTY && opcode != LF_ONLINE_OPCODE_VITALS &&
	    opcode != LF_ONLINE_OPCODE_KILL && opcode != LF_ONLINE_OPCODE_LOOT)
		return FALSE;
	sender = member_get(self, account);
	sender->online = TRUE;
	if (lf_server_get_player_display_name(self->server, account) != NULL &&
	    g_strcmp0(sender->display, lf_server_get_player_display_name(self->server, account)) != 0) {
		g_free(sender->display);
		sender->display = g_strdup(lf_server_get_player_display_name(self->server, account));
	}

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_VITALS:
		handle_vitals(self, sender, payload);
		return TRUE;
	case LF_ONLINE_OPCODE_KILL:
		handle_kill(self, sender, payload);
		return TRUE;
	case LF_ONLINE_OPCODE_LOOT:
		handle_loot(self, sender, payload);
		return TRUE;
	case LF_ONLINE_OPCODE_PARTY:
	default:
		break;
	}

	{
		guint8 command;
		const gchar *target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&su)", &command, &target, &text, &number);
		switch ((LfPartyCommand)command) {
		case LF_PARTY_COMMAND_INVITE:
			cmd_invite(self, sender, target);
			break;
		case LF_PARTY_COMMAND_ACCEPT:
			cmd_accept(self, sender, target);
			break;
		case LF_PARTY_COMMAND_DECLINE:
			cmd_decline(self, sender, target);
			break;
		case LF_PARTY_COMMAND_LEAVE:
			if (sender->group == NULL)
				refuse(self, sender->account, "you are not in a group");
			else
				group_remove(self, sender->group, sender, LF_PARTY_EVENT_LEFT);
			break;
		case LF_PARTY_COMMAND_KICK:
			cmd_kick(self, sender, target);
			break;
		case LF_PARTY_COMMAND_PROMOTE:
			cmd_promote(self, sender, target);
			break;
		case LF_PARTY_COMMAND_RAID:
			cmd_kind(self, sender, LF_PARTY_KIND_RAID);
			break;
		case LF_PARTY_COMMAND_PARTY:
			cmd_kind(self, sender, LF_PARTY_KIND_PARTY);
			break;
		case LF_PARTY_COMMAND_MOVE:
			cmd_move(self, sender, target, number);
			break;
		case LF_PARTY_COMMAND_LOOT_RULE:
			cmd_loot_rule(self, sender, number, target, text);
			break;
		case LF_PARTY_COMMAND_READY_CHECK:
			cmd_ready_check(self, sender);
			break;
		case LF_PARTY_COMMAND_READY:
			cmd_ready(self, sender, number);
			break;
		case LF_PARTY_COMMAND_ROLL:
			cmd_roll(self, sender, number, text);
			break;
		case LF_PARTY_COMMAND_ASSIGN:
			cmd_assign(self, sender, number, target);
			break;
		case LF_PARTY_COMMAND_PORTAL:
			cmd_portal(self, sender, text, number);
			break;
		default:
			refuse(self, sender->account, "unknown group command");
			break;
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Presence                                                           */

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display,
	gpointer     user_data
){
	LfServerGroups *self;
	Member *member;

	(void)server;
	self = LF_SERVER_GROUPS(user_data);
	member = member_get(self, account);
	member->online = TRUE;
	g_free(member->display);
	member->display = g_strdup(display);
	if (member->group != NULL) {
		/* back in its group (a reconnect, or a restart of the server) */
		broadcast_event(self, member->group, LF_PARTY_EVENT_ONLINE, member, NULL, 0);
		mark(self, member->group);
	}
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerGroups *self;
	Member *member;
	guint i;

	(void)server;
	self = LF_SERVER_GROUPS(user_data);
	member = (Member *)g_hash_table_lookup(self->members, account);
	if (member == NULL)
		return;
	member->online = FALSE;
	member->offline_since = now_us(self);
	member->ready = LF_PARTY_READY_UNKNOWN;
	/* invitations to the leaver lapse; the leaver's own stay until their deadline */
	for (i = self->invites->len; i > 0; i--) {
		Invite *invite;
		Group *group;

		invite = (Invite *)g_ptr_array_index(self->invites, i - 1);
		if (g_strcmp0(invite->invitee, account) != 0)
			continue;
		group = group_get(self, invite->group);
		send_event(self, invite->inviter, LF_PARTY_EVENT_LAPSED, member, NULL, 0);
		g_ptr_array_remove_index(self->invites, i - 1);
		if (group != NULL) {
			lrg_mmo_group_decline(group->mmo, member->id);
			mark(self, group);
			group_settle(self, group);
		}
	}
	if (member->group != NULL) {
		Group *group;

		group = member->group;
		broadcast_event(self, group, LF_PARTY_EVENT_OFFLINE, member, NULL, 0);
		mark(self, group);
		if (group->ready_id != 0 && ready_all_answered(self, group))
			ready_finish(self, group);
	}
	member_release(self, member);
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

void
lf_server_groups_tick(LfServerGroups *self)
{
	g_autoptr(GPtrArray) groups = NULL;
	g_autoptr(GPtrArray) due = NULL;
	GHashTableIter iter;
	gpointer value;
	gint64 now;
	gint64 offline_us;
	guint i;

	g_return_if_fail(LF_IS_SERVER_GROUPS(self));

	now = now_us(self);
	offline_us = (gint64)lf_server_config_get_group_offline_timeout(
		lf_server_get_config(self->server)) * G_USEC_PER_SEC;

	/* --- invitations past their deadline --- */
	for (i = self->invites->len; i > 0; i--) {
		Invite *invite;
		Group *group;
		Member *invitee;

		invite = (Invite *)g_ptr_array_index(self->invites, i - 1);
		if (now < invite->deadline)
			continue;
		group = group_get(self, invite->group);
		invitee = (Member *)g_hash_table_lookup(self->members, invite->invitee);
		send_event(self, invite->invitee, LF_PARTY_EVENT_LAPSED,
		           (Member *)g_hash_table_lookup(self->members, invite->inviter), NULL, 0);
		send_event(self, invite->inviter, LF_PARTY_EVENT_LAPSED, invitee, NULL, 0);
		g_ptr_array_remove_index(self->invites, i - 1);
		if (group != NULL) {
			g_autoptr(GArray) lapsed = NULL;

			lapsed = lrg_mmo_group_expire_invites(group->mmo, now);
			mark(self, group);
			group_settle(self, group);
		}
		if (invitee != NULL)
			member_release(self, invitee);
	}

	/* --- per group: ready checks, members offline too long, state --- */
	groups = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->groups);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(groups, value);
	for (i = 0; i < groups->len; i++) {
		Group *group;
		g_autoptr(GPtrArray) members = NULL;
		guint64 id;
		guint j;
		gboolean anyone;

		group = (Group *)g_ptr_array_index(groups, i);
		id = group->id;
		if (group->ready_id != 0 && now >= group->ready_deadline)
			ready_finish(self, group);

		anyone = FALSE;
		members = group_members(self, group);
		for (j = 0; j < members->len; j++) {
			Member *member;

			member = (Member *)g_ptr_array_index(members, j);
			anyone = anyone || member->online;
			if (!member->online && offline_us > 0 && now - member->offline_since >= offline_us) {
				group_remove(self, group, member, LF_PARTY_EVENT_LEFT);
				/* the group may be gone */
				if (group_get(self, id) == NULL)
					break;
			}
		}
		group = group_get(self, id);
		if (group == NULL || !anyone)
			continue;
		if (group->dirty ||
		    (group->vitals_dirty && now - group->last_sent >= VITALS_INTERVAL_US) ||
		    now - group->last_sent >= STATE_REFRESH_US)
			send_group_state(self, group);
	}

	/* --- rolls and assignments past their deadline --- */
	due = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->rolls);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (now >= ((Roll *)value)->deadline)
			g_ptr_array_add(due, value);
	}
	for (i = 0; i < due->len; i++)
		roll_resolve(self, (Roll *)g_ptr_array_index(due, i));

	/* --- the store, a moment after a change --- */
	if (self->store_dirty && g_get_monotonic_time() - self->last_save >= SAVE_INTERVAL_US) {
		g_autoptr(GError) error = NULL;

		if (!lf_server_groups_save(self, &error))
			g_warning("online server: %s", error->message);
	}
}

/* ------------------------------------------------------------------ */
/* The store                                                          */

gboolean
lf_server_groups_save(
	LfServerGroups  *self,
	GError         **error
){
	GVariantBuilder list;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), FALSE);

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	g_hash_table_iter_init(&iter, self->groups);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Group *group;
		g_autoptr(GPtrArray) members = NULL;
		GVariantBuilder people;
		GVariantDict entry;
		Member *leader;
		guint i;

		Member *first;
		guint people_count;

		group = (Group *)value;
		/* a group of one waiting for an answer is not worth keeping */
		if (lrg_mmo_group_get_size(group->mmo) < 2)
			continue;
		members = group_members(self, group);
		/* U17.3: bots are never stored (they leave with the server): the
		 * group is kept with its players only, when two or more remain */
		g_variant_builder_init(&people, G_VARIANT_TYPE("a(ssu)"));
		first = NULL;
		people_count = 0;
		for (i = 0; i < members->len; i++) {
			Member *member;

			member = (Member *)g_ptr_array_index(members, i);
			if (lf_server_account_is_bot(member->account))
				continue;
			if (first == NULL)
				first = member;
			people_count++;
			g_variant_builder_add(&people, "(ssu)", member->account, member->display,
			                      (guint32)lrg_mmo_group_get_subgroup(group->mmo, member->id));
		}
		if (people_count < 2) {
			g_variant_builder_clear(&people);
			continue;
		}
		leader = group_leader(self, group);
		if (leader == NULL || lf_server_account_is_bot(leader->account))
			leader = first;
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "id", "t", group->id);
		g_variant_dict_insert(&entry, "kind", "s", lf_enum_to_nick(LF_TYPE_PARTY_KIND, (gint)group->kind));
		g_variant_dict_insert(&entry, "leader", "s", leader != NULL ? leader->account : "");
		g_variant_dict_insert(&entry, "rule", "s",
		                      lf_enum_to_nick(LF_TYPE_PARTY_LOOT_RULE, (gint)group->rule));
		g_variant_dict_insert(&entry, "master", "s",
		                      group->master != NULL && !lf_server_account_is_bot(group->master)
		                      ? group->master : "");
		g_variant_dict_insert(&entry, "threshold", "s",
		                      lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)group->threshold));
		g_variant_dict_insert(&entry, "cursor", "u", (guint32)group->cursor);
		g_variant_dict_insert_value(&entry, "members", g_variant_builder_end(&people));
		g_variant_builder_add_value(&list, g_variant_dict_end(&entry));
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-id", "t", self->next_group + 1);
	g_variant_dict_insert_value(&dict, "groups", g_variant_builder_end(&list));
	if (!lf_server_store_save_groups(lf_server_get_store(self->server), g_variant_dict_end(&dict),
	                                 error))
		return FALSE;
	self->store_dirty = FALSE;
	self->last_save = g_get_monotonic_time();
	return TRUE;
}

/* one stored group; a bad entry fails the load (nothing is half applied) */
static gboolean
parse_group(
	GVariant   *entry,
	GPtrArray  *out,
	GError    **error
){
	g_autoptr(GVariant) members = NULL;
	const gchar *kind;
	const gchar *leader;
	const gchar *rule;
	const gchar *master;
	const gchar *threshold;
	guint64 id;
	guint32 cursor;
	gint value;

	if (!g_variant_lookup(entry, "id", "t", &id) || id == 0 ||
	    !g_variant_lookup(entry, "kind", "&s", &kind) ||
	    !lf_enum_from_nick(LF_TYPE_PARTY_KIND, kind, &value) ||
	    !g_variant_lookup(entry, "leader", "&s", &leader) || !lf_online_account_is_valid(leader) ||
	    !g_variant_lookup(entry, "rule", "&s", &rule) ||
	    !lf_enum_from_nick(LF_TYPE_PARTY_LOOT_RULE, rule, &value) ||
	    !g_variant_lookup(entry, "master", "&s", &master) ||
	    (master[0] != '\0' && !lf_online_account_is_valid(master)) ||
	    !g_variant_lookup(entry, "threshold", "&s", &threshold) ||
	    !lf_enum_from_nick(LF_TYPE_ITEM_TIER, threshold, &value) ||
	    !g_variant_lookup(entry, "cursor", "u", &cursor) ||
	    (members = g_variant_lookup_value(entry, "members", G_VARIANT_TYPE("a(ssu)"))) == NULL ||
	    g_variant_n_children(members) > LF_RAID_MAX_MEMBERS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server groups: a damaged group");
		return FALSE;
	}
	(void)cursor;
	g_ptr_array_add(out, g_variant_ref(entry));
	return TRUE;
}

gboolean
lf_server_groups_load(
	LfServerGroups  *self,
	GError         **error
){
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GPtrArray) entries = NULL;
	g_autoptr(GError) local = NULL;
	GVariantIter iter;
	GVariant *entry;
	guint64 next;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), FALSE);

	stored = lf_server_store_load_groups(lf_server_get_store(self->server), &local);
	if (stored == NULL) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	list = g_variant_lookup_value(stored, "groups", G_VARIANT_TYPE("aa{sv}"));
	if (list == NULL || !g_variant_lookup(stored, "next-id", "t", &next)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server groups: no group list");
		return FALSE;
	}

	/* --- check everything before anything is applied --- */
	entries = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	g_variant_iter_init(&iter, list);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		gboolean ok;

		ok = parse_group(entry, entries, error);
		g_variant_unref(entry);
		if (!ok)
			return FALSE;
	}

	/* --- rebuild the groups, everybody offline --- */
	self->next_group = MAX(self->next_group, next);
	for (i = 0; i < entries->len; i++) {
		g_autoptr(GVariant) members = NULL;
		GVariantIter people;
		const gchar *account;
		const gchar *display;
		guint32 subgroup;
		const gchar *text;
		Member *leader;
		Group *group;
		guint64 *key;
		gint value;

		entry = (GVariant *)g_ptr_array_index(entries, i);
		g_variant_lookup(entry, "leader", "&s", &account);
		/* U17.3: a bot never comes back from the store */
		if (lf_server_account_is_bot(account))
			continue;
		leader = member_get(self, account);
		if (leader->group != NULL)
			continue;
		group = g_new0(Group, 1);
		g_variant_lookup(entry, "id", "t", &group->id);
		if (group_get(self, group->id) != NULL) {
			g_free(group);
			continue;
		}
		self->next_group = MAX(self->next_group, group->id);
		g_variant_lookup(entry, "kind", "&s", &text);
		lf_enum_from_nick(LF_TYPE_PARTY_KIND, text, &value);
		group->kind = (LfPartyKind)value;
		g_variant_lookup(entry, "rule", "&s", &text);
		lf_enum_from_nick(LF_TYPE_PARTY_LOOT_RULE, text, &value);
		group->rule = (LfPartyLootRule)value;
		g_variant_lookup(entry, "threshold", "&s", &text);
		lf_enum_from_nick(LF_TYPE_ITEM_TIER, text, &value);
		group->threshold = (LfItemTier)value;
		g_variant_lookup(entry, "master", "&s", &text);
		group->master = text[0] != '\0' ? g_strdup(text) : NULL;
		g_variant_lookup(entry, "cursor", "u", &group->cursor);
		group->mmo = lrg_mmo_group_new(leader->id, group->kind == LF_PARTY_KIND_RAID
		                                           ? LF_RAID_MAX_MEMBERS : LF_PARTY_MAX_MEMBERS);
		if (group->kind == LF_PARTY_KIND_RAID)
			lrg_mmo_group_set_subgroup_size(group->mmo, leader->id, LF_RAID_SUBGROUP_SIZE, NULL);
		leader->group = group;
		key = g_new(guint64, 1);
		*key = group->id;
		g_hash_table_replace(self->groups, key, group);

		members = g_variant_lookup_value(entry, "members", G_VARIANT_TYPE("a(ssu)"));
		g_variant_iter_init(&people, members);
		while (g_variant_iter_next(&people, "(&s&su)", &account, &display, &subgroup)) {
			Member *member;

			if (!lf_online_account_is_valid(account) || lf_server_account_is_bot(account))
				continue;
			member = member_get(self, account);
			if (g_strcmp0(member->display, display) != 0 && display[0] != '\0') {
				g_free(member->display);
				member->display = g_strdup(display);
			}
			if (member != leader) {
				if (member->group != NULL ||
				    !lrg_mmo_group_add(group->mmo, leader->id, member->id, NULL))
					continue;
				member->group = group;
			}
			if (group->kind == LF_PARTY_KIND_RAID && subgroup > 0)
				lrg_mmo_group_move(group->mmo, leader->id, member->id, subgroup, NULL);
		}
		if (lrg_mmo_group_get_size(group->mmo) < 2) {
			g_autoptr(GPtrArray) alone = NULL;

			alone = group_members(self, group);
			if (alone->len > 0)
				((Member *)g_ptr_array_index(alone, 0))->group = NULL;
			g_hash_table_remove(self->groups, &group->id);
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The object                                                         */

static void
lf_server_groups_finalize(GObject *object)
{
	LfServerGroups *self;

	self = LF_SERVER_GROUPS(object);
	g_hash_table_unref(self->rolls);
	g_ptr_array_unref(self->invites);
	g_hash_table_unref(self->groups);
	g_hash_table_unref(self->by_id);
	g_hash_table_unref(self->members);
	g_rand_free(self->rand);
	G_OBJECT_CLASS(lf_server_groups_parent_class)->finalize(object);
}

static void
lf_server_groups_class_init(LfServerGroupsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_groups_finalize;

	/* LfServerGroups::item-awarded (account, item name, GBytes state): U17.1 */
	group_signals[SIGNAL_ITEM_AWARDED] = g_signal_new("item-awarded", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_STRING,
		G_TYPE_BYTES);
}

static void
lf_server_groups_init(LfServerGroups *self)
{
	self->members = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, member_free);
	self->by_id = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->groups = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, group_free);
	self->invites = g_ptr_array_new_with_free_func(invite_free);
	self->rolls = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, roll_free);
	self->rand = g_rand_new();
}

LfServerGroups *
lf_server_groups_new(LfServer *server)
{
	LfServerGroups *self;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerGroups *)g_object_new(LF_TYPE_SERVER_GROUPS, NULL);
	self->server = server;
	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self,
	                        (GConnectFlags)0);
	return self;
}

void
lf_server_groups_set_seed(
	LfServerGroups *self,
	guint32         seed
){
	g_return_if_fail(LF_IS_SERVER_GROUPS(self));
	g_rand_set_seed(self->rand, seed);
}

void
lf_server_groups_advance_clock(
	LfServerGroups *self,
	gdouble         seconds
){
	g_return_if_fail(LF_IS_SERVER_GROUPS(self));
	if (seconds > 0.0)
		self->offset += (gint64)(seconds * (gdouble)G_USEC_PER_SEC);
}

guint
lf_server_groups_get_count(LfServerGroups *self)
{
	GHashTableIter iter;
	gpointer value;
	guint count;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), 0);
	/* a group of one waiting for answers does not count */
	count = 0;
	g_hash_table_iter_init(&iter, self->groups);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (lrg_mmo_group_get_size(((Group *)value)->mmo) >= 2)
			count++;
	}
	return count;
}

static Group *
group_of(
	LfServerGroups *self,
	const gchar    *account
){
	Member *member;

	member = account != NULL ? (Member *)g_hash_table_lookup(self->members, account) : NULL;
	return member != NULL ? member->group : NULL;
}

gchar **
lf_server_groups_list_members(
	LfServerGroups *self,
	const gchar    *account
){
	g_autoptr(GPtrArray) members = NULL;
	GStrvBuilder *builder;
	gchar **out;
	Group *group;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), NULL);
	group = group_of(self, account);
	if (group == NULL)
		return NULL;
	members = group_members(self, group);
	builder = g_strv_builder_new();
	for (i = 0; i < members->len; i++)
		g_strv_builder_add(builder, ((Member *)g_ptr_array_index(members, i))->account);
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

guint64
lf_server_groups_get_group_id(
	LfServerGroups *self,
	const gchar    *account
){
	Group *group;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), 0);
	group = group_of(self, account);
	return group != NULL ? group->id : 0;
}

const gchar *
lf_server_groups_get_leader(
	LfServerGroups *self,
	const gchar    *account
){
	Group *group;
	Member *leader;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), NULL);
	group = group_of(self, account);
	leader = group != NULL ? group_leader(self, group) : NULL;
	return leader != NULL ? leader->account : NULL;
}

LfPartyKind
lf_server_groups_get_kind(
	LfServerGroups *self,
	const gchar    *account
){
	Group *group;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), LF_PARTY_KIND_PARTY);
	group = group_of(self, account);
	return group != NULL ? group->kind : LF_PARTY_KIND_PARTY;
}

guint
lf_server_groups_get_subgroup(
	LfServerGroups *self,
	const gchar    *account
){
	Group *group;
	Member *member;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), 0);
	group = group_of(self, account);
	member = account != NULL ? (Member *)g_hash_table_lookup(self->members, account) : NULL;
	return group != NULL && member != NULL ? lrg_mmo_group_get_subgroup(group->mmo, member->id) : 0;
}

LfPartyLootRule
lf_server_groups_get_loot_rule(
	LfServerGroups *self,
	const gchar    *account
){
	Group *group;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), LF_PARTY_LOOT_FREE_FOR_ALL);
	group = group_of(self, account);
	return group != NULL ? group->rule : LF_PARTY_LOOT_FREE_FOR_ALL;
}

/* ------------------------------------------------------------------ */
/* U17.1: the loot of server-run rooms                                */

gboolean
lf_server_groups_share_loot(
	LfServerGroups *self,
	const gchar    *account,
	const gchar    *source,
	GVariant       *items
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GPtrArray) eligible = NULL;
	Member *sender;

	g_return_val_if_fail(LF_IS_SERVER_GROUPS(self), FALSE);
	g_return_val_if_fail(account != NULL && items != NULL, FALSE);

	owned = g_variant_ref_sink(items);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE("a(syuay)")) ||
	    g_variant_n_children(owned) == 0)
		return FALSE;
	sender = (Member *)g_hash_table_lookup(self->members, account);
	/* the looter keeps it all: no group, free-for-all, nobody near */
	if (sender == NULL || sender->group == NULL ||
	    sender->group->rule == LF_PARTY_LOOT_FREE_FOR_ALL)
		return FALSE;
	eligible = near_members(self, sender->group, sender);
	if (eligible->len < 2)
		return FALSE;
	self->sharing = TRUE;
	handle_loot(self, sender, g_variant_new("(s@a(syuay))", source != NULL ? source : "", owned));
	self->sharing = FALSE;
	return TRUE;
}
