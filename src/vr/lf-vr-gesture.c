/*
 * lf-vr-gesture.c - controller swings and thrusts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7; see lf-vr-gesture.h.  The swing's sectors are the
 * mouse gesture's (lf_melee_gesture_direction(), DFU WeaponManager
 * TrackMouseAttack), fed the hand's velocity on the head's axes instead
 * of the summed mouse motion.
 */

#include "librefall.h"
#include "combat/lf-combat-private.h"
#include "vr/lf-vr-private.h"

#include <math.h>
#include <string.h>

struct _LfVrGesture {
	GObject  parent_instance;

	gfloat   swing_speed;
	gboolean started;
	gfloat   last[3];
	gfloat   velocity[3];
	gboolean swing_armed;
	gboolean thrust_armed;
};

G_DEFINE_FINAL_TYPE(LfVrGesture, lf_vr_gesture, G_TYPE_OBJECT)

static void
lf_vr_gesture_class_init(LfVrGestureClass *klass)
{
	(void)klass;
}

static void
lf_vr_gesture_init(LfVrGesture *self)
{
	self->swing_speed = LF_VR_SWING_SPEED;
	self->swing_armed = TRUE;
	self->thrust_armed = TRUE;
}

LfVrGesture *
lf_vr_gesture_new(void)
{
	return (LfVrGesture *)g_object_new(LF_TYPE_VR_GESTURE, NULL);
}

void
lf_vr_gesture_set_swing_speed(
	LfVrGesture *self,
	gfloat       speed
){
	g_return_if_fail(LF_IS_VR_GESTURE(self));

	if (!isfinite(speed))
		return;
	self->swing_speed = CLAMP(speed, 0.5f, 10.0f);
}

gfloat
lf_vr_gesture_get_swing_speed(LfVrGesture *self)
{
	g_return_val_if_fail(LF_IS_VR_GESTURE(self), LF_VR_SWING_SPEED);

	return self->swing_speed;
}

void
lf_vr_gesture_feed(
	LfVrGesture  *self,
	const gfloat *position,
	gfloat        delta
){
	gfloat alpha;
	gint i;

	g_return_if_fail(LF_IS_VR_GESTURE(self));
	g_return_if_fail(position != NULL);

	if (!isfinite(position[0]) || !isfinite(position[1]) || !isfinite(position[2]))
		return;
	if (!self->started || !(delta > 0.0f)) {
		/* the first position (or a frame without time) only starts */
		if (!self->started)
			memset(self->velocity, 0, sizeof(self->velocity));
		memcpy(self->last, position, sizeof(self->last));
		self->started = TRUE;
		return;
	}

	/* an exponential average, the same at any frame rate */
	alpha = 1.0f - expf(-delta / LF_VR_GESTURE_SMOOTHING);
	for (i = 0; i < 3; i++) {
		gfloat raw;

		raw = (position[i] - self->last[i]) / delta;
		self->velocity[i] += (raw - self->velocity[i]) * alpha;
	}
	memcpy(self->last, position, sizeof(self->last));
}

gfloat
lf_vr_gesture_get_velocity(
	LfVrGesture *self,
	gfloat      *velocity
){
	g_return_val_if_fail(LF_IS_VR_GESTURE(self), 0.0f);

	if (velocity != NULL)
		memcpy(velocity, self->velocity, sizeof(self->velocity));
	return sqrtf(lf_vr_vec3_dot(self->velocity, self->velocity));
}

LfSwingDirection
lf_vr_gesture_take_swing(
	LfVrGesture  *self,
	const gfloat *right,
	const gfloat *up
){
	gfloat speed;

	g_return_val_if_fail(LF_IS_VR_GESTURE(self), LF_SWING_DIRECTION_NONE);
	g_return_val_if_fail(right != NULL && up != NULL, LF_SWING_DIRECTION_NONE);

	speed = sqrtf(lf_vr_vec3_dot(self->velocity, self->velocity));
	/* re-arm only once the hand slowed: one swing per stroke */
	if (speed < self->swing_speed * 0.5f)
		self->swing_armed = TRUE;
	if (!self->swing_armed || speed < self->swing_speed)
		return LF_SWING_DIRECTION_NONE;
	self->swing_armed = FALSE;
	return lf_melee_gesture_direction(lf_vr_vec3_dot(self->velocity, right),
	                                  lf_vr_vec3_dot(self->velocity, up));
}

gboolean
lf_vr_gesture_take_thrust(
	LfVrGesture  *self,
	const gfloat *forward
){
	gfloat ahead;

	g_return_val_if_fail(LF_IS_VR_GESTURE(self), FALSE);
	g_return_val_if_fail(forward != NULL, FALSE);

	ahead = lf_vr_vec3_dot(self->velocity, forward);
	if (ahead < LF_VR_THRUST_SPEED * 0.5f)
		self->thrust_armed = TRUE;
	if (!self->thrust_armed || ahead < LF_VR_THRUST_SPEED)
		return FALSE;
	self->thrust_armed = FALSE;
	return TRUE;
}

void
lf_vr_gesture_reset(LfVrGesture *self)
{
	g_return_if_fail(LF_IS_VR_GESTURE(self));

	self->started = FALSE;
	memset(self->velocity, 0, sizeof(self->velocity));
	self->swing_armed = TRUE;
	self->thrust_armed = TRUE;
}
