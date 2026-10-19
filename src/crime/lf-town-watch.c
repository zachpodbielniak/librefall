/*
 * lf-town-watch.c - the town watch fighting monsters in town (M12, U12.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from the behaviour description of Daggerfall Online's
 * systems/town/townWatch.js (MIT, Copyright (c) 2026 Lattymoy; recorded
 * in docs/licenses.org), on Daggerfall Unity's own pieces: the guards'
 * places of PlayerEntity.SpawnCityGuards (lf_npc_manager_spawn_
 * defenders_private()), the witnessed-crime arrival countdown
 * (Random.Range(5, 11) seconds) and EnemySenses' targeting (a defender
 * and a hostile monster target each other, lf_enemy_is_watch_foe()).
 *
 * What is ours: the roster (a town fields LF_TOWN_WATCH_ROSTER guards;
 * a fallen guard's place returns after LF_TOWN_WATCH_RESPAWN_MINUTES
 * game minutes), the call radius around the player, and the reputation
 * a player helping the watch earns with the region's people.
 *
 * Nothing is saved here: the defenders are enemies (their flag rides
 * the enemy record), the roster and the incident are a town visit's.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"
#include "entity/lf-entity-private.h"

#include <math.h>

#define WATCH_DATA_KEY   "lf-town-watch"
#define WATCH_HOOK_OWNER "town-watch"

/* Daggerfall Unity's witnessed-crime countdown, seconds [min, max) */
#define RESPONSE_MIN (5)
#define RESPONSE_MAX (11)

/* guards per call [min, max) */
#define CALL_MIN (2)
#define CALL_MAX (5)

/* no town */
#define NO_TOWN (-1)

struct _LfTownWatch {
	GObject      parent_instance;

	LfSession   *session;      /* weak */
	LfConfig    *config;       /* owned */
	LfHookBus   *hooks;        /* owned, nullable */
	gchar       *owner;        /* hook owner */

	/* --- the town being watched --- */
	gint         town;         /* map pixel key, NO_TOWN */
	gint         region;
	GHashTable  *fallen;       /* town key -> GArray of gint64 (owned) */
	GArray      *returns;      /* the town's array of fallen (or none's): the game
	                            * second each fallen guard's place returns */

	/* --- the incident --- */
	gboolean     counting;     /* the countdown runs */
	gdouble      countdown;    /* seconds before the guards arrive */
	gdouble      quiet;        /* seconds without a threat */
	guint        waves;        /* calls answered this incident */

	/* --- the player's help --- */
	GHashTable  *hurt;         /* load ids of threats the player hurt */
	gint         rep_day;      /* the game day of rep_today */
	gint         rep_today;    /* reputation gained in region rep_region today */
	gint         rep_region;

	/* --- counters --- */
	guint        calls;
	guint        helped;
};

G_DEFINE_FINAL_TYPE(LfTownWatch, lf_town_watch, G_TYPE_OBJECT)

