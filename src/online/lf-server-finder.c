/*
 * lf-server-finder.c - the realm server's group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  Everything runs on the server's main context.
 *
 *   queues     one LrgMmoMatchmaker role queue per activity (a mode
 *              "dungeon-<x>-<y>", "delve-<x>-<y>-t<tier>", "raid-<x>-<y>");
 *              a ticket is a solo player or a whole group queued by its
 *              leader, with each member's role mask and level (the
 *              rating); the finder keeps a mirror of every ticket (its
 *              members, roles, levels and first queued time) so a ticket
 *              can be put back at its place
 *   matching   once a second each mode is asked for a group: every seat
 *              filled, or after finder-fill-after the oldest ticket's
 *              group short (bots take the empty seats when bots-enabled)
 *   proposals  every member accepts within finder-accept-seconds; a
 *              decline or silence takes that ticket out and puts the
 *              others back at their place
 *   forming    the members join one server group (the party ticket's
 *              leader, else the tank leads; a raid turns into a raid
 *              group), an instance opens on LrgMmoInstances (a room per
 *              group: "dungeon:<x>,<y>:f<id>", run from the dungeon's
 *              plan with a memory of its own), bots join in the empty
 *              seats, and the shared quest is to slay a share of its
 *              foes (finder-objective-percent)
 *   instances  only members (and a newcomer of their group while a seat is
 *              free, or a bot gives one up) enter; a member offline keeps
 *              the seat finder-offline-seconds; a member who quits or
 *              leaves the group frees the seat, which a bot backfills
 *              while the quest is not done; empty instances close after
 *              finder-instance-empty-seconds, any after
 *              finder-instance-lifetime (the gaps unit G5: not empty
 *              while a member's corpse lies inside); completing the quest
 *              pays every member online (gold with a signed receipt,
 *              renown)
 *   restarts   the finder record keeps the tickets (with their ages: they
 *              wait parked until all their players are back, at most
 *              finder-offline-seconds), the instances without their bots
 *              (refilled when the group is back) and the completions
 *
 * Every request is checked against the sender's standing; a refused one
 * is answered with a "refused" event and changes nothing.
 */

#include "librefall.h"
#include "online/lf-server-finder-private.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-bots-private.h"
#include "online/lf-server-session-source.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the queue's capacity (accounts) */
#define QUEUE_CAPACITY (8192)

/* matching, expiry and instance checks run this often */
#define WORK_EVERY_US (G_TIME_SPAN_SECOND)

/* the finder record is written at most this often after a change */
#define SAVE_EVERY_US (5 * G_TIME_SPAN_SECOND)

/* renown for a completed activity */
#define COMPLETION_RENOWN (2)

/* the role of a member, as stored in hash tables (role + 1: never NULL) */
#define ROLE_TO_POINTER(role) GUINT_TO_POINTER((guint)(role) + 1u)
#define POINTER_TO_ROLE(p)    ((LfBotRole)(GPOINTER_TO_UINT(p) - 1u))

typedef struct {
	gchar        *mode;
	LfFinderKind  kind;
	gint          x;
	gint          y;
	guint         tier;
	gchar        *name;
} Activity;

typedef struct {
	GPtrArray *accounts;   /* gchar*, the first is the ticket's key */
	GArray    *roles;      /* guint masks */
	GArray    *ratings;    /* guint levels */
	gint64     since;      /* finder clock */
	Activity  *activity;   /* borrowed */
	gint64     park_until; /* restored after a restart: waits for its players */
} Ticket;

typedef struct {
	guint       id;
	Activity   *activity;  /* borrowed */
	GPtrArray  *tickets;   /* Ticket* (owned) */
	GPtrArray  *order;     /* gchar* accounts in the group's order */
	GHashTable *role;      /* account -> ROLE_TO_POINTER */
	GHashTable *accepted;  /* account set */
	gint64      deadline;
} Proposal;

typedef struct {
	guint64     id;        /* the LrgMmoInstances id */
	Activity   *activity;  /* borrowed */
	gchar      *tag;
	gchar      *room;
	GHashTable *role;      /* account -> ROLE_TO_POINTER (humans and bots) */
	GHashTable *display;   /* account -> display name */
	GHashTable *offline;   /* account -> gint64* since */
	guint       objective;
	guint       progress;
	gboolean    counted;   /* the objective was read from the room */
	gboolean    completed;
	guint32     keeper;    /* M19 integration: a delve's keeper (its foe id), 0 none */
} Instance;

struct _LfServerFinder {
	GObject           parent_instance;
	LfServer         *server;       /* borrowed: the server owns its finder */
	LrgMmoMatchmaker *queue;
	LrgMmoInstances  *table;
	GHashTable       *activities;   /* mode -> Activity* */
	GPtrArray        *tickets;      /* Ticket* queued (owned) */
	GPtrArray        *parked;       /* Ticket* restored, waiting for players (owned) */
	GHashTable       *proposals;    /* GUINT id -> Proposal* */
	GHashTable       *instances;    /* guint64* id -> Instance* */
	GHashTable       *by_room;      /* room -> Instance* (borrowed) */
	GHashTable       *prefs;        /* account -> GUINT role mask */
	GHashTable       *completions;  /* account -> GUINT */
	guint             next_proposal;
	guint64           formed;
	gint64            offset;       /* test clock */
	gint64            last_work;
	gint64            last_save;
	gboolean          dirty;
	gboolean          stopping;
	LfServerSessionSource *source; /* M19 integration: rolls a delve keeper's pieces (nullable) */
};

G_DEFINE_FINAL_TYPE(LfServerFinder, lf_server_finder, G_TYPE_OBJECT)

enum {
	SIGNAL_FORMED,
	SIGNAL_COMPLETED,
	SIGNAL_CLOSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void send_state(LfServerFinder *self, const gchar *account);
static GPtrArray *members_of(Instance *inst);
static void close_instance(LfServerFinder *self, Instance *inst, const gchar *why);

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static gint64
now_us(LfServerFinder *self)
{
	return g_get_monotonic_time() + self->offset;
}

static LfServerConfig *
config(LfServerFinder *self)
{
	return lf_server_get_config(self->server);
}

static LfServerGroups *
groups(LfServerFinder *self)
{
	return lf_server_get_groups(self->server);
}

static gboolean
is_bot(const gchar *account)
{
	return lf_server_account_is_bot(account);
}

static gboolean
is_online(
	LfServerFinder *self,
	const gchar    *account
){
	return lf_server_get_player_display_name(self->server, account) != NULL;
}

static const gchar *
display_of(
	LfServerFinder *self,
	const gchar    *account
){
	const gchar *name;

	name = lf_server_get_player_display_name(self->server, account);
	return name != NULL ? name : account;
}

static void
send_event(
	LfServerFinder    *self,
	const gchar       *to,
	LfFinderEventKind  kind,
	const gchar       *who,
	Activity          *activity,
	const gchar       *text,
	guint              number
){
	if (to == NULL || is_bot(to))
		return;
	lf_server_send_to(self->server, to, LF_ONLINE_OPCODE_FINDER_EVENT,
	                  g_variant_new("(ysssu)", (guint8)kind, who != NULL ? who : "",
	                             activity != NULL ? activity->name : "", text != NULL ? text : "",
	                             (guint32)number));
}

static void
refuse(
	LfServerFinder *self,
	const gchar    *account,
	const gchar    *why
){
	send_event(self, account, LF_FINDER_EVENT_REFUSED, NULL, NULL, why, 0);
}

static void
mark(LfServerFinder *self)
{
	self->dirty = TRUE;
}

/* the role a mask offers first, keeping @current when it still fits */
static LfBotRole
first_role(
	guint     mask,
	LfBotRole current
){
	guint role;

	if (mask == 0 || (mask & (1u << current)) != 0)
		return current;
	for (role = LF_BOT_ROLE_TANK; role <= LF_BOT_ROLE_DAMAGE; role++)
		if ((mask & (1u << role)) != 0)
			return (LfBotRole)role;
	return current;
}

static guint
pref_of(
	LfServerFinder *self,
	const gchar    *account
){
	gpointer value;

	value = g_hash_table_lookup(self->prefs, account);
	return value != NULL ? GPOINTER_TO_UINT(value) : LF_FINDER_ROLES_ALL;
}

static guint
level_of(
	LfServerFinder *self,
	const gchar    *account
){
	LfServerVitals vitals;

	if (lf_server_world_get_vitals(lf_server_get_world(self->server), account, &vitals))
		return MAX(vitals.level, 1u);
	return 1;
}

/* the seats of an activity's kind on this realm */
static guint
slots_of(
	LfServerFinder *self,
	LfFinderKind    kind,
	guint          *slots
){
	return lf_finder_get_slots(kind, lf_server_config_get_finder_raid_size(config(self)), slots);
}

/* ------------------------------------------------------------------ */
/* Records                                                            */

static void
activity_free(gpointer data)
{
	Activity *activity;

	activity = (Activity *)data;
	g_free(activity->mode);
	g_free(activity->name);
	g_free(activity);
}

static void
ticket_free(gpointer data)
{
	Ticket *ticket;

	ticket = (Ticket *)data;
	g_ptr_array_unref(ticket->accounts);
	g_array_unref(ticket->roles);
	g_array_unref(ticket->ratings);
	g_free(ticket);
}

static void
proposal_free(gpointer data)
{
	Proposal *proposal;

	proposal = (Proposal *)data;
	g_ptr_array_unref(proposal->tickets);
	g_ptr_array_unref(proposal->order);
	g_hash_table_unref(proposal->role);
	g_hash_table_unref(proposal->accepted);
	g_free(proposal);
}

static void
instance_free(gpointer data)
{
	Instance *inst;

	inst = (Instance *)data;
	g_free(inst->tag);
	g_free(inst->room);
	g_hash_table_unref(inst->role);
	g_hash_table_unref(inst->display);
	g_hash_table_unref(inst->offline);
	g_free(inst);
}

static gchar *
mode_of(
	LfFinderKind kind,
	gint         x,
	gint         y,
	guint        tier
){
	switch (kind) {
	case LF_FINDER_KIND_DELVE:
		return g_strdup_printf("delve-%d-%d-t%u", x, y, tier);
	case LF_FINDER_KIND_RAID:
		return g_strdup_printf("raid-%d-%d", x, y);
	case LF_FINDER_KIND_RANDOM:
		return g_strdup("random");
	case LF_FINDER_KIND_DUNGEON:
	default:
		return g_strdup_printf("dungeon-%d-%d", x, y);
	}
}

/* the activity of a mode, made on first use (the first name wins) */
static Activity *
activity_get(
	LfServerFinder *self,
	LfFinderKind    kind,
	gint            x,
	gint            y,
	guint           tier,
	const gchar    *name
){
	g_autofree gchar *mode = NULL;
	Activity *activity;

	mode = mode_of(kind, x, y, tier);
	activity = (Activity *)g_hash_table_lookup(self->activities, mode);
	if (activity != NULL)
		return activity;
	activity = g_new0(Activity, 1);
	activity->mode = g_steal_pointer(&mode);
	activity->kind = kind;
	activity->x = x;
	activity->y = y;
	activity->tier = tier;
	if (name != NULL && name[0] != '\0')
		activity->name = g_strdup(name);
	else if (kind == LF_FINDER_KIND_RANDOM)
		activity->name = g_strdup("Random dungeon");
	else if (kind == LF_FINDER_KIND_DELVE)
		activity->name = g_strdup_printf("Delve %d,%d tier %u", x, y, tier);
	else
		activity->name = g_strdup_printf("%s %d,%d", kind == LF_FINDER_KIND_RAID ? "Raid" : "Dungeon",
		                                 x, y);
	g_hash_table_replace(self->activities, activity->mode, activity);
	return activity;
}

static Ticket *
ticket_new(Activity *activity)
{
	Ticket *ticket;

	ticket = g_new0(Ticket, 1);
	ticket->accounts = g_ptr_array_new_with_free_func(g_free);
	ticket->roles = g_array_new(FALSE, FALSE, sizeof(guint));
	ticket->ratings = g_array_new(FALSE, FALSE, sizeof(guint));
	ticket->activity = activity;
	return ticket;
}

static void
ticket_add(
	Ticket      *ticket,
	const gchar *account,
	guint        roles,
	guint        rating
){
	g_ptr_array_add(ticket->accounts, g_strdup(account));
	g_array_append_val(ticket->roles, roles);
	g_array_append_val(ticket->ratings, rating);
}

static gboolean
ticket_has(
	Ticket      *ticket,
	const gchar *account
){
	guint i;

	for (i = 0; i < ticket->accounts->len; i++)
		if (g_strcmp0((const gchar *)g_ptr_array_index(ticket->accounts, i), account) == 0)
			return TRUE;
	return FALSE;
}

/* the queued ticket holding @account, NULL */
static Ticket *
queued_ticket(
	LfServerFinder *self,
	const gchar    *account,
	GPtrArray      *list
){
	guint i;

	(void)self;
	for (i = 0; i < list->len; i++) {
		Ticket *ticket;

		ticket = (Ticket *)g_ptr_array_index(list, i);
		if (ticket_has(ticket, account))
			return ticket;
	}
	return NULL;
}

/* the proposal @account is in, NULL */
static Proposal *
proposal_of(
	LfServerFinder *self,
	const gchar    *account
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->proposals);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (g_hash_table_contains(((Proposal *)value)->role, account))
			return (Proposal *)value;
	return NULL;
}

