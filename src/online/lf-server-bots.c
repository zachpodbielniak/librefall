/*
 * lf-server-bots.c - the realm's bots
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  Every realm tick, after the shared world ran its
 * rooms (lf_server_world_tick()):
 *
 *   mirror    every room a bot is in is mirrored: one #LfServerBody per
 *             foe (by its replicated entity id) and per player (by
 *             account, kept while the player plays), refreshed from the
 *             world's own records; piles are read when a brain asks
 *   parties   twice a second each bot's #LfServerBotParty is rebuilt
 *             from its server group (members, leader, the leader's last
 *             foe as the focus)
 *   brains    every bot steps (its actor's motor: walking, blows); then
 *             at most bots-thinks-per-tick brains think, round robin
 *   balance   once a second: fill-ins whose player left or who no
 *             longer fit their group leave, fill-ins travel with their
 *             leader (U19.1 party travel: through a door of the same
 *             map pixel they walk to where the leader left and come in
 *             where the leader came in; on the leader's journey they
 *             arrive with the leader; anywhere else they wait, and leave
 *             when left behind too long), crews shrink as players enter
 *             their room, a crew leader's hunt moves to the nearest foe;
 *             a group finder instance's bots (U19.1) stay in it
 *
 * Bots join groups with the groups' own messages (the leader's invite,
 * the bot's accept), so the rules of U16.3 hold for them; they answer
 * loot rolls with "pass" (a bot never takes a player's loot) and ready
 * checks with "ready", from their messages (#LfServer::bot-message),
 * one tick later (the groups are not re-entered).
 */

#include "librefall.h"
#include "online/lf-server-combat-private.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-bots-private.h"
#include "online/lf-server-pvp-private.h"

#include <math.h>
#include <string.h>

/* parties are rebuilt, and the balance runs, this often (seconds) */
#define PARTY_EVERY (0.5)
#define BALANCE_EVERY (1.0)

/* the bots' work is logged this often while bots play (seconds) */
#define REPORT_EVERY (60.0)

/* the arrows an archer bot comes with, and the bots' weapons: DFU's
 * Weapons.Longsword and Long_Bow template indices (U17.5) */
#define BOT_ARROWS (60)
#define BOT_LONGSWORD (120)
#define BOT_LONG_BOW (130)

/* U19.1: a fill-in this near the leader's way out goes through it (m) */
#define DOOR_REACH (2.0)

/* U19.1: a fill-in left behind this long (real seconds) leaves */
#define LEFT_BEHIND_SECONDS (300.0)

/* U19.1: a party journey's bots join the leader for this long after the
 * wait (the game makes the journey, then enters the destination) */
#define JOURNEY_GRACE_SECONDS (120.0)

/* the ids of mirrored player bodies (never a replicated entity id) */
#define PLAYER_BODY_BASE (G_GUINT64_CONSTANT(1) << 62)

/* names of the realm's bots (our own) */
static const gchar * const bot_names[] = {
	"Aldric", "Brenna", "Corwin", "Daria", "Edric", "Fenna", "Garrick", "Hilde",
	"Ivor", "Jessa", "Kael", "Lisbet", "Marek", "Nessa", "Osric", "Perrin",
	"Quilla", "Roderic", "Sabine", "Tobin", "Ulla", "Varis", "Wenna", "Yorick"
};

typedef struct {
	gchar            *account;
	gchar            *owner;      /* a fill-in's player; NULL for a crew's bot */
	gchar            *crew;       /* a crew's room; NULL for a fill-in */
	guint             id;
	LfBotRole         role;
	gboolean          archer;   /* U17.5: armed with a bow and arrows */
	guint64           hunted;   /* U17.5: the foe a crew leader hunts (kept until it falls) */
	LfServerActor    *actor;
	LfBot            *bot;
	gint              behaviour;  /* the last seen (deaths, kills) */
	/* U19.1 party travel */
	gchar            *instance;   /* a finder instance's room: the bot stays in it */
	gchar            *exit_room;  /* the room the leader was last seen in with the bot */
	gdouble           exit_at[3]; /* where the leader stood there last */
	gboolean          walking;    /* walking to exit_at to follow through a door */
	gchar            *journey;    /* the map pixel "x,y" of the leader's journey */
	gdouble           journey_until;
	gdouble           behind;     /* seconds left behind */
} Bot;

typedef struct {
	gchar      *key;
	GHashTable *foes;        /* guint64* entity -> LfServerBody* */
	GPtrArray  *players;     /* LfServerBody* of the players in the room */
	GPtrArray  *piles;       /* LfBotPile* (cache), NULL: not read this tick */
	guint64     seen;        /* the tick that last needed it */
} Mirror;

typedef struct {
	gchar    *account;
	guint     opcode;
	GVariant *payload;
} Pending;

struct _LfServerBots {
	GObject      parent_instance;

	LfServer    *server;     /* borrowed: the server owns its bots */
	GHashTable  *bots;       /* account -> Bot* */
	GPtrArray   *order;      /* Bot* in the order they came (borrowed from bots) */
	GHashTable  *bodies;     /* account -> LfServerBody* (players mirrored) */
	GHashTable  *people;     /* account -> LfServerActor* (players, not driven) */
	GHashTable  *parties;    /* leader account -> LfServerBotParty* */
	GHashTable  *allies;     /* the gaps unit G5: leader account -> GStrv of players its party looks after */
	GHashTable  *mirrors;    /* room key -> Mirror* */
	GPtrArray   *pending;    /* Pending*: answers to give next tick */
	guint        next_id;
	guint64      next_body;
	guint        cursor;
	guint64      tick;
	gdouble      clock;
	gdouble      party_at;
	gdouble      balance_at;
	gdouble      report_at;
	gboolean     started;

	LfServerBotsStats stats;
};

G_DEFINE_FINAL_TYPE(LfServerBots, lf_server_bots, G_TYPE_OBJECT)

enum {
	SIGNAL_CHAT,
	SIGNAL_JOINED,
	SIGNAL_LEFT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void remove_bot(LfServerBots *self, Bot *bot, const gchar *reason);

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static LfServerConfig *
config(LfServerBots *self)
{
	return lf_server_get_config(self->server);
}

static gboolean
enabled(LfServerBots *self)
{
	return lf_server_config_get_bots_enabled(config(self));
}

static void
bot_free(gpointer data)
{
	Bot *bot;

	bot = (Bot *)data;
	if (bot->bot != NULL)
		lf_bot_set_party(bot->bot, NULL);
	g_clear_object(&bot->bot);
	g_clear_object(&bot->actor);
	g_free(bot->account);
	g_free(bot->owner);
	g_free(bot->crew);
	g_free(bot->instance);
	g_free(bot->exit_room);
	g_free(bot->journey);
	g_free(bot);
}

static void
mirror_free(gpointer data)
{
	Mirror *mirror;

	mirror = (Mirror *)data;
	g_free(mirror->key);
	g_hash_table_unref(mirror->foes);
	g_ptr_array_unref(mirror->players);
	g_clear_pointer(&mirror->piles, g_ptr_array_unref);
	g_free(mirror);
}

static void
pending_free(gpointer data)
{
	Pending *pending;

	pending = (Pending *)data;
	g_free(pending->account);
	g_clear_pointer(&pending->payload, g_variant_unref);
	g_free(pending);
}

static Bot *
bot_get(
	LfServerBots *self,
	const gchar  *account
){
	return account != NULL ? (Bot *)g_hash_table_lookup(self->bots, account) : NULL;
}

/* one group message as @account, through the groups' own checks */
static void
group_command(
	LfServerBots   *self,
	const gchar    *account,
	LfPartyCommand  command,
	const gchar    *target,
	const gchar    *text,
	guint           number
){
	g_autoptr(GVariant) payload = NULL;

	payload = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)command, target != NULL ? target : "",
	                                           text != NULL ? text : "", (guint32)number));
	lf_server_groups_handle(lf_server_get_groups(self->server), account, LF_ONLINE_OPCODE_PARTY,
	                        payload);
}

/* whether @account belongs to @leader's group */
static gboolean
in_group_of(
	LfServerBots *self,
	const gchar  *account,
	const gchar  *leader
){
	const gchar *found;

	found = lf_server_groups_get_leader(lf_server_get_groups(self->server), account);
	return found != NULL && g_strcmp0(found, leader) == 0;
}

/* the number of players (not bots) in @room */
static guint
people_in(
	LfServerBots *self,
	const gchar  *room
){
	g_autoptr(GPtrArray) players = NULL;
	guint count;
	guint i;

	players = lf_server_list_room_players(self->server, room);
	count = 0;
	for (i = 0; i < players->len; i++)
		if (!lf_server_is_player_bot(self->server, (const gchar *)g_ptr_array_index(players, i)))
			count++;
	return count;
}

/* the number of crew bots of @room */
static guint
crew_of(
	LfServerBots *self,
	const gchar  *room
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->order->len; i++)
		if (g_strcmp0(((Bot *)g_ptr_array_index(self->order, i))->crew, room) == 0)
			count++;
	return count;
}

/* ------------------------------------------------------------------ */
/* The mirror                                                         */

/* the mirrored body of a playing player (made on first sight) */
static LfServerBody *
player_body(
	LfServerBots *self,
	const gchar  *account
){
	LfServerBody *body;
	const gchar *name;
	guint64 entity;

	body = (LfServerBody *)g_hash_table_lookup(self->bodies, account);
	if (body != NULL)
		return body;
	name = lf_server_get_player_display_name(self->server, account);
	/* U19.2: a body under its replicated id, so a blow at it names the player */
	entity = lf_server_get_player_entity_id(self->server, account);
	body = lf_server_body_new(LF_SERVER_BODY_PLAYER, entity != 0 ? entity : PLAYER_BODY_BASE + self->next_body++,
	                          name != NULL ? name : account);
	lf_server_body_set_account(body, account);
	g_hash_table_replace(self->bodies, g_strdup(account), body);
	return body;
}

