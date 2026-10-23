/*
 * lf-encounters.h - random encounters: wandering monsters, rest and
 * travel interruptions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.2).  Daggerfall Unity's RandomEncounters
 * (ChooseRandomEnemy) and PlayerEntity.IntermittentEnemySpawn with
 * FormulaHelper's spawn rolls (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/travel/encounters.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENCOUNTERS_H
#define LF_ENCOUNTERS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "rules/lf-random.h"
#include "entity/lf-enemy-catalog.h"
#include "travel/lf-travel-time.h"

G_BEGIN_DECLS

/**
 * LF_ENCOUNTERS_TABLE_UNDERWATER:
 *
 * The encounter table of water spawns (RandomEncounters table 19).
 */
#define LF_ENCOUNTERS_TABLE_UNDERWATER (19)

/**
 * LF_ENCOUNTERS_MIN_DISTANCE_DUNGEON:
 *
 * Closest a dungeon spawn appears to the player, metres
 * (IntermittentEnemySpawn's minDungeonDistance).
 */
#define LF_ENCOUNTERS_MIN_DISTANCE_DUNGEON (8.0f)

/**
 * LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE:
 *
 * Closest an exterior spawn appears to the player, metres
 * (minLocationDistance and minWildernessDistance).
 */
#define LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE (10.0f)

/**
 * LF_ENCOUNTERS_MAX_CATCH_UP_MINUTES:
 *
 * Longest stretch of game minutes one lf_encounters_update() replays
 * (a week); longer jumps (fast travel, a loaded save) skip ahead.
 */
#define LF_ENCOUNTERS_MAX_CATCH_UP_MINUTES (10080)

/**
 * LF_ENCOUNTERS_TRAVEL_CHANCE:
 *
 * Percent chance per started day of fast travel that the trip is
 * interrupted, camping out cautiously (librefall's rule, see
 * lf_encounters_roll_travel_interruption()).
 */
#define LF_ENCOUNTERS_TRAVEL_CHANCE (10)

/**
 * LfEncounterContext:
 * @space: the active space
 * @dungeon_type: the dungeon's type (#LfDungeonType) in a dungeon
 * @building_type: the building's type (RMB value) in an interior, -1
 *   unknown
 * @world_climate: the CLIMATE.PAK value of the player's pixel
 * @in_location_rect: outside, inside a location's area
 * @is_day: 06:00 to 18:00
 * @under_water: the spawn point is under water
 *
 * Where an encounter happens: the input of
 * lf_encounters_choose_table().  Plain value type.
 */
typedef struct {
	LfSpace  space;
	gint     dungeon_type;
	gint     building_type;
	gint     world_climate;
	gboolean in_location_rect;
	gboolean is_day;
	gboolean under_water;
} LfEncounterContext;

#define LF_TYPE_ENCOUNTERS (lf_encounters_get_type())

G_DECLARE_FINAL_TYPE(LfEncounters, lf_encounters, LF, ENCOUNTERS, GObject)

/**
 * LfEncounters:
 *
 * Random encounters.  lf_encounters_update() replays the game minutes
 * since the last tick (the clock jumps an hour at a time while
 * resting) through PlayerEntity.IntermittentEnemySpawn: in the twelve
 * spawn minutes of every 144, a roll of 1 in 24 (in a location at
 * night, the wilderness at night) or 1 in 36 (the wilderness by day)
 * spawns one enemy of the encounter table of the place at least 10
 * metres away; in dungeons only a resting player with enemies already
 * near (DFU's enemy alert) is found, 1 in 36; buildings and a town by
 * day stay quiet.  A spawn near a resting player interrupts the rest
 * (#LfRest ends the next hour with enemies in range).  Fast travel
 * calls lf_encounters_prevent_spawns() so a long trip does not arrive
 * in a crowd, and may stop part way with
 * lf_encounters_roll_travel_interruption().
 *
 * Spawns go through lf_entity_manager_spawn_enemy() (which emits
 * %LF_HOOK_ENTITY_SPAWNED); #LfEncounters::spawned follows.  Every
 * random decision draws from the session's #LfRandom.  GPU-free.
 */

/**
 * LfEncounters::spawned:
 * @encounters: the #LfEncounters
 * @enemy: the #LfEnemy that appeared
 * @table: the encounter table it was chosen from
 *
 * A random encounter appeared.
 */