/* the instance @account is a member of, NULL */
static Instance *
instance_of(
	LfServerFinder *self,
	const gchar    *account
){
	guint64 id;

	id = lrg_mmo_instances_find(self->table, account);
	return id != 0 ? (Instance *)g_hash_table_lookup(self->instances, &id) : NULL;
}

/* the ticket goes into the libregnum queue (at its place, by @since) */
static gboolean
enqueue(
	LfServerFinder  *self,
	Ticket          *ticket,
	GError         **error
){
	GVariantBuilder members;
	g_autoptr(GError) local = NULL;
	g_autoptr(GVariant) party = NULL;
	gint64 now;
	guint i;

	now = now_us(self);
	g_variant_builder_init(&members, G_VARIANT_TYPE("a(suu)"));
	for (i = 0; i < ticket->accounts->len; i++)
		g_variant_builder_add(&members, "(suu)", (const gchar *)g_ptr_array_index(ticket->accounts, i),
		                      g_array_index(ticket->ratings, guint, i),
		                      g_array_index(ticket->roles, guint, i));
	/* the matchmaker borrows the members: hold the only reference here */
	party = g_variant_ref_sink(g_variant_builder_end(&members));
	if (!lrg_mmo_matchmaker_enqueue_roles(self->queue, party,
	                                      ticket->activity->mode, MIN(ticket->since, now), now,
	                                      &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
		            g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NO_SPACE) ? "the queues are full"
		            : g_error_matches(local, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ? "the queue time ran out"
		            : local->message);
		return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The state a player sees                                            */

static GVariant *
build_state(
	LfServerFinder *self,
	const gchar    *account
){
	GVariantBuilder members;
	LfFinderStatus status;
	Activity *activity;
	Ticket *ticket;
	Proposal *proposal;
	Instance *inst;
	gint64 waited;
	guint queued;
	guint proposal_id;
	guint seconds;
	LfBotRole role;
	guint i;

	g_variant_builder_init(&members, G_VARIANT_TYPE("a(ssyyb)"));
	status = LF_FINDER_STATUS_IDLE;
	activity = NULL;
	waited = 0;
	queued = 0;
	proposal_id = 0;
	seconds = 0;
	role = first_role(pref_of(self, account), LF_BOT_ROLE_DAMAGE);
	inst = instance_of(self, account);
	proposal = inst == NULL ? proposal_of(self, account) : NULL;
	ticket = inst == NULL && proposal == NULL ? queued_ticket(self, account, self->tickets) : NULL;

	if (inst != NULL) {
		g_autoptr(GPtrArray) list = NULL;

		status = LF_FINDER_STATUS_INSTANCE;
		activity = inst->activity;
		list = members_of(inst);
		for (i = 0; i < list->len; i++) {
			const gchar *member;
			LfFinderMemberState state;
			const gchar *display;

			member = (const gchar *)g_ptr_array_index(list, i);
			state = g_hash_table_contains(inst->offline, member) ? LF_FINDER_MEMBER_OFFLINE
			        : lrg_mmo_instances_is_inside(self->table, member) ? LF_FINDER_MEMBER_INSIDE
			        : LF_FINDER_MEMBER_OUTSIDE;
			display = (const gchar *)g_hash_table_lookup(inst->display, member);
			g_variant_builder_add(&members, "(ssyyb)", member, display != NULL ? display : member,
			                      (guint8)POINTER_TO_ROLE(g_hash_table_lookup(inst->role, member)),
			                      (guint8)state, is_bot(member));
		}
		role = POINTER_TO_ROLE(g_hash_table_lookup(inst->role, account));
	} else if (proposal != NULL) {
		status = LF_FINDER_STATUS_PROPOSED;
		activity = proposal->activity;
		proposal_id = proposal->id;
		seconds = (guint)MAX((proposal->deadline - now_us(self)) / G_USEC_PER_SEC, (gint64)0);
		for (i = 0; i < proposal->order->len; i++) {
			const gchar *member;

			member = (const gchar *)g_ptr_array_index(proposal->order, i);
			g_variant_builder_add(&members, "(ssyyb)", member, display_of(self, member),
			                      (guint8)POINTER_TO_ROLE(g_hash_table_lookup(proposal->role, member)),
			                      (guint8)(g_hash_table_contains(proposal->accepted, member)
			                               ? LF_FINDER_MEMBER_ACCEPTED : LF_FINDER_MEMBER_PENDING),
			                      FALSE);
		}
		role = POINTER_TO_ROLE(g_hash_table_lookup(proposal->role, account));
	} else if (ticket != NULL) {
		status = LF_FINDER_STATUS_QUEUED;
		activity = ticket->activity;
		waited = MAX((now_us(self) - ticket->since) / G_USEC_PER_SEC, (gint64)0);
		queued = lrg_mmo_matchmaker_get_queued(self->queue, activity->mode);
	}
	return g_variant_new("(yyiiuuxuuuys@a(ssyyb)tsuub)", (guint8)status,
	                     (guint8)(activity != NULL ? activity->kind : LF_FINDER_KIND_DUNGEON),
	                     (gint32)(activity != NULL ? activity->x : 0),
	                     (gint32)(activity != NULL ? activity->y : 0),
	                     (guint32)(activity != NULL ? activity->tier : 0), (guint32)pref_of(self, account),
	                     waited, (guint32)queued, (guint32)proposal_id, (guint32)seconds, (guint8)role,
	                     activity != NULL ? activity->name : "", g_variant_builder_end(&members),
	                     inst != NULL ? inst->id : (guint64)0, inst != NULL ? inst->room : "",
	                     (guint32)(inst != NULL ? inst->progress : 0),
	                     (guint32)(inst != NULL ? inst->objective : 0),
	                     inst != NULL && inst->completed);
}

static void
send_state(
	LfServerFinder *self,
	const gchar    *account
){
	if (account == NULL || is_bot(account) || !is_online(self, account))
		return;
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_FINDER_STATE, build_state(self, account));
}

static void
send_ticket_state(
	LfServerFinder *self,
	Ticket         *ticket
){
	guint i;

	for (i = 0; i < ticket->accounts->len; i++)
		send_state(self, (const gchar *)g_ptr_array_index(ticket->accounts, i));
}

/* the members of an instance (humans and bots): its role table's keys */
static GPtrArray *
members_of(Instance *inst)
{
	GHashTableIter iter;
	gpointer key;
	GPtrArray *out;

	out = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, inst->role);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(out, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(out, (GCompareFunc)g_strcmp0);
	return out;
}

static void
send_instance_state(
	LfServerFinder *self,
	Instance       *inst
){
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	list = members_of(inst);
	for (i = 0; i < list->len; i++)
		send_state(self, (const gchar *)g_ptr_array_index(list, i));
}

static void
tell_instance(
	LfServerFinder    *self,
	Instance          *inst,
	LfFinderEventKind  kind,
	const gchar       *who,
	const gchar       *text,
	guint              number
){
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	list = members_of(inst);
	for (i = 0; i < list->len; i++)
		send_event(self, (const gchar *)g_ptr_array_index(list, i), kind, who, inst->activity, text,
		           number);
}

/* ------------------------------------------------------------------ */
/* Queueing                                                           */

/* takes a queued ticket out of the libregnum queue and the mirror */
static void
unqueue(
	LfServerFinder *self,
	Ticket         *ticket
){
	lrg_mmo_matchmaker_cancel(self->queue, (const gchar *)g_ptr_array_index(ticket->accounts, 0));
	g_ptr_array_remove(self->tickets, ticket);
}

gboolean
lf_server_finder_queue(
	LfServerFinder  *self,
	const gchar     *account,
	LfFinderKind     kind,
	gint             map_x,
	gint             map_y,
	guint            tier,
	guint            roles,
	const gchar     *name,
	GError         **error
){
	g_auto(GStrv) members = NULL;
	g_autofree gchar *raid_name = NULL;
	g_autoptr(GArray) masks = NULL;
	guint slots[3];
	const gchar *leader;
	Activity *activity;
	Ticket *ticket;
	guint seats;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);
	g_return_val_if_fail(account != NULL, FALSE);

	/* --- the request itself --- */
	if (!lf_server_config_get_finder_enabled(config(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no group finder");
		return FALSE;
	}
	if (is_bot(account) || !is_online(self, account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "only a player online queues");
		return FALSE;
	}
	/* a random dungeon is the realm's pick: the place asked is no place */
	if (kind == LF_FINDER_KIND_RANDOM) {
		if (lf_server_config_count_finder_dungeons(config(self)) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm offers no random dungeons");
			return FALSE;
		}
		map_x = map_y = 0;
		name = NULL;
	}
	if ((guint)kind > LF_FINDER_KIND_RANDOM || map_x < 0 || map_x >= LF_WORLD_MAP_WIDTH || map_y < 0 ||
	    map_y >= LF_WORLD_MAP_HEIGHT ||
	    (kind == LF_FINDER_KIND_DELVE ? tier < 1 || tier > LF_FINDER_DELVE_TIERS : tier != 0) ||
	    roles == 0 || roles > LF_FINDER_ROLES_ALL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no such activity");
		return FALSE;
	}
	if (kind == LF_FINDER_KIND_RAID && lf_server_config_get_finder_raids(config(self))[0] != '\0' &&
	    !lf_server_config_find_finder_raid(config(self), map_x, map_y, &raid_name, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm runs no raid there");
		return FALSE;
	}

	/* --- the player's standing: one queue, no instance --- */
	if (instance_of(self, account) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are in an instance: quit it first");
		return FALSE;
	}
	if (proposal_of(self, account) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "answer the group found for you first");
		return FALSE;
	}
	if (queued_ticket(self, account, self->tickets) != NULL ||
	    queued_ticket(self, account, self->parked) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are queued already");
		return FALSE;
	}

	/* --- a group queues as a whole, by its leader --- */
	leader = lf_server_groups_get_leader(groups(self), account);
	if (leader != NULL && g_strcmp0(leader, account) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "your group's leader queues the group");
		return FALSE;
	}
	members = leader != NULL ? lf_server_groups_list_members(groups(self), account) : NULL;
	g_hash_table_replace(self->prefs, g_strdup(account), GUINT_TO_POINTER(roles));
	activity = activity_get(self, kind, map_x, map_y, tier, raid_name != NULL ? raid_name : name);
	ticket = ticket_new(activity);
	ticket->since = now_us(self);
	ticket_add(ticket, account, roles, level_of(self, account));
	for (i = 0; members != NULL && members[i] != NULL; i++) {
		const gchar *member;

		member = members[i];
		/* the party's bots stay behind: the finder seats its own */
		if (g_strcmp0(member, account) == 0 || is_bot(member))
			continue;
		if (!is_online(self, member)) {
			ticket_free(ticket);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is offline", member);
			return FALSE;
		}
		if (instance_of(self, member) != NULL || proposal_of(self, member) != NULL ||
		    queued_ticket(self, member, self->tickets) != NULL) {
			ticket_free(ticket);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is busy in the finder",
			            display_of(self, member));
			return FALSE;
		}
		ticket_add(ticket, member, pref_of(self, member), level_of(self, member));
	}

	/* --- the party must fit the activity's seats --- */
	seats = slots_of(self, kind, slots);
	masks = g_array_new(FALSE, FALSE, sizeof(guint));
	g_array_append_vals(masks, ticket->roles->data, ticket->roles->len);
	if (ticket->accounts->len > seats ||
	    !lrg_mmo_matchmaker_roles_fit((const guint *)(gpointer)masks->data, masks->len, slots, 3)) {
		ticket_free(ticket);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "your group does not fit the seats (%u tank, %u healer, %u damage): change roles",
		            slots[LF_BOT_ROLE_TANK], slots[LF_BOT_ROLE_HEALER], slots[LF_BOT_ROLE_DAMAGE]);
		return FALSE;
	}
	if (!enqueue(self, ticket, error)) {
		ticket_free(ticket);
		return FALSE;
	}
	g_ptr_array_add(self->tickets, ticket);
	for (i = 0; i < ticket->accounts->len; i++)
		send_event(self, (const gchar *)g_ptr_array_index(ticket->accounts, i), LF_FINDER_EVENT_QUEUED,
		           display_of(self, account), activity, NULL,
		           lrg_mmo_matchmaker_get_queued(self->queue, activity->mode));
	send_ticket_state(self, ticket);
	mark(self);
	g_message("online server: %s queued %u for %s", account, ticket->accounts->len, activity->mode);
	return TRUE;
}

/* a ticket leaves the queue (or its parking): everyone on it is told */
static void
drop_ticket(
	LfServerFinder    *self,
	Ticket            *ticket,
	GPtrArray         *list,
	LfFinderEventKind  kind,
	const gchar       *who,
	const gchar       *why
){
	g_autoptr(GPtrArray) told = NULL;
	Activity *activity;
	guint i;

	told = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < ticket->accounts->len; i++)
		g_ptr_array_add(told, g_strdup((const gchar *)g_ptr_array_index(ticket->accounts, i)));
	activity = ticket->activity;
	if (list == self->tickets)
		unqueue(self, ticket);
	else
		g_ptr_array_remove(list, ticket);
	for (i = 0; i < told->len; i++) {
		send_event(self, (const gchar *)g_ptr_array_index(told, i), kind, who, activity, why, 0);
		send_state(self, (const gchar *)g_ptr_array_index(told, i));
	}
	mark(self);
}

