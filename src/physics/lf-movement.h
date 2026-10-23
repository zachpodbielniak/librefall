/*
 * lf-movement.h - the session side of player movement: water, breath,
 * climbing and swimming rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports the parts of Daggerfall Unity's PlayerEnterExit
 * (dungeon water levels, splashes), PlayerEntity (breath, drowning,
 * swimming and climbing fatigue and skill tallies), ClimbingMotor's and
 * RappelMotor's HUD messages and FormulaHelper's climbing inputs that
 * sit between the player entity and the motor (Daggerfall Unity,
 * Copyright (c) Daggerfall Workshop, MIT License; see
 * docs/licenses.org and docs/physics/movement.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOVEMENT_H
#define LF_MOVEMENT_H

#include <glib-object.h>
#include "lf-types.h"
#include "physics/lf-water.h"

G_BEGIN_DECLS

/**
 * LF_MOVEMENT_SAVE_SECTION:
 *
 * Name of the save section lf_movement_register_save_section() adds.
 */
#define LF_MOVEMENT_SAVE_SECTION "movement"

/**
 * LF_MOVEMENT_HOOK_OWNER:
 *
 * Owner tag of the hook handlers an #LfMovement connects.
 */
#define LF_MOVEMENT_HOOK_OWNER "movement"

/**
 * LF_MOVEMENT_BREATH_TICKS:
 *
 * Classic ticks per breath point lost under water (PlayerEntity:
 * `breathUpdateTally > 18`, i.e. every 19th tick, about 1.04 s).
 */
#define LF_MOVEMENT_BREATH_TICKS (19)

#define LF_TYPE_MOVEMENT (lf_movement_get_type())

G_DECLARE_FINAL_TYPE(LfMovement, lf_movement, LF, MOVEMENT, GObject)

/**
 * LfMovement:
 *
 * Joins the session's player entity and #LfPlayerMotor:
 *
 * - before every tick (%LF_HOOK_PRE_UPDATE) it copies the player's live
 *   skills, Luck, race bonus, talents and encumbrance into the motor
 *   (lf_player_motor_set_abilities()), gives it the session's dice and
 *   `enhancements.advanced-climbing` when the configuration has it;
 * - on every space change (#LfWorld::space-changed) and floating origin
 *   shift it refills its #LfWater from the world's collision
 *   (lf_collision_world_fill_water(): the dungeon builder's per block
 *   water planes) and hands it to the motor;
 * - after every tick (%LF_HOOK_POST_UPDATE) it runs the classic ticks
 *   of breath (PlayerEntity: breath = Endurance / 2 when the head goes
 *   under, one point per %LF_MOVEMENT_BREATH_TICKS ticks, Argonians keep
 *   it half of the time, none of this with Water Breathing; at 0 the
 *   player drowns), the per game minute fatigue of climbing and
 *   swimming and the Swimming tally;
 * - it tallies Climbing for every climbing skill check the motor makes
 *   (#LfPlayerMotor::skill-used), posts the "Climbing mode", "Hanging
 *   mode" and "Rappel mode" HUD messages and plays the large splash on
 *   entering water and the swim and wade steps (#LfSession::sound).
 *
 * The session owns one (see docs/design/lane-requests/movement.org);
 * its save section (%LF_MOVEMENT_SAVE_SECTION) keeps the motor state
 * and the breath.  GPU-free, single-threaded.
 */

/**
 * lf_movement_new:
 * @session: the session (not referenced; the session owns the movement)
 *
 * Connects to the session's hook bus, its world's signals and its
 * player motor's signals; when the session has a save game, also
 * registers the save section.  The current space's water is built at
 * once.
 *
 * Returns: (transfer full): the movement rules of @session
 */
LfMovement *
lf_movement_new(LfSession *session);

/**
 * lf_movement_get_for_session:
 * @session: a session
 *
 * The movement of @session: lf_session_get_movement() (the session
 * owns it since the M7 contract).
 *
 * Returns: (transfer none) (nullable): the session's movement
 */
LfMovement *
lf_movement_get_for_session(LfSession *session);

/**
 * lf_movement_detach:
 * @self: an #LfMovement
 *
 * Disconnects every hook, signal and save section (the session calls
 * it before it drops the movement; dispose does it too).
 */