/* a player's body from the server: place, heading, vitals, life */
static void
sync_player(
	LfServerBots *self,
	LfServerBody *body,
	const gchar  *account
){
	LfServerVitals vitals;
	LfEntity *entity;
	gdouble at[3];
	gdouble yaw;
	gfloat feet[3];

	entity = LF_ENTITY(body);
	if (lf_server_get_player_position(self->server, account, at)) {
		feet[0] = (gfloat)at[0];
		feet[1] = (gfloat)at[1];
		feet[2] = (gfloat)at[2];
		lf_entity_set_position(entity, feet);
	}
	if (lf_server_get_player_yaw(self->server, account, &yaw))
		lf_entity_set_yaw(entity, (gfloat)yaw);
	if (!lf_server_world_get_vitals(lf_server_get_world(self->server), account, &vitals))
		return;
	lf_entity_set_level(entity, (gint)MAX(vitals.level, 1u));
	lf_entity_set_max_health(entity, (gint)MAX(vitals.max_health, 1u));
	lf_entity_set_max_magicka(entity, (gint)vitals.max_magicka);
	lf_entity_set_magicka(entity, (gint)vitals.magicka);
	if (vitals.dead) {
		lf_entity_die(entity, NULL);
	} else {
		if (lf_entity_is_dead(entity))
			lf_entity_revive(entity, (gint)MAX(vitals.health, 1u));
		lf_entity_set_health(entity, (gint)vitals.health);
	}
}

typedef struct {
	LfServerBots *self;
	Mirror       *mirror;
	GHashTable   *seen;
} FoeSync;

static void
sync_foe(
	const LfServerFoeView *view,
	gpointer               user_data
){
	FoeSync *sync;
	LfServerBody *body;
	LfEntity *entity;
	gfloat feet[3];
	guint64 key;

	sync = (FoeSync *)user_data;
	key = view->entity;
	body = (LfServerBody *)g_hash_table_lookup(sync->mirror->foes, &key);
	if (body == NULL) {
		guint64 *stored;

		body = lf_server_body_new(LF_SERVER_BODY_FOE, view->entity, view->name);
		stored = g_new(guint64, 1);
		*stored = view->entity;
		g_hash_table_replace(sync->mirror->foes, stored, body);
	}
	g_hash_table_add(sync->seen, (gpointer)body);
	entity = LF_ENTITY(body);
	feet[0] = (gfloat)view->pos[0];
	feet[1] = (gfloat)view->pos[1];
	feet[2] = (gfloat)view->pos[2];
	lf_entity_set_position(entity, feet);
	lf_entity_set_yaw(entity, (gfloat)view->yaw);
	lf_entity_set_level(entity, (gint)MAX(view->level, 1u));
	lf_entity_set_max_health(entity, (gint)MAX(view->max_health, 1u));
	if (!view->alive) {
		lf_entity_die(entity, NULL);
		lf_server_body_set_target(body, NULL);
		return;
	}
	if (lf_entity_is_dead(entity))
		lf_entity_revive(entity, (gint)MAX(view->health, 1u));
	lf_entity_set_health(entity, (gint)view->health);
	lf_server_body_set_target(body, view->target != NULL
	                                ? LF_ENTITY(player_body(sync->self, view->target)) : NULL);
}

static Mirror *
mirror_get(
	LfServerBots *self,
	const gchar  *room
){
	Mirror *mirror;

	mirror = (Mirror *)g_hash_table_lookup(self->mirrors, room);
	if (mirror != NULL)
		return mirror;
	mirror = g_new0(Mirror, 1);
	mirror->key = g_strdup(room);
	mirror->foes = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	mirror->players = g_ptr_array_new_with_free_func(g_object_unref);
	g_hash_table_replace(self->mirrors, g_strdup(room), mirror);
	return mirror;
}

/* one room from the server's records */
static void
mirror_sync(
	LfServerBots *self,
	Mirror       *mirror
){
	g_autoptr(GPtrArray) players = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GHashTableIter iter;
	gpointer value;
	FoeSync sync;
	guint i;

	mirror->seen = self->tick;
	g_clear_pointer(&mirror->piles, g_ptr_array_unref);

	/* --- the players --- */
	g_ptr_array_set_size(mirror->players, 0);
	players = lf_server_list_room_players(self->server, mirror->key);
	for (i = 0; i < players->len; i++) {
		const gchar *account;
		LfServerBody *body;

		account = (const gchar *)g_ptr_array_index(players, i);
		body = player_body(self, account);
		sync_player(self, body, account);
		g_ptr_array_add(mirror->players, g_object_ref(body));
	}

	/* --- the foes (gone ones dropped) --- */
	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	sync.self = self;
	sync.mirror = mirror;
	sync.seen = seen;
	if (!lf_server_world_foreach_foe(lf_server_get_world(self->server), mirror->key, sync_foe, &sync)) {
		g_hash_table_remove_all(mirror->foes);
		return;
	}
	g_hash_table_iter_init(&iter, mirror->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (!g_hash_table_contains(seen, value))
			g_hash_table_iter_remove(&iter);
}

typedef struct {
	LfServerBots *self;
	Mirror       *mirror;
} PileRead;

static void
read_pile(
	const LfServerPileView *view,
	gpointer                user_data
){
	PileRead *read;
	LfBotPile *pile;
	LfServerBody *owner;
	gfloat position[3];
	guint i;

	read = (PileRead *)user_data;
	position[0] = (gfloat)view->pos[0];
	position[1] = (gfloat)view->pos[1];
	position[2] = (gfloat)view->pos[2];
	owner = NULL;
	if (view->body != 0) {
		guint64 key;

		key = view->entity;
		owner = (LfServerBody *)g_hash_table_lookup(read->mirror->foes, &key);
	}
	pile = lf_bot_pile_new(view->entity, position, owner != NULL ? LF_ENTITY(owner) : NULL);
	/* the gold is item 0 of a server container */
	if (view->gold > 0)
		lf_bot_pile_add_item(pile, 0, "gold", (gint)view->gold, TRUE, NULL);
	for (i = 0; i < view->n_items; i++)
		lf_bot_pile_add_item(pile, view->items[i].id, view->items[i].name, (gint)view->items[i].value,
		                     FALSE, NULL);
	g_ptr_array_add(read->mirror->piles, pile);
}

void
lf_server_bots_refresh_foe(
	LfServerBots *self,
	const gchar  *room,
	guint64       entity
){
	LfServerFoeView view;
	g_autoptr(GHashTable) seen = NULL;
	Mirror *mirror;
	FoeSync sync;

	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	mirror = room != NULL ? (Mirror *)g_hash_table_lookup(self->mirrors, room) : NULL;
	if (mirror == NULL || !lf_server_world_get_foe(lf_server_get_world(self->server), room, entity, &view))
		return;
	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	sync.self = self;
	sync.mirror = mirror;
	sync.seen = seen;
	sync_foe(&view, &sync);
}

void
lf_server_bots_forget_piles(
	LfServerBots *self,
	const gchar  *room
){
	Mirror *mirror;

	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	mirror = room != NULL ? (Mirror *)g_hash_table_lookup(self->mirrors, room) : NULL;
	if (mirror != NULL)
		g_clear_pointer(&mirror->piles, g_ptr_array_unref);
}

GPtrArray *
lf_server_bots_list_bodies(
	LfServerBots *self,
	const gchar  *room
){
	GHashTableIter iter;
	gpointer value;
	GPtrArray *bodies;
	Mirror *mirror;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);

	bodies = g_ptr_array_new();
	mirror = room != NULL ? (Mirror *)g_hash_table_lookup(self->mirrors, room) : NULL;
	if (mirror == NULL)
		return bodies;
	g_hash_table_iter_init(&iter, mirror->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(bodies, value);
	for (i = 0; i < mirror->players->len; i++)
		g_ptr_array_add(bodies, g_ptr_array_index(mirror->players, i));
	return bodies;
}

GPtrArray *
lf_server_bots_list_piles(
	LfServerBots *self,
	const gchar  *room
){
	GPtrArray *piles;
	Mirror *mirror;
	PileRead read;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);

	piles = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bot_pile_unref);
	mirror = room != NULL ? (Mirror *)g_hash_table_lookup(self->mirrors, room) : NULL;
	if (mirror == NULL)
		return piles;
	/* read once per tick, on the first brain that asks */
	if (mirror->piles == NULL) {
		mirror->piles = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bot_pile_unref);
		read.self = self;
		read.mirror = mirror;
		lf_server_world_foreach_pile(lf_server_get_world(self->server), room, read_pile, &read);
	}
	for (i = 0; i < mirror->piles->len; i++)
		g_ptr_array_add(piles, lf_bot_pile_ref((LfBotPile *)g_ptr_array_index(mirror->piles, i)));
	return piles;
}

/* ------------------------------------------------------------------ */
/* Parties                                                            */

/* the actor of a group member: the bot's own, or a player's */
static LfServerActor *
member_actor(
	LfServerBots *self,
	const gchar  *account
){
	LfServerActor *actor;
	Bot *bot;

	bot = bot_get(self, account);
	if (bot != NULL)
		return bot->actor;
	actor = (LfServerActor *)g_hash_table_lookup(self->people, account);
	if (actor == NULL) {
		actor = lf_server_actor_new(self->server, account, player_body(self, account), FALSE);
		g_hash_table_replace(self->people, g_strdup(account), actor);
	}
	return actor;
}