gboolean
lf_server_finder_leave(
	LfServerFinder *self,
	const gchar    *account
){
	Ticket *ticket;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	ticket = queued_ticket(self, account, self->tickets);
	if (ticket != NULL) {
		drop_ticket(self, ticket, self->tickets, LF_FINDER_EVENT_LEFT, display_of(self, account), "left");
		return TRUE;
	}
	ticket = queued_ticket(self, account, self->parked);
	if (ticket != NULL) {
		drop_ticket(self, ticket, self->parked, LF_FINDER_EVENT_LEFT, display_of(self, account), "left");
		return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Proposals                                                          */

/* the tickets taken from the queue by a match, in the group's order */
static void
propose(
	LfServerFinder *self,
	Activity       *activity,
	GVariant       *match
){
	GVariantIter iter;
	const gchar *account;
	guint32 role;
	Proposal *proposal;
	guint seconds;
	guint i;

	proposal = g_new0(Proposal, 1);
	proposal->id = ++self->next_proposal;
	proposal->activity = activity;
	proposal->tickets = g_ptr_array_new_with_free_func(ticket_free);
	proposal->order = g_ptr_array_new_with_free_func(g_free);
	proposal->role = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	proposal->accepted = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	seconds = lf_server_config_get_finder_accept_seconds(config(self));
	proposal->deadline = now_us(self) + (gint64)seconds * G_USEC_PER_SEC;

	g_variant_iter_init(&iter, match);
	while (g_variant_iter_next(&iter, "(&su)", &account, &role)) {
		Ticket *ticket;

		g_ptr_array_add(proposal->order, g_strdup(account));
		g_hash_table_replace(proposal->role, g_strdup(account), ROLE_TO_POINTER(role));
		/* the mirror's ticket moves to the proposal (the queue took it) */
		ticket = queued_ticket(self, account, self->tickets);
		if (ticket != NULL) {
			guint index;

			if (g_ptr_array_find(self->tickets, ticket, &index))
				g_ptr_array_steal_index(self->tickets, index);
			g_ptr_array_add(proposal->tickets, ticket);
		}
	}
	g_hash_table_replace(self->proposals, GUINT_TO_POINTER(proposal->id), proposal);
	for (i = 0; i < proposal->order->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(proposal->order, i);
		send_event(self, member, LF_FINDER_EVENT_PROPOSED, NULL, activity, NULL, seconds);
		send_state(self, member);
	}
	mark(self);
	g_message("online server: finder proposal %u for %s (%u players)", proposal->id, activity->mode,
	          proposal->order->len);
}

/*
 * A proposal fails: @who declined (or did not answer, or went offline).
 * Every ticket with a decliner leaves the queue; the others go back in at
 * their place.
 */
static void
proposal_fail(
	LfServerFinder *self,
	Proposal       *proposal,
	GHashTable     *decliners,
	const gchar    *why
){
	guint id;
	guint i;

	id = proposal->id;
	for (i = 0; i < proposal->tickets->len; i++) {
		Ticket *ticket;
		gboolean declined;
		guint j;

		ticket = (Ticket *)g_ptr_array_index(proposal->tickets, i);
		declined = FALSE;
		for (j = 0; j < ticket->accounts->len; j++)
			declined = declined || g_hash_table_contains(decliners,
			                                             g_ptr_array_index(ticket->accounts, j));
		for (j = 0; j < ticket->accounts->len; j++) {
			const gchar *member;
			GHashTableIter iter;
			gpointer key;

			member = (const gchar *)g_ptr_array_index(ticket->accounts, j);
			g_hash_table_iter_init(&iter, decliners);
			while (g_hash_table_iter_next(&iter, &key, NULL))
				send_event(self, member, declined ? LF_FINDER_EVENT_LEFT : LF_FINDER_EVENT_DECLINED,
				           display_of(self, (const gchar *)key), proposal->activity, why, 0);
		}
		if (declined)
			continue;
		/* back at the place it had */
		g_ptr_array_steal_index(proposal->tickets, i);
		i--;
		if (!enqueue(self, ticket, NULL)) {
			for (j = 0; j < ticket->accounts->len; j++)
				send_event(self, (const gchar *)g_ptr_array_index(ticket->accounts, j),
				           LF_FINDER_EVENT_EXPIRED, NULL, proposal->activity, "the queue time ran out", 0);
			ticket_free(ticket);
			continue;
		}
		g_ptr_array_add(self->tickets, ticket);
	}
	{
		g_autoptr(GPtrArray) order = NULL;

		order = g_ptr_array_ref(proposal->order);
		g_hash_table_remove(self->proposals, GUINT_TO_POINTER(id));
		for (i = 0; i < order->len; i++)
			send_state(self, (const gchar *)g_ptr_array_index(order, i));
	}
	mark(self);
}

static void form(LfServerFinder *self, Proposal *proposal);

gboolean
lf_server_finder_answer(
	LfServerFinder *self,
	const gchar    *account,
	gboolean        accept
){
	Proposal *proposal;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	proposal = proposal_of(self, account);
	if (proposal == NULL)
		return FALSE;
	if (!accept) {
		g_autoptr(GHashTable) decliners = NULL;

		decliners = g_hash_table_new(g_str_hash, g_str_equal);
		g_hash_table_add(decliners, (gpointer)account);
		proposal_fail(self, proposal, decliners, "declined");
		return TRUE;
	}
	g_hash_table_add(proposal->accepted, g_strdup(account));
	if (g_hash_table_size(proposal->accepted) < proposal->order->len) {
		for (i = 0; i < proposal->order->len; i++)
			send_state(self, (const gchar *)g_ptr_array_index(proposal->order, i));
		return TRUE;
	}
	form(self, proposal);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Forming a group and its instance                                   */

/* one group message as @account, through the groups' own checks */
static void
group_command(
	LfServerFinder *self,
	const gchar    *account,
	LfPartyCommand  command,
	const gchar    *target
){
	g_autoptr(GVariant) payload = NULL;

	payload = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)command, target != NULL ? target : "",
	                                           "", (guint32)0));
	lf_server_groups_handle(groups(self), account, LF_ONLINE_OPCODE_PARTY, payload);
}

static gboolean
same_group(
	LfServerFinder *self,
	const gchar    *a,
	const gchar    *b
){
	const gchar *la;

	la = lf_server_groups_get_leader(groups(self), a);
	return la != NULL && g_strcmp0(la, lf_server_groups_get_leader(groups(self), b)) == 0;
}

/* the members join @leader's group (a raid group for a raid) */
static void
gather_group(
	LfServerFinder *self,
	const gchar    *leader,
	GPtrArray      *humans,
	gboolean        raid
){
	gboolean converted;
	guint i;

	converted = !raid || lf_server_groups_get_kind(groups(self), leader) == LF_PARTY_KIND_RAID;
	for (i = 0; i < humans->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(humans, i);
		if (g_strcmp0(member, leader) == 0 || same_group(self, member, leader))
			continue;
		if (lf_server_groups_get_leader(groups(self), member) != NULL)
			group_command(self, member, LF_PARTY_COMMAND_LEAVE, NULL);
		group_command(self, leader, LF_PARTY_COMMAND_INVITE, member);
		group_command(self, member, LF_PARTY_COMMAND_ACCEPT, leader);
		/* the group exists from the first newcomer: a raid grows past five */
		if (!converted && lf_server_groups_get_leader(groups(self), leader) != NULL) {
			group_command(self, leader, LF_PARTY_COMMAND_RAID, NULL);
			converted = TRUE;
		}
	}
	if (!converted && lf_server_groups_get_leader(groups(self), leader) != NULL)
		group_command(self, leader, LF_PARTY_COMMAND_RAID, NULL);
}

static void
count_foe(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	if (foe->alive)
		(*(guint *)user_data)++;
}

/* the shared quest: a share of the room's foes, read once it runs */
static void
count_objective(
	LfServerFinder *self,
	Instance       *inst
){
	guint foes;

	if (inst->counted)
		return;
	foes = 0;
	if (!lf_server_world_foreach_foe(lf_server_get_world(self->server), inst->room, count_foe, &foes))
		return;
	inst->counted = TRUE;
	inst->objective = foes > 0 ? MAX((foes * lf_server_config_get_finder_objective_percent(config(self)) +
	                                  99u) / 100u, 1u) : 0;
	mark(self);
}

/* the group's leader now (any human member's), NULL */
static const gchar *
instance_leader(
	LfServerFinder *self,
	Instance       *inst
){
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	list = members_of(inst);
	for (i = 0; i < list->len; i++) {
		const gchar *member;
		const gchar *leader;

		member = (const gchar *)g_ptr_array_index(list, i);
		if (is_bot(member))
			continue;
		leader = lf_server_groups_get_leader(groups(self), member);
		if (leader != NULL && !is_bot(leader))
			return leader;
	}
	return NULL;
}

/* who leads the instance's bots: its group's leader, else (a player alone
 * whose bots are not there yet) its first player online (borrowed from
 * the role table) */
static const gchar *
bots_leader(
	LfServerFinder *self,
	Instance       *inst
){
	GHashTableIter iter;
	gpointer key;
	const gchar *leader;

	leader = instance_leader(self, inst);
	if (leader != NULL)
		return leader;
	g_hash_table_iter_init(&iter, inst->role);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		if (!is_bot((const gchar *)key) && is_online(self, (const gchar *)key) &&
		    !g_hash_table_contains(inst->offline, key))
			return (const gchar *)key;
	return NULL;
}

/* empty seats get bots of the roles missing, while the quest is not done */
static void
backfill(
	LfServerFinder *self,
	Instance       *inst
){
	guint slots[3];
	guint have[3];
	GHashTableIter iter;
	gpointer value;
	const gchar *leader;
	guint seats;
	guint level;
	guint role;
	guint n;

	if (inst->completed || !lf_server_config_get_bots_enabled(config(self)))
		return;
	leader = bots_leader(self, inst);
	if (leader == NULL || !is_online(self, leader))
		return;
	seats = slots_of(self, inst->activity->kind, slots);
	if (g_hash_table_size(inst->role) >= seats)
		return;
	memset(have, 0, sizeof(have));
	g_hash_table_iter_init(&iter, inst->role);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		have[POINTER_TO_ROLE(value)]++;
	level = level_of(self, leader);
	for (role = LF_BOT_ROLE_TANK; role <= LF_BOT_ROLE_DAMAGE; role++) {
		for (n = have[role]; n < slots[role]; n++) {
			g_autoptr(GError) error = NULL;
			g_autofree gchar *bot = NULL;

			bot = lf_server_bots_join_instance(lf_server_get_bots(self->server), leader, (LfBotRole)role,
			                                   inst->room, level, &error);
			if (bot == NULL) {
				g_debug("online server: no bot for %s: %s", inst->room, error->message);
				return;
			}
			if (!lrg_mmo_instances_add_member(self->table, inst->id, bot, &error)) {
				lf_server_bots_remove(lf_server_get_bots(self->server), bot);
				return;
			}
			g_hash_table_replace(inst->role, g_strdup(bot), ROLE_TO_POINTER(role));
			g_hash_table_replace(inst->display, g_strdup(bot), g_strdup(display_of(self, bot)));
			lrg_mmo_instances_enter(self->table, inst->id, bot, NULL);
			tell_instance(self, inst, LF_FINDER_EVENT_JOINED, display_of(self, bot), "bot", (guint)role);
		}
	}
	send_instance_state(self, inst);
	mark(self);
}

static Instance *
instance_new(
	LfServerFinder *self,
	guint64         id,
	Activity       *activity,
	const gchar    *tag
){
	Instance *inst;
	guint64 *key;

	inst = g_new0(Instance, 1);
	inst->id = id;
	inst->activity = activity;
	/* a delve's tag carries its tier, size, seed and layout (lf_finder_delve_tag()) */
	inst->tag = tag != NULL ? g_strdup(tag) : g_strdup_printf("f%" G_GUINT64_FORMAT, id);
	inst->room = g_strdup_printf("dungeon:%d,%d:%s", activity->x, activity->y, inst->tag);
	inst->role = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	inst->display = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	inst->offline = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	key = g_new(guint64, 1);
	*key = id;
	g_hash_table_replace(self->instances, key, inst);
	g_hash_table_replace(self->by_room, inst->room, inst);
	return inst;
}

