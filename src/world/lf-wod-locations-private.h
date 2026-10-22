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
 * LfWodDockKind:
 * What the terrain does for a dock (the wod-docks unit): nothing (no
 * plan), a harbour the sea fills, or a pond of its own.
 */
typedef enum {
	LF_WOD_DOCK_NONE,
	LF_WOD_DOCK_HARBOUR,
	LF_WOD_DOCK_POND
} LfWodDockKind;

/*
 * LfWodDockPlan:
 * @placement: the dock's index in lf_wod_locations_get_all_placements()
 * @kind: harbour or pond
 * @moved: whether it stands elsewhere than the lists put it (out of the
 *   town to its edge, or to the coast)
 * @x: the tile it stands at, its own pixel's (after a move)
 * @y: the same, north
 * @level: the water's surface, where the deck stands (normalised height)
 * @floor: the height everything it covers is dug to (normalised)
 * @band: the samples the basin slopes back over
 *
 * One dock's basin, decided from its own map pixel's ground before any
 * dock is dug (lf_wod_locations_plan_docks()), so every pixel the basin
 * reaches digs the same one.
 */
typedef struct {
	guint         placement;
	LfWodDockKind kind;
	gboolean      moved;
	gint          x;
	gint          y;
	gfloat        level;
	gfloat        floor;
	gint          band;
} LfWodDockPlan;

/*
 * LfWodDockNeighbours:
 * @plan: fills the plan of dock @placement (its index in
 *   lf_wod_locations_get_all_placements()), decided on its own pixel's
 *   ground (lf_wod_locations_plan_docks() over the heights that pixel has
 *   before its docks are dug); FALSE when it cannot be had
 * @rect: fills the classic location's rectangle (tiles) of map pixel
 *   (@map_x, @map_y); FALSE when it has none
 * @user_data: for both
 *
 * How a pixel learns of the docks of the pixels around it whose basins
 * cross its edges (the terrain sampler answers, caching both).
 */
typedef struct {
	gboolean (*plan)(gpointer user_data, guint placement, LfWodDockPlan *out);
	gboolean (*rect)(gpointer user_data, gint map_x, gint map_y, LfTerrainRect *out);
	gpointer user_data;
} LfWodDockNeighbours;

/*
 * lf_wod_locations_flatten_ground:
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
 * not at all when it is left out (lf_wod_locations_fit_roads()).
 * Returns the number of footprints flattened.
 */
guint
lf_wod_locations_flatten_ground(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	gfloat              *heights,
	gfloat              *classic,
	gfloat              *river,
	const LfTerrainRect *classic_rect,
	LfRoadNetwork       *roads
);

/*
 * lf_wod_locations_plan_docks:
 * Appends to @out (LfWodDockPlan) the plan of every dock of map pixel
 * (@map_x, @map_y) whose prefab is known, decided on the pixel's
 * @heights, @classic (nullable) and @river (nullable) as they are before
 * any dock is dug (after lf_wod_locations_flatten_ground()), off
 * @classic_rect (nullable).  A pure function of its inputs.  Returns the
 * plans appended.
 */
guint
lf_wod_locations_plan_docks(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	const gfloat        *heights,
	const gfloat        *classic,
	const gfloat        *river,
	const LfTerrainRect *classic_rect,
	GArray              *out
);

/*
 * lf_wod_locations_shape_docks:
 * Digs the basins of the docks of map pixel (@map_x, @map_y), planned
 * here (lf_wod_locations_plan_docks()), and of the docks of the eight
 * pixels around whose basins reach it (planned through @neighbours,
 * nullable: without it only this pixel's docks are dug).  Everything a
 * dock covers (its measured extent, lf_wod_locations_measure_docks(), and
 * its footprint) is dug to the plan's floor and a band slopes back,
 * only ever lowering, the classic town's samples left alone.  A harbour
 * clears the river water over it (the sea fills it); a pond lays its
 * water into *@river (allocated, NaN elsewhere, when NULL) and marks the
 * samples under it in *@pond (LF_TERRAIN_HEIGHTMAP_DIM squared, allocated
 * when NULL; @pond itself nullable) for the water tiles.  @sample
 * (nullable) records where each of this pixel's docks stands and its
 * water's level (lf_terrain_sample_add_dock()).  Returns the docks of
 * this pixel dug.
 */
