/*
 * lf-head-bobber.h - first-person head bob and landing bounce
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports Daggerfall Unity's HeadBobber (Copyright (c)
 * Daggerfall Workshop, MIT License; see docs/licenses.org and
 * docs/physics/movement.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HEAD_BOBBER_H
#define LF_HEAD_BOBBER_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfBobStyle:
 * @LF_BOB_STYLE_CROUCHING: crouched (strong bob, slow)
 * @LF_BOB_STYLE_WALKING: walking
 * @LF_BOB_STYLE_RUNNING: running
 * @LF_BOB_STYLE_HORSE: riding a horse or cart (#LfTransport, M7 U7.3)
 * @LF_BOB_STYLE_SWIMMING: swimming (no bob, a soft bounce on entry)
 *
 * HeadBobber's BobbingStyle.
 */
typedef enum {
	LF_BOB_STYLE_CROUCHING,
	LF_BOB_STYLE_WALKING,
	LF_BOB_STYLE_RUNNING,
	LF_BOB_STYLE_HORSE,
	LF_BOB_STYLE_SWIMMING
} LfBobStyle;

GType lf_bob_style_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOB_STYLE (lf_bob_style_get_type())

#define LF_TYPE_HEAD_BOBBER (lf_head_bobber_get_type())

G_DECLARE_FINAL_TYPE(LfHeadBobber, lf_head_bobber, LF, HEAD_BOBBER, GObject)

/**
 * LfHeadBobber:
 *
 * The camera offset of walking in first person, as Daggerfall Unity's
 * HeadBobber computes it from the #LfPlayerMotor every frame: a side to
 * side and up and down path (cosine / |sine| of a timer that advances
 * with the horizontal speed), a nod of the view, eased in when the
 * player starts and out over half a second when they stop, and a short
 * dip when landing or entering water.  Nothing bobs while climbing,
 * levitating, airborne, dead or with `controls.head-bobbing` off.
 *
 * The presentation adds lf_head_bobber_get_offset() to the eye (X along
 * the view's right, Y up) and lf_head_bobber_get_nod() to the look.
 * Presentation-side state only; nothing is saved.
 */

/**
 * lf_head_bobber_new:
 *
 * Returns: (transfer full): a bobber at rest
 */
LfHeadBobber *
lf_head_bobber_new(void);

/**
 * lf_head_bobber_update:
 * @self: an #LfHeadBobber
 * @motor: the player's body
 * @enabled: `controls.head-bobbing` and nothing else stops it (alive,
 *   not paused, first person)
 * @delta: seconds since the last update
 *
 * Advances the bob.  Disabled or with the motor climbing, levitating
 * or airborne, the offset holds where it was (DFU returns early) except
 * that a disabled bobber goes back to rest.
 */
void
lf_head_bobber_update(
	LfHeadBobber  *self,
	LfPlayerMotor *motor,
	gboolean       enabled,
	gfloat         delta
);

/**
 * lf_head_bobber_get_offset:
 * @self: an #LfHeadBobber
 * @offset: (out caller-allocates) (array fixed-size=2): sideways (along
 *   the view's right) and vertical eye offset, engine units
 */
void
lf_head_bobber_get_offset(
	LfHeadBobber *self,
	gfloat       *offset
);

/**
 * lf_head_bobber_get_nod:
 * @self: an #LfHeadBobber
 * @nod: (out caller-allocates) (array fixed-size=2): pitch and yaw
 *   added to the view, degrees (HeadBobber.PlotRotation)
 */
void
lf_head_bobber_get_nod(
	LfHeadBobber *self,
	gfloat       *nod
);

/**
 * lf_head_bobber_get_style:
 * @self: an #LfHeadBobber
 *
 * Returns: the style of the last update
 */
LfBobStyle
lf_head_bobber_get_style(LfHeadBobber *self);

/**
 * lf_head_bobber_reset:
 * @self: an #LfHeadBobber
 *
 * Back to rest (teleports, space changes, camera mode changes).
 */
void
lf_head_bobber_reset(LfHeadBobber *self);

G_END_DECLS

#endif /* LF_HEAD_BOBBER_H */