enum {
	SIGNAL_CALLED,
	SIGNAL_HELPED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static gboolean
config_enabled(LfTownWatch *self)
{
	gboolean on;

	on = FALSE;
	g_object_get(self->config, "ai-town-watch", &on, NULL);
	return on;
}

/* the game clock in whole seconds, 0 without one */
static gint64
game_seconds(LfTownWatch *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? (gint64)lf_world_time_to_seconds(clock) : 0;
}

/* G9: ai.town-watch-indoors */
static gboolean
indoors_enabled(LfTownWatch *self)
{
	gboolean on;

	on = FALSE;
	g_object_get(self->config, "ai-town-watch-indoors", &on, NULL);
	return on;
}

/* G9: a building of a town the watch comes into (the crime response's
 * rule: a shop, a tavern or a house) */
static gboolean
watch_enters_building(LfWorld *world)
{
	LfBuildingKey key;
	gint type;

	if (!lf_world_get_interior(world, &key, &type))
		return FALSE;
	return lf_npc_building_is_shop(type) || type == LF_BUILDING_TYPE_TAVERN ||
	       (type >= LF_BUILDING_TYPE_HOUSE1 && type <= LF_BUILDING_TYPE_HOUSE6);
}

/* the player's town (map pixel key) when outside in one, or (G9, with
 * ai.town-watch-indoors) inside one of its shops, taverns or houses;
 * else NO_TOWN */
static gint
current_town(LfTownWatch *self)
{
	LfWorld *world;
	gint x;
	gint y;

	if (self->session == NULL)
		return NO_TOWN;
	world = lf_session_get_world(self->session);
	if (world == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return NO_TOWN;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_crime_is_player_in_town(self->session, TRUE, TRUE))
		return y * 1000 + x;
	if (lf_world_get_space(world) == LF_SPACE_INTERIOR && indoors_enabled(self) &&
	    lf_crime_is_player_in_town(self->session, FALSE, FALSE) && watch_enters_building(world))
		return y * 1000 + x;
	return NO_TOWN;
}

/* G9: a foe a quest of the player's spawned: the player's business, so
 * the watch neither answers nor targets it (marked on the enemy for the
 * enemy AI's watch rule, lf_enemy_is_watch_foe()) */
static gboolean
is_quest_foe(
	LfTownWatch *self,
	LfEntity    *entity
){
	LfQuestSessionWorld *quests;

	if (lf_enemy_is_quest_foe(LF_ENEMY(entity)))
		return TRUE;
	quests = self->session != NULL ? lf_session_get_quest_world(self->session) : NULL;
	if (quests == NULL || !lf_quest_session_world_find_foe(quests, lf_entity_get_load_id(entity), NULL, NULL))
		return FALSE;
	lf_enemy_set_quest_foe(LF_ENEMY(entity), TRUE);
	return TRUE;
}

static gboolean
is_defender(LfEntity *entity)
{
	return entity != NULL && LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
	       lf_enemy_is_defender(LF_ENEMY(entity));
}

/* the session's living defenders, (transfer container) */
static GPtrArray *
collect_defenders(LfTownWatch *self)
{
	LfEntityManager *entities;
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new();
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (entities == NULL)
		return out;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;

		e = lf_entity_manager_get_entity(entities, i);
		if (is_defender(e))
			g_ptr_array_add(out, e);
	}
	return out;
}

/* a living hostile monster the watch answers (no town check); never a
 * quest's foe (G9) */