/* every bot's party from its server group */
static void
refresh_parties(LfServerBots *self)
{
	g_autoptr(GHashTable) used = NULL;
	GHashTableIter iter;
	gpointer key;
	guint i;

	used = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < self->order->len; i++) {
		g_auto(GStrv) members = NULL;
		g_autoptr(GPtrArray) actors = NULL;
		LfServerBotParty *party;
		LfServerVitals vitals;
		LfServerActor *leader_actor;
		LfEntity *focus;
		const gchar *leader;
		const gchar *room;
		Bot *bot;
		guint j;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), bot->account);
		members = leader != NULL ? lf_server_groups_list_members(lf_server_get_groups(self->server),
		                                                         bot->account) : NULL;
		if (leader == NULL || members == NULL) {
			lf_bot_set_party(bot->bot, NULL);
			continue;
		}
		party = (LfServerBotParty *)g_hash_table_lookup(self->parties, leader);
		if (party == NULL) {
			party = lf_server_bot_party_new();
			g_hash_table_replace(self->parties, g_strdup(leader), party);
		}
		/* each party once per refresh */
		if (!g_hash_table_contains(used, leader)) {
			g_hash_table_add(used, (gpointer)leader);
			actors = g_ptr_array_new();
			leader_actor = NULL;
			for (j = 0; members[j] != NULL; j++) {
				LfServerActor *actor;

				/* a member offline is no member the brains can see */
				if (lf_server_get_player_room(self->server, members[j]) == NULL)
					continue;
				actor = member_actor(self, members[j]);
				g_ptr_array_add(actors, actor);
				if (g_strcmp0(members[j], leader) == 0)
					leader_actor = actor;
			}
			/* the gaps unit G5: the players the party looks after (a PvP side's) */
			{
				const gchar * const *allies;

				allies = (const gchar * const *)g_hash_table_lookup(self->allies, leader);
				for (j = 0; allies != NULL && allies[j] != NULL; j++) {
					if (g_strv_contains((const gchar * const *)members, allies[j]) ||
					    lf_server_get_player_room(self->server, allies[j]) == NULL)
						continue;
					g_ptr_array_add(actors, member_actor(self, allies[j]));
				}
			}
			lf_server_bot_party_set_members(party, leader_actor, actors);
			/* the focus: the leader's last foe, alive in the leader's room */
			focus = NULL;
			room = lf_server_get_player_room(self->server, leader);
			if (room != NULL &&
			    lf_server_world_get_vitals(lf_server_get_world(self->server), leader, &vitals) &&
			    vitals.last_target != 0) {
				Mirror *mirror;

				mirror = (Mirror *)g_hash_table_lookup(self->mirrors, room);
				if (mirror != NULL)
					focus = (LfEntity *)g_hash_table_lookup(mirror->foes, &vitals.last_target);
				if (focus != NULL && lf_entity_is_dead(focus))
					focus = NULL;
			}
			lf_server_bot_party_set_focus(party, focus);
		}
		if (lf_bot_get_party(bot->bot) != LF_BOT_PARTY(party))
			lf_bot_set_party(bot->bot, LF_BOT_PARTY(party));
	}
	/* parties nobody uses any more */
	g_hash_table_iter_init(&iter, self->parties);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		if (!g_hash_table_contains(used, key))
			g_hash_table_iter_remove(&iter);
}

/* ------------------------------------------------------------------ */
/* Bots come and go                                                   */

/* a bot's class and figures by role and level */
static void
shape_bot(
	LfServerBots *self,
	Bot          *bot,
	guint         level
){
	guint8 attributes[LF_WORLD_ATTRIBUTES];
	const gchar *class_name;
	guint health;
	guint magicka;
	guint i;

	for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
		attributes[i] = 50;
	switch (bot->role) {
	case LF_BOT_ROLE_TANK:
		class_name = "Knight";
		health = 30 + 9 * level;
		magicka = 20;
		attributes[0] = 70;   /* strength */
		attributes[4] = 70;   /* endurance */
		break;
	case LF_BOT_ROLE_HEALER:
		class_name = "Healer";
		health = 20 + 6 * level;
		magicka = 40 + 6 * level;
		attributes[1] = 75;   /* intelligence */
		attributes[2] = 65;   /* willpower */
		break;
	case LF_BOT_ROLE_DAMAGE:
	default:
		class_name = "Warrior";
		health = 25 + 7 * level;
		magicka = 20;
		attributes[0] = 75;
		attributes[3] = 65;   /* agility */
		break;
	}
	lf_server_world_shape_guest(lf_server_get_world(self->server), bot->account, class_name, level,
	                            health, magicka, attributes);
	/* U17.5: the classic rules fight with skills and weapons: a bot is
	 * trained for its role (20 + 5 per level in what it does, the
	 * realm's default in the rest) and armed when the realm reads items: a tank a longsword, a
	 * damage dealer a long bow and arrows, a healer its spells */
	{
		guint8 skills[LF_WORLD_SKILLS];
		guint8 trained;
		gint weapon;

		trained = (guint8)MIN(20u + 5u * level, 100u);
		memset(skills, LF_SERVER_CHARACTER_DEFAULT_SKILL, sizeof(skills));
		skills[LF_SKILL_DODGING] = trained;
		weapon = -1;
		switch (bot->role) {
		case LF_BOT_ROLE_TANK:
			skills[LF_SKILL_LONG_BLADE] = trained;
			skills[LF_SKILL_CRITICAL_STRIKE] = trained;
			weapon = BOT_LONGSWORD;
			break;
		case LF_BOT_ROLE_HEALER:
			skills[LF_SKILL_RESTORATION] = trained;
			skills[LF_SKILL_DESTRUCTION] = trained;
			skills[LF_SKILL_HAND_TO_HAND] = trained;
			break;
		case LF_BOT_ROLE_DAMAGE:
		default:
			skills[LF_SKILL_ARCHERY] = trained;
			skills[LF_SKILL_CRITICAL_STRIKE] = trained;
			weapon = BOT_LONG_BOW;
			break;
		}
		lf_server_world_equip_guest(lf_server_get_world(self->server), bot->account, -1, 0, skills);
		bot->archer = weapon == BOT_LONG_BOW &&
		              lf_server_world_equip_guest(lf_server_get_world(self->server), bot->account,
		                                          weapon, BOT_ARROWS, NULL);
		if (weapon == BOT_LONGSWORD)
			lf_server_world_equip_guest(lf_server_get_world(self->server), bot->account, weapon, 0,
			                            NULL);
	}
}

/*
 * spawn_bot:
 * Logs a bot in at a point of @room, shapes its realm character and
 * gives it a brain (the realm's difficulty and loot rule).  NULL with
 * @error when the realm or the room refuses it.
 */
static Bot *
spawn_bot(
	LfServerBots  *self,
	LfBotRole      role,
	const gchar   *owner,
	const gchar   *crew,
	const gchar   *room,
	const gdouble *at,
	guint          level,
	GError       **error
){
	g_autofree gchar *account = NULL;
	g_autofree gchar *name = NULL;
	gint difficulty;
	gint loot;
	guint id;
	Bot *bot;

	if (g_hash_table_size(self->bots) >= lf_server_config_get_bots_max(config(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the realm has no more bots to send");
		return NULL;
	}
	id = ++self->next_id;
	account = g_strdup_printf(LF_SERVER_BOT_PREFIX "%u", id);
	if (id <= G_N_ELEMENTS(bot_names))
		name = g_strdup(bot_names[id - 1]);
	else
		name = g_strdup_printf("%s %u", bot_names[(id - 1) % G_N_ELEMENTS(bot_names)],
		                       (guint)((id - 1) / G_N_ELEMENTS(bot_names) + 1));
	if (!lf_server_add_bot(self->server, account, name, room, at[0], at[1], at[2], 0.0, error))
		return NULL;

	bot = g_new0(Bot, 1);
	bot->account = g_steal_pointer(&account);
	bot->owner = g_strdup(owner);
	bot->crew = g_strdup(crew);
	bot->id = id;
	bot->role = role;
	bot->behaviour = -1;
	g_hash_table_replace(self->bots, g_strdup(bot->account), bot);
	g_ptr_array_add(self->order, bot);
	shape_bot(self, bot, CLAMP(level, 1u, 100u));

	bot->actor = lf_server_actor_new(self->server, bot->account, player_body(self, bot->account), TRUE);
	/* U17.5: archers shoot, healers cast the realm's bolt with what their
	 * heals do not need; tanks hold the line in melee */
	if (role == LF_BOT_ROLE_DAMAGE && bot->archer)
		lf_server_actor_set_ranged(bot->actor, TRUE, NULL, 0);
	else if (role == LF_BOT_ROLE_HEALER)
		lf_server_actor_set_ranged(bot->actor, FALSE, LF_SERVER_COMBAT_BOT_SPELL,
		                           2 * LF_SERVER_WORLD_HEAL_COST);
	bot->bot = lf_bot_new(LF_ACTOR(bot->actor), NULL, role, g_str_hash(bot->account) ^ (guint64)id);
	lf_bot_set_id(bot->bot, id);
	if (lf_enum_from_nick(LF_TYPE_BOT_DIFFICULTY, lf_server_config_get_bots_difficulty(config(self)),
	                      &difficulty))
		lf_bot_set_difficulty(bot->bot, (LfBotDifficulty)difficulty);
	if (lf_enum_from_nick(LF_TYPE_BOT_LOOT_RULE, lf_server_config_get_bots_loot(config(self)), &loot))
		lf_bot_set_loot_rule(bot->bot, (LfBotLootRule)loot);
	/* the mirror knows the body before its first think */
	sync_player(self, player_body(self, bot->account), bot->account);
	self->stats.joined++;
	g_signal_emit(self, signals[SIGNAL_JOINED], 0, bot->account);
	return bot;
}

/* the bot leaves its group, then the realm */
static void
remove_bot(
	LfServerBots *self,
	Bot          *bot,
	const gchar  *reason
){
	g_autofree gchar *account = NULL;
	guint index;

	account = g_strdup(bot->account);
	g_debug("online server: bot %s leaves (%s)", account, reason);
	if (lf_server_groups_get_leader(lf_server_get_groups(self->server), account) != NULL)
		group_command(self, account, LF_PARTY_COMMAND_LEAVE, NULL, NULL, 0);
	if (g_ptr_array_find(self->order, bot, &index))
		g_ptr_array_remove_index(self->order, index);
	if (self->cursor > 0 && self->cursor >= self->order->len)
		self->cursor = 0;
	g_hash_table_remove(self->bots, account);
	lf_server_remove_bot(self->server, account);
	g_hash_table_remove(self->bodies, account);
	self->stats.left++;
	g_signal_emit(self, signals[SIGNAL_LEFT], 0, account, reason);
}

gboolean
lf_server_bots_remove(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), FALSE);

	bot = bot_get(self, account);
	if (bot == NULL)
		return FALSE;
	/* the gaps unit G5: the players it looked after go with it */
	g_hash_table_remove(self->allies, account);
	remove_bot(self, bot, "removed");
	return TRUE;
}

