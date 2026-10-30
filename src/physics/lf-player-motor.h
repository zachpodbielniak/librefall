/*
 * lf-player-motor.h - the player's body: walk, run, sneak, crouch, jump, fall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.3 (physics), porting Daggerfall
 * Unity's PlayerMotor, AcrobatMotor, PlayerSpeedChanger and
 * PlayerHeightChanger (Copyright (c) Daggerfall Workshop, MIT License);
 * the constants below are its values.  See docs/design/m2-contract.org
 * and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_MOTOR_H
#define LF_PLAYER_MOTOR_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "physics/lf-collision-world.h"
#include "physics/lf-motor-types.h"
#include "physics/lf-parkour.h"
#include "physics/lf-water.h"

G_BEGIN_DECLS

/**
 * LF_PLAYER_MOTOR_STANDING_HEIGHT:
 *
 * Capsule height standing, engine units (Daggerfall Unity
 * `controllerStandingHeight`).
 */
#define LF_PLAYER_MOTOR_STANDING_HEIGHT (1.8f)

/**
 * LF_PLAYER_MOTOR_CROUCH_HEIGHT:
 *
 * Capsule height crouched (`controllerCrouchHeight`).
 */
#define LF_PLAYER_MOTOR_CROUCH_HEIGHT (0.9f)

/**
 * LF_PLAYER_MOTOR_EYE_OFFSET:
 *
 * Eye distance below the top of the capsule (`eyeHeight`).
 */
#define LF_PLAYER_MOTOR_EYE_OFFSET (0.09f)

/**
 * LF_PLAYER_MOTOR_RADIUS:
 *
 * Capsule radius, engine units.
 */
#define LF_PLAYER_MOTOR_RADIUS (0.35f)

/**
 * LF_PLAYER_MOTOR_STEP_HEIGHT:
 *
 * Highest step climbed without jumping.
 */
#define LF_PLAYER_MOTOR_STEP_HEIGHT (0.4f)

/**
 * LF_PLAYER_MOTOR_MAX_SLOPE:
 *
 * Steepest walkable slope in degrees.
 */
#define LF_PLAYER_MOTOR_MAX_SLOPE (45.0f)

/**
 * LF_PLAYER_MOTOR_GRAVITY:
 *
 * Downward acceleration, units per second squared
 * (`AcrobatMotor.defaultGravity`).
 */
#define LF_PLAYER_MOTOR_GRAVITY (20.0f)

/**
 * LF_PLAYER_MOTOR_JUMP_SPEED:
 *
 * Initial upward speed of a jump before skill modifiers
 * (`AcrobatMotor.defaultJumpSpeed`).
 */
#define LF_PLAYER_MOTOR_JUMP_SPEED (4.5f)

/**
 * LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD:
 *
 * Fall distance below which landing never hurts
 * (`AcrobatMotor.fallingDamageThreshold`).
 */
#define LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD (5.0f)

/**
 * LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE:
 *
 * The Speed attribute assumed until entities exist (M3); 50 gives the
 * classic walking speed of an average character.
 */
#define LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE (50)

/**
 * LfMotorInput:
 * @forward: -1..1, positive moves forward along @yaw
 * @right: -1..1, positive strafes right
 * @up: -1..1, vertical intent for noclip (and levitation later)
 * @yaw: heading in degrees, the #LfCameraRig convention (0 = +Z, 90 = +X)
 * @run: run (ignored while sneaking or crouched)
 * @sneak: sneak; the caller resolves `controls.toggle-sneak`
 * @crouch: crouch
 * @jump: start a jump this step (on the ground only)
 * @pitch: look pitch in degrees, positive up (the #LfCameraRig
 *   convention); levitation flies along the look as Daggerfall Unity's
 *   LevitateMotor does (movement lane; 0 keeps flight level)
 * @jump_held: the jump key is held (M10 parkour: a lip coming into reach
 *   in the air is caught while it is; @jump is only the press)
 *
 * Movement intent for one motor step, decoupled from devices like
 * #LfRigInput so scripts (`lf.player.move`) and tests drive it.
 *
 * Swimming and levitation rise with @up > 0 and sink with @up < 0 or
 * @crouch; with `enhancements.advanced-climbing`, @jump or @crouch let
 * go of a wall or ceiling.
 */
typedef struct {
	gfloat   forward;
	gfloat   right;
	gfloat   up;
	gfloat   yaw;
	gboolean run;
	gboolean sneak;
	gboolean crouch;
	gboolean jump;
	gfloat   pitch;
	gboolean jump_held;
} LfMotorInput;

