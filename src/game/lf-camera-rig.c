/*
 * lf-camera-rig.c - free, first-person and third-person cameras
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Direction convention (matches libregnum's 3D template): forward is
 * (sin yaw cos pitch, sin pitch, cos yaw cos pitch); with Y up in a
 * right-handed space the matching right vector is (-cos yaw, 0, sin yaw).
 */

#include "librefall.h"

#include <math.h>

#define PITCH_LIMIT (89.0f)
#define DEG2RAD(d) ((gfloat)((d) * G_PI / 180.0))

struct _LfCameraRig {
	GObject         parent_instance;

	LfHookBus      *hooks;
	LfCameraMode    mode;
	LfCameraMode    body_mode;     /* last first/third person mode */
	gfloat          player[3];
	gfloat          free_eye[3];
	gfloat          yaw;
	gfloat          pitch;
	gfloat          distance;
	gfloat          shoulder;
	gfloat          vertical_speed;
	gboolean        airborne;
	LfGroundFunc    ground;
	gpointer        ground_data;
	GDestroyNotify  ground_destroy;
};

G_DEFINE_FINAL_TYPE(LfCameraRig, lf_camera_rig, G_TYPE_OBJECT)

static void
lf_camera_rig_dispose(GObject *object)
{
	LfCameraRig *self;

	self = LF_CAMERA_RIG(object);
	g_clear_object(&self->hooks);
	lf_camera_rig_set_ground_func(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_camera_rig_parent_class)->dispose(object);
}

static void
lf_camera_rig_class_init(LfCameraRigClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_camera_rig_dispose;
}

static void
lf_camera_rig_init(LfCameraRig *self)
{
	self->mode = LF_CAMERA_MODE_FIRST_PERSON;
	self->body_mode = LF_CAMERA_MODE_FIRST_PERSON;
	self->distance = 4.0f;
	self->shoulder = 0.6f;
	self->yaw = 180.0f;
}

LfCameraRig *
lf_camera_rig_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfCameraRig *self;
	gdouble distance;
	gdouble shoulder;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfCameraRig *)g_object_new(LF_TYPE_CAMERA_RIG, NULL);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;

	g_object_get(config,
	             "camera-distance", &distance,
	             "camera-shoulder-offset", &shoulder,
	             NULL);
	self->distance = (gfloat)distance;
	self->shoulder = (gfloat)shoulder;

	/* the configured start mode, without a change notification */
	self->mode = lf_config_get_camera_mode(config);
	if (self->mode != LF_CAMERA_MODE_FREE)
		self->body_mode = self->mode;
	return self;
}

/* --- direction helpers --- */

static void
forward_flat(
	LfCameraRig *self,
	gfloat      *out
){
	out[0] = sinf(DEG2RAD(self->yaw));
	out[1] = 0.0f;
	out[2] = cosf(DEG2RAD(self->yaw));
}

static void
forward_full(
	LfCameraRig *self,
	gfloat      *out
){
	gfloat cp;

	cp = cosf(DEG2RAD(self->pitch));
	out[0] = sinf(DEG2RAD(self->yaw)) * cp;
	out[1] = sinf(DEG2RAD(self->pitch));
	out[2] = cosf(DEG2RAD(self->yaw)) * cp;
}

static void
right_vector(
	LfCameraRig *self,
	gfloat      *out
){
	out[0] = -cosf(DEG2RAD(self->yaw));
	out[1] = 0.0f;
	out[2] = sinf(DEG2RAD(self->yaw));
}

/* --- mode --- */

LfCameraMode
lf_camera_rig_get_mode(LfCameraRig *self)
{
	g_return_val_if_fail(LF_IS_CAMERA_RIG(self), LF_CAMERA_MODE_FIRST_PERSON);
	return self->mode;
}