/* U19.2: a bot of its own (a match's): no player, no crew, no group */
gchar *
lf_server_bots_spawn(
	LfServerBots   *self,
	LfBotRole       role,
	const gchar    *room,
	const gdouble  *at,
	guint           level,
	GError        **error
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	g_return_val_if_fail(room != NULL && at != NULL, NULL);

	if (!enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no bots");
		return NULL;
	}
	bot = spawn_bot(self, role, NULL, NULL, room, at, level, error);
	if (bot == NULL)
		return NULL;
	return g_strdup(bot->account);
}

gboolean
lf_server_bots_form_group(
	LfServerBots        *self,
	const gchar * const *accounts
){
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), FALSE);

	if (accounts == NULL || accounts[0] == NULL || accounts[1] == NULL)
		return FALSE;
	for (i = 0; accounts[i] != NULL; i++)
		if (bot_get(self, accounts[i]) == NULL)
			return FALSE;
	/* the groups' own way in: the first invites, each accepts */
	for (i = 1; accounts[i] != NULL; i++) {
		group_command(self, accounts[0], LF_PARTY_COMMAND_INVITE, accounts[i], NULL, 0);
		group_command(self, accounts[i], LF_PARTY_COMMAND_ACCEPT, accounts[0], NULL, 0);
		if (!in_group_of(self, accounts[i], accounts[0]))
			return FALSE;
	}
	refresh_parties(self);
	return TRUE;
}

void
lf_server_bots_set_allies(
	LfServerBots        *self,
	const gchar         *leader,
	const gchar * const *accounts
){
	g_return_if_fail(LF_IS_SERVER_BOTS(self));
	g_return_if_fail(leader != NULL);

	if (accounts == NULL || accounts[0] == NULL)
		g_hash_table_remove(self->allies, leader);
	else
		g_hash_table_replace(self->allies, g_strdup(leader), g_strdupv((gchar **)accounts));
	refresh_parties(self);
}

/* ------------------------------------------------------------------ */
/* Fill-ins                                                           */

/* the role a party lacks most: a tank, a healer, then damage */
static LfBotRole
missing_role(
	LfServerBots *self,
	const gchar  *leader
){
	gboolean tank;
	gboolean healer;
	guint i;

	tank = FALSE;
	healer = FALSE;
	for (i = 0; i < self->order->len; i++) {
		Bot *bot;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		if (!in_group_of(self, bot->account, leader))
			continue;
		tank = tank || bot->role == LF_BOT_ROLE_TANK;
		healer = healer || bot->role == LF_BOT_ROLE_HEALER;
	}
	if (!tank)
		return LF_BOT_ROLE_TANK;
	if (!healer)
		return LF_BOT_ROLE_HEALER;
	return LF_BOT_ROLE_DAMAGE;
}

gchar **
lf_server_bots_fill_party(
	LfServerBots  *self,
	const gchar   *account,
	guint          count,
	const gchar   *roles,
	GError       **error
){
	g_auto(GStrv) words = NULL;
	g_auto(GStrv) members = NULL;
	g_autoptr(GArray) wanted = NULL;
	GStrvBuilder *joined;
	LfServerVitals vitals;
	const gchar *room;
	const gchar *leader;
	gdouble at[3];
	guint size;
	guint room_left;
	guint i;
	GStrv out;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no bots");
		return NULL;
	}
	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || lf_server_is_player_bot(self->server, account) ||
	    !lf_server_get_player_position(self->server, account, at) ||
	    !lf_server_world_get_vitals(lf_server_get_world(self->server), account, &vitals)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "enter a place first");
		return NULL;
	}
	leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), account);
	if (leader != NULL && g_strcmp0(leader, account) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "only the group's leader asks for bots");
		return NULL;
	}
	if (lf_server_groups_get_kind(lf_server_get_groups(self->server), account) == LF_PARTY_KIND_RAID) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bots fill parties, not raids");
		return NULL;
	}

	/* --- the roles asked for, checked before anybody comes --- */
	wanted = g_array_new(FALSE, FALSE, sizeof(gint));
	words = g_strsplit(roles != NULL ? roles : "", " ", -1);
	for (i = 0; words[i] != NULL; i++) {
		gint role;

		if (words[i][0] == '\0')
			continue;
		if (!lf_enum_from_nick(LF_TYPE_BOT_ROLE, words[i], &role)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a role: %s (tank, healer, damage)",
			            words[i]);
			return NULL;
		}
		g_array_append_val(wanted, role);
	}

	/* --- how many fit: the party's size and the realm's bots --- */
	members = lf_server_groups_list_members(lf_server_get_groups(self->server), account);
	size = members != NULL ? g_strv_length(members) : 1;
	room_left = lf_server_config_get_bots_party_size(config(self)) > size
	            ? lf_server_config_get_bots_party_size(config(self)) - size : 0;
	count = MIN(MAX(count, 1u), room_left);
	if (count == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the party is full");
		return NULL;
	}

	joined = g_strv_builder_new();
	for (i = 0; i < count; i++) {
		g_autoptr(GError) local = NULL;
		LfBotRole role;
		gdouble spot[3];
		Bot *bot;

		role = i < wanted->len ? (LfBotRole)g_array_index(wanted, gint, i) : missing_role(self, account);
		/* beside the player, a step apart */
		spot[0] = at[0] + 1.5 * cos((gdouble)i * 1.3);
		spot[1] = at[1];
		spot[2] = at[2] + 1.5 * sin((gdouble)i * 1.3);
		bot = spawn_bot(self, role, account, NULL, room, spot, vitals.level, &local);
		if (bot == NULL) {
			if (i == 0) {
				g_strv_builder_unref(joined);
				g_propagate_error(error, g_steal_pointer(&local));
				return NULL;
			}
			break;
		}
		/* the group's own way in: the player invites, the bot accepts */
		group_command(self, account, LF_PARTY_COMMAND_INVITE, bot->account, NULL, 0);
		group_command(self, bot->account, LF_PARTY_COMMAND_ACCEPT, account, NULL, 0);
		if (!in_group_of(self, bot->account, account)) {
			remove_bot(self, bot, "no room in the group");
			break;
		}
		g_strv_builder_add(joined, bot->account);
	}
	out = g_strv_builder_end(joined);
	g_strv_builder_unref(joined);
	if (out[0] != NULL)
		g_message("online server: %u bots joined the party of %s", g_strv_length(out), account);
	if (out[0] == NULL) {
		g_strfreev(out);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the party is full");
		return NULL;
	}
	refresh_parties(self);
	return out;
}

guint
lf_server_bots_dismiss(
	LfServerBots *self,
	const gchar  *account
){
	g_autoptr(GPtrArray) going = NULL;
	gboolean leads;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), 0);

	leads = g_strcmp0(lf_server_groups_get_leader(lf_server_get_groups(self->server), account),
	                  account) == 0;
	going = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < self->order->len; i++) {
		Bot *bot;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		if (g_strcmp0(bot->owner, account) == 0 || (leads && in_group_of(self, bot->account, account)))
			g_ptr_array_add(going, g_strdup(bot->account));
	}
	for (i = 0; i < going->len; i++) {
		Bot *bot;

		bot = bot_get(self, (const gchar *)g_ptr_array_index(going, i));
		if (bot != NULL)
			remove_bot(self, bot, "dismissed");
	}
	return going->len;
}

/* ------------------------------------------------------------------ */
/* Crews                                                              */

guint
lf_server_bots_fill_rooms(LfServerBots *self)
{
	g_auto(GStrv) rooms = NULL;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), 0);

	if (!enabled(self))
		return 0;
	added = 0;
	rooms = lf_server_config_list_bots_rooms(config(self));
	for (i = 0; rooms[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;
		const gchar *leader;
		gdouble spawn[3];
		guint have;
		guint want;
		guint n;

		have = people_in(self, rooms[i]) + crew_of(self, rooms[i]);
		want = lf_server_config_get_bots_per_room(config(self));
		if (have >= want)
			continue;
		/* the room opens (and its plan runs) before the crew stands at its start */
		if (lf_server_open_room(self->server, rooms[i], &error) == NULL) {
			g_warning("online server: bots for %s: %s", rooms[i], error->message);
			continue;
		}
		if (!lf_server_world_get_spawn(lf_server_get_world(self->server), rooms[i], spawn))
			memset(spawn, 0, sizeof(spawn));

		/* the crew's leader: its first bot still here */
		leader = NULL;
		for (n = 0; n < self->order->len && leader == NULL; n++)
			if (g_strcmp0(((Bot *)g_ptr_array_index(self->order, n))->crew, rooms[i]) == 0)
				leader = ((Bot *)g_ptr_array_index(self->order, n))->account;
		for (n = have; n < want; n++) {
			static const LfBotRole crew_roles[] = {
				LF_BOT_ROLE_TANK, LF_BOT_ROLE_HEALER, LF_BOT_ROLE_DAMAGE, LF_BOT_ROLE_DAMAGE,
				LF_BOT_ROLE_DAMAGE
			};
			g_autoptr(GError) local = NULL;
			gdouble spot[3];
			Bot *bot;

			spot[0] = spawn[0] + 1.5 * cos((gdouble)n * 1.3);
			spot[1] = spawn[1];
			spot[2] = spawn[2] + 1.5 * sin((gdouble)n * 1.3);
			bot = spawn_bot(self, crew_roles[crew_of(self, rooms[i]) % G_N_ELEMENTS(crew_roles)], NULL,
			                rooms[i], rooms[i], spot, lf_server_config_get_bots_level(config(self)),
			                &local);
			if (bot == NULL) {
				g_debug("online server: crew of %s: %s", rooms[i], local->message);
				break;
			}
			added++;
			if (leader == NULL) {
				/* the leader hunts the room (its hold point moves to the foes) */
				leader = bot->account;
				lf_bot_set_command(bot->bot, LF_BOT_COMMAND_HOLD);
				continue;
			}
			group_command(self, leader, LF_PARTY_COMMAND_INVITE, bot->account, NULL, 0);
			group_command(self, bot->account, LF_PARTY_COMMAND_ACCEPT, leader, NULL, 0);
		}
	}
	if (added > 0) {
		g_message("online server: %u bots came for the crews of bots-rooms (%u playing)", added,
		          g_hash_table_size(self->bots));
		refresh_parties(self);
	}
	return added;
}