/* everyone accepted: the group, its instance, its bots */
static void
form(
	LfServerFinder *self,
	Proposal       *proposal
){
	g_autoptr(GPtrArray) humans = NULL;
	g_autoptr(GError) error = NULL;
	GStrvBuilder *builder;
	g_auto(GStrv) members = NULL;
	g_autofree gchar *leader_owned = NULL;
	const gchar *leader;
	Instance *inst;
	Activity *activity;
	guint slots[3];
	guint seats;
	guint64 id;
	guint i;

	/* a random dungeon: the realm picks one of finder-dungeons now */
	activity = proposal->activity;
	if (activity->kind == LF_FINDER_KIND_RANDOM) {
		g_autofree gchar *picked = NULL;
		guint count;
		gint px;
		gint py;

		count = lf_server_config_count_finder_dungeons(config(self));
		if (count > 0 && lf_server_config_get_finder_dungeon(config(self),
		                                                     (guint)g_random_int_range(0, (gint32)count), &px, &py,
		                                                     &picked))
			activity = activity_get(self, LF_FINDER_KIND_DUNGEON, px, py, 0, picked);
	}
	humans = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < proposal->order->len; i++)
		g_ptr_array_add(humans, g_strdup((const gchar *)g_ptr_array_index(proposal->order, i)));

	/* --- the instance first: when none is free, everybody waits in the queue --- */
	seats = slots_of(self, activity->kind, slots);
	builder = g_strv_builder_new();
	for (i = 0; i < humans->len; i++)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(humans, i));
	members = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	id = lrg_mmo_instances_create(self->table, activity->mode, seats,
	                              (const gchar * const *)members, now_us(self), &error);
	if (id == 0) {
		g_autoptr(GHashTable) nobody = NULL;

		g_message("online server: no instance for %s: %s", activity->mode, error->message);
		for (i = 0; i < humans->len; i++)
			refuse(self, (const gchar *)g_ptr_array_index(humans, i),
			       "every instance is in use: you stay in the queue");
		nobody = g_hash_table_new(g_str_hash, g_str_equal);
		proposal_fail(self, proposal, nobody, "busy");
		return;
	}
	/* a delve: its layout and its foes' scaling travel in the tag */
	if (activity->kind == LF_FINDER_KIND_DELVE) {
		g_autofree gchar *tag = NULL;
		guint party;
		guint32 seed;

		party = lf_server_config_get_bots_enabled(config(self)) ? seats : MIN(humans->len, seats);
		seed = (guint32)(g_str_hash(activity->mode) ^ (guint32)(id * 2654435761u));
		tag = lf_finder_delve_tag(id, activity->tier, CLAMP(party, 1u, (guint)LF_FINDER_GROUP_SIZE),
		                          seed, party >= 4 ? 3u : 2u);
		inst = instance_new(self, id, activity, tag);
	} else {
		inst = instance_new(self, id, activity, NULL);
	}
	for (i = 0; i < humans->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(humans, i);
		g_hash_table_replace(inst->role, g_strdup(member), g_hash_table_lookup(proposal->role, member));
		g_hash_table_replace(inst->display, g_strdup(member), g_strdup(display_of(self, member)));
	}

	/* --- the group: a party ticket's leader leads, else the tank, else the first --- */
	leader = NULL;
	for (i = 0; i < proposal->tickets->len && leader == NULL; i++) {
		Ticket *ticket;

		ticket = (Ticket *)g_ptr_array_index(proposal->tickets, i);
		if (ticket->accounts->len > 1)
			leader = (const gchar *)g_ptr_array_index(ticket->accounts, 0);
	}
	for (i = 0; i < humans->len && leader == NULL; i++)
		if (POINTER_TO_ROLE(g_hash_table_lookup(inst->role, g_ptr_array_index(humans, i))) ==
		    LF_BOT_ROLE_TANK)
			leader = (const gchar *)g_ptr_array_index(humans, i);
	if (leader == NULL)
		leader = (const gchar *)g_ptr_array_index(humans, 0);
	leader = leader_owned = g_strdup(leader);
	/* the group's own fill-ins leave: the finder seats its bots */
	for (i = 0; i < humans->len; i++)
		lf_server_bots_dismiss(lf_server_get_bots(self->server), (const gchar *)g_ptr_array_index(humans, i));
	gather_group(self, leader, humans, activity->kind == LF_FINDER_KIND_RAID);

	/* --- the room: run from the dungeon's plan; the quest is a share of its foes --- */
	if (lf_server_open_room(self->server, inst->room, &error) == NULL)
		g_warning("online server: instance %s: %s", inst->room, error->message);
	count_objective(self, inst);

	g_hash_table_remove(self->proposals, GUINT_TO_POINTER(proposal->id));
	self->formed++;
	for (i = 0; i < humans->len; i++)
		send_event(self, (const gchar *)g_ptr_array_index(humans, i), LF_FINDER_EVENT_FORMED,
		           display_of(self, leader), inst->activity, inst->room, inst->objective);
	backfill(self, inst);
	send_instance_state(self, inst);
	mark(self);
	g_message("online server: finder instance %s (%s) for %u players", inst->room, inst->activity->mode,
	          humans->len);
	g_signal_emit(self, signals[SIGNAL_FORMED], 0, inst->id, inst->room);
}

/* ------------------------------------------------------------------ */
/* Instances                                                          */

static void
close_instance(
	LfServerFinder *self,
	Instance       *inst,
	const gchar    *why
){
	g_autoptr(GPtrArray) list = NULL;
	g_autofree gchar *room = NULL;
	guint64 id;
	guint i;

	id = inst->id;
	room = g_strdup(inst->room);
	list = members_of(inst);
	tell_instance(self, inst, LF_FINDER_EVENT_CLOSED, NULL, why, 0);
	/* the table may have closed it already (lrg_mmo_instances_expire()) */
	lrg_mmo_instances_close(self->table, id);
	/* M19 integration: a closed instance leaves no room memory behind */
	lf_server_world_forget_room(lf_server_get_world(self->server), room);
	g_hash_table_remove(self->by_room, room);
	g_hash_table_remove(self->instances, &id);
	/* the instance's bots go with it */
	for (i = 0; i < list->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(list, i);
		if (is_bot(member))
			lf_server_bots_remove(lf_server_get_bots(self->server), member);
		else
			send_state(self, member);
	}
	mark(self);
	g_message("online server: finder instance %s closed (%s)", room, why);
	g_signal_emit(self, signals[SIGNAL_CLOSED], 0, id, room);
}

/* @account gives up its seat (quit, left the group, offline too long) */
static void
depart(
	LfServerFinder *self,
	Instance       *inst,
	const gchar    *account,
	const gchar    *why
){
	g_autofree gchar *who = NULL;
	g_autoptr(GPtrArray) left = NULL;
	gboolean humans;
	guint i;

	who = g_strdup(g_hash_table_lookup(inst->display, account) != NULL
	               ? (const gchar *)g_hash_table_lookup(inst->display, account) : account);
	/* a seat lost while offline: the group's leader lets the member go,
	 * so the seat in the group is free for whoever takes it */
	if (g_strcmp0(why, "offline") == 0) {
		const gchar *leader;

		leader = instance_leader(self, inst);
		if (leader != NULL && g_strcmp0(leader, account) != 0 && is_online(self, leader) &&
		    same_group(self, leader, account))
			group_command(self, leader, LF_PARTY_COMMAND_KICK, account);
	}
	lrg_mmo_instances_remove_member(self->table, account, now_us(self));
	g_hash_table_remove(inst->role, account);
	g_hash_table_remove(inst->offline, account);
	send_event(self, account, LF_FINDER_EVENT_DEPARTED, who, inst->activity, why, 0);
	send_state(self, account);
	tell_instance(self, inst, LF_FINDER_EVENT_DEPARTED, who, why, 0);
	mark(self);

	/* an instance without players closes */
	left = members_of(inst);
	humans = FALSE;
	for (i = 0; i < left->len; i++)
		humans = humans || !is_bot((const gchar *)g_ptr_array_index(left, i));
	if (!humans) {
		close_instance(self, inst, "empty");
		return;
	}
	send_instance_state(self, inst);
}

gboolean
lf_server_finder_quit(
	LfServerFinder *self,
	const gchar    *account
){
	Instance *inst;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	inst = instance_of(self, account);
	if (inst == NULL || is_bot(account))
		return FALSE;
	/* the finder's group goes too */
	if (lf_server_groups_get_leader(groups(self), account) != NULL)
		group_command(self, account, LF_PARTY_COMMAND_LEAVE, NULL);
	depart(self, inst, account, "quit");
	return TRUE;
}

/*
 * personal_pieces:
 * The gaps unit (G4): a finder delve's pieces are personal, as the
 * raids' loot (U19.3): every member gets the tier's pieces of their own,
 * rolled by the realm's session with a seed of the instance and the
 * member, into their own bag; the keeper's body holds none.  NULL for a
 * run that is no delve or a realm without a session.  Returns a
 * floating a(syuay).
 */
static GVariant *
personal_pieces(
	LfServerFinder *self,
	Instance       *inst,
	guint           member
){
	GVariantBuilder items;
	LfDelveTier row;
	guint tier;
	gint i;

	if (self->source == NULL || inst->activity->kind != LF_FINDER_KIND_DELVE)
		return NULL;
	if (!lf_finder_parse_delve_tag(inst->tag, &tier, NULL, NULL, NULL))
		tier = MAX(inst->activity->tier, 1u);
	lf_delve_tier_get((gint)tier, &row);
	if (row.pieces <= 0)
		return NULL;
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	for (i = 0; i < row.pieces; i++) {
		g_autoptr(GVariant) rolled = NULL;
		GVariantIter iter;
		GVariant *one;

		rolled = lf_server_session_source_roll_item(self->source, (gint)row.reward_tier, row.item_level,
		                                            (guint64)inst->id * 131u + (guint64)member * 7919u +
		                                            (guint64)i);
		if (rolled == NULL)
			continue;
		g_variant_ref_sink(rolled);
		g_variant_iter_init(&iter, rolled);
		while ((one = g_variant_iter_next_value(&iter)) != NULL) {
			g_variant_builder_add_value(&items, one);
			g_variant_unref(one);
		}
	}
	return g_variant_builder_end(&items);
}

/* the quest is done: every member online is paid */
static void
complete(
	LfServerFinder *self,
	Instance       *inst
){
	g_autoptr(GPtrArray) list = NULL;
	LfServerWorld *world;
	gdouble factor;
	guint gold;
	guint i;

	inst->completed = TRUE;
	switch (inst->activity->kind) {
	case LF_FINDER_KIND_DELVE:
		/* the delve tier table's gold (M12), below */
		factor = 1.0;
		break;
	case LF_FINDER_KIND_RAID:
		factor = 2.0;
		break;
	case LF_FINDER_KIND_DUNGEON:
	default:
		factor = 1.0;
		break;
	}
	gold = (guint)floor((gdouble)lf_server_config_get_finder_reward_gold(config(self)) * factor);
	if (inst->activity->kind == LF_FINDER_KIND_DELVE) {
		LfDelveTier row;

		lf_delve_tier_get((gint)inst->activity->tier, &row);
		gold = (guint)MAX(row.gold, 0);
	}
	world = lf_server_get_world(self->server);
	list = members_of(inst);
	for (i = 0; i < list->len; i++) {
		const gchar *member;
		g_autofree gchar *reason = NULL;
		g_autoptr(GVariant) pieces = NULL;

		member = (const gchar *)g_ptr_array_index(list, i);
		if (is_bot(member))
			continue;
		g_hash_table_replace(self->completions, g_strdup(member),
		                     GUINT_TO_POINTER(lf_server_finder_get_completions(self, member) + 1));
		reason = g_strdup_printf("the group finder: %s", inst->activity->name);
		/* the gaps unit (G4): the member's own pieces */
		pieces = personal_pieces(self, inst, i);
		if (pieces != NULL)
			g_variant_ref_sink(pieces);
		if (!is_online(self, member) || g_hash_table_contains(inst->offline, member)) {
			g_autoptr(GError) error = NULL;
			g_autofree gchar *text = NULL;

			/* away at the end: the reward waits in the realm's mail (a
			 * guest's is held by the mail for its next log-in, G5's
			 * lf_server_world_hold_guest_award()) */
			text = g_strdup_printf("Your share for %s while you were away.", inst->activity->name);
			if (pieces != NULL) {
				if (!lf_server_world_mail_reward(world, member, "The group finder", inst->activity->name, text,
				                                 gold, pieces, &error))
					g_message("online server: finder reward for %s: %s", member, error->message);
			} else if (gold > 0 &&
			           !lf_server_world_send_realm_mail(world, member, "The group finder", text, gold, &error)) {
				g_message("online server: finder reward for %s: %s", member, error->message);
			}
			continue;
		}
		if (gold > 0)
			lf_server_world_give_gold(world, member, gold, reason);
		if (pieces != NULL)
			lf_server_world_grant_reward(world, member, 0, pieces, reason);
		lf_server_world_add_renown(world, member, COMPLETION_RENOWN, reason);
	}
	tell_instance(self, inst, LF_FINDER_EVENT_COMPLETED, NULL, inst->room, gold);
	send_instance_state(self, inst);
	mark(self);
	g_message("online server: finder instance %s completed", inst->room);
	g_signal_emit(self, signals[SIGNAL_COMPLETED], 0, inst->id, inst->room);
}

/* ------------------------------------------------------------------ */
/* M19 integration: a delve's keeper on the realm                     */

/* the keeper's foe id in its room (above any plan's and raid's ids) */
#define KEEPER_FOE_ID (0x7ffffff0u)

typedef struct {
	gboolean found;
	guint32  id;
	guint    level;
	guint    max_health;
	gdouble  pos[3];
	gchar   *name;
} Strongest;

static void
find_strongest(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	Strongest *s;

	s = (Strongest *)user_data;
	if (foe->id == KEEPER_FOE_ID || (s->found && foe->max_health <= s->max_health))
		return;
	s->found = TRUE;
	s->id = foe->id;
	s->level = foe->level;
	s->max_health = foe->max_health;
	memcpy(s->pos, foe->pos, sizeof(s->pos));
	g_free(s->name);
	s->name = g_strdup(foe->name);
}

/*
 * keeper_reachable:
 * The gaps pass (batch 3): the offline keeper's rule on the realm (the
 * batch 2 integration's keeper_floor() in lf-delves.c).  @pos (where the
 * last foe fell, or the strongest foe stands) is checked against the
 * walk mesh of the room's plan from a member of the instance standing in
 * the room (else the room's spawn): on the floor of the members' region
 * it stays (moved onto the floor beside a wall); off it (a ledge, a pit,
 * a part the members cannot walk to) the keeper comes a few metres from
 * the member towards it, or at the member's feet when that is no floor of
 * theirs either.  A plan without a walk mesh leaves @pos as it is.
 * Returns TRUE when @pos was changed.
 */
