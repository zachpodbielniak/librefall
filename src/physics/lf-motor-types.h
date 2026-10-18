/*
 * lf-motor-types.h - value types of the player's movement modes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane: the modes Daggerfall Unity's ClimbingMotor,
 * HangingMotor, RappelMotor and LevitateMotor (swimming and levitation)
 * put the player in, the water depth PlayerEnterExit and PlayerFootsteps
 * classify, and the character values the motors read from the player
 * entity (Daggerfall Unity, Copyright (c) Daggerfall Workshop, MIT
 * License; see docs/licenses.org and docs/physics/movement.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOTOR_TYPES_H
#define LF_MOTOR_TYPES_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfMotorMode:
 * @LF_MOTOR_MODE_GROUND: walking, running, jumping, falling (the
 *   #LfMotorState says which)
 * @LF_MOTOR_MODE_SWIM: swimming in dungeon water or on an exterior water
 *   tile (LevitateMotor.IsSwimming)
 * @LF_MOTOR_MODE_CLIMB: holding a wall (ClimbingMotor), possibly
 *   slipping down it
 * @LF_MOTOR_MODE_HANG: hanging from a ceiling (HangingMotor;
 *   `enhancements.advanced-climbing` only)
 * @LF_MOTOR_MODE_RAPPEL: swinging down from a ledge onto its face
 *   (RappelMotor; `enhancements.advanced-climbing` only)
 * @LF_MOTOR_MODE_LEVITATE: levitating (the Levitate effect)
 * @LF_MOTOR_MODE_NOCLIP: `debug.noclip`
 * @LF_MOTOR_MODE_PARKOUR: a parkour move, hang or free climb holds the
 *   body (M10; lf_player_motor_get_parkour_state() says which)
 *
 * Which of Daggerfall Unity's motors moves the player.  Value nicks
 * ("ground", "swim", ...) are the names scripts and saves use.
 */
typedef enum {
	LF_MOTOR_MODE_GROUND,
	LF_MOTOR_MODE_SWIM,
	LF_MOTOR_MODE_CLIMB,
	LF_MOTOR_MODE_HANG,
	LF_MOTOR_MODE_RAPPEL,
	LF_MOTOR_MODE_LEVITATE,
	LF_MOTOR_MODE_NOCLIP,
	LF_MOTOR_MODE_PARKOUR
} LfMotorMode;

GType lf_motor_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOTOR_MODE (lf_motor_mode_get_type())

/**
 * LfWaterDepth:
 * @LF_WATER_DEPTH_NONE: no water at the player (or above it)
 * @LF_WATER_DEPTH_SHALLOW: wading: the water reaches the legs
 *   (PlayerFootsteps' shallow splash steps)
 * @LF_WATER_DEPTH_SWIMMING: swimming, the head above the surface
 *   (PlayerEnterExit.IsPlayerSwimming)
 * @LF_WATER_DEPTH_SUBMERGED: swimming with the head under water: the
 *   player holds breath (PlayerEnterExit.IsPlayerSubmerged)
 *
 * How deep the player is in water, from Daggerfall Unity's comparisons
 * of the capsule centre against the block water level.
 */
typedef enum {
	LF_WATER_DEPTH_NONE,
	LF_WATER_DEPTH_SHALLOW,
	LF_WATER_DEPTH_SWIMMING,
	LF_WATER_DEPTH_SUBMERGED
} LfWaterDepth;

GType lf_water_depth_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WATER_DEPTH (lf_water_depth_get_type())

/**
 * LfMotorAbilities:
 * @running: live Running skill (run speed)
 * @jumping: live Jumping skill (jump speed, up to +50 %)
 * @swimming: live Swimming skill (swim speed)
 * @climbing: live Climbing skill (climbing skill checks)
 * @luck: live Luck (climbing skill checks)
 * @climbing_bonus: added to the Climbing skill before the checks
 *   (FormulaHelper.CalculateClimbingChance: +30 for Khajiit)
 * @athleticism: the career's Athleticism talent (+10 % jump speed)
 * @improved_athleticism: an Improved Athleticism effect (another +10 %)
 * @overencumbered: carried weight * 4 > 250 kg: the player sinks in
 *   water (LevitateMotor, PlayerEnterExit)
 *
 * The character values the movement motors read every step.  The
 * session's #LfMovement copies them from the player entity; tests and
 * scripts set them directly with lf_player_motor_set_abilities().
 * Plain value type.
 */
typedef struct {
	gint     running;
	gint     jumping;
	gint     swimming;
	gint     climbing;
	gint     luck;
	gint     climbing_bonus;
	gboolean athleticism;
	gboolean improved_athleticism;
	gboolean overencumbered;
} LfMotorAbilities;

GType lf_motor_abilities_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOTOR_ABILITIES (lf_motor_abilities_get_type())

/**
 * lf_motor_abilities_init:
 * @out: (out caller-allocates): the abilities to fill
 *
 * The values a motor starts with until a player entity provides them:
 * Running, Swimming and Climbing 50, Jumping 0 (the plain
 * %LF_PLAYER_MOTOR_JUMP_SPEED), Luck 50, no bonus, no talents.
 */
void
lf_motor_abilities_init(LfMotorAbilities *out);

/**
 * lf_motor_abilities_copy:
 * @self: an #LfMotorAbilities
 *
 * Returns: (transfer full): a copy
 */
LfMotorAbilities *
lf_motor_abilities_copy(const LfMotorAbilities *self);

/**
 * lf_motor_abilities_free:
 * @self: (nullable): an #LfMotorAbilities from lf_motor_abilities_copy()
 */
void
lf_motor_abilities_free(LfMotorAbilities *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMotorAbilities, lf_motor_abilities_free)

G_END_DECLS

#endif /* LF_MOTOR_TYPES_H */