static gboolean
is_monster(
	LfTownWatch *self,
	LfEntity    *entity
){
	LfMobileTeam team;

	if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
		return FALSE;
	if (!lf_enemy_is_hostile(LF_ENEMY(entity)) || lf_enemy_is_defender(LF_ENEMY(entity)))
		return FALSE;
	team = lf_entity_get_team(entity);
	if (team == LF_MOBILE_TEAM_CITY_WATCH || team == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;
	return !is_quest_foe(self, entity);
}

/* drops the roster's places whose time has come */
static void
expire_returns(LfTownWatch *self)
{
	gint64 now;
	guint i;

	now = game_seconds(self);
	for (i = self->returns->len; i > 0; i--)
		if (g_array_index(self->returns, gint64, i - 1) <= now)
			g_array_remove_index(self->returns, i - 1);
}

/* a new town (or none): its own roster (the fallen are remembered per
 * town until a load or a new game) and no incident */
static void
enter_town(
	LfTownWatch *self,
	gint         town
){
	GArray *returns;

	self->town = town;
	self->region = town != NO_TOWN && self->session != NULL
	               ? lf_crime_get_player_region(self->session) : -1;
	returns = (GArray *)g_hash_table_lookup(self->fallen, GINT_TO_POINTER(town));
	if (returns == NULL) {
		returns = g_array_new(FALSE, FALSE, sizeof(gint64));
		g_hash_table_insert(self->fallen, GINT_TO_POINTER(town), returns);
	}
	self->returns = returns;
	g_hash_table_remove_all(self->hurt);
	self->counting = FALSE;
	self->countdown = 0.0;
	self->quiet = 0.0;
	self->waves = 0;
}

/*
 * enlist:
 * A crime in town: the defenders become the ordinary watch on the spot,
 * hostile and hunting the player (Daggerfall Online's rule).
 */
static void
enlist(LfTownWatch *self)
{
	g_autoptr(GPtrArray) defenders = NULL;
	LfPlayer *player;
	guint i;

	defenders = collect_defenders(self);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	for (i = 0; i < defenders->len; i++) {
		LfEnemy *guard;

		guard = LF_ENEMY(g_ptr_array_index(defenders, i));
		lf_enemy_set_defender(guard, FALSE);
		lf_enemy_set_hostile(guard, TRUE);
		if (player != NULL && lf_enemy_get_ai(guard) != NULL)
			lf_enemy_ai_respond_private(lf_enemy_get_ai(guard), LF_ENTITY(player));
	}
	self->counting = FALSE;
	self->waves = 0;
}

/* the nearest threat to @feet, NULL without; @in_radius: only within the call radius of @feet */
static LfEntity *
nearest_threat(
	LfTownWatch  *self,
	const gfloat *feet,
	gboolean      in_radius
){
	LfEntityManager *entities;
	LfEntity *best;
	gfloat best_d;
	guint i;

	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return NULL;
	best = NULL;
	best_d = G_MAXFLOAT;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;
		gfloat at[3];
		gfloat d;

		e = lf_entity_manager_get_entity(entities, i);
		if (!is_monster(self, e))
			continue;
		lf_entity_get_position(e, at);
		d = lf_entity_distance(feet, at);
		if (in_radius && d > LF_TOWN_WATCH_CALL_RADIUS)
			continue;
		if (d < best_d) {
			best_d = d;
			best = e;
		}
	}
	return best;
}