/* a crew leader's hunt: its hold point at the nearest living foe it can
 * walk to (U17.5: the room's walk mesh; storeys count), kept on that foe
 * until it falls or cannot be reached, so the crew does not turn back and
 * forth between two foes */
static void
hunt(
	LfServerBots *self,
	Bot          *bot
){
	GHashTableIter iter;
	gpointer value;
	Mirror *mirror;
	gfloat feet[3];
	gfloat best_at[3];
	gfloat best;
	guint64 best_id;
	gdouble a[3];

	mirror = (Mirror *)g_hash_table_lookup(self->mirrors, bot->crew);
	if (mirror == NULL || lf_bot_get_command(bot->bot) != LF_BOT_COMMAND_HOLD ||
	    !lf_actor_get_position(LF_ACTOR(bot->actor), feet))
		return;
	a[0] = feet[0];
	a[1] = feet[1];
	a[2] = feet[2];
	best = G_MAXFLOAT;
	best_id = 0;
	g_hash_table_iter_init(&iter, mirror->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		gfloat at[3];
		gdouble b[3];
		gfloat d;

		if (lf_entity_is_dead(LF_ENTITY(value)))
			continue;
		lf_entity_get_position(LF_ENTITY(value), at);
		b[0] = at[0];
		b[1] = at[1];
		b[2] = at[2];
		if (!lf_server_world_reachable(lf_server_get_world(self->server), bot->crew, a, b))
			continue;
		d = (at[0] - feet[0]) * (at[0] - feet[0]) + (at[1] - feet[1]) * (at[1] - feet[1]) +
		    (at[2] - feet[2]) * (at[2] - feet[2]);
		/* the foe hunted already wins while it stands */
		if (lf_server_body_get_entity_id(LF_SERVER_BODY(value)) == bot->hunted)
			d = -1.0f;
		if (d < best) {
			best = d;
			best_id = lf_server_body_get_entity_id(LF_SERVER_BODY(value));
			memcpy(best_at, at, sizeof(best_at));
		}
	}
	bot->hunted = best_id;
	/* no foe left: the crew holds where it is */
	lf_bot_set_hold_point(bot->bot, best < G_MAXFLOAT ? best_at : feet);
}

/* ------------------------------------------------------------------ */
/* U19.1: party travel                                                */

/* whether two room keys are spaces of the same map pixel (a door apart) */
static gboolean
same_pixel(
	const gchar *a,
	const gchar *b
){
	gint ax;
	gint ay;
	gint bx;
	gint by;

	return lf_online_room_key_parse(a, NULL, &ax, &ay) && lf_online_room_key_parse(b, NULL, &bx, &by) &&
	       ax == bx && ay == by;
}

/* the bot goes into @room where the leader stands, and follows again */
static void
come_in(
	LfServerBots  *self,
	Bot           *bot,
	const gchar   *room,
	const gdouble *at
){
	g_autoptr(GError) error = NULL;

	if (!lf_server_place_bot(self->server, bot->account, room, at[0] + 1.0, at[1], at[2] + 1.0, 0.0,
	                         &error)) {
		g_debug("online server: %s cannot follow: %s", bot->account, error->message);
		return;
	}
	bot->walking = FALSE;
	bot->behind = 0.0;
	g_clear_pointer(&bot->journey, g_free);
	g_free(bot->exit_room);
	bot->exit_room = g_strdup(room);
	memcpy(bot->exit_at, at, sizeof(bot->exit_at));
	if (lf_bot_get_command(bot->bot) == LF_BOT_COMMAND_HOLD)
		lf_bot_set_command(bot->bot, LF_BOT_COMMAND_FOLLOW);
}

/*
 * A fill-in and its leader, once a second.  Same room: the bot follows as
 * its brain does, and remembers where the leader stands (the way out the
 * leader may take).  The leader went through a door of the same map
 * pixel: the bot walks to where the leader was last seen and, there,
 * comes in where the leader stands.  The leader made a journey the bot
 * was on: the bot arrives where the leader arrived.  A finder instance's
 * bot never leaves its instance.  Anything else: the bot waits where it
 * is.  FALSE when it has been left behind too long.
 */
static gboolean
travel_with_leader(
	LfServerBots  *self,
	Bot           *bot,
	const gchar   *room,
	const gchar   *leader_room,
	const gdouble *at
){
	gint x;
	gint y;

	if (g_strcmp0(leader_room, room) == 0) {
		bot->behind = 0.0;
		bot->walking = FALSE;
		g_free(bot->exit_room);
		bot->exit_room = g_strdup(room);
		memcpy(bot->exit_at, at, sizeof(bot->exit_at));
		return TRUE;
	}
	if (bot->instance != NULL)
		return TRUE;

	/* the leader's journey: the bot arrives where the leader arrived */
	if (bot->journey != NULL && bot->journey_until > self->clock &&
	    lf_online_room_key_parse(leader_room, NULL, &x, &y)) {
		g_autofree gchar *pixel = g_strdup_printf("%d,%d", x, y);

		if (g_strcmp0(pixel, bot->journey) == 0) {
			come_in(self, bot, leader_room, at);
			return TRUE;
		}
	}

	/* a door of the same map pixel: walk to the way out, then come in */
	if (room != NULL && same_pixel(room, leader_room) && g_strcmp0(bot->exit_room, room) == 0) {
		gfloat feet[3];
		gfloat point[3];
		gdouble dx;
		gdouble dz;

		if (lf_actor_get_position(LF_ACTOR(bot->actor), feet)) {
			dx = (gdouble)feet[0] - bot->exit_at[0];
			dz = (gdouble)feet[2] - bot->exit_at[2];
			if (dx * dx + dz * dz <= DOOR_REACH * DOOR_REACH) {
				come_in(self, bot, leader_room, at);
				return TRUE;
			}
		}
		if (!bot->walking) {
			point[0] = (gfloat)bot->exit_at[0];
			point[1] = (gfloat)bot->exit_at[1];
			point[2] = (gfloat)bot->exit_at[2];
			lf_bot_set_command(bot->bot, LF_BOT_COMMAND_HOLD);
			lf_bot_set_hold_point(bot->bot, point);
			bot->walking = TRUE;
		}
		bot->behind += BALANCE_EVERY;
		return bot->behind < LEFT_BEHIND_SECONDS;
	}

	/* elsewhere: the bot waits for the leader to come back */
	bot->behind += BALANCE_EVERY;
	return bot->behind < LEFT_BEHIND_SECONDS;
}

/* LfServerWorld::travelled: the bots near the leader go on its journey */
static void
on_travelled(
	LfServerWorld *world,
	const gchar   *account,
	guint64        target,
	gpointer       user_data
){
	LfServerBots *self;
	const gchar *room;
	guint i;

	(void)world;
	self = LF_SERVER_BOTS(user_data);
	room = lf_server_get_player_room(self->server, account);
	for (i = 0; i < self->order->len; i++) {
		Bot *bot;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		if (bot->owner == NULL || bot->instance != NULL || !in_group_of(self, bot->account, account) ||
		    g_strcmp0(lf_server_get_player_room(self->server, bot->account), room) != 0)
			continue;
		g_free(bot->journey);
		bot->journey = g_strdup_printf("%d,%d", lf_world_travel_target_get_x(target),
		                               lf_world_travel_target_get_y(target));
		bot->journey_until = self->clock + JOURNEY_GRACE_SECONDS;
	}
}

gchar *
lf_server_bots_join_instance(
	LfServerBots  *self,
	const gchar   *leader,
	LfBotRole      role,
	const gchar   *room,
	guint          level,
	GError       **error
){
	gdouble spawn[3];
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	g_return_val_if_fail(leader != NULL && room != NULL, NULL);

	if (!enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no bots");
		return NULL;
	}
	if (!lf_server_world_get_spawn(lf_server_get_world(self->server), room, spawn))
		memset(spawn, 0, sizeof(spawn));
	spawn[0] += 1.5 * cos((gdouble)self->next_id * 1.3);
	spawn[2] += 1.5 * sin((gdouble)self->next_id * 1.3);
	bot = spawn_bot(self, role, leader, NULL, room, spawn, level, error);
	if (bot == NULL)
		return NULL;
	bot->instance = g_strdup(room);
	/* the group's own way in (a raid takes more than five) */
	group_command(self, leader, LF_PARTY_COMMAND_INVITE, bot->account, NULL, 0);
	group_command(self, bot->account, LF_PARTY_COMMAND_ACCEPT, leader, NULL, 0);
	if (!in_group_of(self, bot->account, leader)) {
		remove_bot(self, bot, "no room in the group");
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the group has no seat for a bot");
		return NULL;
	}
	refresh_parties(self);
	return g_strdup(bot->account);
}

const gchar *
lf_server_bots_get_instance(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	bot = bot_get(self, account);
	return bot != NULL ? bot->instance : NULL;
}