void
lf_camera_rig_set_mode(
	LfCameraRig  *self,
	LfCameraMode  mode
){
	LfCameraMode previous;

	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (mode == self->mode)
		return;

	/* the free camera starts exactly where the view was */
	if (mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(self, self->free_eye);
	else
		self->body_mode = mode;

	previous = self->mode;
	self->mode = mode;

	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_CAMERA_MODE_CHANGED);
		lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_CAMERA_MODE, (gint)mode));
		lf_hook_event_set_string(event, "previous",
		                         lf_enum_to_nick(LF_TYPE_CAMERA_MODE, (gint)previous));
		lf_hook_bus_emit(self->hooks, event);
	}
}

void
lf_camera_rig_toggle_person(LfCameraRig *self)
{
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_set_mode(self, self->body_mode);
	else if (self->mode == LF_CAMERA_MODE_FIRST_PERSON)
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_THIRD_PERSON);
	else
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_FIRST_PERSON);
}

void
lf_camera_rig_toggle_free(LfCameraRig *self)
{
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_set_mode(self, self->body_mode);
	else
		lf_camera_rig_set_mode(self, LF_CAMERA_MODE_FREE);
}

/* --- state --- */

void
lf_camera_rig_set_player_position(
	LfCameraRig  *self,
	const gfloat *position
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(position != NULL);

	self->player[0] = position[0];
	self->player[1] = position[1];
	self->player[2] = position[2];
	self->vertical_speed = 0.0f;
	self->airborne = FALSE;

	if (self->mode == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(self, self->free_eye);
}

void
lf_camera_rig_get_player_position(
	LfCameraRig *self,
	gfloat      *position
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(position != NULL);

	position[0] = self->player[0];
	position[1] = self->player[1];
	position[2] = self->player[2];
}

void
lf_camera_rig_translate(
	LfCameraRig  *self,
	const gfloat *offset
){
	guint axis;

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(offset != NULL);

	/* both positions move so a free camera does not snap to the body */
	for (axis = 0; axis < 3; axis++) {
		self->player[axis] += offset[axis];
		self->free_eye[axis] += offset[axis];
	}
}

void
lf_camera_rig_set_look(
	LfCameraRig *self,
	gfloat       yaw,
	gfloat       pitch
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	self->yaw = fmodf(yaw, 360.0f);
	if (self->yaw < 0.0f)
		self->yaw += 360.0f;
	self->pitch = CLAMP(pitch, -PITCH_LIMIT, PITCH_LIMIT);
}

void
lf_camera_rig_get_look(
	LfCameraRig *self,
	gfloat      *yaw,
	gfloat      *pitch
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (yaw != NULL)
		*yaw = self->yaw;
	if (pitch != NULL)
		*pitch = self->pitch;
}

void
lf_camera_rig_set_ground_func(
	LfCameraRig    *self,
	LfGroundFunc    func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	if (self->ground_destroy != NULL)
		self->ground_destroy(self->ground_data);

	self->ground = func;
	self->ground_data = user_data;
	self->ground_destroy = destroy;
}

/* --- movement --- */

static void
update_free(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	gfloat fwd[3];
	gfloat right[3];
	gfloat speed;
	guint axis;

	forward_full(self, fwd);
	right_vector(self, right);
	speed = LF_CAMERA_RIG_FLY_SPEED * (input->run ? 4.0f : 1.0f) * delta;

	for (axis = 0; axis < 3; axis++)
		self->free_eye[axis] += (fwd[axis] * input->forward + right[axis] * input->right) * speed;
	self->free_eye[1] += input->up * speed;
}

static void
update_body(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	gfloat fwd[3];
	gfloat right[3];
	gfloat speed;
	gfloat ground;
	gboolean has_ground;

	forward_flat(self, fwd);
	right_vector(self, right);
	speed = LF_CAMERA_RIG_WALK_SPEED * (input->run ? 2.0f : 1.0f) * delta;

	self->player[0] += (fwd[0] * input->forward + right[0] * input->right) * speed;
	self->player[2] += (fwd[2] * input->forward + right[2] * input->right) * speed;

	ground = 0.0f;
	has_ground = self->ground != NULL &&
	             self->ground(self->player[0], self->player[2], &ground, self->ground_data);
	if (!has_ground)
		return;

	/* jumping and falling back to the ground */
	if (input->jump && !self->airborne) {
		self->vertical_speed = sqrtf(2.0f * LF_CAMERA_RIG_GRAVITY * LF_CAMERA_RIG_JUMP_HEIGHT);
		self->airborne = TRUE;
	}

	if (self->airborne) {
		self->vertical_speed -= LF_CAMERA_RIG_GRAVITY * delta;
		self->player[1] += self->vertical_speed * delta;
		if (self->player[1] <= ground) {
			self->player[1] = ground;
			self->vertical_speed = 0.0f;
			self->airborne = FALSE;
		}
	} else {
		self->player[1] = ground;
	}
}

void
lf_camera_rig_update(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(input != NULL);

	if (self->mode == LF_CAMERA_MODE_FREE)
		update_free(self, input, delta);
	else
		update_body(self, input, delta);
}

/* --- derived camera --- */

/* eye height point, shifted sideways in third person */
static void
pivot(
	LfCameraRig *self,
	gfloat      *out
){
	gfloat right[3];
	gfloat side;

	right_vector(self, right);
	side = self->mode == LF_CAMERA_MODE_THIRD_PERSON ? self->shoulder : 0.0f;
	out[0] = self->player[0] + right[0] * side;
	out[1] = self->player[1] + LF_CAMERA_RIG_EYE_HEIGHT;
	out[2] = self->player[2] + right[2] * side;
}

void
lf_camera_rig_get_eye(
	LfCameraRig *self,
	gfloat      *eye
){
	gfloat p[3];
	gfloat fwd[3];

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(eye != NULL);

	switch (self->mode) {
	case LF_CAMERA_MODE_FREE:
		eye[0] = self->free_eye[0];
		eye[1] = self->free_eye[1];
		eye[2] = self->free_eye[2];
		return;
	case LF_CAMERA_MODE_THIRD_PERSON:
		pivot(self, p);
		forward_full(self, fwd);
		eye[0] = p[0] - fwd[0] * self->distance;
		eye[1] = p[1] - fwd[1] * self->distance;
		eye[2] = p[2] - fwd[2] * self->distance;
		return;
	case LF_CAMERA_MODE_FIRST_PERSON:
	default:
		pivot(self, eye);
		return;
	}
}

void
lf_camera_rig_get_target(
	LfCameraRig *self,
	gfloat      *target
){
	gfloat eye[3];
	gfloat fwd[3];

	g_return_if_fail(LF_IS_CAMERA_RIG(self));
	g_return_if_fail(target != NULL);

	if (self->mode == LF_CAMERA_MODE_THIRD_PERSON) {
		/* look at the pivot so the player stays framed */
		pivot(self, target);
		return;
	}

	lf_camera_rig_get_eye(self, eye);
	forward_full(self, fwd);
	target[0] = eye[0] + fwd[0];
	target[1] = eye[1] + fwd[1];
	target[2] = eye[2] + fwd[2];
}

/* --- M2 contract stubs (U2.0); implemented by U2.3 --- */

/*
 * lf_camera_rig_set_body_driven:
 * Stub: the rig keeps moving the body itself until U2.3 lands.
 */
void
lf_camera_rig_set_body_driven(
	LfCameraRig *self,
	gboolean     driven
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	(void)driven;
}

/*
 * lf_camera_rig_set_eye_height:
 * Stub: the eye stays at LF_CAMERA_RIG_EYE_HEIGHT until U2.3 lands.
 */
void
lf_camera_rig_set_eye_height(
	LfCameraRig *self,
	gfloat       height
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	(void)height;
}

/*
 * lf_camera_rig_set_collision_world:
 * Stub: no spring arm until U2.3 lands.
 */
void
lf_camera_rig_set_collision_world(
	LfCameraRig      *self,
	LfCollisionWorld *world
){
	g_return_if_fail(LF_IS_CAMERA_RIG(self));

	(void)world;
}
