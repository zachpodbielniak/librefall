/*
 * lf-motor-swim.c - swimming, water walking and the footstep cadence
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports the water tests of Daggerfall Unity's
 * PlayerEnterExit, the swimming half of LevitateMotor,
 * PlayerSpeedChanger.GetSwimSpeed and the step distance of
 * PlayerFootsteps (Daggerfall Unity, Copyright (c) Daggerfall Workshop,
 * MIT License; see docs/licenses.org).
 *
 * In a dungeon the player swims while the capsule centre + 0.30 is
 * below the block's water level: there is no gravity and no buoyancy,
 * the body moves along the heading at the swim speed, jump (up) rises
 * until the head reaches the surface, crouch (down) sinks, and an
 * overencumbered player sinks whatever they press.  Water walking
 * swims at the walking speed without sinking and, as classic does,
 * stands on the surface once the feet are out of the water.  Outside,
 * water is a terrain tile (lf_player_motor_set_on_water_tile()); the
 * ground motor walks it with the body sunk, at the swim speed.
 */

#include "librefall.h"
#include "physics/lf-player-motor-private.h"

#include <math.h>
#include <string.h>

/* FrictionMotor / LevitateMotor: diagonal input keeps the speed */
#define DIAGONAL_FACTOR    (0.7071f)
/* PlayerFootsteps' teleport guard (a step larger than this is a jump) */
#define TELEPORT_DISTANCE  (5.0f)
/* water walking: feet this close above the surface stand on it */
#define SURFACE_TOLERANCE  (0.05f)

gboolean
lf_motor_water_surface(
	LfPlayerMotor *self,
	const gfloat  *position,
	gfloat        *surface
){
	if (self->water != NULL)
		return lf_water_get_surface(self->water, position, surface);
	if (self->collision != NULL)
		return lf_collision_world_get_water_surface(self->collision, position, surface);
	return FALSE;
}

LfWaterDepth
lf_motor_water_depth(LfPlayerMotor *self)
{
	gfloat surface;

	if (!lf_motor_water_surface(self, self->feet, &surface))
		return LF_WATER_DEPTH_NONE;
	return lf_water_classify_depth(self->feet[1], self->height, surface);
}

gfloat
lf_motor_swim_speed(
	LfPlayerMotor *self,
	gfloat         base
){
	return base * ((gfloat)self->abilities.swimming / 200.0f) + base / 4.0f;
}

/*
 * lf_motor_water_update:
 * PlayerEnterExit.Update's dungeon branch: swimming below centre +
 * 0.30, submerged below centre + 0.95 (lf_water_classify_depth()).  The
 * first swimming step plays the large splash and cancels the movement
 * (LevitateMotor.SetSwimming), so a fall into water never hurts.
 */
void
lf_motor_water_update(LfPlayerMotor *self)
{
	gboolean was_swimming;
	gboolean water_walking;
	LfWaterDepth depth;

	was_swimming = self->swimming;
	water_walking = (self->magic & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) != 0;

	/* PlayerMotor.GetOnExteriorWaterMethod */
	self->tile_swimming = self->on_water_tile && !water_walking;

	depth = lf_motor_water_depth(self);
	self->swimming = depth >= LF_WATER_DEPTH_SWIMMING;
	if (self->tile_swimming && depth < LF_WATER_DEPTH_SWIMMING)
		depth = LF_WATER_DEPTH_SWIMMING;
	self->depth = depth;

	if (self->swimming && !was_swimming) {
		g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_SPLASH], 0);
		lf_motor_cancel_movement(self);
		self->step_distance = 0.0f;
	}
}

/*
 * lf_motor_swim_step:
 * LevitateMotor.Update + AddMovement while swimming (not levitating).
 */