void
lf_movement_detach(LfMovement *self);

/**
 * lf_movement_parkour_flags:
 * @config: the configuration
 *
 * M10 (U10.4): the parkour sub-features `enhancements.parkour` and its
 * `enhancements.parkour-*` parts turn on; lf_movement_sync() hands them
 * to the player motor every tick.
 *
 * Returns: the flags, %LF_PARKOUR_NONE while `enhancements.parkour` is off
 */
LfParkourFlags
lf_movement_parkour_flags(LfConfig *config);

/**
 * lf_movement_sync:
 * @self: an #LfMovement
 *
 * Copies the player's abilities and the configuration into the motor
 * now (otherwise done before every tick).
 */
void
lf_movement_sync(LfMovement *self);

/**
 * lf_movement_update:
 * @self: an #LfMovement
 * @delta: seconds of the tick that just ran
 *
 * Breath, drowning, fatigue, tallies and sounds of one tick (otherwise
 * done after every tick).
 */
void
lf_movement_update(
	LfMovement *self,
	gdouble     delta
);

/**
 * lf_movement_refresh_water:
 * @self: an #LfMovement
 *
 * Refills the water from the world's collision (a dungeon's block
 * water, none elsewhere) and gives it to the motor.
 */
void
lf_movement_refresh_water(LfMovement *self);

/**
 * LF_MOVEMENT_INLAND_RADIUS:
 *
 * pack-behaviours: how far round the player (metres, half a square's
 * side) the streamed inland water becomes water volumes.
 */
#define LF_MOVEMENT_INLAND_RADIUS (32.0f)

/**
 * LF_MOVEMENT_INLAND_STEP:
 *
 * pack-behaviours: how far the player walks before the inland water is
 * laid again round them.
 */
#define LF_MOVEMENT_INLAND_STEP (10.0f)

/**
 * lf_movement_lay_inland_water:
 * @self: an #LfMovement
 * @overworld: (nullable): the streamed world the player is in, %NULL
 *   in a dungeon or an interior
 *
 * pack-behaviours: the rivers, ponds and raised harbour and stream water
 * of the streamed world are water volumes like a dungeon's and the sea's
 * (lf_overworld_fill_inland_water() within %LF_MOVEMENT_INLAND_RADIUS,
 * regions of level %LF_WATER_INLAND_LEVEL), so the player dives below
 * their surface, sees the underwater view and runs out of breath there
 * as at sea.  Laid again after %LF_MOVEMENT_INLAND_STEP metres, when
 * pixels stream or when the water was cleared; #LfSession calls it every
 * step.  See docs/world/wod-terrain.org, "Water volumes".
 */
void
lf_movement_lay_inland_water(
	LfMovement  *self,
	LfOverworld *overworld
);

/**
 * lf_movement_get_water:
 * @self: an #LfMovement
 *
 * Returns: (transfer none): the water of the current space (never
 *   %NULL; possibly without regions)
 */
LfWater *
lf_movement_get_water(LfMovement *self);

/**
 * lf_movement_get_breath:
 * @self: an #LfMovement
 *
 * Returns: breath left under water; 0 while breathing air
 *   (PlayerEntity.CurrentBreath)
 */
gint
lf_movement_get_breath(LfMovement *self);

/**
 * lf_movement_get_max_breath:
 * @self: an #LfMovement
 *
 * Returns: Endurance / 2 of the player (DaggerfallEntity.MaxBreath), 0
 *   without a player
 */
gint
lf_movement_get_max_breath(LfMovement *self);

/**
 * lf_movement_set_breath:
 * @self: an #LfMovement
 * @breath: breath left, clamped to 0 .. lf_movement_get_max_breath()
 */
void
lf_movement_set_breath(
	LfMovement *self,
	gint        breath
);

/**
 * lf_movement_register_save_section:
 * @self: an #LfMovement
 * @save: the session's save game
 *
 * Adds the %LF_MOVEMENT_SAVE_SECTION section: the motor state
 * (lf_player_motor_save_state()), the breath and the breath tally.
 *
 * Returns: %FALSE when the name is taken
 */
gboolean
lf_movement_register_save_section(
	LfMovement *self,
	LfSaveGame *save
);

G_END_DECLS

#endif /* LF_MOVEMENT_H */
