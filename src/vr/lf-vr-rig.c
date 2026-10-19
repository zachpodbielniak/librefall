/*
 * lf-vr-rig.c - the headset's tracking space mapped into the world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The mapping, for a point p and a rotation R in tracking space:
 *
 *   world(p).xz = anchor.xz + Ry(phi) * (p.xz - centre.xz)
 *   world(p).y  = anchor.y + (p.y - centre.y) + height offset
 *   world(R)    = Ry(phi) * R
 *
 * phi = body yaw + pi - head heading at the recentre, so tracking's -Z
 * at the recentre is the body's forward (sin yaw, 0, cos yaw).  centre.y
 * is the reference eye height minus the calibration's adjustment: the
 * calibrated head is at the anchor, a crouch lowers it.  Seated, the
 * head's height is the anchor's every frame (centre.y follows the head).
 */

#include "librefall.h"
#include "vr/lf-vr-private.h"

#include <math.h>
#include <string.h>

struct _LfVrRig {
	GObject       parent_instance;

	LrgVRComfort *comfort;      /* owned */
	gfloat        anchor[3];
	gfloat        body_yaw;     /* degrees */
	gfloat        height_offset;
	gboolean      centred;
	gfloat        heading0;     /* radians: head heading at the recentre */
	gfloat        centre[3];    /* tracking point under the anchor */
	gfloat        head[16];     /* last head pose, tracking space */
};

G_DEFINE_FINAL_TYPE(LfVrRig, lf_vr_rig, G_TYPE_OBJECT)

static void
lf_vr_rig_finalize(GObject *object)
{
	LfVrRig *self;

	self = LF_VR_RIG(object);
	g_clear_object(&self->comfort);
	G_OBJECT_CLASS(lf_vr_rig_parent_class)->finalize(object);
}

static void
lf_vr_rig_class_init(LfVrRigClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_vr_rig_finalize;
}

static void
lf_vr_rig_init(LfVrRig *self)
{
	lf_vr_mat4_identity(self->head);
}

LfVrRig *
lf_vr_rig_new(LrgVRComfort *comfort)
{
	LfVrRig *self;

	g_return_val_if_fail(comfort == NULL || LRG_IS_VR_COMFORT(comfort), NULL);

	self = (LfVrRig *)g_object_new(LF_TYPE_VR_RIG, NULL);
	self->comfort = comfort != NULL ? (LrgVRComfort *)g_object_ref(comfort) : lrg_vr_comfort_new(NULL);
	return self;
}

LrgVRComfort *
lf_vr_rig_get_comfort(LfVrRig *self)
{
	g_return_val_if_fail(LF_IS_VR_RIG(self), NULL);

	return self->comfort;
}

void
lf_vr_rig_set_anchor(
	LfVrRig      *self,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_VR_RIG(self));
	g_return_if_fail(eye != NULL);

	memcpy(self->anchor, eye, sizeof(self->anchor));
}

void
lf_vr_rig_get_anchor(
	LfVrRig *self,
	gfloat  *eye
){
	g_return_if_fail(LF_IS_VR_RIG(self));
	g_return_if_fail(eye != NULL);

	memcpy(eye, self->anchor, sizeof(self->anchor));
}

void
lf_vr_rig_set_body_yaw(
	LfVrRig *self,
	gfloat   yaw
){
	g_return_if_fail(LF_IS_VR_RIG(self));

	if (!isfinite(yaw))
		return;
	self->body_yaw = (gfloat)fmod((gdouble)yaw, 360.0);
}

gfloat
lf_vr_rig_get_body_yaw(LfVrRig *self)
{
	g_return_val_if_fail(LF_IS_VR_RIG(self), 0.0f);

	return self->body_yaw;
}

void
lf_vr_rig_set_height_offset(
	LfVrRig *self,
	gfloat   offset
){
	g_return_if_fail(LF_IS_VR_RIG(self));

	self->height_offset = isfinite(offset) ? offset : 0.0f;
}