#define LF_TYPE_PLAYER_MOTOR (lf_player_motor_get_type())

G_DECLARE_FINAL_TYPE(LfPlayerMotor, lf_player_motor, LF, PLAYER_MOTOR, GObject)

/**
 * LfPlayerMotor:
 *
 * The player's capsule and its movement rules:
 *
 * - walk speed from the Speed attribute, as Daggerfall Unity's
 *   `PlayerSpeedChanger.GetWalkSpeed()`
 *   ((speed + 150 - drag) / 39.5 units/s); run, sneak and crouch
 *   speeds from the same port;
 * - capsule height standing/crouched (`PlayerHeightChanger`), eye
 *   %LF_PLAYER_MOTOR_EYE_OFFSET below the top;
 * - jump and gravity (`AcrobatMotor`), fall distance tracking;
 * - move-and-slide through lf_collision_world_move_capsule(), so walls,
 *   steps, slopes and moving platforms behave;
 * - `debug.noclip`: flies through geometry (%LF_MOTOR_STATE_NOCLIP).
 *
 * Landing after a jump or fall emits %LF_HOOK_PLAYER_LANDED with
 * "fall-distance" (double), "damage" (int, computed with the classic
 * formula but not applied before M3), "x", "y", "z" (doubles, feet).
 *
 * Without a collision world the motor walks on a flat plane at its
 * current height (headless tests).  Owned by #LfSession; single-threaded.
 */

/**
 * lf_player_motor_new:
 * @config: `debug.noclip`, `controls.*`
 * @hooks: (nullable): bus for %LF_HOOK_PLAYER_LANDED
 *
 * Returns: (transfer full): a motor standing at the origin
 */
LfPlayerMotor *
lf_player_motor_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_player_motor_set_collision_world:
 * @self: an #LfPlayerMotor
 * @world: (nullable): what the capsule collides with
 */
void
lf_player_motor_set_collision_world(
	LfPlayerMotor    *self,
	LfCollisionWorld *world
);

/**
 * lf_player_motor_get_collision_world:
 * @self: an #LfPlayerMotor
 *
 * Returns: (transfer none) (nullable): the collision world
 */
LfCollisionWorld *
lf_player_motor_get_collision_world(LfPlayerMotor *self);

/**
 * lf_player_motor_step:
 * @self: an #LfPlayerMotor
 * @input: movement intent
 * @delta: seconds (the session's tick)
 *
 * One simulation step.
 */
void
lf_player_motor_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/**
 * lf_player_motor_set_position:
 * @self: an #LfPlayerMotor
 * @feet: (array fixed-size=3): new feet position
 *
 * Teleports the capsule; vertical speed and fall distance reset.
 */
void
lf_player_motor_set_position(
	LfPlayerMotor *self,
	const gfloat  *feet
);

/**
 * lf_player_motor_get_position:
 * @self: an #LfPlayerMotor
 * @feet: (out caller-allocates) (array fixed-size=3): feet position
 */
void
lf_player_motor_get_position(
	LfPlayerMotor *self,
	gfloat        *feet
);

/**
 * lf_player_motor_get_eye_position:
 * @self: an #LfPlayerMotor
 * @eye: (out caller-allocates) (array fixed-size=3): eye position
 *   (follows crouching)
 */
void
lf_player_motor_get_eye_position(
	LfPlayerMotor *self,
	gfloat        *eye
);

/**
 * lf_player_motor_translate:
 * @self: an #LfPlayerMotor
 * @offset: (array fixed-size=3): floating origin shift
 */
void
lf_player_motor_translate(
	LfPlayerMotor *self,
	const gfloat  *offset
);

/**
 * lf_player_motor_get_height:
 * @self: an #LfPlayerMotor
 *
 * Returns: current capsule height (standing, crouched or between)
 */
gfloat
lf_player_motor_get_height(LfPlayerMotor *self);

/**
 * lf_player_motor_get_state:
 * @self: an #LfPlayerMotor
 *
 * Returns: what the motor did in its last step
 */
LfMotorState
lf_player_motor_get_state(LfPlayerMotor *self);

/**
 * lf_player_motor_is_grounded:
 * @self: an #LfPlayerMotor
 *
 * Returns: %TRUE when standing on walkable ground
 */
gboolean
lf_player_motor_is_grounded(LfPlayerMotor *self);