/* a defender fighting a monster keeps the town from being quiet */
static gboolean
any_engaged(
	LfTownWatch *self,
	GPtrArray   *defenders
)
{
	guint i;

	for (i = 0; i < defenders->len; i++) {
		LfEnemyAi *ai;

		ai = lf_enemy_get_ai(LF_ENEMY(g_ptr_array_index(defenders, i)));
		if (ai != NULL && is_monster(self, lf_enemy_ai_get_target(ai)))
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the player's help                                                   */
/* ------------------------------------------------------------------ */

/*
 * reward:
 * The region's people think better of the player: +1 for each monster
 * the player helped kill, at most LF_TOWN_WATCH_REPUTATION_PER_DAY a
 * game day in one region (no propagation: the town's own people).
 */
static void
reward(LfTownWatch *self)
{
	LfFactionTable *factions;
	LfWorldTime *clock;
	gint faction;
	gint day;
	gint delta;

	self->helped++;
	factions = lf_session_get_factions(self->session);
	clock = lf_session_get_world_time(self->session);
	faction = factions != NULL && self->region >= 0
	          ? lf_faction_table_get_region_faction(factions, self->region) : -1;
	delta = 0;
	if (faction >= 0) {
		day = clock != NULL ? (gint)(lf_world_time_to_seconds(clock) / 86400) : 0;
		if (day != self->rep_day || self->region != self->rep_region) {
			self->rep_day = day;
			self->rep_region = self->region;
			self->rep_today = 0;
		}
		delta = MIN(LF_TOWN_WATCH_REPUTATION, LF_TOWN_WATCH_REPUTATION_PER_DAY - self->rep_today);
		if (delta > 0) {
			lf_faction_table_change_reputation(factions, faction, delta, FALSE, "town-watch");
			self->rep_today += delta;
		} else {
			delta = 0;
		}
	}
	g_debug("town watch: the player helped (region %d, faction %d, %+d)", self->region, faction, delta);
	g_signal_emit(self, signals[SIGNAL_HELPED], 0, self->region, delta);
}

/* the player hurt a threat in town: remembered for its death */
static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTownWatch *self;
	GObject *subject;

	self = LF_TOWN_WATCH(user_data);
	if (self->session == NULL || !config_enabled(self) ||
	    lf_hook_event_get_int(event, "attacker-load-id", -1) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENTITY(subject) ||
	    !lf_town_watch_is_threat(self, LF_ENTITY(subject)))
		return FALSE;
	g_hash_table_add(self->hurt, GSIZE_TO_POINTER((gsize)lf_entity_get_load_id(LF_ENTITY(subject))));
	return FALSE;
}

/* a fallen defender's place, a hurt monster's reward */
static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTownWatch *self;
	GObject *subject;
	LfEntity *entity;
	gpointer key;

	self = LF_TOWN_WATCH(user_data);
	if (self->session == NULL)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENEMY(subject))
		return FALSE;
	entity = LF_ENTITY(subject);

	/* --- a defender fell: the roster's place returns later --- */
	if (lf_enemy_is_defender(LF_ENEMY(entity))) {
		gint64 at;

		at = game_seconds(self) + (gint64)LF_TOWN_WATCH_RESPAWN_MINUTES * 60;
		g_array_append_val(self->returns, at);
		g_debug("town watch: a defender fell (%u fallen)", self->returns->len);
		return FALSE;
	}

	/* --- a monster the player hurt died in town --- */
	key = GSIZE_TO_POINTER((gsize)lf_entity_get_load_id(entity));
	if (g_hash_table_remove(self->hurt, key) && config_enabled(self) && self->town != NO_TOWN)
		reward(self);
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_town_watch_update(LF_TOWN_WATCH(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/*
 * The M13 integration's seam with U13.6: a raiding party of the living
 * world reached a town.  With ai.town-watch the town's watch turns out
 * for it: %LF_TOWN_WATCH_ROSTER guards, each worth
 * %LF_TOWN_WATCH_RAID_STRENGTH of the raid's defenders (the town's
 * fallen guards are only counted for the town the player is in).
 */
static gboolean
on_raid_defend(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTownWatch *self;
	gint guards;

	self = LF_TOWN_WATCH(user_data);
	if (!config_enabled(self))
		return FALSE;
	guards = LF_TOWN_WATCH_ROSTER;
	if (self->town != NO_TOWN && current_town(self) == self->town) {
		expire_returns(self);
		guards = MAX(0, guards - (gint)self->returns->len);
	}
	lf_hook_event_set_int(event, "defenders",
	                      lf_hook_event_get_int(event, "defenders", 0) + guards * LF_TOWN_WATCH_RAID_STRENGTH);
	return FALSE;
}

/* a new space: the incident ends (the defenders stay with their space) */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	enter_town(LF_TOWN_WATCH(user_data), NO_TOWN);
	return FALSE;
}

/* a load or a new game: every town's roster is full again */
static gboolean
on_forget(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTownWatch *self;

	(void)event;
	self = LF_TOWN_WATCH(user_data);
	self->returns = NULL;
	g_hash_table_remove_all(self->fallen);
	enter_town(self, NO_TOWN);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* GObject                                                             */
/* ------------------------------------------------------------------ */

static void
lf_town_watch_dispose(GObject *object)
{
	LfTownWatch *self;

	self = LF_TOWN_WATCH(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	g_clear_pointer(&self->owner, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_town_watch_parent_class)->dispose(object);
}

static void
lf_town_watch_finalize(GObject *object)
{
	LfTownWatch *self;

	self = LF_TOWN_WATCH(object);
	g_hash_table_unref(self->fallen);
	g_hash_table_unref(self->hurt);
	G_OBJECT_CLASS(lf_town_watch_parent_class)->finalize(object);
}

static void
lf_town_watch_class_init(LfTownWatchClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_town_watch_dispose;
	object_class->finalize = lf_town_watch_finalize;

	/**
	 * LfTownWatch::called:
	 * @self: the watch
	 * @monster: (type LfEntity): the monster the guards answered
	 * @count: the guards who came
	 *
	 * Guards answered a call (after %LF_HOOK_WATCH_CALLED).
	 */
	signals[SIGNAL_CALLED] = g_signal_new("called", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                      LF_TYPE_ENTITY, G_TYPE_UINT);

	/**
	 * LfTownWatch::helped:
	 * @self: the watch
	 * @region: the town's region
	 * @delta: the reputation gained (0 past the day's cap or without a
	 *   regional faction)
	 *
	 * A monster the player hurt died in town.
	 */
	signals[SIGNAL_HELPED] = g_signal_new("helped", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                      G_TYPE_INT, G_TYPE_INT);
}

static void
lf_town_watch_init(LfTownWatch *self)
{
	self->fallen = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                     (GDestroyNotify)g_array_unref);
	self->hurt = g_hash_table_new(g_direct_hash, g_direct_equal);
	enter_town(self, NO_TOWN);
	self->rep_day = -1;
	self->rep_region = -1;
}

/* ------------------------------------------------------------------ */
/* public                                                              */
/* ------------------------------------------------------------------ */

LfTownWatch *
lf_town_watch_attach(LfSession *session)
{
	LfTownWatch *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_town_watch_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfTownWatch *)g_object_new(LF_TYPE_TOWN_WATCH, NULL);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), WATCH_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", WATCH_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE_APPLIED, self->owner,
		                         on_damage_applied, self, NULL, LF_HOOK_PRIORITY_LATE);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED, self->owner, on_entity_died,
		                         self, NULL, LF_HOOK_PRIORITY_LATE);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, self->owner, on_space_changed,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner, on_forget, self, NULL, 0);
		/* M13 integration: the watch defends against the living world's
		 * raids (U13.6's raid-defend seam) */
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_RAID_DEFEND, self->owner, on_raid_defend, self,
		                         NULL, LF_HOOK_PRIORITY_EARLY);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_forget, self,
		                         NULL, 0);
	}
	return self;
}

