/*
 * lf-encounters.c - random encounters: wandering monsters, rest and
 * travel interruptions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * RandomEncounters.ChooseRandomEnemy (the table choice; the window
 * choice is lf_enemy_catalog_pick_random_encounter()), PlayerEntity's
 * minute catch-up loop and IntermittentEnemySpawn, FormulaHelper's
 * RollRandomSpawn_* and the distances of GameObjectHelper's foe
 * spawner.  The encounter lists are data/tables/encounters.yaml, read
 * by #LfEnemyCatalog.  The travel ambush is librefall's own rule.  See
 * docs/travel/encounters.org and docs/licenses.org.
 */

#include "librefall.h"
#include "travel/lf-encounters.h"
#include "entity/lf-progression-private.h"

#include <math.h>
#include <string.h>

#define ENCOUNTERS_DATA_KEY "lf-encounters"
#define ENCOUNTERS_TICK_PRIORITY (110)

/* classic day boundaries of IntermittentEnemySpawn (minutes of the day) */
#define DAY_START_MINUTE (360)
#define DAY_END_MINUTE   (1080)
#define MINUTES_PER_DAY  (1440)

/* placement: directions tried and how far beyond the minimum to look */
#define SPAWN_DIRECTIONS (12)
#define SPAWN_EXTRA_RANGE (1.0f)
#define SPAWN_WALL_MARGIN (1.0f)
#define SPAWN_CHEST_HEIGHT (1.0f)
#define SPAWN_GROUND_PROBE (60.0f)

/* the location area's clearance around its blocks (ground tiles) */
#define LOCATION_CLEARANCE_TILES (2.0f)

typedef struct {
	LfEncounters *encounters;  /* weak */
	LfSession    *session;     /* weak */
} EncountersTick;

struct _LfEncounters {
	GObject     parent_instance;

	gboolean    enabled;
	gboolean    started;          /* last_minute is valid */
	guint32     last_minute;      /* classic minutes of the last update */
	guint       spawn_count;

	LfHookBus  *hooks;            /* the tick's bus (owned) */
	guint       tick_id;
};

enum {
	SIGNAL_SPAWNED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfEncounters, lf_encounters, G_TYPE_OBJECT)

static void
lf_encounters_dispose(GObject *object)
{
	LfEncounters *self;

	self = LF_ENCOUNTERS(object);
	if (self->tick_id != 0 && self->hooks != NULL)
		lf_hook_bus_disconnect(self->hooks, self->tick_id);
	self->tick_id = 0;
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_encounters_parent_class)->dispose(object);
}

static void
lf_encounters_class_init(LfEncountersClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_encounters_dispose;

	signals[SIGNAL_SPAWNED] = g_signal_new("spawned", G_TYPE_FROM_CLASS(klass),
	                                       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                       G_TYPE_NONE, 2, LF_TYPE_ENEMY, G_TYPE_INT);
}

static void
lf_encounters_init(LfEncounters *self)
{
	self->enabled = TRUE;
}

LfEncounters *
lf_encounters_new(void)
{
	return (LfEncounters *)g_object_new(LF_TYPE_ENCOUNTERS, NULL);
}

/* --- the session's encounters (interim, see the header) --- */

static void
encounters_tick_free(gpointer data)
{
	EncountersTick *tick;

	tick = (EncountersTick *)data;
	g_clear_weak_pointer(&tick->encounters);
	g_clear_weak_pointer(&tick->session);
	g_free(tick);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	EncountersTick *tick;

	tick = (EncountersTick *)user_data;
	if (tick->encounters != NULL && tick->session != NULL)
		lf_encounters_update(tick->encounters, tick->session,
		                     lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

LfEncounters *
lf_encounters_get_for_session(LfSession *session)
{
	LfEncounters *self;
	EncountersTick *tick;
	LfHookBus *hooks;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfEncounters *)g_object_get_data(G_OBJECT(session), ENCOUNTERS_DATA_KEY);
	if (self != NULL)
		return self;

	self = lf_encounters_new();
	g_object_set_data_full(G_OBJECT(session), ENCOUNTERS_DATA_KEY, self, g_object_unref);
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(hooks);
		tick = g_new0(EncountersTick, 1);
		g_set_weak_pointer(&tick->encounters, self);
		g_set_weak_pointer(&tick->session, session);
		self->tick_id = lf_hook_bus_connect(hooks, LF_HOOK_POST_UPDATE, on_post_update, tick,
		                                    encounters_tick_free, ENCOUNTERS_TICK_PRIORITY);
	}
	return self;
}