static gboolean
keeper_reachable(
	LfServerFinder *self,
	Instance       *inst,
	gdouble        *pos
){
	g_autoptr(GPtrArray) members = NULL;
	LfServerWorld *world;
	gdouble anchor[3];
	gdouble toward[3];
	gdouble dx;
	gdouble dz;
	gdouble length;
	gboolean anchored;
	gint changed;
	guint i;

	world = lf_server_get_world(self->server);
	anchored = FALSE;
	members = members_of(inst);
	for (i = 0; i < members->len && !anchored; i++) {
		const gchar *account;

		account = (const gchar *)g_ptr_array_index(members, i);
		anchored = g_strcmp0(lf_server_get_player_room(self->server, account), inst->room) == 0 &&
		           lf_server_get_player_position(self->server, account, anchor);
	}
	if (!anchored && !lf_server_world_get_spawn(world, inst->room, anchor))
		return FALSE;

	/* --- on the members' floor: kept (or onto the floor beside it) --- */
	{
		gdouble point[3];

		memcpy(point, pos, sizeof(point));
		changed = lf_server_world_check_points(world, inst->room, anchor, point, 1);
		if (changed <= 0)
			return FALSE;
		if (point[0] != anchor[0] || point[1] != anchor[1] || point[2] != anchor[2]) {
			memcpy(pos, point, sizeof(point));
			return TRUE;
		}
	}

	/* --- refused: a few metres from the member, its way --- */
	dx = pos[0] - anchor[0];
	dz = pos[2] - anchor[2];
	length = sqrt(dx * dx + dz * dz);
	toward[0] = anchor[0] + (length > 1e-3 ? dx / length * 3.0 : 0.0);
	toward[1] = anchor[1];
	toward[2] = anchor[2] + (length > 1e-3 ? dz / length * 3.0 : 0.0);
	(void)lf_server_world_check_points(world, inst->room, anchor, toward, 1);
	memcpy(pos, toward, sizeof(toward));
	return TRUE;
}

/*
 * summon_keeper:
 * M12's rule on the realm: once a finder delve's group slew its
 * objective, the delve's keeper comes where the last foe fell: of the
 * room's strongest kind, M12's keeper health (twice a foe's at the tier,
 * the party and the week's affixes) and its damage; its body holds the
 * run's pieces (the tier's reward tier and item level, rolled by the
 * realm's own session when it has one) and the tier's gold.  The keeper
 * is transient: a restart calls it again (check_keeper()).  It stands on
 * floor the group's walk reaches (keeper_reachable()).  FALSE when the
 * room runs no foe to take the kind from.
 */
static gboolean
summon_keeper(
	LfServerFinder *self,
	Instance       *inst,
	guint32         last
){
	g_autoptr(GError) error = NULL;
	GVariantBuilder foes;
	GVariantBuilder items;
	GVariantDict dict;
	LfServerFoeView fell;
	LfServerWorld *world;
	LfDelveTier row;
	Strongest strongest;
	gdouble health_scale;
	guint affixes;
	guint week;
	guint tier;
	guint party;
	guint health;

	world = lf_server_get_world(self->server);
	memset(&strongest, 0, sizeof(strongest));
	if (!lf_server_world_foreach_foe(world, inst->room, find_strongest, &strongest) || !strongest.found) {
		g_free(strongest.name);
		return FALSE;
	}
	if (!lf_finder_parse_delve_tag(inst->tag, &tier, &party, NULL, NULL)) {
		tier = MAX(inst->activity->tier, 1u);
		party = 1;
	}
	week = lf_delve_week_of_seconds(lf_server_world_get_world_seconds(world));
	affixes = lf_delve_affixes_for_tier(lf_delve_week_affixes(week), week, (gint)tier);
	/* the room's foes are scaled already (delve_scaled_plan()): the keeper
	 * takes the keeper's share of M12's scale on top */
	health_scale = lf_delve_foe_health_scale((gint)tier, party, affixes, TRUE) /
	               MAX(lf_delve_foe_health_scale((gint)tier, party, affixes, FALSE), 0.01);
	health = (guint)CLAMP((gdouble)strongest.max_health * health_scale, 1.0, 100000.0);
	if (last != 0 && lf_server_world_find_foe(world, inst->room, last, &fell))
		memcpy(strongest.pos, fell.pos, sizeof(strongest.pos));
	/* the gaps pass (batch 3): on floor the group's walk reaches */
	if (keeper_reachable(self, inst, strongest.pos))
		g_debug("online server: the keeper of %s placed where the group reaches (%.1f %.1f %.1f)",
		        inst->room, strongest.pos[0], strongest.pos[1], strongest.pos[2]);
	lf_delve_tier_get((gint)tier, &row);

	/* the gaps unit (G4): the run's pieces are personal (personal_pieces(),
	 * paid at completion into each member's bag); the body holds none */
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "u", KEEPER_FOE_ID);
	g_variant_dict_insert(&dict, "name", "s", strongest.name != NULL ? strongest.name : "Keeper");
	g_variant_dict_insert(&dict, "mobile", "i",
	                      (gint32)lf_server_world_get_foe_mobile(world, inst->room, strongest.id));
	g_variant_dict_insert(&dict, "level", "u", MAX(strongest.level, 1u));
	g_variant_dict_insert(&dict, "health", "u", health);
	g_variant_dict_insert(&dict, "damage-min", "u",
	                      (guint)CLAMP((1.0 + strongest.level / 2.0) * lf_delve_foe_damage_scale((gint)tier, affixes),
	                                   1.0, 100000.0));
	g_variant_dict_insert(&dict, "damage-max", "u",
	                      (guint)CLAMP((2.0 + strongest.level) * 2.0 * lf_delve_foe_damage_scale((gint)tier, affixes),
	                                   2.0, 100000.0));
	g_variant_dict_insert(&dict, "armor", "u", 10u);
	g_variant_dict_insert(&dict, "x", "d", strongest.pos[0]);
	g_variant_dict_insert(&dict, "y", "d", strongest.pos[1]);
	g_variant_dict_insert(&dict, "z", "d", strongest.pos[2]);
	g_variant_dict_insert(&dict, "gold", "u", (guint32)MAX(row.gold, 0));
	g_variant_dict_insert_value(&dict, "items", g_variant_builder_end(&items));
	g_variant_dict_insert(&dict, "transient", "b", TRUE);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&foes, g_variant_dict_end(&dict));
	g_free(strongest.name);
	if (!lf_server_world_add_foes(world, inst->room, g_variant_builder_end(&foes), &error)) {
		g_message("online server: the keeper of %s: %s", inst->room, error->message);
		return FALSE;
	}
	inst->keeper = KEEPER_FOE_ID;
	tell_instance(self, inst, LF_FINDER_EVENT_PROGRESS, NULL, "keeper", inst->progress);
	return TRUE;
}

/*
 * check_keeper:
 * A delve whose objective was met has its keeper standing while its room
 * runs: the keeper is transient (never in the room's memory), so a room
 * that slept, or a restarted realm (the keeper is not in the finder's
 * record), calls it again.
 */
static void
check_keeper(
	LfServerFinder *self,
	Instance       *inst
){
	LfServerFoeView view;
	LfServerWorld *world;

	if (inst->completed || inst->activity->kind != LF_FINDER_KIND_DELVE || inst->objective == 0 ||
	    inst->progress < inst->objective)
		return;
	world = lf_server_get_world(self->server);
	if (!lf_server_world_is_room_run(world, inst->room))
		return;
	if (inst->keeper != 0 && lf_server_world_find_foe(world, inst->room, inst->keeper, &view))
		return;
	inst->keeper = 0;
	if (summon_keeper(self, inst, 0))
		send_instance_state(self, inst);
}

static void
on_foe_died(
	LfServerWorld *world,
	const gchar   *room,
	guint          object_id,
	const gchar   *killer,
	gpointer       user_data
){
	LfServerFinder *self;
	Instance *inst;

	(void)world;
	(void)object_id;
	self = LF_SERVER_FINDER(user_data);
	inst = (Instance *)g_hash_table_lookup(self->by_room, room);
	if (inst == NULL || inst->completed)
		return;
	/* M19 integration: a delve is done when its keeper falls */
	if (inst->keeper != 0 && object_id == inst->keeper) {
		complete(self, inst);
		return;
	}
	count_objective(self, inst);
	inst->progress++;
	tell_instance(self, inst, LF_FINDER_EVENT_PROGRESS, killer != NULL ? display_of(self, killer) : NULL,
	              NULL, inst->progress);
	mark(self);
	if (inst->objective > 0 && inst->progress >= inst->objective) {
		/* M12 on the realm: the objective draws out a delve's keeper */
		if (inst->activity->kind == LF_FINDER_KIND_DELVE && inst->keeper == 0 &&
		    summon_keeper(self, inst, object_id))
			send_instance_state(self, inst);
		else if (inst->keeper == 0)
			complete(self, inst);
	} else {
		send_instance_state(self, inst);
	}
}

gboolean
lf_server_finder_admit(
	LfServerFinder  *self,
	const gchar     *account,
	const gchar     *key,
	GError         **error
){
	g_autoptr(GPtrArray) inside = NULL;
	g_autoptr(GPtrArray) list = NULL;
	const gchar *tag;
	Instance *inst;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	tag = lf_online_room_key_get_instance(key);
	if (tag == NULL)
		return TRUE;
	inst = (Instance *)g_hash_table_lookup(self->by_room, key);
	if (inst == NULL) {
		/* a finder tag is "f" and digits: such an instance has closed */
		if (lf_finder_tag_is_finder(tag)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "that instance has closed");
			return FALSE;
		}
		/* another instance (a delve) belongs to the first group inside */
		inside = lf_server_list_room_players(self->server, key);
		for (i = 0; i < inside->len; i++) {
			const gchar *there;

			there = (const gchar *)g_ptr_array_index(inside, i);
			if (g_strcmp0(there, account) == 0 || same_group(self, there, account))
				return TRUE;
		}
		if (inside->len == 0)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "that instance belongs to another group");
		return FALSE;
	}
	if (lrg_mmo_instances_find(self->table, account) == inst->id)
		return TRUE;

	/* a newcomer of the group takes a free seat, or a bot's */
	list = members_of(inst);
	for (i = 0; i < list->len; i++)
		if (!is_bot((const gchar *)g_ptr_array_index(list, i)) &&
		    same_group(self, (const gchar *)g_ptr_array_index(list, i), account))
			break;
	if (i == list->len || is_bot(account) || instance_of(self, account) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "that instance belongs to another group");
		return FALSE;
	}
	if (list->len >= lrg_mmo_instances_get_capacity(self->table, inst->id)) {
		const gchar *bot;
		LfBotRole wanted;

		/* a bot of a role the newcomer offers gives its seat up first */
		bot = NULL;
		for (i = 0; i < list->len; i++) {
			const gchar *member;

			member = (const gchar *)g_ptr_array_index(list, i);
			if (!is_bot(member))
				continue;
			wanted = POINTER_TO_ROLE(g_hash_table_lookup(inst->role, member));
			if (bot == NULL || (pref_of(self, account) & (1u << wanted)) != 0)
				bot = member;
		}
		if (bot == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the instance is full");
			return FALSE;
		}
		wanted = POINTER_TO_ROLE(g_hash_table_lookup(inst->role, bot));
		lrg_mmo_instances_remove_member(self->table, bot, now_us(self));
		g_hash_table_remove(inst->role, bot);
		lf_server_bots_remove(lf_server_get_bots(self->server), bot);
		g_hash_table_replace(inst->role, g_strdup(account), ROLE_TO_POINTER(wanted));
	} else {
		g_hash_table_replace(inst->role, g_strdup(account),
		                     ROLE_TO_POINTER(first_role(pref_of(self, account), LF_BOT_ROLE_DAMAGE)));
	}
	if (!lrg_mmo_instances_add_member(self->table, inst->id, account, NULL)) {
		g_hash_table_remove(inst->role, account);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the instance is full");
		return FALSE;
	}
	g_hash_table_replace(inst->display, g_strdup(account), g_strdup(display_of(self, account)));
	tell_instance(self, inst, LF_FINDER_EVENT_JOINED, display_of(self, account), NULL,
	              (guint)POINTER_TO_ROLE(g_hash_table_lookup(inst->role, account)));
	mark(self);
	return TRUE;
}

void
lf_server_finder_entered(
	LfServerFinder *self,
	const gchar    *account,
	const gchar    *key
){
	Instance *inst;

	g_return_if_fail(LF_IS_SERVER_FINDER(self));

	inst = (Instance *)g_hash_table_lookup(self->by_room, key);
	if (inst == NULL || !lrg_mmo_instances_enter(self->table, inst->id, account, NULL))
		return;
	count_objective(self, inst);
	if (!is_bot(account)) {
		/* a group back after a restart gets its bots again */
		backfill(self, inst);
		send_instance_state(self, inst);
	}
}

void
lf_server_finder_left_room(
	LfServerFinder *self,
	const gchar    *account,
	const gchar    *key
){
	Instance *inst;

	g_return_if_fail(LF_IS_SERVER_FINDER(self));

	inst = (Instance *)g_hash_table_lookup(self->by_room, key != NULL ? key : "");
	if (inst == NULL || !lrg_mmo_instances_is_inside(self->table, account))
		return;
	lrg_mmo_instances_leave(self->table, account, now_us(self));
	if (!self->stopping && !is_bot(account))
		send_instance_state(self, inst);
}

/* ------------------------------------------------------------------ */
/* Roles and quests                                                   */

