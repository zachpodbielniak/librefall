/*
 * lf-vr-gesture.h - controller swings and thrusts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  An #LfVrGesture follows one controller's engine
 * position frame by frame and turns its velocity into the game's
 * gestures: a swing (the hand moving faster than the swing speed) gives
 * a melee #LfSwingDirection from its direction in the head's frame, cut
 * into the same sectors classic Daggerfall cuts a mouse gesture into; a
 * thrust (the hand pushed ahead of the head) casts.  Each fires once and
 * re-arms when the hand slows below half its speed.  See
 * docs/vr/input.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VR_GESTURE_H
#define LF_VR_GESTURE_H

#include <glib-object.h>

#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_VR_SWING_SPEED:
 *
 * Default hand speed (metres per second) that swings a weapon
 * (vr.swing-speed).
 */
#define LF_VR_SWING_SPEED  (2.0f)

/**
 * LF_VR_THRUST_SPEED:
 *
 * Hand speed straight ahead (metres per second) that casts the ready
 * spell.
 */
#define LF_VR_THRUST_SPEED (1.6f)

/**
 * LF_VR_GESTURE_SMOOTHING:
 *
 * Time constant (seconds) of the velocity's smoothing.
 */
#define LF_VR_GESTURE_SMOOTHING (0.02f)

#define LF_TYPE_VR_GESTURE (lf_vr_gesture_get_type())

G_DECLARE_FINAL_TYPE(LfVrGesture, lf_vr_gesture, LF, VR_GESTURE, GObject)

/**
 * lf_vr_gesture_new:
 *
 * Returns: (transfer full): a gesture tracker with the default speeds
 */
LfVrGesture *
lf_vr_gesture_new(void);

/**
 * lf_vr_gesture_set_swing_speed:
 * @self: an #LfVrGesture
 * @speed: metres per second (clamped to 0.5 .. 10)
 */
void
lf_vr_gesture_set_swing_speed(
	LfVrGesture *self,
	gfloat       speed
);

/**
 * lf_vr_gesture_get_swing_speed:
 * @self: an #LfVrGesture
 *
 * Returns: the swing speed, metres per second
 */
gfloat
lf_vr_gesture_get_swing_speed(LfVrGesture *self);

/**
 * lf_vr_gesture_feed:
 * @self: an #LfVrGesture
 * @position: (array fixed-size=3): the hand's engine position this frame
 * @delta: seconds since the last feed
 *
 * Takes this frame's position; the velocity is the smoothed difference
 * from the last one (the first feed after creation or
 * lf_vr_gesture_reset() only starts it).
 */
void
lf_vr_gesture_feed(
	LfVrGesture  *self,
	const gfloat *position,
	gfloat        delta
);

/**
 * lf_vr_gesture_get_velocity:
 * @self: an #LfVrGesture
 * @velocity: (out caller-allocates) (array fixed-size=3): engine units
 *   (metres) per second
 *
 * Returns: the speed
 */
gfloat
lf_vr_gesture_get_velocity(
	LfVrGesture *self,
	gfloat      *velocity
);

/**
 * lf_vr_gesture_take_swing:
 * @self: an #LfVrGesture
 * @right: (array fixed-size=3): the head's right, engine space
 * @up: (array fixed-size=3): the head's up
 *
 * A swing, once per stroke: the hand is faster than the swing speed and
 * the swing has re-armed since the last one.  Its direction is the
 * velocity's on the head's right and up axes, in classic Daggerfall's
 * mouse gesture sectors (right, up, left, down-left, down, down-right).
 *
 * Returns: the swing, or %LF_SWING_DIRECTION_NONE
 */
LfSwingDirection
lf_vr_gesture_take_swing(
	LfVrGesture  *self,
	const gfloat *right,
	const gfloat *up
);

/**
 * lf_vr_gesture_take_thrust:
 * @self: an #LfVrGesture
 * @forward: (array fixed-size=3): the head's forward, engine space
 *
 * A thrust, once per push: the hand moves ahead (along @forward) faster
 * than %LF_VR_THRUST_SPEED.
 *
 * Returns: %TRUE when a thrust fired
 */
gboolean
lf_vr_gesture_take_thrust(
	LfVrGesture  *self,
	const gfloat *forward
);

/**
 * lf_vr_gesture_reset:
 * @self: an #LfVrGesture
 *
 * Forgets the position and the velocity and re-arms both gestures (the
 * controller lost tracking).
 */
void
lf_vr_gesture_reset(LfVrGesture *self);

G_END_DECLS

#endif /* LF_VR_GESTURE_H */
