/*
 * lf-wod-terrain-private.h - World of Daggerfall - Terrain: the sampler hook
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The terrain sampler adds World of
 * Daggerfall - Terrain's relief to a map pixel's heights on its worker
 * threads through this.  See docs/world/wod-terrain.org.
 */

#ifndef LF_WOD_TERRAIN_PRIVATE_H
#define LF_WOD_TERRAIN_PRIVATE_H

#include "librefall.h"
#include "world/lf-wod-rivers-private.h"

G_BEGIN_DECLS

/* metres a World of Daggerfall river's bed is lowered at its middle */
#define LF_WOD_RIVER_DIP (2.5f)

/*
 * lf_wod_terrain_shape:
 * @self: a complete relief
 * @maps: MAPS.BSA (locations in range are flattened)
 * @roads: (nullable): the road network; the added noise is held back
 *   along its roads and tracks
 * @rivers: (nullable): World of Daggerfall's river network
 *   (lf_wod_rivers_new(): the climate map's rivers, smoothed and routed
 *   under the bridges); the added noise is held back along them
 * @map_x, @map_y: the map pixel
 * @terrain_scale: the sampler's height scale (visual metres per height
 *   unit)
 * @raw: LF_TERRAIN_HEIGHTMAP_DIM squared classic heights before the ocean
 *   clamp and the normalization (lf_terrain_generate_raw_heights()).
 *   Row 0 is the south edge, and y grows north.  Read only
 * @heights: (out) the same count of normalized heights, the ocean clamp
 *   and the 0 .. 1 range applied as lf_terrain_generate_heights() does
 *
 * Every sample is a function of its world position and the maps around
 * it, so neighbouring pixels share their edge heights exactly and the
 * result is the same on every thread and every run.
 */
void
lf_wod_terrain_shape(
	LfWodTerrain  *self,
	LfMapsFile    *maps,
	LfRoadNetwork *roads,
	LfWodRivers   *rivers,
	gint           map_x,
	gint           map_y,
	gfloat         terrain_scale,
	const gfloat  *raw,
	gfloat        *heights
);

G_END_DECLS

#endif /* LF_WOD_TERRAIN_PRIVATE_H */