void
lf_motor_swim_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfCollisionMove move;
	gboolean water_walking;
	gfloat forward[3];
	gfloat right[3];
	gfloat start[3];
	gfloat motion[3];
	gfloat factor;
	gfloat speed;
	gfloat up;
	gfloat surface;
	guint k;

	water_walking = (self->magic & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) != 0;
	memcpy(start, self->feet, sizeof(start));

	/* water walking moves at the motor's speed, swimming at the swim speed of the base */
	speed = water_walking ? self->speed : lf_motor_swim_speed(self, lf_motor_walk_speed(self));

	/* horizontal: along the heading, never up or down */
	lf_motor_heading_vectors(input->yaw, forward, right);
	factor = (input->forward != 0.0f && input->right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;

	/* vertical: sinking with too much weight, else jump rises, crouch sinks */
	if (self->abilities.overencumbered && !self->climbing && !water_walking)
		up = -1.0f;
	else if (input->up > 0.0f)
		up = 1.0f;
	else if (input->up < 0.0f || input->crouch)
		up = -1.0f;
	else
		up = 0.0f;

	/* the head stops at the surface (water walking climbs out onto it) */
	if (up > 0.0f && !water_walking && lf_motor_water_surface(self, self->feet, &surface) &&
	    self->feet[1] + 0.5f * self->height + LF_WATER_SURFACE_OFFSET >= surface)
		up = 0.0f;

	for (k = 0; k < 3; k++)
		self->move[k] = (forward[k] * input->forward + right[k] * input->right) * factor * speed;
	self->move[1] = up * speed;
	for (k = 0; k < 3; k++)
		motion[k] = self->move[k] * delta;
	lf_motor_move(self, motion, LF_PLAYER_MOTOR_STEP_HEIGHT, FALSE, &move);
	lf_motor_water_walk_clamp(self, start);

	self->moving = input->forward != 0.0f || input->right != 0.0f || up != 0.0f;
	self->grounded = self->touch_below;
	if (self->grounded)
		self->grounded_time += delta;
	else
		self->grounded_time = 0.0f;
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	/* no falls in water: one leaving the water starts at its edge */
	self->falling = FALSE;
	self->jumping = FALSE;
	self->fall_start = self->feet[1];
}

/*
 * lf_motor_water_walk_clamp:
 * Water walking: a body at or above the surface that moved down onto it
 * stands on the surface (a floor nothing else collides with).
 */
gboolean
lf_motor_water_walk_clamp(
	LfPlayerMotor *self,
	const gfloat  *start
){
	gfloat surface;

	if ((self->magic & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) == 0 ||
	    !lf_motor_water_surface(self, self->feet, &surface))
		return FALSE;
	if (start[1] < surface - SURFACE_TOLERANCE || self->feet[1] > surface)
		return FALSE;
	self->feet[1] = surface;
	self->touch_below = TRUE;
	self->swimming = FALSE;
	return TRUE;
}

/* the body stands on a water surface (water walking) */
static gboolean
on_water_surface(LfPlayerMotor *self)
{
	gfloat surface;

	if ((self->magic & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) == 0 ||
	    !lf_motor_water_surface(self, self->feet, &surface))
		return FALSE;
	return fabsf(self->feet[1] - surface) <= SURFACE_TOLERANCE;
}

/*
 * lf_motor_footsteps:
 * PlayerFootsteps.FixedUpdate's cadence: a step every 2.5 units of
 * horizontal travel on the ground or in water, half volume below half
 * speed (sneaking, crouching).  Losing the ground restarts the count;
 * walls, ceilings and rappels make no steps.
 */
void
lf_motor_footsteps(LfPlayerMotor *self)
{
	LfWaterDepth depth;
	gboolean in_water;
	gfloat dx;
	gfloat dz;
	gfloat moved;
	gdouble volume;

	in_water = self->swimming || self->tile_swimming;
	if (self->climbing || self->hanging || self->rappel_stage != LF_RAPPEL_INACTIVE ||
	    (!in_water && !self->grounded)) {
		self->step_distance = 0.0f;
		self->step_have_last = FALSE;
		return;
	}
	if (!self->step_have_last) {
		self->step_have_last = TRUE;
		self->step_last[0] = self->feet[0];
		self->step_last[1] = self->feet[2];
		return;
	}

	dx = self->feet[0] - self->step_last[0];
	dz = self->feet[2] - self->step_last[1];
	moved = sqrtf(dx * dx + dz * dz);
	self->step_last[0] = self->feet[0];
	self->step_last[1] = self->feet[2];
	if (moved > TELEPORT_DISTANCE) {
		self->step_distance = 0.0f;
		return;
	}
	if (!self->moving)
		return;

	self->step_distance += moved;
	if (self->step_distance <= LF_PLAYER_MOTOR_STEP_INTERVAL)
		return;
	self->step_distance = 0.0f;

	volume = (self->sneaking || (self->crouched && !in_water)) ? 0.5 : 1.0;
	depth = self->depth;
	if (on_water_surface(self))
		depth = LF_WATER_DEPTH_SHALLOW;
	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_FOOTSTEP], 0, (gint)depth, volume);
}