/**
 * lf_player_motor_is_wedged:
 * @self: an #LfPlayerMotor
 *
 * M24: a body whose fall the collision stopped with no walkable floor
 * under it (a roof's slope against a wall) stands there; this says so.
 *
 * Returns: %TRUE when standing only because the body is wedged
 */
gboolean
lf_player_motor_is_wedged(LfPlayerMotor *self);

/**
 * lf_player_motor_get_velocity:
 * @self: an #LfPlayerMotor
 * @velocity: (out caller-allocates) (array fixed-size=3): units per second
 */
void
lf_player_motor_get_velocity(
	LfPlayerMotor *self,
	gfloat        *velocity
);

/**
 * lf_player_motor_get_speed:
 * @self: an #LfPlayerMotor
 * @state: %LF_MOTOR_STATE_WALK, %LF_MOTOR_STATE_RUN,
 *   %LF_MOTOR_STATE_SNEAK or %LF_MOTOR_STATE_CROUCH
 *
 * Returns: the horizontal speed of @state for the current Speed
 *   attribute, units per second; 0 for other states
 */
gfloat
lf_player_motor_get_speed(
	LfPlayerMotor *self,
	LfMotorState   state
);

/**
 * lf_player_motor_get_jump_reach:
 * @self: an #LfPlayerMotor
 * @rise: the landing's height over the take-off, metres (negative: lower)
 *
 * M24: how far (flat, metres, from take-off to landing of the feet) a
 * running jump carries the player onto a floor @rise above or below:
 * the run speed and the jump's forward push over the time the jump's
 * own speed and gravity (lf_player_motor's AcrobatMotor port: the
 * Jumping skill, athleticism and the Jumping spell included) take to
 * come down to @rise.  The navigation mesh's jump links are judged by
 * it (#LF_NAV_MESH_JUMP_ID).
 *
 * Returns: the reach, 0 when @rise is above the jump's top
 */
gfloat
lf_player_motor_get_jump_reach(
	LfPlayerMotor *self,
	gfloat         rise
);

/**
 * lf_player_motor_set_speed_attribute:
 * @self: an #LfPlayerMotor
 * @speed: the Speed attribute (1..100; M3 entities set it)
 */
void
lf_player_motor_set_speed_attribute(
	LfPlayerMotor *self,
	gint           speed
);

/**
 * lf_player_motor_get_speed_attribute:
 * @self: an #LfPlayerMotor
 *
 * Returns: the Speed attribute in use
 */
gint
lf_player_motor_get_speed_attribute(LfPlayerMotor *self);

/**
 * lf_player_motor_set_ride_base:
 * @self: an #LfPlayerMotor
 * @base: the riding speed base in classic speed units (Daggerfall
 *   Unity's PlayerSpeedChanger dfRideBase 375 on a horse, dfCartBase 250
 *   with a cart), 0 or less on foot
 *
 * Riding (M7 parity, U7.3; DFU PlayerMotor.IsRiding): the walking speed
 * becomes (Speed + @base) / 39.5 units per second and running multiplies
 * it by 1.35 + Running / 200 as on foot; a rider neither crouches nor
 * sneaks.  Swimming keeps the swim speed.  #LfTransport sets it.
 */
void
lf_player_motor_set_ride_base(
	LfPlayerMotor *self,
	gfloat         base
);

/**
 * lf_player_motor_get_ride_base:
 * @self: an #LfPlayerMotor
 *
 * Returns: the riding speed base, 0 on foot
 */
gfloat
lf_player_motor_get_ride_base(LfPlayerMotor *self);

/**
 * lf_player_motor_set_noclip:
 * @self: an #LfPlayerMotor
 * @noclip: fly through geometry
 *
 * The motor starts with `debug.noclip` and follows the option whenever
 * it changes; this sets the flag directly.
 */
void
lf_player_motor_set_noclip(
	LfPlayerMotor *self,
	gboolean       noclip
);

/**
 * lf_player_motor_get_noclip:
 * @self: an #LfPlayerMotor
 *
 * Returns: whether noclip is on
 */
gboolean
lf_player_motor_get_noclip(LfPlayerMotor *self);

/**
 * lf_player_motor_get_last_fall_distance:
 * @self: an #LfPlayerMotor
 *
 * Returns: the fall distance of the last landing, units
 */
gfloat
lf_player_motor_get_last_fall_distance(LfPlayerMotor *self);

/* ------------------------------------------------------------------ */
/* Movement lane: climbing, hanging, rappelling, swimming, levitation   */