/* ------------------------------------------------------------------ */
/* The balance                                                        */

static void
balance(LfServerBots *self)
{
	g_autoptr(GPtrArray) going = NULL;
	g_autoptr(GPtrArray) why = NULL;
	g_autoptr(GHashTable) crews = NULL;
	guint i;

	going = g_ptr_array_new_with_free_func(g_free);
	why = g_ptr_array_new();
	crews = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < self->order->len; i++) {
		Bot *bot;
		const gchar *room;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		room = lf_server_get_player_room(self->server, bot->account);

		/* --- a fill-in: its player, its group, its leader's room --- */
		if (bot->owner != NULL) {
			g_auto(GStrv) members = NULL;
			const gchar *leader;
			const gchar *leader_room;
			gdouble at[3];

			leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), bot->account);
			if (lf_server_get_player_room(self->server, bot->owner) == NULL &&
			    (leader == NULL || lf_server_get_player_room(self->server, leader) == NULL)) {
				g_ptr_array_add(going, g_strdup(bot->account));
				g_ptr_array_add(why, (gpointer)"owner-left");
				continue;
			}
			if (leader == NULL) {
				g_ptr_array_add(going, g_strdup(bot->account));
				g_ptr_array_add(why, (gpointer)"left-group");
				continue;
			}
			/* a player came: the group sheds bots down to bots-party-size */
			members = lf_server_groups_list_members(lf_server_get_groups(self->server), bot->account);
			if (members != NULL &&
			    g_strv_length(members) > lf_server_config_get_bots_party_size(config(self))) {
				guint over;
				guint j;
				guint shed;

				over = g_strv_length(members) - lf_server_config_get_bots_party_size(config(self));
				shed = 0;
				for (j = 0; j < going->len; j++)
					if (in_group_of(self, (const gchar *)g_ptr_array_index(going, j), leader))
						shed++;
				if (shed < over) {
					g_ptr_array_add(going, g_strdup(bot->account));
					g_ptr_array_add(why, (gpointer)"yielded");
					continue;
				}
			}
			/* U19.1: party travel instead of an instant follow */
			leader_room = lf_server_get_player_room(self->server, leader);
			if (leader_room != NULL && !lf_server_is_player_bot(self->server, leader) &&
			    lf_server_get_player_position(self->server, leader, at)) {
				if (!travel_with_leader(self, bot, room, leader_room, at)) {
					g_ptr_array_add(going, g_strdup(bot->account));
					g_ptr_array_add(why, (gpointer)"left-behind");
				}
			}
			continue;
		}

		/* --- a crew's bot: players take its place --- */
		if (bot->crew != NULL) {
			guint people;
			guint have;
			guint want;

			people = people_in(self, bot->crew);
			want = lf_server_config_get_bots_per_room(config(self));
			have = GPOINTER_TO_UINT(g_hash_table_lookup(crews, bot->crew));
			/* this bot is the (have + 1)-th of its crew: it stays while it fits */
			if (people + have + 1 > want || !enabled(self)) {
				g_ptr_array_add(going, g_strdup(bot->account));
				g_ptr_array_add(why, (gpointer)"yielded");
				continue;
			}
			g_hash_table_replace(crews, bot->crew, GUINT_TO_POINTER(have + 1));
			hunt(self, bot);
		}
	}
	/* the newest leave first: walk the list backwards */
	for (i = going->len; i > 0; i--) {
		Bot *bot;

		bot = bot_get(self, (const gchar *)g_ptr_array_index(going, i - 1));
		if (bot != NULL)
			remove_bot(self, bot, (const gchar *)g_ptr_array_index(why, i - 1));
	}
}

gboolean
lf_server_bots_make_room(LfServerBots *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), FALSE);

	/* a crew's newest bot first, then a fill-in's */
	for (i = self->order->len; i > 0; i--) {
		Bot *bot;

		bot = (Bot *)g_ptr_array_index(self->order, i - 1);
		if (bot->crew != NULL) {
			remove_bot(self, bot, "yielded");
			return TRUE;
		}
	}
	if (self->order->len == 0)
		return FALSE;
	remove_bot(self, (Bot *)g_ptr_array_index(self->order, self->order->len - 1), "yielded");
	return TRUE;
}

void
lf_server_bots_clear(LfServerBots *self)
{
	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	while (self->order->len > 0)
		remove_bot(self, (Bot *)g_ptr_array_index(self->order, self->order->len - 1), "stopping");
	g_hash_table_remove_all(self->parties);
	g_hash_table_remove_all(self->mirrors);
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

static gboolean
handle_request(
	LfServerBots *self,
	const gchar  *account,
	const gchar  *text,
	guint         number
){
	g_autofree gchar *trimmed = NULL;
	g_autoptr(GString) answer = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *rest;
	guint i;

	trimmed = g_strstrip(g_strdup(text));
	answer = g_string_new(NULL);
	if (g_str_has_prefix(trimmed, "fill")) {
		g_auto(GStrv) joined = NULL;

		rest = trimmed + strlen("fill");
		joined = lf_server_bots_fill_party(self, account, number > 0 ? number : 1, rest, &error);
		if (joined == NULL) {
			g_string_append(answer, error->message);
		} else {
			g_string_append(answer, "Bots joined:");
			for (i = 0; joined[i] != NULL; i++) {
				Bot *bot;

				bot = bot_get(self, joined[i]);
				g_string_append_printf(answer, "%s %s (%s)", i > 0 ? "," : "",
				                       lf_server_get_player_display_name(self->server, joined[i]),
				                       lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)bot->role));
			}
		}
	} else if (g_strcmp0(trimmed, "dismiss") == 0) {
		g_string_append_printf(answer, "Bots dismissed: %u", lf_server_bots_dismiss(self, account));
	} else if (g_strcmp0(trimmed, "list") == 0 || trimmed[0] == '\0') {
		const gchar *leader;
		guint shown;

		leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), account);
		shown = 0;
		g_string_append(answer, "Your bots:");
		for (i = 0; i < self->order->len; i++) {
			Bot *bot;

			bot = (Bot *)g_ptr_array_index(self->order, i);
			if (g_strcmp0(bot->owner, account) != 0 &&
			    (leader == NULL || !in_group_of(self, bot->account, leader)))
				continue;
			g_string_append_printf(answer, "%s %s (%s, %s)", shown > 0 ? "," : "",
			                       lf_server_get_player_display_name(self->server, bot->account),
			                       lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)bot->role),
			                       lf_enum_to_nick(LF_TYPE_BOT_BEHAVIOUR,
			                                       (gint)lf_bot_get_behaviour(bot->bot)));
			shown++;
		}
		if (shown == 0)
			g_string_append(answer, " none");
		g_string_append_printf(answer, ". The realm runs %u bots.", g_hash_table_size(self->bots));
	} else {
		g_string_append(answer, "/bots [fill [N] [ROLE ...] | dismiss | list]");
	}
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_NOTICE,
	               g_variant_new("(us)", (guint32)LF_ONLINE_NOTICE_INFO, answer->str));
	return TRUE;
}

gboolean
lf_server_bots_handle(
	LfServerBots *self,
	const gchar  *account,
	guint         opcode,
	GVariant     *payload
){
	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), FALSE);
	g_return_val_if_fail(account != NULL && payload != NULL, FALSE);

	if (!enabled(self))
		return FALSE;

	/* --- the world action "bots" --- */
	if (opcode == LF_ONLINE_OPCODE_WORLD_ACTION) {
		guint8 action;
		guint64 target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(yt&su)", &action, &target, &text, &number);
		if (action != LF_WORLD_ACTION_BOTS)
			return FALSE;
		return handle_request(self, account, text, number);
	}

	/* --- a leader invites a player into a full party with bots: a bot
	 *     leaves first (the groups then take the invitation as usual) --- */
	if (opcode == LF_ONLINE_OPCODE_PARTY) {
		g_auto(GStrv) members = NULL;
		const gchar *target;
		const gchar *invitee;
		guint8 command;
		guint i;

		g_variant_get(payload, "(y&s&su)", &command, &target, NULL, NULL);
		if (command != LF_PARTY_COMMAND_INVITE)
			return FALSE;
		invitee = lf_server_find_player(self->server, target);
		if (invitee == NULL || lf_server_is_player_bot(self->server, invitee) ||
		    g_strcmp0(lf_server_groups_get_leader(lf_server_get_groups(self->server), account),
		              account) != 0 ||
		    lf_server_groups_get_kind(lf_server_get_groups(self->server), account) != LF_PARTY_KIND_PARTY)
			return FALSE;
		members = lf_server_groups_list_members(lf_server_get_groups(self->server), account);
		if (members == NULL || g_strv_length(members) < LF_PARTY_MAX_MEMBERS)
			return FALSE;
		for (i = g_strv_length(members); i > 0; i--) {
			Bot *bot;

			bot = bot_get(self, members[i - 1]);
			if (bot != NULL) {
				remove_bot(self, bot, "yielded");
				break;
			}
		}
		return FALSE;
	}
	return FALSE;
}

/* what a bot heard: refusals counted, rolls and ready checks answered */
static void
on_bot_message(
	LfServer    *server,
	const gchar *account,
	guint        opcode,
	GVariant    *payload,
	gpointer     user_data
){
	LfServerBots *self;
	Bot *bot;

	(void)server;
	self = LF_SERVER_BOTS(user_data);
	bot = bot_get(self, account);
	if (bot == NULL)
		return;
	if (opcode == LF_ONLINE_OPCODE_WORLD_EVENT) {
		guint8 kind;
		const gchar *text;

		g_variant_get(payload, "(yt&s&si)", &kind, NULL, NULL, &text, NULL);
		if (kind == LF_WORLD_EVENT_REFUSED) {
			g_debug("online server: bot %s refused: %s", account, text);
			lf_server_actor_note_refusal(bot->actor, text);
			self->stats.refusals++;
		}
		return;
	}
	if (opcode == LF_ONLINE_OPCODE_LOOT_ROLL || opcode == LF_ONLINE_OPCODE_PARTY_EVENT) {
		Pending *pending;

		pending = g_new0(Pending, 1);
		pending->account = g_strdup(account);
		pending->opcode = opcode;
		pending->payload = g_variant_ref(payload);
		g_ptr_array_add(self->pending, pending);
	}
}

