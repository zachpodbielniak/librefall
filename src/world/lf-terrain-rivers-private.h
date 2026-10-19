/*
 * lf-terrain-rivers-private.h - river beds and cut roads in the landforms
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U14.3 / U10.2).  With video.landforms on, the terrain heights
 * gain relief; this adds what that relief lacked: river beds (libregnum's
 * LrgTerrainDetail rivers, video.river-beds metres deep, meandering along the
 * level line of a warped noise, continuous across pixels) and benches cut
 * into the slopes where Basic Roads' roads run.  Not installed and not
 * introspected.
 */

#ifndef LF_TERRAIN_RIVERS_PRIVATE_H
#define LF_TERRAIN_RIVERS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_terrain_sampler_set_river_depth:
 * Cuts river beds @depth metres deep (0 for none) into the landforms of
 * samples taken from now on; needs the landforms on (lf_terrain_sampler_
 * set_landform_relief() above 0) or stands on its own with relief 0.
 */
void
lf_terrain_sampler_set_river_depth(
	LfTerrainSampler *self,
	gdouble           depth
);

/*
 * lf_terrain_cut_roads:
 * Levels the slope beside every road tile (record 46) outside the
 * location rectangle: each sample next to a road corner (4-neighbours)
 * takes the mean of itself and the road corners beside it, so a road on a
 * hillside sits on a bench with a bank above and an embankment below.  The
 * road's own corners are not moved.  @heights has 129 x 129 samples,
 * @tilemap 128 x 128 tiles.  Returns the samples changed.
 */
guint
lf_terrain_cut_roads(
	gfloat       *heights,
	const guint8 *tilemap,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
);

G_END_DECLS

#endif /* LF_TERRAIN_RIVERS_PRIVATE_H */