/**
 * LF_PLAYER_MOTOR_SWIM_HEIGHT:
 *
 * Capsule height on an exterior water tile (PlayerHeightChanger
 * `controllerSwimHeight`): the body sinks so the eyes are at the water.
 */
#define LF_PLAYER_MOTOR_SWIM_HEIGHT (0.30f)

/**
 * LF_PLAYER_MOTOR_STEP_INTERVAL:
 *
 * Horizontal distance between two #LfPlayerMotor::footstep signals,
 * walking or running (PlayerFootsteps.WalkStepInterval, matched to
 * classic).
 */
#define LF_PLAYER_MOTOR_STEP_INTERVAL (2.5f)

/**
 * LF_PLAYER_MOTOR_CLASSIC_TICK:
 *
 * Seconds per tick of classic's system timer (PlayerMotor
 * `systemTimerUpdatesDivisor`); climbing, hanging and breath count in
 * these ticks.
 */
#define LF_PLAYER_MOTOR_CLASSIC_TICK (0.0549254f)

/**
 * lf_player_motor_get_mode:
 * @self: an #LfPlayerMotor
 *
 * Returns: which movement mode ran the last step
 */
LfMotorMode
lf_player_motor_get_mode(LfPlayerMotor *self);

/**
 * lf_player_motor_set_abilities:
 * @self: an #LfPlayerMotor
 * @abilities: the skills and talents to use from the next step
 *
 * Out-of-range skills are clamped to 0..100 (bonus to 0..100).
 */
void
lf_player_motor_set_abilities(
	LfPlayerMotor          *self,
	const LfMotorAbilities *abilities
);

/**
 * lf_player_motor_get_abilities:
 * @self: an #LfPlayerMotor
 * @out: (out caller-allocates): the abilities in use
 */
void
lf_player_motor_get_abilities(
	LfPlayerMotor    *self,
	LfMotorAbilities *out
);

/**
 * lf_player_motor_set_random:
 * @self: an #LfPlayerMotor
 * @random: (nullable): the dice for climbing skill checks (the
 *   session's), %NULL for the motor's own (seed 0)
 */
void
lf_player_motor_set_random(
	LfPlayerMotor *self,
	LfRandom      *random
);

/**
 * lf_player_motor_set_advanced_climbing:
 * @self: an #LfPlayerMotor
 * @advanced: Daggerfall Unity's AdvancedClimbing option
 *   (`enhancements.advanced-climbing`): climb down and sideways, let go
 *   with jump or crouch (and jump off the wall), hang from ceilings,
 *   rappel down a ledge walked off backwards
 */
void
lf_player_motor_set_advanced_climbing(
	LfPlayerMotor *self,
	gboolean       advanced
);

/**
 * lf_player_motor_get_advanced_climbing:
 * @self: an #LfPlayerMotor
 *
 * Returns: whether advanced climbing is on (initially off, as DFU)
 */
gboolean
lf_player_motor_get_advanced_climbing(LfPlayerMotor *self);

/**
 * lf_player_motor_set_water:
 * @self: an #LfPlayerMotor
 * @water: (nullable): the water of the active space, %NULL for the
 *   collision world's water
 *
 * The motor swims where the water says the capsule is deep enough.
 * Without an #LfWater it reads the collision world's water planes
 * (lf_collision_world_get_water_surface(): the dungeon builder puts one
 * over every block with a water level), so a session swims with no
 * further wiring; #LfMovement hands over the same water as an #LfWater.
 */
void
lf_player_motor_set_water(
	LfPlayerMotor *self,
	LfWater       *water
);

/**
 * lf_player_motor_get_water:
 * @self: an #LfPlayerMotor
 *
 * Returns: (transfer none) (nullable): the water set with
 *   lf_player_motor_set_water(), %NULL when the collision world's water
 *   is used
 */
LfWater *
lf_player_motor_get_water(LfPlayerMotor *self);

/**
 * lf_player_motor_set_on_water_tile:
 * @self: an #LfPlayerMotor
 * @on_water: the player stands on an exterior water tile (terrain tile
 *   record 0, PlayerMotor.GetOnExteriorWaterMethod)
 *
 * Outside, water is a terrain tile: without water walking the player
 * swims (capsule sunk to %LF_PLAYER_MOTOR_SWIM_HEIGHT, swim speed, no
 * jumping, no fall damage on landing in it).
 */
void
lf_player_motor_set_on_water_tile(
	LfPlayerMotor *self,
	gboolean       on_water
);