/**
 * lf_encounters_new:
 *
 * Returns: (transfer full): random encounters, enabled
 */
LfEncounters *
lf_encounters_new(void);

/**
 * lf_encounters_get_for_session:
 * @session: an #LfSession
 *
 * The session's random encounters: the same as
 * lf_session_get_encounters() (kept for the travel lane's callers).  The
 * session creates them and steps them every tick.
 *
 * Returns: (transfer none) (nullable): the encounters
 */
LfEncounters *
lf_encounters_get_for_session(LfSession *session);

/**
 * lf_encounters_set_random:
 * @self: an #LfEncounters
 * @random: (nullable): the stream spawn rolls and enemy choices draw
 *   from, %NULL for the session's
 *
 * The session gives the encounters a stream of their own (seeded from
 * the session seed), so wandering monsters never shift the rolls of
 * combat, loot or AI.
 */
void
lf_encounters_set_random(
	LfEncounters *self,
	LfRandom     *random
);

/**
 * lf_encounters_set_enabled:
 * @self: an #LfEncounters
 * @enabled: whether intermittent spawns happen
 *
 * Off: lf_encounters_update() only follows the clock (scripts, tests);
 * lf_encounters_spawn() still works.
 */
void
lf_encounters_set_enabled(
	LfEncounters *self,
	gboolean      enabled
);

/**
 * lf_encounters_get_enabled:
 * @self: an #LfEncounters
 *
 * Returns: whether intermittent spawns happen
 */
gboolean
lf_encounters_get_enabled(LfEncounters *self);

/**
 * lf_encounters_get_climate_table:
 * @world_climate: a CLIMATE.PAK value (#LfClimate)
 * @which: 0 the location area at night, 1 the wilderness by day, 2 the
 *   wilderness at night
 *
 * The exterior encounter table of a climate (Daggerfall Unity's
 * RandomEncounters triples 20 .. 37: desert, mountain, rainforest,
 * subtropical, woodlands with swamp and mountain woods, haunted
 * woodlands).
 *
 * Returns: the table index, or -1 for the ocean and unknown climates or
 *   a bad @which
 */
gint
lf_encounters_get_climate_table(
	gint world_climate,
	gint which
);

/**
 * lf_encounters_choose_table:
 * @context: where the encounter happens
 *
 * RandomEncounters.ChooseRandomEnemy's table choice: water 19; a
 * dungeon its type (0-18); a building 40 (guild hall), 41 (temple), 42
 * (palace, house 1), 43 (house 2), 44 (house 3), else 39; outside by
 * climate, day or night and the location area: the desert tables 20-22,
 * mountain 23-25, rainforest 26-28, subtropical 29-31, swamp and the
 * woods 32-34, haunted woodlands 35-37 (the first of each triple is a
 * location area at night, the second the wilderness by day, the third
 * the wilderness at night).
 *
 * Returns: the table, or -1 where nothing spawns (a location area by
 *   day, the ocean, nothing loaded)
 */
gint
lf_encounters_choose_table(const LfEncounterContext *context);

/**
 * lf_encounters_choose_enemy:
 * @catalog: the enemy catalog (encounter lists)
 * @table: an encounter table (lf_encounters_choose_table())
 * @player_level: the player's level
 * @random: the random source
 *
 * The rest of ChooseRandomEnemy: a d100 and the level select a window
 * of the list (lf_enemy_catalog_pick_random_encounter()).
 *
 * Returns: a mobile id, or -1 for a bad table
 */
gint
lf_encounters_choose_enemy(
	LfEnemyCatalog *catalog,
	gint            table,
	gint            player_level,
	LfRandom       *random
);

/**
 * lf_encounters_is_spawn_minute:
 * @minute: classic game minutes
 *
 * IntermittentEnemySpawn's timeForSpawn: ((minute / 12) % 12) == 0.
 *
 * Returns: %TRUE when a spawn may be rolled at @minute
 */
gboolean
lf_encounters_is_spawn_minute(guint32 minute);