gboolean
lf_server_finder_set_roles(
	LfServerFinder  *self,
	const gchar     *account,
	guint            roles,
	GError         **error
){
	Ticket *ticket;
	Instance *inst;
	guint index;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	if (roles == 0 || roles > LF_FINDER_ROLES_ALL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "offer at least one role");
		return FALSE;
	}
	if (proposal_of(self, account) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "answer the group found for you first");
		return FALSE;
	}
	ticket = queued_ticket(self, account, self->tickets);
	if (ticket != NULL) {
		g_autoptr(GArray) masks = NULL;
		guint slots[3];

		/* the party must still fit, or the swap is refused */
		masks = g_array_copy(ticket->roles);
		g_ptr_array_find_with_equal_func(ticket->accounts, account, g_str_equal, &index);
		g_array_index(masks, guint, index) = roles;
		slots_of(self, ticket->activity->kind, slots);
		if (!lrg_mmo_matchmaker_roles_fit((const guint *)(gpointer)masks->data, masks->len, slots, 3)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "your group would no longer fit the seats with these roles");
			return FALSE;
		}
		if (!lrg_mmo_matchmaker_set_roles(self->queue, account, roles, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the queue lost your ticket");
			return FALSE;
		}
		g_array_index(ticket->roles, guint, index) = roles;
	}
	g_hash_table_replace(self->prefs, g_strdup(account), GUINT_TO_POINTER(roles));
	inst = instance_of(self, account);
	if (inst != NULL) {
		LfBotRole role;

		role = first_role(roles, POINTER_TO_ROLE(g_hash_table_lookup(inst->role, account)));
		g_hash_table_replace(inst->role, g_strdup(account), ROLE_TO_POINTER(role));
		tell_instance(self, inst, LF_FINDER_EVENT_ROLES, display_of(self, account), NULL, roles);
		send_instance_state(self, inst);
	} else if (ticket != NULL) {
		guint i;

		for (i = 0; i < ticket->accounts->len; i++)
			send_event(self, (const gchar *)g_ptr_array_index(ticket->accounts, i), LF_FINDER_EVENT_ROLES,
			           display_of(self, account), ticket->activity, NULL, roles);
		send_ticket_state(self, ticket);
	} else {
		send_state(self, account);
	}
	mark(self);
	return TRUE;
}