LfTownWatch *
lf_town_watch_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfTownWatch *)g_object_get_data(G_OBJECT(session), WATCH_DATA_KEY);
}

gboolean
lf_town_watch_is_enabled(LfTownWatch *self)
{
	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), FALSE);

	return config_enabled(self);
}

gboolean
lf_town_watch_is_threat(
	LfTownWatch *self,
	LfEntity    *entity
){
	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(entity), FALSE);

	return is_monster(self, entity) && current_town(self) != NO_TOWN;
}

/*
 * lf_town_watch_call:
 * Two to four guards (the session's seeded source), at most the
 * roster's free places and the defenders' cap, then the hook and the
 * signal.
 */
guint
lf_town_watch_call(
	LfTownWatch  *self,
	LfEntity     *monster,
	GError      **error
){
	g_autoptr(GPtrArray) arrived = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	LfNpcManager *npcs;
	guint wanted;
	guint spawned;
	guint out;
	guint free_places;

	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);
	g_return_val_if_fail(LF_IS_ENTITY(monster), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (self->session == NULL || !config_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the town watch is off (ai.town-watch)");
		return 0;
	}
	if (!lf_town_watch_is_threat(self, monster)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the town watch answers hostile monsters in town only");
		return 0;
	}
	if (current_town(self) != self->town)
		enter_town(self, current_town(self));
	expire_returns(self);

	/* --- how many come --- */
	{
		g_autoptr(GPtrArray) defenders = NULL;

		defenders = collect_defenders(self);
		out = defenders->len;
	}
	free_places = lf_town_watch_get_available(self);
	wanted = (guint)lf_session_random_int_range(self->session, CALL_MIN, CALL_MAX);
	wanted = MIN(wanted, free_places);
	wanted = MIN(wanted, out < LF_TOWN_WATCH_MAX_DEFENDERS ? LF_TOWN_WATCH_MAX_DEFENDERS - out : 0);
	if (wanted == 0)
		return 0;

	/* --- they come from nearby --- */
	npcs = lf_session_get_npcs(self->session);
	if (npcs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no town watch without the townsfolk");
		return 0;
	}
	arrived = g_ptr_array_new();
	spawned = lf_npc_manager_spawn_defenders_private(npcs, self->session, monster, wanted,
	                                                 LF_TOWN_WATCH_CALL_RADIUS, arrived, &local);
	if (spawned == 0) {
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		return 0;
	}
	self->calls++;
	self->quiet = 0.0;

	/* --- announce --- */
	event = lf_hook_event_new(LF_HOOK_WATCH_CALLED);
	lf_hook_event_set_subject(event, G_OBJECT(monster));
	lf_hook_event_set_int(event, "monster-load-id", (gint64)lf_entity_get_load_id(monster));
	lf_hook_event_set_int(event, "guards", (gint64)spawned);
	lf_hook_event_set_int(event, "region", self->region);
	lf_hook_event_set_int(event, "wave", (gint64)self->waves + 1);
	lf_hook_event_set_int(event, "fallen", (gint64)self->returns->len);
	if (self->hooks != NULL)
		lf_hook_bus_emit(self->hooks, event);
	g_debug("town watch: %u guard(s) answer %s", spawned, lf_entity_get_name(monster));
	/* G9: the guards' "Halt!" where the first of them stands (the HUD's
	 * line is the presentation's, on LfTownWatch::called) */
	if (arrived->len > 0) {
		gfloat at[3];
		gint clip;

		lf_entity_get_position(LF_ENTITY(g_ptr_array_index(arrived, 0)), at);
		at[1] += 1.6f;
		clip = lf_sound_clip_from_name(LF_TOWN_WATCH_CALL_SOUND);
		if (clip != LF_SOUND_CLIP_NONE)
			lf_session_play_sound(self->session, clip, at, 1.0f);
	}
	g_signal_emit(self, signals[SIGNAL_CALLED], 0, monster, spawned);
	return spawned;
}