/* the answers the bots owe, given outside the groups' own calls */
static void
answer_pending(LfServerBots *self)
{
	g_autoptr(GPtrArray) pending = NULL;
	guint i;

	if (self->pending->len == 0)
		return;
	pending = g_steal_pointer(&self->pending);
	self->pending = g_ptr_array_new_with_free_func(pending_free);
	for (i = 0; i < pending->len; i++) {
		Pending *entry;

		entry = (Pending *)g_ptr_array_index(pending, i);
		if (bot_get(self, entry->account) == NULL)
			continue;
		if (entry->opcode == LF_ONLINE_OPCODE_LOOT_ROLL) {
			guint32 id;
			guint8 assign;

			g_variant_get(entry->payload, "(u&s&syuyu)", &id, NULL, NULL, NULL, NULL, &assign, NULL);
			/* a bot never takes a player's loot */
			if (assign == 0)
				group_command(self, entry->account, LF_PARTY_COMMAND_ROLL, NULL, "pass", id);
		} else {
			guint8 kind;
			guint32 number;

			g_variant_get(entry->payload, "(y&s&s&su)", &kind, NULL, NULL, NULL, &number);
			if (kind == LF_PARTY_EVENT_READY_CHECK)
				group_command(self, entry->account, LF_PARTY_COMMAND_READY, NULL, NULL, 1);
		}
	}
}

void
lf_server_bots_say(
	LfServerBots *self,
	const gchar  *account,
	const gchar  *name,
	const gchar  *line
){
	LfServerSocial *social;
	LfServerGroups *groups;

	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	g_signal_emit(self, signals[SIGNAL_CHAT], 0, account, name, line);
	/* the gaps unit: the line reaches the players as chat too, to the
	 * bot's party when it has one, else said in its room */
	social = lf_server_get_social(self->server);
	groups = lf_server_get_groups(self->server);
	if (social == NULL || line == NULL)
		return;
	if (groups != NULL && lf_server_groups_get_group_id(groups, account) != 0 &&
	    lf_server_social_speak(social, account, name, LF_ONLINE_CHAT_PARTY, line) > 0)
		return;
	(void)lf_server_social_speak(social, account, name, LF_ONLINE_CHAT_SAY, line);
}

void
lf_server_bots_count_request(LfServerBots *self)
{
	g_return_if_fail(LF_IS_SERVER_BOTS(self));
	self->stats.requests++;
}

/* ------------------------------------------------------------------ */
/* The world's signals                                                */

static void
on_event_due(
	LfServerWorld *world,
	const gchar   *name,
	guint64        occurrence,
	gpointer       user_data
){
	(void)world;
	(void)occurrence;
	if (g_strcmp0(name, LF_SERVER_BOTS_FILL_EVENT) == 0)
		lf_server_bots_fill_rooms(LF_SERVER_BOTS(user_data));
}

static void
on_foe_died(
	LfServerWorld *world,
	const gchar   *room,
	guint          object_id,
	const gchar   *killer,
	gpointer       user_data
){
	LfServerBots *self;
	Mirror *mirror;

	(void)object_id;
	self = LF_SERVER_BOTS(user_data);
	if (bot_get(self, killer) != NULL)
		self->stats.kills++;
	/* the brains see the fall at once, not at the next mirror */
	mirror = (Mirror *)g_hash_table_lookup(self->mirrors, room);
	if (mirror != NULL) {
		guint64 entity;
		LfServerBody *body;

		entity = lf_server_world_get_entity_id(world, room, object_id);
		body = (LfServerBody *)g_hash_table_lookup(mirror->foes, &entity);
		if (body != NULL)
			lf_entity_die(LF_ENTITY(body), NULL);
	}
}

static void
on_player_died(
	LfServerWorld *world,
	const gchar   *account,
	const gchar   *room,
	gpointer       user_data
){
	LfServerBots *self;
	LfServerBody *body;

	(void)world;
	(void)room;
	self = LF_SERVER_BOTS(user_data);
	if (bot_get(self, account) != NULL)
		self->stats.deaths++;
	body = (LfServerBody *)g_hash_table_lookup(self->bodies, account);
	if (body != NULL)
		lf_entity_die(LF_ENTITY(body), NULL);
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerBots *self;

	(void)server;
	self = LF_SERVER_BOTS(user_data);
	/* a bot logged out from elsewhere (lf_server_remove_bot()) is forgotten */
	if (bot_get(self, account) != NULL) {
		Bot *bot;
		guint index;

		bot = bot_get(self, account);
		if (g_ptr_array_find(self->order, bot, &index))
			g_ptr_array_remove_index(self->order, index);
		if (self->cursor >= self->order->len)
			self->cursor = 0;
		g_hash_table_remove(self->bots, account);
		self->stats.left++;
	}
	g_hash_table_remove(self->people, account);
	g_hash_table_remove(self->bodies, account);
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

/*
 * report_vitals:
 * The gaps unit: a bot in a group tells it its vitals as a client does
 * (the party frames' health, magicka and fatigue bars): health and
 * magicka from its realm character, fatigue from its body (a body
 * without fatigue shows a full bar), level from the character.
 */
static void
report_vitals(LfServerBots *self)
{
	guint i;

	for (i = 0; i < self->order->len; i++) {
		g_autoptr(GVariant) payload = NULL;
		LfServerVitals vitals;
		LfEntity *body;
		Bot *bot;
		guint32 fatigue;
		guint32 max_fatigue;

		bot = (Bot *)g_ptr_array_index(self->order, i);
		if (lf_server_groups_get_leader(lf_server_get_groups(self->server), bot->account) == NULL ||
		    !lf_server_world_get_vitals(lf_server_get_world(self->server), bot->account, &vitals))
			continue;
		body = bot->actor != NULL ? LF_ENTITY(lf_server_actor_get_body(bot->actor)) : NULL;
		max_fatigue = body != NULL ? (guint32)MAX(lf_entity_get_max_fatigue(body), 0) : 0;
		fatigue = body != NULL ? (guint32)MAX(lf_entity_get_fatigue(body), 0) : 0;
		if (max_fatigue == 0)
			max_fatigue = fatigue = 1;
		payload = g_variant_ref_sink(g_variant_new("(uuuuuuu)",
		                                           MIN(vitals.health, vitals.max_health),
		                                           MIN(vitals.max_health, (guint32)LF_PARTY_MAX_VITAL),
		                                           MIN(vitals.magicka, vitals.max_magicka),
		                                           MIN(vitals.max_magicka, (guint32)LF_PARTY_MAX_VITAL),
		                                           MIN(fatigue, max_fatigue),
		                                           MIN(max_fatigue, (guint32)LF_PARTY_MAX_VITAL),
		                                           (guint32)CLAMP(vitals.level, 1u, 1000u)));
		lf_server_groups_handle(lf_server_get_groups(self->server), bot->account, LF_ONLINE_OPCODE_VITALS,
		                        payload);
	}
}

void
lf_server_bots_tick(
	LfServerBots *self,
	gdouble       step
){
	g_autoptr(GHashTable) rooms = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gint64 started;
	gint64 spent;
	guint budget;
	guint visited;
	guint i;

	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	if (!enabled(self) && self->order->len == 0)
		return;
	started = g_get_monotonic_time();
	self->tick++;
	self->clock += step;

	/* --- the first tick: the crews, and their check on the realm clock --- */
	if (!self->started) {
		self->started = TRUE;
		if (enabled(self)) {
			lf_server_world_schedule(lf_server_get_world(self->server), LF_SERVER_BOTS_FILL_EVENT,
			                         lf_server_config_get_bots_fill_period(config(self)), 0, FALSE);
			lf_server_bots_fill_rooms(self);
		}
	}
	answer_pending(self);

	/* --- the rooms the bots are in, mirrored; the others forgotten --- */
	rooms = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < self->order->len; i++) {
		const gchar *room;

		room = lf_server_get_player_room(self->server, ((Bot *)g_ptr_array_index(self->order, i))->account);
		if (room != NULL && !g_hash_table_contains(rooms, room)) {
			g_hash_table_add(rooms, (gpointer)room);
			mirror_sync(self, mirror_get(self, room));
		}
	}
	g_hash_table_iter_init(&iter, self->mirrors);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (!g_hash_table_contains(rooms, key))
			g_hash_table_iter_remove(&iter);

	/* --- the parties and the balance --- */
	if (self->clock >= self->party_at) {
		self->party_at = self->clock + PARTY_EVERY;
		refresh_parties(self);
		report_vitals(self);
	}
	if (self->clock >= self->balance_at) {
		self->balance_at = self->clock + BALANCE_EVERY;
		balance(self);
	}

	/* --- every bot steps; the thinking within the budget, round robin --- */
	for (i = 0; i < self->order->len; i++)
		lf_bot_step(((Bot *)g_ptr_array_index(self->order, i))->bot, step);
	budget = lf_server_config_get_bots_thinks_per_tick(config(self));
	for (visited = 0; visited < self->order->len && budget > 0; visited++) {
		Bot *bot;

		if (self->cursor >= self->order->len)
			self->cursor = 0;
		bot = (Bot *)g_ptr_array_index(self->order, self->cursor);
		self->cursor++;
		if (!lf_bot_wants_think(bot->bot))
			continue;
		lf_bot_think(bot->bot);
		self->stats.thinks++;
		budget--;
	}

	/* --- the bots' share of the tick --- */
	spent = g_get_monotonic_time() - started;
	self->stats.ticks++;
	self->stats.tick_us_last = spent;
	self->stats.tick_us_total += spent;
	self->stats.tick_us_max = MAX(self->stats.tick_us_max, spent);
	if (self->clock >= self->report_at) {
		if (self->report_at > 0.0 && self->order->len > 0)
			g_message("online server: %u bots in %u rooms: %" G_GUINT64_FORMAT " kills, %" G_GUINT64_FORMAT
			          " deaths, %" G_GUINT64_FORMAT " requests (%" G_GUINT64_FORMAT " refused), %.0f us "
			          "per tick", self->order->len, g_hash_table_size(self->mirrors), self->stats.kills,
			          self->stats.deaths, self->stats.requests, self->stats.refusals,
			          (gdouble)self->stats.tick_us_total / (gdouble)MAX(self->stats.ticks, 1));
		self->report_at = self->clock + REPORT_EVERY;
	}
}