/* a quest offered to the group (or taken from a member's offer) */
static void
share_quest(
	LfServerFinder    *self,
	const gchar       *account,
	const gchar       *quest,
	LfFinderEventKind  kind
){
	g_auto(GStrv) members = NULL;
	guint sent;
	guint i;

	members = lf_server_groups_list_members(groups(self), account);
	if (members == NULL) {
		refuse(self, account, "share quests with a group");
		return;
	}
	sent = 0;
	for (i = 0; members[i] != NULL; i++) {
		if (g_strcmp0(members[i], account) == 0 || is_bot(members[i]) || !is_online(self, members[i]))
			continue;
		send_event(self, members[i], kind, display_of(self, account), NULL, quest, 0);
		sent++;
	}
	if (sent == 0 && kind == LF_FINDER_EVENT_QUEST_OFFER)
		refuse(self, account, "nobody of your group is online to share with");
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

gboolean
lf_server_finder_handle(
	LfServerFinder *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
){
	g_autoptr(GError) error = NULL;
	guint8 command;
	guint8 kind;
	gint32 x;
	gint32 y;
	guint32 tier;
	guint32 roles;
	const gchar *text;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	if (opcode != LF_ONLINE_OPCODE_FINDER)
		return FALSE;
	g_variant_get(payload, "(yyiiuu&s)", &command, &kind, &x, &y, &tier, &roles, &text);
	switch ((LfFinderCommand)command) {
	case LF_FINDER_COMMAND_QUEUE:
		if (!lf_server_finder_queue(self, account, (LfFinderKind)kind, x, y, tier, roles, text, &error))
			refuse(self, account, error->message);
		break;
	case LF_FINDER_COMMAND_LEAVE:
		if (!lf_server_finder_leave(self, account))
			refuse(self, account, "you are not queued");
		break;
	case LF_FINDER_COMMAND_ACCEPT:
	case LF_FINDER_COMMAND_DECLINE:
		if (!lf_server_finder_answer(self, account, command == LF_FINDER_COMMAND_ACCEPT))
			refuse(self, account, "no group was found for you");
		break;
	case LF_FINDER_COMMAND_ROLES:
		if (!lf_server_finder_set_roles(self, account, roles, &error))
			refuse(self, account, error->message);
		break;
	case LF_FINDER_COMMAND_QUIT:
		if (!lf_server_finder_quit(self, account))
			refuse(self, account, "you are in no instance");
		break;
	case LF_FINDER_COMMAND_SHARE:
		share_quest(self, account, text, LF_FINDER_EVENT_QUEST_OFFER);
		break;
	case LF_FINDER_COMMAND_TAKE:
		share_quest(self, account, text, LF_FINDER_EVENT_QUEST_TAKEN);
		break;
	case LF_FINDER_COMMAND_STATUS:
	default:
		send_state(self, account);
		break;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Players come and go                                                */

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display,
	gpointer     user_data
){
	LfServerFinder *self;
	Instance *inst;
	guint i;

	(void)server;
	(void)display;
	self = LF_SERVER_FINDER(user_data);
	if (is_bot(account))
		return;
	/* back in time: the seat is the member's again */
	inst = instance_of(self, account);
	if (inst != NULL && g_hash_table_remove(inst->offline, account)) {
		g_hash_table_replace(inst->display, g_strdup(account), g_strdup(display_of(self, account)));
		tell_instance(self, inst, LF_FINDER_EVENT_JOINED, display_of(self, account), "back",
		              (guint)POINTER_TO_ROLE(g_hash_table_lookup(inst->role, account)));
		send_instance_state(self, inst);
		mark(self);
	}
	/* a ticket kept over a restart goes back in when all its players are here */
	for (i = 0; i < self->parked->len; i++) {
		Ticket *ticket;
		gboolean all;
		guint j;

		ticket = (Ticket *)g_ptr_array_index(self->parked, i);
		if (!ticket_has(ticket, account))
			continue;
		all = TRUE;
		for (j = 0; j < ticket->accounts->len; j++)
			all = all && is_online(self, (const gchar *)g_ptr_array_index(ticket->accounts, j));
		if (!all)
			break;
		g_ptr_array_steal_index(self->parked, i);
		if (!enqueue(self, ticket, NULL)) {
			for (j = 0; j < ticket->accounts->len; j++)
				send_event(self, (const gchar *)g_ptr_array_index(ticket->accounts, j),
				           LF_FINDER_EVENT_EXPIRED, NULL, ticket->activity, "the queue time ran out", 0);
			ticket_free(ticket);
			break;
		}
		g_ptr_array_add(self->tickets, ticket);
		for (j = 0; j < ticket->accounts->len; j++)
			send_event(self, (const gchar *)g_ptr_array_index(ticket->accounts, j), LF_FINDER_EVENT_QUEUED,
			           NULL, ticket->activity, "restored",
			           lrg_mmo_matchmaker_get_queued(self->queue, ticket->activity->mode));
		send_ticket_state(self, ticket);
		mark(self);
		break;
	}
	send_state(self, account);
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerFinder *self;
	Instance *inst;
	Proposal *proposal;
	Ticket *ticket;

	(void)server;
	self = LF_SERVER_FINDER(user_data);
	if (self->stopping)
		return;
	inst = instance_of(self, account);

	/* --- a bot gone (dismissed, yielded a seat): its seat is free --- */
	if (is_bot(account)) {
		if (inst != NULL) {
			lrg_mmo_instances_remove_member(self->table, account, now_us(self));
			g_hash_table_remove(inst->role, account);
			send_instance_state(self, inst);
			mark(self);
		}
		return;
	}

	/* --- queued: the whole ticket leaves, the others are told --- */
	ticket = queued_ticket(self, account, self->tickets);
	if (ticket != NULL) {
		Activity *activity;
		g_autoptr(GPtrArray) rest = NULL;
		gint64 since;
		guint i;

		activity = ticket->activity;
		since = ticket->since;
		rest = g_ptr_array_new_with_free_func(g_free);
		for (i = 0; i < ticket->accounts->len; i++)
			if (g_strcmp0((const gchar *)g_ptr_array_index(ticket->accounts, i), account) != 0)
				g_ptr_array_add(rest, g_strdup((const gchar *)g_ptr_array_index(ticket->accounts, i)));
		drop_ticket(self, ticket, self->tickets, LF_FINDER_EVENT_LEFT, account, "offline");
		/* a party's members still here wait on at their place without the one gone */
		if (rest->len > 0) {
			Ticket *again;

			again = ticket_new(activity);
			again->since = since;
			for (i = 0; i < rest->len; i++)
				ticket_add(again, (const gchar *)g_ptr_array_index(rest, i),
				           pref_of(self, (const gchar *)g_ptr_array_index(rest, i)),
				           level_of(self, (const gchar *)g_ptr_array_index(rest, i)));
			if (enqueue(self, again, NULL)) {
				g_ptr_array_add(self->tickets, again);
				for (i = 0; i < rest->len; i++)
					send_event(self, (const gchar *)g_ptr_array_index(rest, i), LF_FINDER_EVENT_QUEUED,
					           NULL, activity, "requeued", lrg_mmo_matchmaker_get_queued(self->queue,
					                                                                   activity->mode));
				send_ticket_state(self, again);
			} else {
				ticket_free(again);
			}
		}
	}

	/* --- proposed: going offline is a decline --- */
	proposal = proposal_of(self, account);
	if (proposal != NULL) {
		g_autoptr(GHashTable) decliners = NULL;

		decliners = g_hash_table_new(g_str_hash, g_str_equal);
		g_hash_table_add(decliners, (gpointer)account);
		proposal_fail(self, proposal, decliners, "offline");
	}

	/* --- an instance member keeps the seat for a while --- */
	if (inst != NULL) {
		gint64 *since;

		since = g_new(gint64, 1);
		*since = now_us(self);
		g_hash_table_replace(inst->offline, g_strdup(account), since);
		lrg_mmo_instances_leave(self->table, account, now_us(self));
		send_instance_state(self, inst);
		mark(self);
	}
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

static void
expire_queue(LfServerFinder *self)
{
	g_autoptr(GPtrArray) expired = NULL;
	guint i;

	expired = lrg_mmo_matchmaker_expire(self->queue, now_us(self));
	for (i = 0; i < expired->len; i++) {
		Ticket *ticket;

		ticket = queued_ticket(self, (const gchar *)g_ptr_array_index(expired, i), self->tickets);
		if (ticket == NULL)
			continue;
		/* already out of the libregnum queue: only the mirror goes */
		{
			g_autoptr(GPtrArray) told = NULL;
			Activity *activity;
			guint j;

			activity = ticket->activity;
			told = g_ptr_array_new_with_free_func(g_free);
			for (j = 0; j < ticket->accounts->len; j++)
				g_ptr_array_add(told, g_strdup((const gchar *)g_ptr_array_index(ticket->accounts, j)));
			g_ptr_array_remove(self->tickets, ticket);
			for (j = 0; j < told->len; j++) {
				send_event(self, (const gchar *)g_ptr_array_index(told, j), LF_FINDER_EVENT_EXPIRED, NULL,
				           activity, "the queue time ran out", 0);
				send_state(self, (const gchar *)g_ptr_array_index(told, j));
			}
		}
		mark(self);
	}

	/* a ticket the queue dropped on its own (expired inside another call) */
	for (i = self->tickets->len; i > 0; i--) {
		Ticket *ticket;
		g_autoptr(GPtrArray) told = NULL;
		Activity *activity;
		guint j;

		ticket = (Ticket *)g_ptr_array_index(self->tickets, i - 1);
		if (lrg_mmo_matchmaker_is_queued(self->queue, (const gchar *)g_ptr_array_index(ticket->accounts, 0)))
			continue;
		activity = ticket->activity;
		told = g_ptr_array_new_with_free_func(g_free);
		for (j = 0; j < ticket->accounts->len; j++)
			g_ptr_array_add(told, g_strdup((const gchar *)g_ptr_array_index(ticket->accounts, j)));
		g_ptr_array_remove_index(self->tickets, i - 1);
		for (j = 0; j < told->len; j++) {
			send_event(self, (const gchar *)g_ptr_array_index(told, j), LF_FINDER_EVENT_EXPIRED, NULL,
			           activity, "the queue time ran out", 0);
			send_state(self, (const gchar *)g_ptr_array_index(told, j));
		}
		mark(self);
	}

	/* tickets kept over a restart whose players did not come back */
	for (i = self->parked->len; i > 0; i--) {
		Ticket *ticket;

		ticket = (Ticket *)g_ptr_array_index(self->parked, i - 1);
		if (now_us(self) < ticket->park_until)
			continue;
		g_ptr_array_remove_index(self->parked, i - 1);
		mark(self);
	}
}

static void
expire_proposals(LfServerFinder *self)
{
	g_autoptr(GList) list = NULL;
	GList *item;

	list = g_hash_table_get_values(self->proposals);
	for (item = list; item != NULL; item = item->next) {
		Proposal *proposal;
		g_autoptr(GHashTable) silent = NULL;
		guint i;

		proposal = (Proposal *)item->data;
		if (now_us(self) < proposal->deadline)
			continue;
		silent = g_hash_table_new(g_str_hash, g_str_equal);
		for (i = 0; i < proposal->order->len; i++)
			if (!g_hash_table_contains(proposal->accepted, g_ptr_array_index(proposal->order, i)))
				g_hash_table_add(silent, g_ptr_array_index(proposal->order, i));
		proposal_fail(self, proposal, silent, "no answer");
	}
}

static void
match(LfServerFinder *self)
{
	g_autoptr(GPtrArray) modes = NULL;
	gint64 fill_after;
	guint min_size;
	guint i;

	modes = lrg_mmo_matchmaker_list_modes(self->queue);
	fill_after = (gint64)lf_server_config_get_finder_fill_after(config(self)) * G_USEC_PER_SEC;
	for (i = 0; i < modes->len; i++) {
		g_autoptr(GVariant) group = NULL;
		g_autoptr(GError) error = NULL;
		Activity *activity;
		guint slots[3];
		guint seats;

		activity = (Activity *)g_hash_table_lookup(self->activities, g_ptr_array_index(modes, i));
		if (activity == NULL)
			continue;
		seats = slots_of(self, activity->kind, slots);
		/* with bots a group may start with one player; without, a group is two or more
		 * (a raid at least half its seats) */
		min_size = lf_server_config_get_bots_enabled(config(self)) ? 1u
		           : activity->kind == LF_FINDER_KIND_RAID ? MAX(seats / 2u, 2u) : 2u;
		group = lrg_mmo_matchmaker_take_roles(self->queue, activity->mode, slots, 3,
		                                      lf_server_config_get_finder_level_spread(config(self)),
		                                      min_size, fill_after, now_us(self), &error);
		if (group == NULL) {
			g_warning("online server: finder %s: %s", activity->mode, error->message);
			continue;
		}
		if (g_variant_n_children(group) > 0)
			propose(self, activity, group);
	}
}

static void
check_instances(LfServerFinder *self)
{
	g_autoptr(GArray) closed = NULL;
	g_autoptr(GList) list = NULL;
	GList *item;
	gint64 offline_us;
	guint i;

	offline_us = (gint64)lf_server_config_get_finder_offline_seconds(config(self)) * G_USEC_PER_SEC;
	list = g_hash_table_get_values(self->instances);
	for (item = list; item != NULL; item = item->next) {
		Instance *inst;
		g_autoptr(GPtrArray) members = NULL;
		guint64 id;

		inst = (Instance *)item->data;
		id = inst->id;
		members = members_of(inst);
		for (i = 0; i < members->len; i++) {
			const gchar *member;
			gint64 *since;

			member = (const gchar *)g_ptr_array_index(members, i);
			if (is_bot(member))
				continue;
			since = (gint64 *)g_hash_table_lookup(inst->offline, member);
			if (since != NULL) {
				/* offline too long: the seat goes */
				if (now_us(self) - *since >= offline_us)
					depart(self, inst, member, "offline");
			} else if (is_online(self, member) &&
			           lf_server_groups_get_leader(groups(self), member) == NULL &&
			           instance_leader(self, inst) != NULL) {
				/* out of the group the others are in: out of its instance */
				depart(self, inst, member, "left-group");
			}
			if (g_hash_table_lookup(self->instances, &id) == NULL)
				break;
		}
		if (g_hash_table_lookup(self->instances, &id) != NULL) {
			const gchar *dead;

			backfill(self, inst);
			check_keeper(self, inst);
			/* the gaps unit G5: a member's corpse lies inside: the
			 * instance stays open for the ghost's run back (its empty
			 * time starts again; its lifetime still ends it) */
			if (lf_server_world_holds_corpse(lf_server_get_world(self->server), inst->room, &dead) &&
			    g_hash_table_contains(inst->role, dead) &&
			    !lrg_mmo_instances_is_inside(self->table, dead) &&
			    lrg_mmo_instances_enter(self->table, inst->id, dead, NULL))
				lrg_mmo_instances_leave(self->table, dead, now_us(self));
		}
	}

	/* empty or too old: the table closes them, the rest follows here */
	closed = lrg_mmo_instances_expire(self->table,
	                                  (gint64)lf_server_config_get_finder_instance_empty_seconds(config(self)) *
	                                  G_USEC_PER_SEC,
	                                  (gint64)lf_server_config_get_finder_instance_lifetime(config(self)) *
	                                  G_USEC_PER_SEC, now_us(self));
	for (i = 0; i < closed->len; i++) {
		guint64 id;
		Instance *inst;

		id = g_array_index(closed, guint64, i);
		inst = (Instance *)g_hash_table_lookup(self->instances, &id);
		if (inst != NULL)
			close_instance(self, inst, "expired");
	}
}

GVariant *
lf_server_finder_get_personal_pieces(
	LfServerFinder *self,
	const gchar    *account
){
	g_autoptr(GPtrArray) list = NULL;
	Instance *inst;
	guint index;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), NULL);

	inst = account != NULL ? instance_of(self, account) : NULL;
	if (inst == NULL)
		return NULL;
	list = members_of(inst);
	if (!g_ptr_array_find_with_equal_func(list, account, g_str_equal, &index))
		return NULL;
	return personal_pieces(self, inst, index);
}

void
lf_server_finder_set_session_source(
	LfServerFinder        *self,
	LfServerSessionSource *source
){
	g_return_if_fail(LF_IS_SERVER_FINDER(self));
	g_return_if_fail(source == NULL || LF_IS_SERVER_SESSION_SOURCE(source));

	g_set_object(&self->source, source);
}

void
lf_server_finder_tick(LfServerFinder *self)
{
	g_autoptr(GError) error = NULL;
	gint64 now;

	g_return_if_fail(LF_IS_SERVER_FINDER(self));

	if (self->stopping)
		return;
	now = now_us(self);
	if (now - self->last_work >= WORK_EVERY_US) {
		self->last_work = now;
		expire_queue(self);
		expire_proposals(self);
		if (lf_server_config_get_finder_enabled(config(self)))
			match(self);
		check_instances(self);
	}
	if (self->dirty && now - self->last_save >= SAVE_EVERY_US) {
		if (!lf_server_finder_save(self, &error))
			g_warning("online server: %s", error->message);
	}
}

void
lf_server_finder_advance(
	LfServerFinder *self,
	gdouble         seconds
){
	g_return_if_fail(LF_IS_SERVER_FINDER(self));
	g_return_if_fail(seconds >= 0.0);

	self->offset += (gint64)(seconds * (gdouble)G_USEC_PER_SEC);
}

/* ------------------------------------------------------------------ */
/* The record                                                         */

static void
add_ticket_value(
	GVariantBuilder *builder,
	Ticket          *ticket,
	gint64           now
){
	GVariantBuilder members;
	guint i;

	g_variant_builder_init(&members, G_VARIANT_TYPE("a(suu)"));
	for (i = 0; i < ticket->accounts->len; i++)
		g_variant_builder_add(&members, "(suu)", (const gchar *)g_ptr_array_index(ticket->accounts, i),
		                      g_array_index(ticket->ratings, guint, i), g_array_index(ticket->roles, guint, i));
	g_variant_builder_add(builder, "(sxa(suu))", ticket->activity->mode, MAX(now - ticket->since, (gint64)0),
	                      &members);
}

gboolean
lf_server_finder_save(
	LfServerFinder  *self,
	GError         **error
){
	GVariantBuilder tickets;
	GVariantBuilder activities;
	GVariantBuilder table;
	GVariantBuilder extra;
	GVariantBuilder accounts;
	GVariantDict queue;
	GVariantDict instances;
	GVariantDict completions;
	GVariantDict sections;
	g_autoptr(GHashTable) used = NULL;
	g_autoptr(GVariant) saved_table = NULL;
	g_autoptr(GVariant) entries = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GVariantIter entry_iter;
	guint64 next_id;
	gint64 now;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), FALSE);

	now = now_us(self);
	used = g_hash_table_new(g_str_hash, g_str_equal);

	/* --- the queue: queued, proposed and parked tickets with their ages --- */
	g_variant_builder_init(&tickets, G_VARIANT_TYPE("a(sxa(suu))"));
	for (i = 0; i < self->tickets->len; i++) {
		add_ticket_value(&tickets, (Ticket *)g_ptr_array_index(self->tickets, i), now);
		g_hash_table_add(used, ((Ticket *)g_ptr_array_index(self->tickets, i))->activity->mode);
	}
	for (i = 0; i < self->parked->len; i++) {
		add_ticket_value(&tickets, (Ticket *)g_ptr_array_index(self->parked, i), now);
		g_hash_table_add(used, ((Ticket *)g_ptr_array_index(self->parked, i))->activity->mode);
	}
	g_hash_table_iter_init(&iter, self->proposals);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Proposal *proposal;

		proposal = (Proposal *)value;
		for (i = 0; i < proposal->tickets->len; i++)
			add_ticket_value(&tickets, (Ticket *)g_ptr_array_index(proposal->tickets, i), now);
		g_hash_table_add(used, proposal->activity->mode);
	}

	/* --- the instances, without their bots --- */
	saved_table = lrg_mmo_instances_save(self->table, now);
	g_variant_get(saved_table, "(t@a(tsuxas))", &next_id, &entries);
	g_variant_builder_init(&table, G_VARIANT_TYPE("a(tsuxas)"));
	g_variant_builder_init(&extra, G_VARIANT_TYPE("a(tsuubba{su}a{ss})"));
	g_variant_iter_init(&entry_iter, entries);
	{
		guint64 id;
		const gchar *content;
		guint32 capacity;
		gint64 age;
		GVariant *members;

		while (g_variant_iter_next(&entry_iter, "(t&sux@as)", &id, &content, &capacity, &age, &members)) {
			GVariantBuilder people;
			GVariantBuilder roles;
			GVariantBuilder names;
			GVariantIter member_iter;
			const gchar *member;
			Instance *inst;

			inst = (Instance *)g_hash_table_lookup(self->instances, &id);
			g_variant_builder_init(&people, G_VARIANT_TYPE("as"));
			g_variant_builder_init(&roles, G_VARIANT_TYPE("a{su}"));
			g_variant_builder_init(&names, G_VARIANT_TYPE("a{ss}"));
			g_variant_iter_init(&member_iter, members);
			while (g_variant_iter_next(&member_iter, "&s", &member)) {
				if (is_bot(member))
					continue;
				g_variant_builder_add(&people, "s", member);
				if (inst != NULL) {
					const gchar *display;

					g_variant_builder_add(&roles, "{su}", member,
					                      (guint32)POINTER_TO_ROLE(g_hash_table_lookup(inst->role, member)));
					display = (const gchar *)g_hash_table_lookup(inst->display, member);
					g_variant_builder_add(&names, "{ss}", member, display != NULL ? display : member);
				}
			}
			g_variant_unref(members);
			g_variant_builder_add(&table, "(tsuxas)", id, content, capacity, age, &people);
			g_variant_builder_add(&extra, "(tsuubba{su}a{ss})", id, inst != NULL ? inst->tag : "",
			                      (guint32)(inst != NULL ? inst->objective : 0),
			                      (guint32)(inst != NULL ? inst->progress : 0),
			                      inst != NULL && inst->counted, inst != NULL && inst->completed, &roles,
			                      &names);
			if (inst != NULL)
				g_hash_table_add(used, inst->activity->mode);
		}
	}

	g_variant_builder_init(&activities, G_VARIANT_TYPE("a(syiius)"));
	g_hash_table_iter_init(&iter, used);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		Activity *activity;

		activity = (Activity *)g_hash_table_lookup(self->activities, key);
		g_variant_builder_add(&activities, "(syiius)", activity->mode, (guint8)activity->kind,
		                      (gint32)activity->x, (gint32)activity->y, (guint32)activity->tier,
		                      activity->name);
	}

	g_variant_builder_init(&accounts, G_VARIANT_TYPE("a{su}"));
	g_hash_table_iter_init(&iter, self->completions);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&accounts, "{su}", (const gchar *)key, (guint32)GPOINTER_TO_UINT(value));

	g_variant_dict_init(&queue, NULL);
	g_variant_dict_insert_value(&queue, "tickets", g_variant_builder_end(&tickets));
	g_variant_dict_insert_value(&queue, "activities", g_variant_builder_end(&activities));
	g_variant_dict_init(&instances, NULL);
	g_variant_dict_insert_value(&instances, "table",
	                            g_variant_new("(t@a(tsuxas))", next_id, g_variant_builder_end(&table)));
	g_variant_dict_insert_value(&instances, "extra", g_variant_builder_end(&extra));
	g_variant_dict_init(&completions, NULL);
	g_variant_dict_insert_value(&completions, "accounts", g_variant_builder_end(&accounts));
	g_variant_dict_insert(&completions, "formed", "t", self->formed);
	g_variant_dict_insert(&completions, "next-proposal", "u", (guint32)self->next_proposal);

	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "queue", g_variant_dict_end(&queue));
	g_variant_dict_insert_value(&sections, "instances", g_variant_dict_end(&instances));
	g_variant_dict_insert_value(&sections, "completions", g_variant_dict_end(&completions));
	self->last_save = now;
	self->dirty = FALSE;
	return lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_FINDER, NULL,
	                                   g_variant_dict_end(&sections), error);
}

/*
 * Reads the finder record: activities first, then the instances (the
 * table checks itself; its members are offline until they come back),
 * then the tickets, parked until their players are back.  A damaged
 * record is refused as a whole (lf_server_new() fails, nothing is
 * overwritten); a missing one is a new realm.
 */
