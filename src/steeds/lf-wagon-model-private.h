/*
 * lf-wagon-model-private.h - our own wagons, carts and caravans, drawn procedurally
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U10.2 / U10.5).  The wagons were boxes until a model of
 * our own existed; this is one, generated in code (no art is read or
 * shipped): a bed with side and end boards, axles, spoked wheels that turn
 * with the distance travelled, a tongue with its singletree, a driver's
 * bench, the caravan's arched canvas roof on hoops, and a rope harness (two
 * traces, libregnum's LrgRope) from the singletree to the horse standing
 * in front.  Not installed and not introspected.
 */

#ifndef LF_WAGON_MODEL_PRIVATE_H
#define LF_WAGON_MODEL_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/* what the model needs of a wagon */
typedef struct {
	gfloat      feet[3];       /* engine units, the ground under the wagon's middle */
	gfloat      heading;       /* degrees, 0 north (-Z), 90 east (+X) */
	LfWagonSize size;
	gboolean    ruined;        /* condition 0: darker wood */
} LfWagonPose;

/* per wagon state that lives between frames */
typedef struct {
	LrgRope *trace[2];         /* left and right trace, NULL until a horse hitches */
	gfloat   anchor[2][6];     /* where each trace's ends were last frame (start, end) */
	gfloat   wheel_turn;       /* radians the wheels have turned */
	gfloat   last[3];          /* where it was drawn */
	gboolean have_last;
} LfWagonState;

/* the wagon's dimensions for @size: length, width, wheel radius, bed height */
void
lf_wagon_model_dimensions(
	LfWagonSize  size,
	gfloat      *length,
	gfloat      *width,
	gfloat      *wheel_radius,
	gfloat      *bed_height
);

/*
 * lf_wagon_model_hitch_points:
 * Where the two traces start, at the singletree's ends in front of the
 * wagon (engine units).
 */
void
lf_wagon_model_hitch_points(
	const LfWagonPose *pose,
	gfloat            *out_left,
	gfloat            *out_right
);

/*
 * lf_wagon_model_draw:
 * Draws the wagon (and, with @puller, its harness to the horse standing at
 * @puller, @puller_height tall) and advances @state: the wheels by the
 * distance travelled since the last draw, the traces by @delta seconds.
 * @puller NULL: no horse, the tongue rests on the ground and no trace is
 * drawn.  A graphics context is required.
 */
void
lf_wagon_model_draw(
	const LfWagonPose *pose,
	LfWagonState      *state,
	const gfloat      *puller,
	gfloat             puller_height,
	gdouble            delta
);

/* frees a state's ropes (the struct itself is the caller's) */
void
lf_wagon_state_clear(LfWagonState *state);

G_END_DECLS

#endif /* LF_WAGON_MODEL_PRIVATE_H */
