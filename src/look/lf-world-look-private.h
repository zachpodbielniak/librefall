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

/*
 * lf_world_look_river_water:
 * gaps G8: the river water of a streamed pixel in the world look's draw
 * order (rows from the north edge): @out_y gets the water's engine Y at
 * each of the LF_TERRAIN_HEIGHTMAP_DIM squared samples (NaN outside the
 * channel), @out_cells one flag per tile cell that holds water (its four
 * corners in the channel, the water 5 cm above the ground at one of
 * them).  Both NULL (and 0 returned) without water.  Returns the wet
 * cells.
 */
guint
lf_world_look_river_water(
	LfTerrainSample  *sample,
	gfloat          **out_y,
	guint8          **out_cells
);

/*
 * lf_world_look_raised_water:
 * gaps G8: adds to a pixel's river water (lf_world_look_river_water()'s
 * arrays, created when NULL) the water tiles that lie more than 25 cm
 * above the sea: a harbour in a town's flattened ground, a stream's tiles
 * on a hillside, World of Daggerfall's rivers in their carved beds.
 * pack-finish: each vertex of their water stands 5 cm over the highest
 * ground of the raised cells it touches, so no cell's ground reaches its
 * water whichever diagonal splits it (one level surface across a river,
 * stepping down along it); a vertex a river already set keeps the
 * river's level, and a water tile touching a river or pond level below
 * its ground is that water's shore and gets none (one surface).
 * Returns the cells added.
 */
guint
lf_world_look_raised_water(
	LfTerrainSample  *sample,
	gfloat          **inout_y,
	guint8          **inout_cells
);

/*
 * lf_world_look_far_ground:
 * gaps G8: the height of the far land at absolute engine position (@x,
 * @z) as the horizon ring builds it from WOODS.WLD alone (the small height
 * map bilinear, the large map's relief of the pixel; the sea's level at
 * least), absolute engine units: the ground a far place's impostor stands
 * on without sampling its pixel.
 */
gfloat
lf_world_look_far_ground(
	LfWoodsFile *woods,
	gfloat       terrain_scale,
	gdouble      x,
	gdouble      z
);

G_END_DECLS

#endif /* LF_WORLD_LOOK_PRIVATE_H */