/* the heading of a pose: the rotation about +Y that takes -Z to its
 * flattened forward */
static gfloat
pose_heading(const gfloat *pose)
{
	gfloat fx;
	gfloat fz;

	fx = -pose[8];
	fz = -pose[10];
	if (fabsf(fx) < 1e-6f && fabsf(fz) < 1e-6f)
		return 0.0f;
	return atan2f(-fx, -fz);
}

gboolean
lf_vr_rig_set_head_pose(
	LfVrRig      *self,
	const gfloat *pose
){
	LrgVRComfortSettings *settings;

	g_return_val_if_fail(LF_IS_VR_RIG(self), FALSE);
	g_return_val_if_fail(pose != NULL, FALSE);

	/* a runtime reports identity until it tracks: keep the last pose */
	if (lf_vr_mat4_is_identity(pose))
		return FALSE;
	memcpy(self->head, pose, sizeof(self->head));

	/* --- the first pose after a recentre: heading, floor point, height --- */
	if (!self->centred || lrg_vr_comfort_needs_calibration(self->comfort)) {
		if (!self->centred) {
			self->heading0 = pose_heading(pose);
			self->centre[0] = pose[12];
			self->centre[2] = pose[14];
		}
		lrg_vr_comfort_calibrate_height(self->comfort, pose[13], LF_VR_REFERENCE_EYE_HEIGHT);
		self->centred = TRUE;
	}

	/* --- the head height maps to the anchor, less a real crouch --- */
	settings = lrg_vr_comfort_get_settings(self->comfort);
	if (lrg_vr_comfort_settings_get_seated(settings))
		self->centre[1] = pose[13];
	else
		self->centre[1] = LF_VR_REFERENCE_EYE_HEIGHT -
		                  lrg_vr_comfort_settings_get_height_adjustment(settings);
	return TRUE;
}

static gfloat rig_phi(LfVrRig *self);

/*
 * lf_vr_rig_absorb:
 * The mapping is world.xz = anchor.xz + R(phi) * (p.xz - centre.xz), R
 * taking (x, z) to (x c + z s, z c - x s).  The body moved by (dx, dz) in
 * the world; moving the centre by R^-1 (dx, dz) = (dx c - dz s, dx s + dz c)
 * leaves the head's world position where it was while the anchor follows
 * the body.
 */
void
lf_vr_rig_absorb(
	LfVrRig *self,
	gfloat   dx,
	gfloat   dz
){
	gfloat phi;
	gfloat c;
	gfloat s;

	g_return_if_fail(LF_IS_VR_RIG(self));

	if (!isfinite(dx) || !isfinite(dz) || !self->centred)
		return;
	phi = rig_phi(self);
	c = cosf(phi);
	s = sinf(phi);
	self->centre[0] += dx * c - dz * s;
	self->centre[2] += dx * s + dz * c;
}

void
lf_vr_rig_recenter(LfVrRig *self)
{
	g_return_if_fail(LF_IS_VR_RIG(self));

	self->centred = FALSE;
	lrg_vr_comfort_reset(self->comfort);
}

gboolean
lf_vr_rig_is_centred(LfVrRig *self)
{
	g_return_val_if_fail(LF_IS_VR_RIG(self), FALSE);

	return self->centred;
}

gfloat
lf_vr_rig_turn(
	LfVrRig *self,
	gfloat   stick_x,
	gfloat   delta
){
	gfloat degrees;

	g_return_val_if_fail(LF_IS_VR_RIG(self), 0.0f);

	if (!isfinite(stick_x) || !isfinite(delta))
		return 0.0f;
	degrees = lrg_vr_comfort_turn(self->comfort, stick_x, delta);
	if (degrees != 0.0f)
		lf_vr_rig_set_body_yaw(self, self->body_yaw - degrees);
	return degrees;
}

/* phi: the tracking space's rotation about +Y into engine space */
static gfloat
rig_phi(LfVrRig *self)
{
	return self->body_yaw * (gfloat)G_PI / 180.0f + (gfloat)G_PI - self->heading0;
}

