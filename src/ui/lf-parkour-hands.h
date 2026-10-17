/*
 * lf-parkour-hands.h - first-person hands on the ledge while climbing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 (U10.4).  Daggerfall Online's Parkour-Arc puts the hands off the
 * weapon and onto the wall while climbing (CLIMB4, src/combat/
 * climbHands.js; Copyright (c) 2026 Lattymoy, MIT License): the poses
 * here are re-derived from that behaviour and drawn procedurally (our
 * own shapes, no game art).  See docs/physics/parkour.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PARKOUR_HANDS_H
#define LF_PARKOUR_HANDS_H

#include <glib-object.h>
#include "physics/lf-parkour.h"
#include "physics/lf-player-motor.h"

G_BEGIN_DECLS

/**
 * LfParkourHandPose:
 * @visible: whether the hands are drawn (the weapon is not)
 * @left: (array fixed-size=4): the left hand's palm: x, y, width and
 *   height as shares of the view (0..1, y down)
 * @right: (array fixed-size=4): the right hand's palm, the same way
 * @curl: how far the fingers curl over the ledge, 0 (flat on the wall)
 *   to 1 (gripping a lip)
 * @strain: 0 relaxed to 1 a failing grip (the hands shake and pale)
 *
 * Where the two hands are in the first-person view.  Plain value type.
 */
typedef struct {
	gboolean visible;
	gfloat   left[4];
	gfloat   right[4];
	gfloat   curl;
	gfloat   strain;
} LfParkourHandPose;

GType lf_parkour_hand_pose_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARKOUR_HAND_POSE (lf_parkour_hand_pose_get_type())

/**
 * lf_parkour_hand_pose_copy:
 * @self: an #LfParkourHandPose
 *
 * Returns: (transfer full): a copy
 */
LfParkourHandPose *
lf_parkour_hand_pose_copy(const LfParkourHandPose *self);

/**
 * lf_parkour_hand_pose_free:
 * @self: (nullable): an #LfParkourHandPose from lf_parkour_hand_pose_copy()
 */
void
lf_parkour_hand_pose_free(LfParkourHandPose *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfParkourHandPose, lf_parkour_hand_pose_free)

/**
 * lf_parkour_hands_pose:
 * @state: the parkour state
 * @progress: the move's progress 0..1 (-1 outside a move)
 * @grip: the grip left 0..1
 * @time: seconds (a free climb's hands take turns, a failing grip shakes)
 * @out: (out caller-allocates): the pose
 *
 * The pose for a parkour state: on the lip by the head while hanging,
 * the hands taking turns up the wall in a free climb, pressing down on
 * the top as a mantle or a clamber lifts the body over it (gone once
 * over), one hand on the obstacle in a vault, reaching out in a leap,
 * sliding up onto the lip as a climb down lowers the body.  None
 * outside parkour.
 */
void
lf_parkour_hands_pose(
	LfParkourState     state,
	gfloat             progress,
	gfloat             grip,
	gfloat             time,
	LfParkourHandPose *out
);

/**
 * lf_parkour_hands_pose_for_motor:
 * @motor: the player motor
 * @time: seconds
 * @out: (out caller-allocates): the pose for the motor's parkour now
 *
 * Returns: whether the hands show (needs %LF_PARKOUR_HANDS)
 */
gboolean
lf_parkour_hands_pose_for_motor(
	LfPlayerMotor     *motor,
	gfloat             time,
	LfParkourHandPose *out
);

/**
 * lf_parkour_hands_draw:
 * @pose: the pose
 * @width: view width in pixels
 * @height: view height in pixels
 *
 * Draws the hands (2D, after the 3D pass, where the weapon goes):
 * rounded palms with four fingers and a thumb, in a skin tone that pales
 * under strain.  Needs a GPU context.
 */
void
lf_parkour_hands_draw(
	const LfParkourHandPose *pose,
	gint                     width,
	gint                     height
);

G_END_DECLS

#endif /* LF_PARKOUR_HANDS_H */
