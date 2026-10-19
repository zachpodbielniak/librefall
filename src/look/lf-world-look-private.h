/*
 * lf-world-look-private.h - the shaded sea's place in the frame
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U14.3).  The shaded sea captures the frame drawn so far
 * for its reflection and refraction, and lf_world_look_draw() (the end of
 * lf_overworld_draw()) used to draw it before the entities, the people and
 * the missiles, which therefore left no reflection.  The game window asks
 * for the sea to be deferred (lf_world_look_set_water_deferred()) and draws
 * it itself (lf_world_look_draw_water()) after those, still inside the
 * lighting's draw so it is lit and fogged as before.  Not installed and not
 * introspected.
 */

#ifndef LF_WORLD_LOOK_PRIVATE_H
#define LF_WORLD_LOOK_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* TRUE: lf_world_look_draw() leaves the shaded sea to lf_world_look_draw_water() */
void
lf_world_look_set_water_deferred(
	LfWorldLook *self,
	gboolean     deferred
);

/*
 * lf_world_look_draw_water:
 * Draws the shaded sea of the exterior @overworld now (a no-op unless
 * video.water is shader and the frame was deferred).  Returns whether
 * the sea was drawn.
 */
gboolean
lf_world_look_draw_water(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
);

G_END_DECLS

#endif /* LF_WORLD_LOOK_PRIVATE_H */
