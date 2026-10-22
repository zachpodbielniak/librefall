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
 * been queried once (sorted) before workers call this.  A placement
 * over @roads' ribbon (nullable) is flattened where it is moved to, or
 * not at all when it is left out (lf_wod_locations_fit_roads()).  The
 * docks are dug into harbours or flattened into landings, a dock whose
 * ground is too high over the sea moved to the nearest coast first and
 * the move recorded in @sample (nullable) for the scene build.
 * Returns the number of footprints flattened and docks shaped.
 */
guint
lf_wod_locations_shape_terrain(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	gfloat              *heights,
	gfloat              *classic,
	gfloat              *river,
	const LfTerrainRect *classic_rect,
	LfRoadNetwork       *roads,
	LfTerrainSample     *sample
);

/*
 * LfWodRoadFit:
 * What librefall's roads do to a placement (the pack-gaps unit):
 * nothing (it stands clear of them), move it (the nearest spot clear of
 * them in whole tiles, up to LF_WOD_LOCATIONS_ROAD_SHIFT, the eight
 * directions in turn), or drop it (no such spot).
 */
typedef enum {
	LF_WOD_ROAD_CLEAR,
	LF_WOD_ROAD_MOVED,
	LF_WOD_ROAD_DROPPED
} LfWodRoadFit;

/* metres over the sea the ground at a dock's centre may stand for its
 * footprint to be dug into a harbour the sea fills (higher, it is an
 * inland landing) */
#define LF_WOD_LOCATIONS_HARBOUR_RISE (60.0f)

/* the widest band (height samples) a harbour slopes down over */
#define LF_WOD_LOCATIONS_HARBOUR_BAND (20)

/* how far (tiles) a dock too high over the sea looks for the coast, and
 * how high over the sea (metres) a coast spot's ground may be */
#define LF_WOD_LOCATIONS_COAST_REACH (48)
#define LF_WOD_LOCATIONS_COAST_RISE  (3.0f)

/* tiles a ground placement keeps between itself and a road (rocks keep none) */
#define LF_WOD_LOCATIONS_ROAD_MARGIN (1)
/* the farthest a placement is moved off a road, in tiles */
#define LF_WOD_LOCATIONS_ROAD_SHIFT (24)

/*
 * lf_wod_locations_road_ribbon:
 * The tiles of map pixel (@map_x, @map_y) that @roads' roads and tracks
 * cover (lf_road_network_paint() on bare grass): a newly allocated
 * LF_TERRAIN_TILEMAP_DIM squared mask, non-zero on the ribbon, or NULL
 * when no road or track crosses the pixel (or @roads is NULL).
 */
guint8 *
lf_wod_locations_road_ribbon(
	LfRoadNetwork *roads,
	gint           map_x,
	gint           map_y
);

/*
 * lf_wod_locations_fit_roads:
 * Where @placement stands with the pixel's road @ribbon (nullable) in
 * mind: ground placements whose footprint, with
 * LF_WOD_LOCATIONS_ROAD_MARGIN, and overlapping (rock) placements whose
 * footprint touches the ribbon are moved or dropped
 * (LfWodRoadFit); ports and bridges belong on the water and the roads.
 * @out gets the placement as it stands (moved, or a copy); a moved
 * ground placement keeps clear of @classic_rect and its flattening band
 * inside the pixel.  The same answer for the same inputs, so the
 * terrain workers and the scene build agree.
 */
LfWodRoadFit
lf_wod_locations_fit_roads(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	const guint8         *ribbon,
	const LfTerrainRect  *classic_rect,
	LfWodPlacement       *out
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