/**
 * lf_player_motor_get_on_water_tile:
 * @self: an #LfPlayerMotor
 *
 * Returns: %TRUE when lf_player_motor_set_on_water_tile() last said the
 *   player stands on an exterior water tile
 */
gboolean
lf_player_motor_get_on_water_tile(LfPlayerMotor *self);

/**
 * lf_player_motor_get_water_depth:
 * @self: an #LfPlayerMotor
 *
 * Returns: how deep the player was in water after the last step
 */
LfWaterDepth
lf_player_motor_get_water_depth(LfPlayerMotor *self);

/**
 * lf_player_motor_is_slipping:
 * @self: an #LfPlayerMotor
 *
 * Returns: %TRUE while a failed climbing check makes the player slide
 *   down the wall (ClimbingMotor.IsSlipping)
 */
gboolean
lf_player_motor_is_slipping(LfPlayerMotor *self);

/**
 * lf_player_motor_can_save:
 * @self: an #LfPlayerMotor
 *
 * Daggerfall Unity refuses to save in the middle of a rappel
 * (RappelMotor's prevent-save condition).
 *
 * Returns: %FALSE while rappelling
 */
gboolean
lf_player_motor_can_save(LfPlayerMotor *self);

/**
 * lf_player_motor_save_state:
 * @self: an #LfPlayerMotor
 *
 * The motor's state as an `a{sv}` dictionary: feet, velocity, height,
 * posture, the fall in progress, the mode and the climbing and hanging
 * state (ClimbingMotor's AdvancedClimbingData_v1 and more).
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_player_motor_save_state(LfPlayerMotor *self);

/**
 * lf_player_motor_restore_state:
 * @self: an #LfPlayerMotor
 * @state: a state from lf_player_motor_save_state()
 * @error: return location for a #GError
 *
 * Validates the whole state first; on error nothing changes.  A
 * restored climb or hang holds still for one second
 * (PlayerMotor.FreezeMotor) before input moves the body again.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_player_motor_restore_state(
	LfPlayerMotor  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_player_motor_get_contacts:
 * @self: an #LfPlayerMotor
 * @ground: (out) (optional): the scene object the body stood on after
 *   the last step, %LF_SCENE_OBJECT_LOAD_ID_NONE for none (static
 *   geometry, terrain, air)
 * @wall: (out) (optional): the scene object a blocked horizontal move
 *   ran into during the last step, %LF_SCENE_OBJECT_LOAD_ID_NONE for none
 *
 * What the body touched in the last lf_player_motor_step() (Daggerfall
 * Unity's DaggerfallActionCollision, M7 acceptance): the session sends
 * them walk-on and walk-into triggers while the player moves, so
 * teleport pads, pressure plates and traps fire.
 */
void
lf_player_motor_get_contacts(
	LfPlayerMotor *self,
	guint64       *ground,
	guint64       *wall
);

/* ------------------------------------------------------------------ */
/* M10 (U10.4): parkour and climbing                                   */

/**
 * lf_player_motor_set_parkour:
 * @self: an #LfPlayerMotor
 * @flags: the parkour sub-features to use, %LF_PARKOUR_NONE for none
 *
 * Parkour (docs/physics/parkour.org): Jump at a lip in reach mantles,
 * clambers or (moving forward) vaults; Jump held in the air catches a
 * lip and hangs from it (Forward climbs up, strafing shimmies along it
 * and round corners, Crouch lets go); Forward held against a sheer wall
 * free-climbs it on the grip; crouched off an edge lowers into a hang;
 * Jump from a hold leaps (with Back off the wall) and a running Jump at
 * an edge is a long leap scaled by Jumping.  The grip drains on the
 * Climbing skill and Fatigue (#LfPlayerMotor::parkour-fatigue).  With
 * %LF_PARKOUR_FREE_CLIMB the classic climb does not start.  Turning
 * parkour off lets go of any hold.  Initially %LF_PARKOUR_NONE;
 * #LfMovement sets it from `enhancements.parkour*`.
 */
void
lf_player_motor_set_parkour(
	LfPlayerMotor  *self,
	LfParkourFlags  flags
);

/**
 * lf_player_motor_get_parkour:
 * @self: an #LfPlayerMotor
 *
 * Returns: the parkour sub-features in use
 */
LfParkourFlags
lf_player_motor_get_parkour(LfPlayerMotor *self);