void
lf_encounters_set_enabled(
	LfEncounters *self,
	gboolean      enabled
){
	g_return_if_fail(LF_IS_ENCOUNTERS(self));

	self->enabled = enabled;
}

gboolean
lf_encounters_get_enabled(LfEncounters *self)
{
	g_return_val_if_fail(LF_IS_ENCOUNTERS(self), FALSE);

	return self->enabled;
}

guint
lf_encounters_get_spawn_count(LfEncounters *self)
{
	g_return_val_if_fail(LF_IS_ENCOUNTERS(self), 0);

	return self->spawn_count;
}

/* --- tables and rolls --- */

/*
 * outside_table:
 * The climate triples of ChooseRandomEnemy: @which is 0 for a location
 * area at night, 1 for the wilderness by day, 2 for the wilderness at
 * night.
 */
static gint
outside_table(
	gint world_climate,
	gint which
){
	gint first;

	switch (world_climate) {
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
		first = 20;
		break;
	case LF_CLIMATE_MOUNTAIN:
		first = 23;
		break;
	case LF_CLIMATE_RAINFOREST:
		first = 26;
		break;
	case LF_CLIMATE_SUBTROPICAL:
		first = 29;
		break;
	case LF_CLIMATE_SWAMP:
	case LF_CLIMATE_MOUNTAIN_WOODS:
	case LF_CLIMATE_WOODLANDS:
		first = 32;
		break;
	case LF_CLIMATE_HAUNTED_WOODLANDS:
		first = 35;
		break;
	default:
		/* the ocean and unknown climates: nothing */
		return -1;
	}
	return first + which;
}

gint
lf_encounters_choose_table(const LfEncounterContext *context)
{
	g_return_val_if_fail(context != NULL, -1);

	if (context->under_water)
		return LF_ENCOUNTERS_TABLE_UNDERWATER;

	switch (context->space) {
	case LF_SPACE_DUNGEON:
		if (context->dungeon_type < 0 || context->dungeon_type >= LF_ENCOUNTERS_TABLE_UNDERWATER)
			return -1;
		return context->dungeon_type;

	case LF_SPACE_INTERIOR:
		switch (context->building_type) {
		case LF_BUILDING_TYPE_GUILD_HALL:
			return 40;
		case LF_BUILDING_TYPE_TEMPLE:
			return 41;
		case LF_BUILDING_TYPE_PALACE:
		case LF_BUILDING_TYPE_HOUSE1:
			return 42;
		case LF_BUILDING_TYPE_HOUSE2:
			return 43;
		case LF_BUILDING_TYPE_HOUSE3:
			return 44;
		default:
			return 39;
		}

	case LF_SPACE_EXTERIOR:
		if (context->in_location_rect)
			return context->is_day ? -1 : outside_table(context->world_climate, 0);
		return outside_table(context->world_climate, context->is_day ? 1 : 2);

	case LF_SPACE_NONE:
	default:
		return -1;
	}
}

gint
lf_encounters_choose_enemy(
	LfEnemyCatalog *catalog,
	gint            table,
	gint            player_level,
	LfRandom       *random
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	if (table < 0)
		return -1;
	/* the catalog indexes its lists by table number; water is table 19 */
	return lf_enemy_catalog_pick_random_encounter(catalog, table, player_level,
	                                              table == LF_ENCOUNTERS_TABLE_UNDERWATER,
	                                              random);
}

gboolean
lf_encounters_is_spawn_minute(guint32 minute)
{
	return ((minute / 12) % 12) == 0;
}

/*
 * lf_encounters_roll_spawn:
 * IntermittentEnemySpawn for one minute.  The rolls are
 * Random.Range(0, n) == 0; the dungeon roll is 1 (no spawn) without an
 * enemy alert.
 */
