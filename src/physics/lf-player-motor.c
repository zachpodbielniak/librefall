/*
 * lf-player-motor.c - the player's body: walk, run, sneak, crouch, jump, fall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.3 ports Daggerfall Unity's PlayerMotor,
 * AcrobatMotor, PlayerSpeedChanger and PlayerHeightChanger (MIT) here.
 * The stub keeps position, noclip and the Speed attribute so callers
 * can be written against it; lf_player_motor_step() does not move.
 */

#include "librefall.h"

#include <string.h>

struct _LfPlayerMotor {
	GObject           parent_instance;

	LfConfig         *config;     /* owned */
	LfHookBus        *hooks;      /* owned, nullable */
	LfCollisionWorld *collision;  /* owned, nullable */
	gfloat            feet[3];
	gint              speed_attribute;
	gboolean          noclip;
};

G_DEFINE_FINAL_TYPE(LfPlayerMotor, lf_player_motor, G_TYPE_OBJECT)

static void
lf_player_motor_dispose(GObject *object)
{
	LfPlayerMotor *self;

	self = LF_PLAYER_MOTOR(object);
	g_clear_object(&self->collision);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_player_motor_parent_class)->dispose(object);
}

static void
lf_player_motor_class_init(LfPlayerMotorClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_player_motor_dispose;
}

static void
lf_player_motor_init(LfPlayerMotor *self)
{
	self->speed_attribute = LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE;
}

LfPlayerMotor *
lf_player_motor_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfPlayerMotor *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfPlayerMotor *)g_object_new(LF_TYPE_PLAYER_MOTOR, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	g_object_get(config, "debug-noclip", &self->noclip, NULL);
	return self;
}

void
lf_player_motor_set_collision_world(
	LfPlayerMotor    *self,
	LfCollisionWorld *world
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(world == NULL || LF_IS_COLLISION_WORLD(world));

	g_set_object(&self->collision, world);
}

LfCollisionWorld *
lf_player_motor_get_collision_world(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), NULL);

	return self->collision;
}

/* stub: U2.3 moves the capsule */
void
lf_player_motor_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(input != NULL);

	(void)delta;
}

void
lf_player_motor_set_position(
	LfPlayerMotor *self,
	const gfloat  *feet
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(feet != NULL);

	memcpy(self->feet, feet, sizeof(self->feet));
}

void
lf_player_motor_get_position(
	LfPlayerMotor *self,
	gfloat        *feet
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(feet != NULL);

	memcpy(feet, self->feet, sizeof(self->feet));
}

/* the eye sits LF_PLAYER_MOTOR_EYE_OFFSET below the standing capsule top */
void
lf_player_motor_get_eye_position(
	LfPlayerMotor *self,
	gfloat        *eye
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(eye != NULL);

	eye[0] = self->feet[0];
	eye[1] = self->feet[1] + LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
	eye[2] = self->feet[2];
}

void
lf_player_motor_translate(
	LfPlayerMotor *self,
	const gfloat  *offset
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(offset != NULL);

	self->feet[0] += offset[0];
	self->feet[1] += offset[1];
	self->feet[2] += offset[2];
}

gfloat
lf_player_motor_get_height(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PLAYER_MOTOR_STANDING_HEIGHT);

	return LF_PLAYER_MOTOR_STANDING_HEIGHT;
}

/* stub: the motor never moves before U2.3 */
LfMotorState
lf_player_motor_get_state(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_MOTOR_STATE_IDLE);

	return self->noclip ? LF_MOTOR_STATE_NOCLIP : LF_MOTOR_STATE_IDLE;
}

/* stub: no ground before U2.3 */
gboolean
lf_player_motor_is_grounded(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return FALSE;
}

void
lf_player_motor_get_velocity(
	LfPlayerMotor *self,
	gfloat        *velocity
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(velocity != NULL);

	velocity[0] = 0.0f;
	velocity[1] = 0.0f;
	velocity[2] = 0.0f;
}

/* stub: U2.3 ports PlayerSpeedChanger */
gfloat
lf_player_motor_get_speed(
	LfPlayerMotor *self,
	LfMotorState   state
){
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	(void)state;
	return 0.0f;
}

void
lf_player_motor_set_speed_attribute(
	LfPlayerMotor *self,
	gint           speed
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->speed_attribute = CLAMP(speed, 1, 100);
}

gint
lf_player_motor_get_speed_attribute(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE);

	return self->speed_attribute;
}

void
lf_player_motor_set_noclip(
	LfPlayerMotor *self,
	gboolean       noclip
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->noclip = noclip;
}

gboolean
lf_player_motor_get_noclip(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->noclip;
}

/* stub: nothing ever lands before U2.3 */
gfloat
lf_player_motor_get_last_fall_distance(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	return 0.0f;
}