/*
 * lf_town_watch_update:
 * Off or out of town the defenders leave; a crime enlists them; else a
 * threat near the player starts the countdown, which ends in a call
 * (at most LF_TOWN_WATCH_MAX_WAVES an incident), idle defenders go for
 * the nearest threat, and quiet time sends them away.
 */
void
lf_town_watch_update(
	LfTownWatch *self,
	gdouble      delta
){
	g_autoptr(GPtrArray) defenders = NULL;
	LfCrimeSystem *crime;
	LfEntity *threat;
	gfloat feet[3];
	gint town;
	guint i;

	g_return_if_fail(LF_IS_TOWN_WATCH(self));

	if (self->session == NULL)
		return;
	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	/* --- off, or not outside in a town: nobody defends (off, the town
	 * is not even looked up: a plain run pays one entity scan) --- */
	town = config_enabled(self) ? current_town(self) : NO_TOWN;
	if (town == NO_TOWN) {
		if (lf_town_watch_get_defender_count(self) > 0)
			lf_town_watch_dismiss(self);
		if (town != self->town)
			enter_town(self, town);
		return;
	}
	if (town != self->town)
		enter_town(self, town);
	expire_returns(self);

	/* --- a crime: the defenders are the ordinary watch now --- */
	crime = lf_session_get_crime(self->session);
	if (crime != NULL && lf_crime_system_get_crime(crime) != LF_CRIME_NONE) {
		enlist(self);
		return;
	}

	/* --- the threats --- */
	lf_session_get_player_position(self->session, feet);
	threat = nearest_threat(self, feet, TRUE);
	defenders = collect_defenders(self);
	if (threat == NULL && !any_engaged(self, defenders)) {
		self->counting = FALSE;
		self->quiet += delta;
		if (self->quiet >= LF_TOWN_WATCH_QUIET_SECONDS) {
			if (defenders->len > 0)
				lf_town_watch_dismiss(self);
			self->waves = 0;
		}
		return;
	}
	self->quiet = 0.0;

	/* --- idle defenders go for the nearest threat --- */
	for (i = 0; i < defenders->len; i++) {
		LfEntity *guard;
		LfEnemyAi *ai;
		LfEntity *target;
		gfloat at[3];

		guard = LF_ENTITY(g_ptr_array_index(defenders, i));
		ai = lf_enemy_get_ai(LF_ENEMY(guard));
		if (ai == NULL || is_monster(self, lf_enemy_ai_get_target(ai)))
			continue;
		/* G9: a defender after a quest's foe lets it be */
		if (lf_enemy_ai_get_target(ai) != NULL && LF_IS_ENEMY(lf_enemy_ai_get_target(ai)) &&
		    is_quest_foe(self, lf_enemy_ai_get_target(ai)))
			lf_enemy_ai_set_target(ai, NULL);
		lf_entity_get_position(guard, at);
		target = nearest_threat(self, at, FALSE);
		if (target != NULL)
			lf_enemy_ai_respond_private(ai, target);
	}

	/* --- the call: the countdown, then the guards --- */
	if (threat == NULL || defenders->len > 0 || self->waves >= LF_TOWN_WATCH_MAX_WAVES)
		return;
	if (!self->counting) {
		self->counting = TRUE;
		self->countdown = (gdouble)lf_session_random_int_range(self->session, RESPONSE_MIN,
		                                                       RESPONSE_MAX);
		return;
	}
	self->countdown -= delta;
	if (self->countdown > 0.0)
		return;
	self->counting = FALSE;
	{
		g_autoptr(GError) error = NULL;

		if (lf_town_watch_call(self, threat, &error) > 0)
			self->waves++;
		else if (error != NULL)
			g_debug("town watch: no answer: %s", error->message);
	}
}