gboolean
lf_encounters_roll_spawn(
	const LfEncounterContext *context,
	guint32                   minute,
	gboolean                  resting,
	gboolean                  enemy_alert,
	LfRandom                 *random
){
	guint32 time_of_day;

	g_return_val_if_fail(context != NULL, FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	if (!lf_encounters_is_spawn_minute(minute))
		return FALSE;

	time_of_day = minute % MINUTES_PER_DAY;
	switch (context->space) {
	case LF_SPACE_EXTERIOR:
		if (context->in_location_rect) {
			/* in a location area only at night */
			if (time_of_day >= DAY_START_MINUTE && time_of_day <= DAY_END_MINUTE)
				return FALSE;
			return lf_random_range(random, 0, 24) == 0;
		}
		if (time_of_day >= DAY_START_MINUTE && time_of_day <= DAY_END_MINUTE)
			return lf_random_range(random, 0, 36) == 0;
		return lf_random_range(random, 0, 24) == 0;

	case LF_SPACE_DUNGEON:
		if (!resting || !enemy_alert)
			return FALSE;
		return lf_random_range(random, 0, 36) == 0;

	case LF_SPACE_INTERIOR:
	case LF_SPACE_NONE:
	default:
		return FALSE;
	}
}

/*
 * in_location_rect:
 * PlayerGPS.IsPlayerInLocationRect: the player's pixel has a location
 * and the feet lie inside its blocks, widened by the ground clearance.
 * The pixel scene's origin is the location's south-west corner: blocks
 * run east (+X) and north (-Z, see lf-coords.h) from it.
 */
static gboolean
in_location_rect(
	LfWorld      *world,
	gint          map_x,
	gint          map_y,
	const gfloat *feet
){
	LfOverworld *overworld;
	LfLocation *location;
	gfloat origin[3];
	gfloat clearance;
	gfloat width;
	gfloat height;

	overworld = lf_world_get_overworld(world);
	location = lf_world_get_location(world);
	if (overworld == NULL || location == NULL)
		return FALSE;
	if (lf_location_get_summary(location)->map_pixel_x != map_x ||
	    lf_location_get_summary(location)->map_pixel_y != map_y)
		return FALSE;
	if (!lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
		return FALSE;

	clearance = LOCATION_CLEARANCE_TILES * LF_RMB_TILE_SIDE;
	width = (gfloat)lf_location_get_width(location) * LF_RMB_SIDE;
	height = (gfloat)lf_location_get_height(location) * LF_RMB_SIDE;
	return feet[0] >= origin[0] - clearance && feet[0] <= origin[0] + width + clearance &&
	       feet[2] <= origin[2] + clearance && feet[2] >= origin[2] - height - clearance;
}

gboolean
lf_encounters_get_context(
	LfSession          *session,
	LfEncounterContext *out_context
){
	LfWorld *world;
	LfWorldTime *clock;
	LfLocation *location;
	LfMapsFile *maps;
	gfloat feet[3];
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out_context != NULL, FALSE);

	memset(out_context, 0, sizeof(*out_context));
	out_context->dungeon_type = -1;
	out_context->building_type = -1;
	out_context->world_climate = LF_CLIMATE_DEFAULT;

	world = lf_session_get_world(session);
	if (world == NULL)
		return FALSE;
	out_context->space = lf_world_get_space(world);
	if (out_context->space == LF_SPACE_NONE)
		return FALSE;

	clock = lf_session_get_world_time(session);
	out_context->is_day = clock != NULL ? lf_world_time_is_day(clock) : TRUE;

	location = lf_world_get_location(world);
	if (out_context->space == LF_SPACE_DUNGEON && location != NULL)
		out_context->dungeon_type = (gint)lf_location_get_summary(location)->dungeon_type;
	if (out_context->space == LF_SPACE_INTERIOR)
		lf_world_get_interior(world, NULL, &out_context->building_type);

	if (lf_world_get_map_pixel(world, &map_x, &map_y)) {
		maps = lf_world_get_maps(world);
		if (maps != NULL) {
			gint climate;

			climate = lf_maps_file_get_climate_index(maps, map_x, map_y);
			if (climate >= 0)
				out_context->world_climate = climate;
		}
		if (out_context->space == LF_SPACE_EXTERIOR) {
			lf_session_get_player_position(session, feet);
			out_context->in_location_rect = in_location_rect(world, map_x, map_y, feet);
		}
	}
	return TRUE;
}

/* --- placement --- */

/*
 * find_spot:
 * The foe spawner's spot: around the player in SPAWN_DIRECTIONS evenly
 * spaced directions starting at a random angle, the farthest open point
 * between @min_distance and twice it (a wall stops the ray a metre
 * short), dropped to the ground below.  Directions blocked closer than
 * the minimum are skipped.
 */
static gboolean
find_spot(
	LfSession    *session,
	gfloat        min_distance,
	LfRandom     *random,
	gfloat       *out_feet
){
	LfWorld *world;
	LfCollisionWorld *collision;
	LfOverworld *overworld;
	gfloat feet[3];
	gfloat start_angle;
	guint i;

	world = lf_session_get_world(session);
	if (world == NULL)
		return FALSE;
	collision = lf_world_get_collision(world);
	overworld = lf_world_get_space(world) == LF_SPACE_EXTERIOR ? lf_world_get_overworld(world)
	                                                            : NULL;
	lf_session_get_player_position(session, feet);
	start_angle = lf_random_float_range(random, 0.0f, (gfloat)(2.0 * G_PI));

	for (i = 0; i < SPAWN_DIRECTIONS; i++) {
		LfCollisionHit hit;
		gfloat origin[3];
		gfloat direction[3];
		gfloat probe[3];
		gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		gfloat angle;
		gfloat reach;
		gfloat ground;

		angle = start_angle + (gfloat)i * (gfloat)(2.0 * G_PI) / (gfloat)SPAWN_DIRECTIONS;
		direction[0] = sinf(angle);
		direction[1] = 0.0f;
		direction[2] = cosf(angle);
		origin[0] = feet[0];
		origin[1] = feet[1] + SPAWN_CHEST_HEIGHT;
		origin[2] = feet[2];

		/* how far the open ground reaches in this direction */
		reach = min_distance * (1.0f + SPAWN_EXTRA_RANGE);
		if (collision != NULL &&
		    lf_collision_world_raycast(collision, origin, direction, reach, &hit))
			reach = hit.distance - SPAWN_WALL_MARGIN;
		if (reach < min_distance)
			continue;
		reach = lf_random_float_range(random, min_distance, reach);

		probe[0] = origin[0] + direction[0] * reach;
		probe[1] = origin[1];
		probe[2] = origin[2] + direction[2] * reach;

		/* the ground below the spot */
		if (collision != NULL &&
		    lf_collision_world_raycast(collision, probe, down, SPAWN_GROUND_PROBE, &hit)) {
			out_feet[0] = hit.position[0];
			out_feet[1] = hit.position[1];
			out_feet[2] = hit.position[2];
			return TRUE;
		}
		if (overworld != NULL &&
		    lf_overworld_get_ground_height(overworld, probe[0], probe[2], &ground)) {
			out_feet[0] = probe[0];
			out_feet[1] = ground;
			out_feet[2] = probe[2];
			return TRUE;
		}
		/* without collision data (headless fixtures) the floor is the player's */
		if (collision == NULL) {
			out_feet[0] = probe[0];
			out_feet[1] = feet[1];
			out_feet[2] = probe[2];
			return TRUE;
		}
	}
	return FALSE;
}

LfEnemy *
lf_encounters_spawn(
	LfEncounters  *self,
	LfSession     *session,
	gint           table,
	GError       **error
){
	LfEncounterContext context;
	LfEnemyCatalog *catalog;
	LfEntityManager *entities;
	LfRandom *random;
	LfPlayer *player;
	LfEnemy *enemy;
	gfloat feet[3];
	gint mobile_id;
	gint level;

	g_return_val_if_fail(LF_IS_ENCOUNTERS(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	catalog = lf_session_get_enemies(session);
	entities = lf_session_get_entities(session);
	random = lf_session_get_random(session);
	if (catalog == NULL || entities == NULL || random == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "encounters: the session has no enemies");
		return NULL;
	}

	/* --- 1. the table of the place --- */
	if (!lf_encounters_get_context(session, &context)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "encounters: no world yet");
		return NULL;
	}
	if (table < 0)
		table = lf_encounters_choose_table(&context);
	if (table < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "encounters: nothing wanders here");
		return NULL;
	}

	/* --- 2. the enemy for the player's level --- */
	player = lf_session_get_player(session);
	level = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1;
	mobile_id = lf_encounters_choose_enemy(catalog, table, level, random);
	if (mobile_id < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "encounters: table %d has no enemies", table);
		return NULL;
	}

	/* --- 3. a spot out of reach --- */
	if (!find_spot(session,
	               context.space == LF_SPACE_DUNGEON ? LF_ENCOUNTERS_MIN_DISTANCE_DUNGEON
	                                                 : LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE,
	               random, feet)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "encounters: no room for an enemy around the player");
		return NULL;
	}

	enemy = lf_entity_manager_spawn_enemy(entities, mobile_id, feet, error);
	if (enemy == NULL)
		return NULL;
	self->spawn_count++;
	g_debug("encounters: mobile %d from table %d at (%.1f, %.1f, %.1f)", mobile_id, table,
	        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2]);
	g_signal_emit(self, signals[SIGNAL_SPAWNED], 0, enemy, table);
	return enemy;
}