void
lf_vr_rig_pose_to_world(
	LfVrRig      *self,
	const gfloat *pose,
	gfloat       *out
){
	gfloat phi;
	gfloat c;
	gfloat s;
	gfloat dx;
	gfloat dz;
	gint col;

	g_return_if_fail(LF_IS_VR_RIG(self));
	g_return_if_fail(pose != NULL && out != NULL);

	phi = rig_phi(self);
	c = cosf(phi);
	s = sinf(phi);

	/* the rotation's columns turn about +Y: x' = x c + z s, z' = z c - x s */
	for (col = 0; col < 3; col++) {
		gfloat x;
		gfloat z;

		x = pose[col * 4 + 0];
		z = pose[col * 4 + 2];
		out[col * 4 + 0] = x * c + z * s;
		out[col * 4 + 1] = pose[col * 4 + 1];
		out[col * 4 + 2] = z * c - x * s;
		out[col * 4 + 3] = 0.0f;
	}

	/* the position: about the centre, onto the anchor */
	dx = pose[12] - self->centre[0];
	dz = pose[14] - self->centre[2];
	out[12] = self->anchor[0] + dx * c + dz * s;
	out[13] = self->anchor[1] + (pose[13] - self->centre[1]) + self->height_offset;
	out[14] = self->anchor[2] + dz * c - dx * s;
	out[15] = 1.0f;
}

void
lf_vr_rig_pose_ray(
	LfVrRig      *self,
	const gfloat *pose,
	gfloat       *origin,
	gfloat       *direction
){
	gfloat world[16];

	g_return_if_fail(LF_IS_VR_RIG(self));
	g_return_if_fail(pose != NULL && origin != NULL && direction != NULL);

	lf_vr_rig_pose_to_world(self, pose, world);
	origin[0] = world[12];
	origin[1] = world[13];
	origin[2] = world[14];
	direction[0] = -world[8];
	direction[1] = -world[9];
	direction[2] = -world[10];
	lf_vr_vec3_normalize(direction);
}

void
lf_vr_rig_get_head(
	LfVrRig *self,
	gfloat  *position,
	gfloat  *yaw,
	gfloat  *pitch
){
	gfloat world[16];
	gfloat forward[3];

	g_return_if_fail(LF_IS_VR_RIG(self));

	lf_vr_rig_pose_to_world(self, self->head, world);
	if (position != NULL) {
		position[0] = world[12];
		position[1] = world[13];
		position[2] = world[14];
	}
	forward[0] = -world[8];
	forward[1] = -world[9];
	forward[2] = -world[10];
	lf_vr_vec3_normalize(forward);
	lf_vr_direction_to_look(forward, yaw, pitch);
}

void
lf_vr_rig_get_head_axes(
	LfVrRig *self,
	gfloat  *right,
	gfloat  *up,
	gfloat  *forward
){
	gfloat world[16];
	gint i;

	g_return_if_fail(LF_IS_VR_RIG(self));

	lf_vr_rig_pose_to_world(self, self->head, world);
	for (i = 0; i < 3; i++) {
		if (right != NULL)
			right[i] = world[i];
		if (up != NULL)
			up[i] = world[4 + i];
		if (forward != NULL)
			forward[i] = -world[8 + i];
	}
}

void
lf_vr_rig_get_view(
	LfVrRig      *self,
	const gfloat *eye_pose,
	gfloat       *view,
	gfloat       *eye
){
	gfloat world[16];

	g_return_if_fail(LF_IS_VR_RIG(self));
	g_return_if_fail(eye_pose != NULL && view != NULL);

	lf_vr_rig_pose_to_world(self, eye_pose, world);
	lf_vr_mat4_invert_rigid(world, view);
	if (eye != NULL) {
		eye[0] = world[12];
		eye[1] = world[13];
		eye[2] = world[14];
	}
}