/**
 * lf_encounters_roll_spawn:
 * @context: where the player is
 * @minute: classic game minutes (the hour decides day or night)
 * @resting: the player rests
 * @enemy_alert: enemies already know of the player
 * @random: the random source
 *
 * One minute of IntermittentEnemySpawn without the placement: outside a
 * location area at night 1 in 24 (FormulaHelper.RollRandomSpawn_
 * LocationNight), the wilderness by day 1 in 36 or at night 1 in 24, a
 * resting player in a dungeon under alert 1 in 36.  Not a spawn minute,
 * a location area by day, or a building: never.
 *
 * Returns: %TRUE when an enemy should appear
 */
gboolean
lf_encounters_roll_spawn(
	const LfEncounterContext *context,
	guint32                   minute,
	gboolean                  resting,
	gboolean                  enemy_alert,
	LfRandom                 *random
);

/**
 * lf_encounters_get_context:
 * @session: the session
 * @out_context: (out caller-allocates): where the player is now
 *
 * Fills the context from the world: the space, the dungeon's type, the
 * building's type, the pixel's climate, whether the player stands in
 * the location's area (its blocks plus two ground tiles of clearance)
 * and the time of day.
 *
 * Returns: %FALSE before the world has a space
 */
gboolean
lf_encounters_get_context(
	LfSession          *session,
	LfEncounterContext *out_context
);

/**
 * lf_encounters_spawn:
 * @self: an #LfEncounters
 * @session: the session
 * @table: an encounter table, or -1 for the table of the player's place
 * @error: return location for a #GError
 *
 * GameObjectHelper.CreateFoeSpawner for one enemy: chooses the enemy
 * for the player's level and places it on open ground at least
 * %LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE (dungeons
 * %LF_ENCOUNTERS_MIN_DISTANCE_DUNGEON) away from the player, as far as
 * the geometry allows within twice that.
 *
 * Returns: (transfer none) (nullable): the enemy; %NULL with
 *   %LF_ERROR_NOT_FOUND (no table here, no catalog) or %LF_ERROR_FAILED
 *   (no room around the player)
 */
LfEnemy *
lf_encounters_spawn(
	LfEncounters  *self,
	LfSession     *session,
	gint           table,
	GError       **error
);

/**
 * lf_encounters_update:
 * @self: an #LfEncounters
 * @session: the session
 * @delta: seconds (unused: spawns follow the clock)
 *
 * Replays every game minute since the previous update (at most
 * %LF_ENCOUNTERS_MAX_CATCH_UP_MINUTES) with lf_encounters_roll_spawn()
 * and stops at the first spawn, as PlayerEntity.Update does.  Nothing
 * happens while disabled, before the world has a space or with the
 * player dead.
 *
 * Returns: the enemies spawned (0 or 1)
 */
guint
lf_encounters_update(
	LfEncounters *self,
	LfSession    *session,
	gdouble       delta
);

/**
 * lf_encounters_prevent_spawns:
 * @self: an #LfEncounters
 * @session: the session
 *
 * PlayerEntity.PreventEnemySpawns: the minutes up to now are skipped
 * (fast travel, a loaded save, a teleport); call it after the clock
 * moved.
 */
void
lf_encounters_prevent_spawns(
	LfEncounters *self,
	LfSession    *session
);

/**
 * lf_encounters_get_spawn_count:
 * @self: an #LfEncounters
 *
 * Returns: random encounters spawned so far
 */
guint
lf_encounters_get_spawn_count(LfEncounters *self);

/**
 * lf_encounters_roll_travel_interruption:
 * @plan: the trip
 * @maps: the MAPS.BSA the plan was computed with
 * @random: the random source
 * @out_minutes: (out) (optional): minutes into the trip where the
 *   encounter happens
 *
 * librefall's travel ambush (classic and Daggerfall Unity never stop a
 * fast travel): every started day of the trip rolls
 * %LF_ENCOUNTERS_TRAVEL_CHANCE percent, halved when staying at inns and
 * doubled when travelling recklessly; the first success stops the trip
 * at a random minute of that day.  Sea legs are safe: an ambush whose
 * spot falls on an ocean pixel does not happen, nor one that would stop
 * the trip before it left the start pixel.
 *
 * Returns: %TRUE when the trip is interrupted
 */
gboolean
lf_encounters_roll_travel_interruption(
	const LfTravelPlan *plan,
	LfMapsFile         *maps,
	LfRandom           *random,
	gint               *out_minutes
);

G_END_DECLS

#endif /* LF_ENCOUNTERS_H */
