/*
 * lf-vr-rig.h - the headset's tracking space mapped into the world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  An #LfVrRig turns poses in the VR runtime's tracking
 * space (metres, Y up, -Z ahead, as #LrgVRService reports them) into
 * engine space: the head lands on the camera rig's eye (the anchor), the
 * tracking space turns with the body yaw (snap or smooth turning through
 * #LrgVRComfort), and real head motion is added on top, so looking around
 * never turns the body.  Pure math: it reads no device.  See
 * docs/vr/rig.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VR_RIG_H
#define LF_VR_RIG_H

#include <glib-object.h>
#include <libregnum.h>

G_BEGIN_DECLS

/**
 * LF_VR_REFERENCE_EYE_HEIGHT:
 *
 * The standing eye height (metres) a calibrated head maps to: the
 * camera rig's %LF_CAMERA_RIG_EYE_HEIGHT.  A standing player who crouches
 * in the room lowers the view by as much as the head went down.
 */
#define LF_VR_REFERENCE_EYE_HEIGHT (1.7f)

#define LF_TYPE_VR_RIG (lf_vr_rig_get_type())

G_DECLARE_FINAL_TYPE(LfVrRig, lf_vr_rig, LF, VR_RIG, GObject)

/**
 * lf_vr_rig_new: (skip)
 * @comfort: (nullable): the comfort state to turn and calibrate with,
 *   %NULL for one with default settings
 *
 * Returns: (transfer full): a rig at the origin, body yaw 0, waiting for
 *   its first head pose to recentre on
 */
LfVrRig *
lf_vr_rig_new(LrgVRComfort *comfort);

/**
 * lf_vr_rig_get_comfort: (skip)
 * @self: an #LfVrRig
 *
 * Returns: (transfer none): the comfort state
 */
LrgVRComfort *
lf_vr_rig_get_comfort(LfVrRig *self);

/**
 * lf_vr_rig_set_anchor:
 * @self: an #LfVrRig
 * @eye: (array fixed-size=3): the engine position the calibrated head
 *   sits at: the camera rig's first-person eye
 */
void
lf_vr_rig_set_anchor(
	LfVrRig      *self,
	const gfloat *eye
);

/**
 * lf_vr_rig_get_anchor:
 * @self: an #LfVrRig
 * @eye: (out caller-allocates) (array fixed-size=3): the anchor
 */
void
lf_vr_rig_get_anchor(
	LfVrRig *self,
	gfloat  *eye
);

/**
 * lf_vr_rig_set_body_yaw:
 * @self: an #LfVrRig
 * @yaw: degrees, #LfCameraRig convention (0 = +Z, 90 = +X)
 *
 * The heading the recentred head faces when it looks straight ahead.
 */
void
lf_vr_rig_set_body_yaw(
	LfVrRig *self,
	gfloat   yaw
);

/**
 * lf_vr_rig_get_body_yaw:
 * @self: an #LfVrRig
 *
 * Returns: the body yaw in degrees
 */
gfloat
lf_vr_rig_get_body_yaw(LfVrRig *self);

/**
 * lf_vr_rig_set_height_offset:
 * @self: an #LfVrRig
 * @offset: metres added to every height (vr.height: a taller or shorter
 *   view than the calibration gives)
 */
void
lf_vr_rig_set_height_offset(
	LfVrRig *self,
	gfloat   offset
);

/**
 * lf_vr_rig_set_head_pose:
 * @self: an #LfVrRig
 * @pose: (array fixed-size=16): the head pose in tracking space
 *   (column-major, metres)
 *
 * The frame's head pose.  The first one after creation or
 * lf_vr_rig_recenter() recentres: its heading becomes the body's
 * forward, its floor position the body's, and its height is calibrated
 * to %LF_VR_REFERENCE_EYE_HEIGHT (lrg_vr_comfort_calibrate_height()).
 * An identity pose means "not tracked yet" and is ignored.
 *
 * Returns: %TRUE when the pose was taken
 */
gboolean
lf_vr_rig_set_head_pose(
	LfVrRig      *self,
	const gfloat *pose
);