void
lf_server_bots_advance(
	LfServerBots *self,
	gdouble       seconds
){
	gint64 left;

	g_return_if_fail(LF_IS_SERVER_BOTS(self));

	/* the realm's fixed ticks: the world, the groups, then the bots */
	left = (gint64)(seconds * G_USEC_PER_SEC);
	while (left > 0) {
		gint64 tick;

		tick = MIN(left, (gint64)(G_USEC_PER_SEC / 20));
		lf_server_world_advance(lf_server_get_world(self->server), (gdouble)tick / (gdouble)G_USEC_PER_SEC);
		lf_server_groups_tick(lf_server_get_groups(self->server));
		lf_server_bots_tick(self, (gdouble)tick / (gdouble)G_USEC_PER_SEC);
		/* U19.2: duels, queues and matches */
		lf_server_pvp_tick(lf_server_get_pvp(self->server), (gdouble)tick / (gdouble)G_USEC_PER_SEC);
		left -= tick;
	}
}

/* ------------------------------------------------------------------ */
/* Reading                                                            */

guint
lf_server_bots_get_count(LfServerBots *self)
{
	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), 0);
	return g_hash_table_size(self->bots);
}

GPtrArray *
lf_server_bots_list(LfServerBots *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);

	out = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < self->order->len; i++)
		g_ptr_array_add(out, g_strdup(((Bot *)g_ptr_array_index(self->order, i))->account));
	return out;
}

LfBot *
lf_server_bots_get_bot(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	bot = bot_get(self, account);
	return bot != NULL ? bot->bot : NULL;
}

LfServerActor *
lf_server_bots_get_actor(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	bot = bot_get(self, account);
	return bot != NULL ? bot->actor : NULL;
}

const gchar *
lf_server_bots_get_owner(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	bot = bot_get(self, account);
	return bot != NULL ? bot->owner : NULL;
}

const gchar *
lf_server_bots_get_crew_room(
	LfServerBots *self,
	const gchar  *account
){
	Bot *bot;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), NULL);
	bot = bot_get(self, account);
	return bot != NULL ? bot->crew : NULL;
}

void
lf_server_bots_get_stats(
	LfServerBots      *self,
	LfServerBotsStats *out_stats
){
	g_return_if_fail(LF_IS_SERVER_BOTS(self));
	g_return_if_fail(out_stats != NULL);

	*out_stats = self->stats;
	out_stats->bots = g_hash_table_size(self->bots);
	out_stats->mirrored_rooms = g_hash_table_size(self->mirrors);
}

/* one body against the server: TRUE when they agree */
static gboolean
check_player(
	LfServerBots  *self,
	LfServerBody  *body,
	GError       **error
){
	LfServerVitals vitals;
	const gchar *account;
	gdouble at[3];
	gfloat feet[3];

	account = lf_server_body_get_account(body);
	if (!lf_server_get_player_position(self->server, account, at) ||
	    !lf_server_world_get_vitals(lf_server_get_world(self->server), account, &vitals))
		return TRUE;
	lf_entity_get_position(LF_ENTITY(body), feet);
	if (fabs(feet[0] - at[0]) > 1e-3 || fabs(feet[1] - at[1]) > 1e-3 || fabs(feet[2] - at[2]) > 1e-3) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s stands elsewhere in the mirror", account);
		return FALSE;
	}
	if (vitals.dead != lf_entity_is_dead(LF_ENTITY(body)) ||
	    (!vitals.dead && (gint)vitals.health != lf_entity_get_health(LF_ENTITY(body)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: health %u (%s) on the server, %d (%s) mirrored",
		            account, vitals.health, vitals.dead ? "dead" : "alive",
		            lf_entity_get_health(LF_ENTITY(body)),
		            lf_entity_is_dead(LF_ENTITY(body)) ? "dead" : "alive");
		return FALSE;
	}
	return TRUE;
}

typedef struct {
	Mirror     *mirror;
	GHashTable *bodies;
	GError     *error;
} FoeCheck;

static void
check_foe(
	const LfServerFoeView *view,
	gpointer               user_data
){
	FoeCheck *check;
	LfServerBody *body;
	LfEntity *target;
	gfloat feet[3];
	guint64 key;

	check = (FoeCheck *)user_data;
	if (check->error != NULL)
		return;
	key = view->entity;
	body = (LfServerBody *)g_hash_table_lookup(check->mirror->foes, &key);
	if (body == NULL) {
		g_set_error(&check->error, LF_ERROR, LF_ERROR_INVALID_DATA, "foe %s of %s is not mirrored",
		            view->name, check->mirror->key);
		return;
	}
	lf_entity_get_position(LF_ENTITY(body), feet);
	if (fabs(feet[0] - view->pos[0]) > 1e-3 || fabs(feet[2] - view->pos[2]) > 1e-3 ||
	    view->alive == lf_entity_is_dead(LF_ENTITY(body)) ||
	    (view->alive && (gint)view->health != lf_entity_get_health(LF_ENTITY(body)))) {
		g_set_error(&check->error, LF_ERROR, LF_ERROR_INVALID_DATA, "foe %s of %s differs from the mirror",
		            view->name, check->mirror->key);
		return;
	}
	target = lf_server_body_get_target(body);
	if (view->alive && g_strcmp0(view->target, target != NULL && LF_IS_SERVER_BODY(target)
	                                           ? lf_server_body_get_account(LF_SERVER_BODY(target))
	                                           : NULL) != 0)
		g_set_error(&check->error, LF_ERROR, LF_ERROR_INVALID_DATA, "foe %s of %s fights someone else",
		            view->name, check->mirror->key);
}

gboolean
lf_server_bots_check_mirror(
	LfServerBots  *self,
	GError       **error
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERVER_BOTS(self), FALSE);

	g_hash_table_iter_init(&iter, self->mirrors);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Mirror *mirror;
		FoeCheck check;
		guint i;

		mirror = (Mirror *)value;
		for (i = 0; i < mirror->players->len; i++)
			if (!check_player(self, (LfServerBody *)g_ptr_array_index(mirror->players, i), error))
				return FALSE;
		check.mirror = mirror;
		check.bodies = self->bodies;
		check.error = NULL;
		lf_server_world_foreach_foe(lf_server_get_world(self->server), mirror->key, check_foe, &check);
		if (check.error != NULL) {
			g_propagate_error(error, check.error);
			return FALSE;
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_bots_dispose(GObject *object)
{
	LfServerBots *self;

	self = LF_SERVER_BOTS(object);
	/* the brains first: they hold the parties and the actors */
	if (self->order != NULL)
		g_ptr_array_set_size(self->order, 0);
	if (self->bots != NULL)
		g_hash_table_remove_all(self->bots);
	if (self->parties != NULL)
		g_hash_table_remove_all(self->parties);
	if (self->people != NULL)
		g_hash_table_remove_all(self->people);
	if (self->mirrors != NULL)
		g_hash_table_remove_all(self->mirrors);
	if (self->bodies != NULL)
		g_hash_table_remove_all(self->bodies);
	G_OBJECT_CLASS(lf_server_bots_parent_class)->dispose(object);
}

static void
lf_server_bots_finalize(GObject *object)
{
	LfServerBots *self;

	self = LF_SERVER_BOTS(object);
	g_ptr_array_unref(self->order);
	g_hash_table_unref(self->bots);
	g_hash_table_unref(self->parties);
	g_hash_table_unref(self->allies);
	g_hash_table_unref(self->people);
	g_hash_table_unref(self->mirrors);
	g_hash_table_unref(self->bodies);
	g_ptr_array_unref(self->pending);
	G_OBJECT_CLASS(lf_server_bots_parent_class)->finalize(object);
}

static void
lf_server_bots_class_init(LfServerBotsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_bots_dispose;
	object_class->finalize = lf_server_bots_finalize;

	/* LfServerBots::chat (account, name, line) */
	signals[SIGNAL_CHAT] = g_signal_new("chat", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
		NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
	/* LfServerBots::joined (account) */
	signals[SIGNAL_JOINED] = g_signal_new("joined", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	/* LfServerBots::left (account, reason) */
	signals[SIGNAL_LEFT] = g_signal_new("left", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
		NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

static void
lf_server_bots_init(LfServerBots *self)
{
	self->bots = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, bot_free);
	self->order = g_ptr_array_new();
	self->bodies = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->people = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->parties = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->allies = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	self->mirrors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, mirror_free);
	self->pending = g_ptr_array_new_with_free_func(pending_free);
}

LfServerBots *
lf_server_bots_new(LfServer *server)
{
	LfServerBots *self;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerBots *)g_object_new(LF_TYPE_SERVER_BOTS, NULL);
	self->server = server;
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self, (GConnectFlags)0);
	g_signal_connect_object(server, "bot-message", G_CALLBACK(on_bot_message), self, (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_world(server), "event-due", G_CALLBACK(on_event_due), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_world(server), "foe-died", G_CALLBACK(on_foe_died), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_world(server), "player-died", G_CALLBACK(on_player_died), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_world(server), "travelled", G_CALLBACK(on_travelled), self,
	                        (GConnectFlags)0);
	return self;
}