/* --- the minute loop --- */

void
lf_encounters_prevent_spawns(
	LfEncounters *self,
	LfSession    *session
){
	LfWorldTime *clock;

	g_return_if_fail(LF_IS_ENCOUNTERS(self));
	g_return_if_fail(LF_IS_SESSION(session));

	clock = lf_session_get_world_time(session);
	if (clock != NULL) {
		self->last_minute = lf_world_time_to_classic(clock);
		self->started = TRUE;
	}
}

/*
 * lf_encounters_update:
 * PlayerEntity.Update's "catch up time and break if something spawns".
 * The context is read once: the player does not move between the
 * replayed minutes.  The table follows the replayed minute's day or
 * night (DFU asks the clock, which already shows the end of the jump).
 */
guint
lf_encounters_update(
	LfEncounters *self,
	LfSession    *session,
	gdouble       delta
){
	LfEncounterContext context;
	LfWorldTime *clock;
	LfRandom *random;
	LfRest *rest;
	guint32 now;
	guint32 minute;
	guint32 first;
	gboolean resting;
	gboolean alert;
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(LF_IS_ENCOUNTERS(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);
	(void)delta;

	clock = lf_session_get_world_time(session);
	random = lf_session_get_random(session);
	if (clock == NULL || random == NULL)
		return 0;

	now = lf_world_time_to_classic(clock);
	if (!self->started || now < self->last_minute) {
		self->started = TRUE;
		self->last_minute = now;
		return 0;
	}
	if (now == self->last_minute)
		return 0;

	first = self->last_minute + 1;
	if (now - self->last_minute > LF_ENCOUNTERS_MAX_CATCH_UP_MINUTES)
		first = now - LF_ENCOUNTERS_MAX_CATCH_UP_MINUTES + 1;
	self->last_minute = now;

	if (!self->enabled || lf_session_is_player_dead(session))
		return 0;
	if (!lf_encounters_get_context(session, &context))
		return 0;

	rest = lf_session_get_rest(session);
	resting = rest != NULL && lf_rest_is_resting(rest);
	alert = context.space == LF_SPACE_DUNGEON && resting &&
	        lf_progression_enemy_near(session, LF_REST_ENEMY_RANGE);

	for (minute = first; minute <= now; minute++) {
		LfEncounterContext at;
		guint32 time_of_day;

		if (!lf_encounters_roll_spawn(&context, minute, resting, alert, random))
			continue;
		/* the table of the replayed minute's day or night */
		at = context;
		time_of_day = minute % MINUTES_PER_DAY;
		at.is_day = time_of_day >= DAY_START_MINUTE && time_of_day <= DAY_END_MINUTE;
		if (lf_encounters_spawn(self, session, lf_encounters_choose_table(&at), &error) != NULL)
			return 1;
		g_debug("%s", error->message);
		g_clear_error(&error);
		/* DFU breaks after a spawn attempt too */
		return 0;
	}
	return 0;
}

/* --- travel --- */

/*
 * lf_encounters_roll_travel_interruption:
 * One roll per started day; the spot is a random minute of the day the
 * roll succeeded on.
 */
gboolean
lf_encounters_roll_travel_interruption(
	const LfTravelPlan *plan,
	LfMapsFile         *maps,
	LfRandom           *random,
	gint               *out_minutes
){
	gint chance;
	gint day;
	gint days;

	g_return_val_if_fail(plan != NULL, FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	if (plan->minutes <= 0)
		return FALSE;

	chance = LF_ENCOUNTERS_TRAVEL_CHANCE;
	if (plan->options.sleep_inn)
		chance /= 2;
	if (!plan->options.speed_cautious)
		chance *= 2;

	days = lf_travel_time_days(plan->minutes);
	for (day = 0; day < days; day++) {
		gint start;
		gint end;
		gint minute;
		gint spent;
		gint x;
		gint y;

		if (!lf_random_success_roll(random, chance))
			continue;
		start = day * LF_TRAVEL_MINUTES_PER_DAY;
		end = MIN(plan->minutes, start + LF_TRAVEL_MINUTES_PER_DAY);
		minute = lf_random_range(random, start, end);
		spent = lf_travel_plan_get_point(plan, maps, minute, &x, &y);

		/* not before leaving, not at the destination, never at sea */
		if (spent <= 0 || (x == plan->to_x && y == plan->to_y))
			continue;
		if (maps != NULL && lf_maps_file_get_climate_index(maps, x, y) == LF_CLIMATE_OCEAN)
			continue;
		if (out_minutes != NULL)
			*out_minutes = spent;
		return TRUE;
	}
	return FALSE;
}