/**
 * lf_vr_rig_absorb:
 * @self: an #LfVrRig
 * @dx: engine X the body walked
 * @dz: engine Z the body walked
 *
 * Room-scale walking (vr.room-scale): once the body has been moved by
 * the head's own step, the step is taken out of the head's offset (the
 * tracking centre moves with it) so the view does not count it twice.
 */
void
lf_vr_rig_absorb(
	LfVrRig *self,
	gfloat   dx,
	gfloat   dz
);

/**
 * lf_vr_rig_recenter:
 * @self: an #LfVrRig
 *
 * The next head pose recentres and recalibrates (and resets the comfort
 * state's vignette and snap turn).
 */
void
lf_vr_rig_recenter(LfVrRig *self);

/**
 * lf_vr_rig_is_centred:
 * @self: an #LfVrRig
 *
 * Returns: %TRUE once a head pose recentred the rig
 */
gboolean
lf_vr_rig_is_centred(LfVrRig *self);

/**
 * lf_vr_rig_turn:
 * @self: an #LfVrRig
 * @stick_x: the turn stick, -1 (left) .. 1 (right)
 * @delta: seconds
 *
 * One frame of comfort turning (lrg_vr_comfort_turn()) applied to the
 * body yaw; turning right lowers the yaw (the #LfCameraRig convention).
 *
 * Returns: the degrees turned to the right this frame
 */
gfloat
lf_vr_rig_turn(
	LfVrRig *self,
	gfloat   stick_x,
	gfloat   delta
);

/**
 * lf_vr_rig_pose_to_world:
 * @self: an #LfVrRig
 * @pose: (array fixed-size=16): a pose in tracking space
 * @out: (out caller-allocates) (array fixed-size=16): the pose in engine
 *   space (rotation and position)
 */
void
lf_vr_rig_pose_to_world(
	LfVrRig      *self,
	const gfloat *pose,
	gfloat       *out
);

/**
 * lf_vr_rig_pose_ray:
 * @self: an #LfVrRig
 * @pose: (array fixed-size=16): a pose in tracking space (a controller's
 *   aim pose)
 * @origin: (out caller-allocates) (array fixed-size=3): its engine
 *   position
 * @direction: (out caller-allocates) (array fixed-size=3): the unit
 *   engine direction it points (its -Z axis)
 */
void
lf_vr_rig_pose_ray(
	LfVrRig      *self,
	const gfloat *pose,
	gfloat       *origin,
	gfloat       *direction
);

/**
 * lf_vr_rig_get_head:
 * @self: an #LfVrRig
 * @position: (out caller-allocates) (optional) (array fixed-size=3): the
 *   head's engine position
 * @yaw: (out) (optional): the head's heading, degrees (#LfCameraRig
 *   convention)
 * @pitch: (out) (optional): degrees, positive up
 *
 * The last head pose in engine space: what the camera looks along.
 */
void
lf_vr_rig_get_head(
	LfVrRig *self,
	gfloat  *position,
	gfloat  *yaw,
	gfloat  *pitch
);

/**
 * lf_vr_rig_get_head_axes:
 * @self: an #LfVrRig
 * @right: (out caller-allocates) (optional) (array fixed-size=3): the
 *   head's right, engine space
 * @up: (out caller-allocates) (optional) (array fixed-size=3): its up
 * @forward: (out caller-allocates) (optional) (array fixed-size=3): its
 *   forward
 */
void
lf_vr_rig_get_head_axes(
	LfVrRig *self,
	gfloat  *right,
	gfloat  *up,
	gfloat  *forward
);

/**
 * lf_vr_rig_get_view:
 * @self: an #LfVrRig
 * @eye_pose: (array fixed-size=16): an eye's pose in tracking space
 *   (lrg_vr_service_begin_view())
 * @view: (out caller-allocates) (array fixed-size=16): the engine view
 *   matrix for that eye (column-major, the inverse of its world pose)
 * @eye: (out caller-allocates) (optional) (array fixed-size=3): the eye's
 *   engine position (billboards and culling face it)
 */
void
lf_vr_rig_get_view(
	LfVrRig      *self,
	const gfloat *eye_pose,
	gfloat       *view,
	gfloat       *eye
);

G_END_DECLS

#endif /* LF_VR_RIG_H */