guint
lf_wod_locations_shape_docks(
	LfWodLocations            *self,
	gint                       map_x,
	gint                       map_y,
	gfloat                    *heights,
	gfloat                    *classic,
	gfloat                   **river,
	guint8                   **pond,
	const LfTerrainRect       *classic_rect,
	LfTerrainSample           *sample,
	const LfWodDockNeighbours *neighbours
);

/*
 * lf_wod_locations_shape_terrain:
 * lf_wod_locations_flatten_ground(), then lf_wod_locations_shape_docks()
 * on the result.  Returns the footprints flattened and the docks dug.
 */
guint
lf_wod_locations_shape_terrain(
	LfWodLocations            *self,
	gint                       map_x,
	gint                       map_y,
	gfloat                    *heights,
	gfloat                    *classic,
	gfloat                   **river,
	guint8                   **pond,
	const LfTerrainRect       *classic_rect,
	LfRoadNetwork             *roads,
	LfTerrainSample           *sample,
	const LfWodDockNeighbours *neighbours
);

/*
 * lf_wod_locations_measure_docks:
 * The wod-docks unit: builds each dock prefab the port lists place into a
 * scratch scene (@assets, @blocks nullable) and keeps the cells its
 * collision geometry covers from above as the prefab's extent
 * (lf_wod_locations_set_extent()): the landing, the pier and the boats,
 * which the footprint the lists give does not cover.  The wod-bridges
 * unit measures the bridge prefabs the Bridges lists place the same way,
 * and their parts (the location prefabs they nest), whose 1.2 km spans
 * run far past their footprint.  Once per index, before any terrain
 * worker shapes with it; later calls do nothing.  Returns the prefabs
 * measured.
 */
guint
lf_wod_locations_measure_docks(
	LfWodLocations *self,
	LfAssets       *assets,
	LfBlocksFile   *blocks
);

/*
 * lf_wod_locations_set_extent:
 * Sets prefab @prefab's extent: @width x @height cells from local tile
 * (@x0, @y0) (Unity x east, z north as the placement's tiles before its
 * turn), @mask non-zero where it covers.  Unknown prefabs are ignored.
 */
void
lf_wod_locations_set_extent(
	LfWodLocations *self,
	const gchar    *prefab,
	gint            x0,
	gint            y0,
	gint            width,
	gint            height,
	const guint8   *mask
);

/*
 * lf_wod_locations_dock_covers:
 * Whether heightmap sample (@x, @y) (the placement's own pixel's samples,
 * any number: a neighbour's are off its range) lies under dock
 * @placement standing where it is: in its footprint, or within half a
 * tile of a cell of its measured extent.  FALSE for unknown prefabs.
 */
gboolean
lf_wod_locations_dock_covers(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	gint                  x,
	gint                  y
);

/*
 * lf_wod_locations_get_span_parts:
 * The wod-bridges unit: the parts of bridge prefab @prefab along its span
 * (its top-level location objects, WOD_WoodenBridge_04's six
 * WOD_WoodenBridge_01 spans), each from @a0 to @a1 local tiles along the
 * prefab's local Z (unscaled), @index its object's index in the prefab;
 * at most @max.  0 when the prefab has none, when one is unmeasured,
 * turned or stretched along the span (it is then one part), or when
 * there are more than @max or the parts start past the 32nd object.
 */
guint
lf_wod_locations_get_span_parts(
	LfWodLocations *self,
	const gchar    *prefab,
	gdouble        *a0,
	gdouble        *a1,
	guint          *index,
	guint           max
);

/* the extent's cells (any out argument nullable); FALSE when unmeasured */
gboolean
lf_wod_locations_get_extent(
	LfWodLocations  *self,
	const gchar     *prefab,
	gint            *x0,
	gint            *y0,
	gint            *width,
	gint            *height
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

/*
 * lf_wod_locations_build_prefab:
 * Adds the objects of location prefab @prefab to @scene under
 * @unity_world (a Unity-space matrix in the scene's frame, engine Z the
 * mirror of Unity Z), as lf_wod_locations_instantiate() builds a
 * placement, but without a map pixel: building doors get no interior
 * keys.  @blocks (nullable) holds the RMB blocks; @stats (nullable)
 * adds the counts.  Returns FALSE when no bundle has the prefab.
 */
gboolean
lf_wod_locations_build_prefab(
	LfWodLocations    *self,
	LfScene           *scene,
	LfBlocksFile      *blocks,
	const gchar       *prefab,
	const LfTransform *unity_world,
	LfWodStats        *stats
);

G_END_DECLS

#endif /* LF_WOD_LOCATIONS_PRIVATE_H */