static gboolean
load(
	LfServerFinder  *self,
	GError         **error
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) queue = NULL;
	g_autoptr(GVariant) instances = NULL;
	g_autoptr(GVariant) completions = NULL;
	g_autoptr(GVariant) tickets = NULL;
	g_autoptr(GVariant) activities = NULL;
	g_autoptr(GVariant) table = NULL;
	g_autoptr(GVariant) extra = NULL;
	g_autoptr(GVariant) accounts = NULL;
	g_autoptr(GError) local = NULL;
	GVariantIter iter;
	gint64 now;
	gint64 park;

	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_FINDER, NULL,
	                                     &local);
	if (record == NULL) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	now = now_us(self);
	park = now + (gint64)lf_server_config_get_finder_offline_seconds(config(self)) * G_USEC_PER_SEC;
	queue = g_variant_lookup_value(record, "queue", G_VARIANT_TYPE_VARDICT);
	instances = g_variant_lookup_value(record, "instances", G_VARIANT_TYPE_VARDICT);
	completions = g_variant_lookup_value(record, "completions", G_VARIANT_TYPE_VARDICT);
	if (queue != NULL) {
		tickets = g_variant_lookup_value(queue, "tickets", G_VARIANT_TYPE("a(sxa(suu))"));
		activities = g_variant_lookup_value(queue, "activities", G_VARIANT_TYPE("a(syiius)"));
	}
	if (instances != NULL) {
		table = g_variant_lookup_value(instances, "table", G_VARIANT_TYPE("(ta(tsuxas))"));
		extra = g_variant_lookup_value(instances, "extra", G_VARIANT_TYPE("a(tsuubba{su}a{ss})"));
	}

	/* --- activities --- */
	if (activities != NULL) {
		const gchar *mode;
		guint8 kind;
		gint32 x;
		gint32 y;
		guint32 tier;
		const gchar *name;

		g_variant_iter_init(&iter, activities);
		while (g_variant_iter_next(&iter, "(&syiiu&s)", &mode, &kind, &x, &y, &tier, &name)) {
			g_autofree gchar *expected = NULL;
			Activity *activity;

			if (kind > LF_FINDER_KIND_RANDOM) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "finder record: bad activity %s", mode);
				return FALSE;
			}
			expected = mode_of((LfFinderKind)kind, x, y, tier);
			if (g_strcmp0(expected, mode) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "finder record: bad activity %s", mode);
				return FALSE;
			}
			activity = activity_get(self, (LfFinderKind)kind, x, y, tier, name);
			(void)activity;
		}
	}

	/* --- instances --- */
	if (table != NULL) {
		g_autoptr(GVariant) entries = NULL;
		guint64 next_id;
		guint64 id;
		const gchar *content;
		guint32 capacity;
		gint64 age;
		GVariant *members;

		if (!lrg_mmo_instances_load(self->table, table, now, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "finder record: %s", local->message);
			return FALSE;
		}
		g_variant_get(table, "(t@a(tsuxas))", &next_id, &entries);
		g_variant_iter_init(&iter, entries);
		while (g_variant_iter_next(&iter, "(t&sux@as)", &id, &content, &capacity, &age, &members)) {
			GVariantIter member_iter;
			const gchar *member;
			Activity *activity;
			Instance *inst;

			activity = (Activity *)g_hash_table_lookup(self->activities, content);
			if (activity == NULL) {
				g_variant_unref(members);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "finder record: instance %" G_GUINT64_FORMAT " of an unknown activity", id);
				return FALSE;
			}
			inst = instance_new(self, id, activity, NULL);
			g_variant_iter_init(&member_iter, members);
			while (g_variant_iter_next(&member_iter, "&s", &member)) {
				gint64 *since;

				since = g_new(gint64, 1);
				*since = now;
				g_hash_table_replace(inst->offline, g_strdup(member), since);
				g_hash_table_replace(inst->role, g_strdup(member), ROLE_TO_POINTER(LF_BOT_ROLE_DAMAGE));
			}
			g_variant_unref(members);
		}
	}
	if (extra != NULL) {
		guint64 id;
		const gchar *tag;
		guint32 objective;
		guint32 progress;
		gboolean counted;
		gboolean completed;
		GVariant *roles;
		GVariant *names;

		g_variant_iter_init(&iter, extra);
		while (g_variant_iter_next(&iter, "(t&suubb@a{su}@a{ss})", &id, &tag, &objective, &progress,
		                           &counted, &completed, &roles, &names)) {
			Instance *inst;
			GVariantIter pairs;
			const gchar *member;
			const gchar *display;
			guint32 role;

			inst = (Instance *)g_hash_table_lookup(self->instances, &id);
			/* a delve's stored tag carries its layout: the room is keyed by it */
			if (inst != NULL && g_strcmp0(inst->tag, tag) != 0 && lf_finder_tag_is_finder(tag) &&
			    g_str_has_prefix(tag, inst->tag) && tag[strlen(inst->tag)] == '-' &&
			    lf_online_instance_tag_is_valid(tag)) {
				g_hash_table_remove(self->by_room, inst->room);
				g_free(inst->tag);
				g_free(inst->room);
				inst->tag = g_strdup(tag);
				inst->room = g_strdup_printf("dungeon:%d,%d:%s", inst->activity->x, inst->activity->y, tag);
				g_hash_table_replace(self->by_room, inst->room, inst);
			}
			if (inst != NULL && g_strcmp0(inst->tag, tag) == 0) {
				inst->objective = objective;
				inst->progress = progress;
				inst->counted = counted;
				inst->completed = completed;
				g_variant_iter_init(&pairs, roles);
				while (g_variant_iter_next(&pairs, "{&su}", &member, &role))
					if (role <= LF_BOT_ROLE_DAMAGE && g_hash_table_contains(inst->role, member))
						g_hash_table_replace(inst->role, g_strdup(member), ROLE_TO_POINTER(role));
				g_variant_iter_init(&pairs, names);
				while (g_variant_iter_next(&pairs, "{&s&s}", &member, &display))
					g_hash_table_replace(inst->display, g_strdup(member), g_strdup(display));
			}
			g_variant_unref(roles);
			g_variant_unref(names);
		}
	}

	/* --- tickets: parked, with their ages, until their players are back --- */
	if (tickets != NULL) {
		const gchar *mode;
		gint64 ticket_age;
		GVariant *members;

		g_variant_iter_init(&iter, tickets);
		while (g_variant_iter_next(&iter, "(&sx@a(suu))", &mode, &ticket_age, &members)) {
			GVariantIter member_iter;
			const gchar *member;
			guint32 rating;
			guint32 roles;
			Activity *activity;
			Ticket *ticket;

			activity = (Activity *)g_hash_table_lookup(self->activities, mode);
			if (activity == NULL || ticket_age < 0 || g_variant_n_children(members) == 0) {
				g_variant_unref(members);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "finder record: bad ticket of %s", mode);
				return FALSE;
			}
			ticket = ticket_new(activity);
			ticket->since = now - ticket_age;
			ticket->park_until = park;
			g_variant_iter_init(&member_iter, members);
			while (g_variant_iter_next(&member_iter, "(&suu)", &member, &rating, &roles)) {
				if (!lf_online_account_is_valid(member) || roles == 0 || roles > LF_FINDER_ROLES_ALL ||
				    queued_ticket(self, member, self->parked) != NULL) {
					ticket_free(ticket);
					g_variant_unref(members);
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "finder record: bad ticket of %s",
					            mode);
					return FALSE;
				}
				ticket_add(ticket, member, roles, rating);
			}
			g_variant_unref(members);
			g_ptr_array_add(self->parked, ticket);
		}
	}

	/* --- completions --- */
	if (completions != NULL) {
		guint64 formed;
		guint32 next;

		accounts = g_variant_lookup_value(completions, "accounts", G_VARIANT_TYPE("a{su}"));
		if (accounts != NULL) {
			const gchar *account;
			guint32 count;

			g_variant_iter_init(&iter, accounts);
			while (g_variant_iter_next(&iter, "{&su}", &account, &count))
				g_hash_table_replace(self->completions, g_strdup(account), GUINT_TO_POINTER(count));
		}
		if (g_variant_lookup(completions, "formed", "t", &formed))
			self->formed = formed;
		if (g_variant_lookup(completions, "next-proposal", "u", &next))
			self->next_proposal = next;
	}
	g_message("online server: finder record: %u tickets parked, %u instances",
	          self->parked->len, g_hash_table_size(self->instances));
	return TRUE;
}

void
lf_server_finder_stop(LfServerFinder *self)
{
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_SERVER_FINDER(self));

	if (self->stopping)
		return;
	if (!lf_server_finder_save(self, &error))
		g_warning("online server: %s", error->message);
	self->stopping = TRUE;
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_finder_finalize(GObject *object)
{
	LfServerFinder *self;

	self = LF_SERVER_FINDER(object);
	g_clear_object(&self->source);
	g_clear_pointer(&self->proposals, g_hash_table_unref);
	g_clear_pointer(&self->tickets, g_ptr_array_unref);
	g_clear_pointer(&self->parked, g_ptr_array_unref);
	g_clear_pointer(&self->by_room, g_hash_table_unref);
	g_clear_pointer(&self->instances, g_hash_table_unref);
	g_clear_pointer(&self->activities, g_hash_table_unref);
	g_clear_pointer(&self->prefs, g_hash_table_unref);
	g_clear_pointer(&self->completions, g_hash_table_unref);
	g_clear_object(&self->queue);
	g_clear_object(&self->table);
	G_OBJECT_CLASS(lf_server_finder_parent_class)->finalize(object);
}

static void
lf_server_finder_class_init(LfServerFinderClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_finder_finalize;

	/**
	 * LfServerFinder::formed:
	 * @self: the finder
	 * @instance: the instance's id
	 * @room: its room key
	 *
	 * A group formed and its instance opened.
	 */
	signals[SIGNAL_FORMED] = g_signal_new("formed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_STRING);
	/**
	 * LfServerFinder::completed:
	 * @self: the finder
	 * @instance: the instance's id
	 * @room: its room key
	 *
	 * An instance's shared quest was completed (its members were paid).
	 */
	signals[SIGNAL_COMPLETED] = g_signal_new("completed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_STRING);
	/**
	 * LfServerFinder::closed:
	 * @self: the finder
	 * @instance: the instance's id
	 * @room: its room key
	 *
	 * An instance closed (empty, too old, or nobody left in it).
	 */
	signals[SIGNAL_CLOSED] = g_signal_new("closed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_STRING);
}

static void
lf_server_finder_init(LfServerFinder *self)
{
	self->queue = lrg_mmo_matchmaker_new(QUEUE_CAPACITY);
	self->activities = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, activity_free);
	self->tickets = g_ptr_array_new_with_free_func(ticket_free);
	self->parked = g_ptr_array_new_with_free_func(ticket_free);
	self->proposals = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, proposal_free);
	self->instances = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, instance_free);
	self->by_room = g_hash_table_new(g_str_hash, g_str_equal);
	self->prefs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->completions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfServerFinder *
lf_server_finder_new(
	LfServer  *server,
	GError   **error
){
	g_autoptr(LfServerFinder) self = NULL;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerFinder *)g_object_new(LF_TYPE_SERVER_FINDER, NULL);
	self->server = server;
	self->table = lrg_mmo_instances_new(lf_server_config_get_finder_instances_max(lf_server_get_config(server)));
	lrg_mmo_matchmaker_set_timeout(self->queue,
	                               (gint64)lf_server_config_get_finder_queue_timeout(lf_server_get_config(server)) *
	                               G_USEC_PER_SEC);
	if (!load(self, error))
		return NULL;
	self->last_save = now_us(self);
	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self, (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self, (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_world(server), "foe-died", G_CALLBACK(on_foe_died), self,
	                        (GConnectFlags)0);
	return g_steal_pointer(&self);
}

/* ------------------------------------------------------------------ */
/* Queries                                                            */

LfFinderStatus
lf_server_finder_get_status(
	LfServerFinder *self,
	const gchar    *account
){
	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), LF_FINDER_STATUS_IDLE);

	if (instance_of(self, account) != NULL)
		return LF_FINDER_STATUS_INSTANCE;
	if (proposal_of(self, account) != NULL)
		return LF_FINDER_STATUS_PROPOSED;
	if (queued_ticket(self, account, self->tickets) != NULL)
		return LF_FINDER_STATUS_QUEUED;
	return LF_FINDER_STATUS_IDLE;
}

guint
lf_server_finder_get_queued(LfServerFinder *self)
{
	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), 0);
	return lrg_mmo_matchmaker_get_queued(self->queue, NULL);
}

guint
lf_server_finder_get_instance_count(LfServerFinder *self)
{
	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), 0);
	return g_hash_table_size(self->instances);
}

const gchar *
lf_server_finder_get_instance_room(
	LfServerFinder *self,
	const gchar    *account
){
	Instance *inst;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), NULL);
	inst = instance_of(self, account);
	return inst != NULL ? inst->room : NULL;
}

GStrv
lf_server_finder_list_members(
	LfServerFinder *self,
	const gchar    *account
){
	g_autoptr(GPtrArray) list = NULL;
	GStrvBuilder *builder;
	GStrv out;
	Instance *inst;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), NULL);
	inst = instance_of(self, account);
	if (inst == NULL)
		return NULL;
	list = lrg_mmo_instances_get_members(self->table, inst->id);
	builder = g_strv_builder_new();
	for (i = 0; list != NULL && i < list->len; i++)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(list, i));
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

guint
lf_server_finder_get_progress(
	LfServerFinder *self,
	const gchar    *account,
	guint          *out_objective,
	gboolean       *out_completed
){
	Instance *inst;

	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), 0);
	inst = instance_of(self, account);
	if (out_objective != NULL)
		*out_objective = inst != NULL ? inst->objective : 0;
	if (out_completed != NULL)
		*out_completed = inst != NULL && inst->completed;
	return inst != NULL ? inst->progress : 0;
}

guint
lf_server_finder_get_completions(
	LfServerFinder *self,
	const gchar    *account
){
	g_return_val_if_fail(LF_IS_SERVER_FINDER(self), 0);
	return GPOINTER_TO_UINT(g_hash_table_lookup(self->completions, account));
}
