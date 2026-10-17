/*
 * lf-motor-types.c - value types of the player's movement modes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane: registers LfMotorMode, LfWaterDepth and the boxed
 * LfMotorAbilities (see lf-motor-types.h and docs/physics/movement.org).
 */

#include "librefall.h"

#include <string.h>

/* the motor's defaults until the player entity provides its own */
#define DEFAULT_SKILL (50)
#define DEFAULT_LUCK  (50)

G_DEFINE_ENUM_TYPE(LfMotorMode, lf_motor_mode,
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_GROUND, "ground"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_SWIM, "swim"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_CLIMB, "climb"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_HANG, "hang"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_RAPPEL, "rappel"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_LEVITATE, "levitate"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_NOCLIP, "noclip"),
	G_DEFINE_ENUM_VALUE(LF_MOTOR_MODE_PARKOUR, "parkour"))

G_DEFINE_ENUM_TYPE(LfWaterDepth, lf_water_depth,
	G_DEFINE_ENUM_VALUE(LF_WATER_DEPTH_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_WATER_DEPTH_SHALLOW, "shallow"),
	G_DEFINE_ENUM_VALUE(LF_WATER_DEPTH_SWIMMING, "swimming"),
	G_DEFINE_ENUM_VALUE(LF_WATER_DEPTH_SUBMERGED, "submerged"))

G_DEFINE_BOXED_TYPE(LfMotorAbilities, lf_motor_abilities,
                    lf_motor_abilities_copy, lf_motor_abilities_free)

void
lf_motor_abilities_init(LfMotorAbilities *out)
{
	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	out->running = DEFAULT_SKILL;
	out->jumping = 0;
	out->swimming = DEFAULT_SKILL;
	out->climbing = DEFAULT_SKILL;
	out->luck = DEFAULT_LUCK;
}

LfMotorAbilities *
lf_motor_abilities_copy(const LfMotorAbilities *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfMotorAbilities *)g_memdup2(self, sizeof(LfMotorAbilities));
}

void
lf_motor_abilities_free(LfMotorAbilities *self)
{
	g_free(self);
}