/**
 * lf_player_motor_get_parkour_state:
 * @self: an #LfPlayerMotor
 *
 * Returns: the parkour sub-state (%LF_PARKOUR_STATE_NONE outside parkour)
 */
LfParkourState
lf_player_motor_get_parkour_state(LfPlayerMotor *self);

/**
 * lf_player_motor_get_grip:
 * @self: an #LfPlayerMotor
 *
 * Returns: the grip left, 0..1 of a full hold (it comes back on the ground)
 */
gfloat
lf_player_motor_get_grip(LfPlayerMotor *self);

/**
 * lf_player_motor_set_grip:
 * @self: an #LfPlayerMotor
 * @grip: the grip, clamped to 0..1 (tests and scripts)
 */
void
lf_player_motor_set_grip(
	LfPlayerMotor *self,
	gfloat         grip
);

/**
 * lf_player_motor_set_fatigue:
 * @self: an #LfPlayerMotor
 * @fatigue: the body's current Fatigue
 * @max_fatigue: its most; 0 or less when unknown (the grip then counts
 *   the body rested and never lets go for Fatigue)
 *
 * The Fatigue the grip reads (#LfMovement copies the player's every
 * tick).  A hold lets go when it reaches 0.
 */
void
lf_player_motor_set_fatigue(
	LfPlayerMotor *self,
	gint           fatigue,
	gint           max_fatigue
);

/**
 * lf_player_motor_get_fatigue:
 * @self: an #LfPlayerMotor
 *
 * Returns: the Fatigue the motor counts with (after its own bills), -1
 *   when unknown
 */
gint
lf_player_motor_get_fatigue(LfPlayerMotor *self);

/**
 * lf_player_motor_get_parkour_hold:
 * @self: an #LfPlayerMotor
 * @out: (out caller-allocates): the lip held (a hang) or the face (a
 *   free climb)
 *
 * Returns: %TRUE while hanging or climbing
 */
gboolean
lf_player_motor_get_parkour_hold(
	LfPlayerMotor *self,
	LfLedge       *out
);

/**
 * lf_player_motor_get_parkour_progress:
 * @self: an #LfPlayerMotor
 *
 * Returns: how far the move in flight is, 0..1; -1 when no move runs
 *   (the hands' poses follow it)
 */
gfloat
lf_player_motor_get_parkour_progress(LfPlayerMotor *self);

/**
 * lf_player_motor_parkour_sense:
 * @self: an #LfPlayerMotor
 * @out: (out caller-allocates): what the ledge sensor sees along the
 *   last step's heading, in the hands' reach
 *
 * Returns: %TRUE when a lip is in reach
 */
gboolean
lf_player_motor_parkour_sense(
	LfPlayerMotor *self,
	LfLedge       *out
);

/**
 * lf_player_motor_parkour_mantle_now:
 * @self: an #LfPlayerMotor
 *
 * Starts the move a Jump would start now, without one: on the ground a
 * mantle, vault or clamber onto or over the lip in reach (or a hang
 * under a high one); in the air the catch; from a hang or a climb the
 * climb up over the lip held.
 *
 * Returns: %TRUE when a move started
 */
gboolean
lf_player_motor_parkour_mantle_now(LfPlayerMotor *self);

/**
 * lf_player_motor_parkour_release:
 * @self: an #LfPlayerMotor
 *
 * Lets go of a hang or a free climb: the body falls from there.
 *
 * Returns: %TRUE when something was held
 */
gboolean
lf_player_motor_parkour_release(LfPlayerMotor *self);

/**
 * lf_player_motor_parkour_leap:
 * @self: an #LfPlayerMotor
 * @way: where to leap
 *
 * A leap from a hang (up to a lip above, left or right to a hold along
 * the wall, back off it) or from a free climb (back only), scaled by the
 * Jumping skill.
 *
 * Returns: %TRUE when the leap started
 */
gboolean
lf_player_motor_parkour_leap(
	LfPlayerMotor *self,
	LfParkourLeap  way
);

/**
 * lf_player_motor_parkour_climb_down:
 * @self: an #LfPlayerMotor
 *
 * Steps off the edge behind the body backwards and lowers it into a
 * hang under the edge (needs %LF_PARKOUR_CLIMB_DOWN and %LF_PARKOUR_HANG).
 *
 * Returns: %TRUE when the lower started
 */
gboolean
lf_player_motor_parkour_climb_down(LfPlayerMotor *self);

G_END_DECLS

#endif /* LF_PLAYER_MOTOR_H */
