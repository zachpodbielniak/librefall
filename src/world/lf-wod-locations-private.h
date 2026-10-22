/*
 * lf-wod-locations-private.h - World of Daggerfall's locations: the terrain hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The terrain sampler flattens the
 * ground under World of Daggerfall's locations on its worker threads,
 * and the overworld keeps nature out of their footprints, through these.
 * Both decide which placements stand exactly as
 * lf_wod_locations_instantiate() does.  See docs/world/wod-locations.org.
 */

#ifndef LF_WOD_LOCATIONS_PRIVATE_H
#define LF_WOD_LOCATIONS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_wod_locations_shape_terrain:
 * Flattens the heightmap of map pixel (@map_x, @map_y) under each
 * ground placement (LF_WOD_PLACEMENT_GROUND) that stands (not over
 * @classic_rect, the pixel's classic location in tiles, nullable): its
 * footprint (width x height tiles, turned and scaled, as an axis-aligned
 * box) is set to the average of the heights inside it, and the
 * LF_WOD_LOCATIONS_FLATTEN_BAND samples around it blend back with a
 * smoothstep.  A footprint whose band would reach the pixel's edge is
 * not flattened (the neighbouring chunk could not match the edge).
 * @heights and @classic (nullable) are LF_TERRAIN_HEIGHTMAP_DIM squared
 * normalised heights, rows north from the south edge; both get the
 * same target; @river (nullable, the sample's river water levels)
 * holds no water (NAN) over the flattened samples.  The index must have
 * been queried once (sorted) before workers call this.  Returns the
 * number of footprints flattened.
 */
guint
lf_wod_locations_shape_terrain(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	gfloat              *heights,
	gfloat              *classic,
	gfloat              *river,
	const LfTerrainRect *classic_rect
);

/*
 * lf_wod_locations_clearance:
 * Marks in @mask (LF_TERRAIN_TILEMAP_DIM squared bytes, rows north) the
 * tiles of the sample's map pixel that the standing ground, port and
 * bridge placements cover, where no nature grows.  Returns whether any
 * tile was marked (@mask is left untouched otherwise).
 */
gboolean
lf_wod_locations_clearance(
	LfWodLocations  *self,
	LfTerrainSample *sample,
	guint8          *mask
);

G_END_DECLS

#endif /* LF_WOD_LOCATIONS_PRIVATE_H */