/* the defenders leave the active space; nothing is left behind */
void
lf_town_watch_dismiss(LfTownWatch *self)
{
	g_autoptr(GPtrArray) defenders = NULL;
	LfEntityManager *entities;
	guint i;

	g_return_if_fail(LF_IS_TOWN_WATCH(self));

	self->counting = FALSE;
	self->quiet = 0.0;
	self->waves = 0;
	if (self->session == NULL)
		return;
	entities = lf_session_get_entities(self->session);
	defenders = collect_defenders(self);
	for (i = 0; entities != NULL && i < defenders->len; i++)
		lf_entity_manager_remove(entities, LF_ENTITY(g_ptr_array_index(defenders, i)));
	if (defenders->len > 0)
		g_debug("town watch: %u defender(s) walk away", defenders->len);
}

guint
lf_town_watch_get_defender_count(LfTownWatch *self)
{
	g_autoptr(GPtrArray) defenders = NULL;

	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);

	defenders = collect_defenders(self);
	return defenders->len;
}

guint
lf_town_watch_get_fallen_count(LfTownWatch *self)
{
	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);

	expire_returns(self);
	return self->returns->len;
}

guint
lf_town_watch_get_available(LfTownWatch *self)
{
	guint busy;

	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);

	busy = lf_town_watch_get_fallen_count(self) + lf_town_watch_get_defender_count(self);
	return busy >= LF_TOWN_WATCH_ROSTER ? 0 : LF_TOWN_WATCH_ROSTER - busy;
}

guint
lf_town_watch_get_helped_count(LfTownWatch *self)
{
	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);

	return self->helped;
}

guint
lf_town_watch_get_call_count(LfTownWatch *self)
{
	g_return_val_if_fail(LF_IS_TOWN_WATCH(self), 0);

	return self->calls;
}
