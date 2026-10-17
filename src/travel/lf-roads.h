/*
 * lf-roads.h - the road and track network, generated from the map's own data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2.  The network is ours: it is derived at run time from
 * the player's MAPS.BSA (location positions and types) and WOODS.WLD
 * (the small height map), never from shipped path data.  The design
 * follows Daggerfall Online's own generated network (roadNetwork.js,
 * MIT License, Copyright (c) 2026 Lattymoy): one compass byte per map
 * pixel, roads joining cities and hamlets (nearest neighbours plus a
 * spanning tree), tracks reaching villages, taverns, temples, wealthy
 * homes, cults and covens, each edge routed by A* over the height map
 * with a climb and a turn cost.  The painter that draws the network
 * into the terrain's tilemap is a port of Basic Roads'
 * BasicRoadsTexturing.PaintPath (MIT License, Copyright (C) 2020
 * Hazelnut) by way of Daggerfall Online's roadPainter.js; Basic Roads'
 * hand-drawn path data is not used.  See docs/travel/roads.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ROADS_H
#define LF_ROADS_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-woods-file.h"

G_BEGIN_DECLS

/**
 * LF_ROAD_DIR_N:
 * Compass bit of an edge leaving a map pixel to the north (map Y - 1).
 * The eight bits run clockwise: N 128, NE 64, E 32, SE 16, S 8, SW 4,
 * W 2, NW 1.
 */
#define LF_ROAD_DIR_N  (128)
/**
 * LF_ROAD_DIR_NE:
 * Compass bit towards the north-east.
 */
#define LF_ROAD_DIR_NE (64)
/**
 * LF_ROAD_DIR_E:
 * Compass bit towards the east (map X + 1).
 */
#define LF_ROAD_DIR_E  (32)
/**
 * LF_ROAD_DIR_SE:
 * Compass bit towards the south-east.
 */
#define LF_ROAD_DIR_SE (16)
/**
 * LF_ROAD_DIR_S:
 * Compass bit towards the south (map Y + 1).
 */
#define LF_ROAD_DIR_S  (8)
/**
 * LF_ROAD_DIR_SW:
 * Compass bit towards the south-west.
 */
#define LF_ROAD_DIR_SW (4)
/**
 * LF_ROAD_DIR_W:
 * Compass bit towards the west.
 */
#define LF_ROAD_DIR_W  (2)
/**
 * LF_ROAD_DIR_NW:
 * Compass bit towards the north-west.
 */
#define LF_ROAD_DIR_NW (1)

/**
 * LF_ROADS_WATER_HEIGHT:
 * Small height map values at or below this are water to the network
 * (the terrain's beach line, %LF_TERRAIN_BEACH_ELEVATION divided back
 * by %LF_TERRAIN_BASE_HEIGHT_SCALE), so roads and the terrain agree
 * where the sea starts.
 */
#define LF_ROADS_WATER_HEIGHT (5)

/**
 * LF_ROADS_CACHE_VERSION:
 * Version of the cache file layout and of the generator; a cache
 * written by another version is rebuilt.
 */
#define LF_ROADS_CACHE_VERSION (1)

/**
 * LfRoadKind:
 * @LF_ROAD_KIND_NONE: open ground (nick "none")
 * @LF_ROAD_KIND_ROAD: a road between cities and hamlets (nick "road")
 * @LF_ROAD_KIND_TRACK: a dirt track to a village, tavern, temple,
 *   wealthy home, cult or coven (nick "track")
 * What a map pixel carries.  Values are append-only.
 */
typedef enum {
	LF_ROAD_KIND_NONE,
	LF_ROAD_KIND_ROAD,
	LF_ROAD_KIND_TRACK
} LfRoadKind;

GType lf_road_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ROAD_KIND (lf_road_kind_get_type())

/**
 * LfRoadNode:
 * @x: map pixel X (0-999)
 * @y: map pixel Y (0-499)
 * @type: the location's type; cities and hamlets are road nodes,
 *   villages, taverns, temples, wealthy homes, cults and covens track
 *   nodes, everything else is only an obstacle a route walks around
 * A settlement handed to lf_road_network_build().  Plain value type.
 */
typedef struct {
	gint           x;
	gint           y;
	LfLocationType type;
} LfRoadNode;

/**
 * LfRoadStats:
 * @road_nodes: cities and hamlets
 * @track_nodes: track-grade settlements
 * @road_edges: road edges routed or attempted
 * @track_links: track links laid between settlements
 * @track_spurs: tracks laid from a settlement to the nearest path
 * @unrouted: edges that found no route (an island, a range)
 * @road_pixels: map pixels with a road bit
 * @track_pixels: map pixels with a track bit and no road bit
 * What a build produced.  Plain value type.
 */
typedef struct {
	guint road_nodes;
	guint track_nodes;
	guint road_edges;
	guint track_links;
	guint track_spurs;
	guint unrouted;
	guint road_pixels;
	guint track_pixels;
} LfRoadStats;

/* ------------------------------------------------------------------ */

#define LF_TYPE_ROAD_ROUTE (lf_road_route_get_type())

/**
 * LfRoadRoute:
 * A route between two map pixels from lf_road_network_find_route(): a
 * chain of neighbouring map pixels (8-connected), each with the kind
 * of ground the step onto it runs on.  Reference-counted and
 * immutable.
 */
typedef struct _LfRoadRoute LfRoadRoute;

GType
lf_road_route_get_type(void) G_GNUC_CONST;

/**
 * lf_road_route_ref:
 * @self: a route
 * Returns: (transfer full): @self
 */
LfRoadRoute *
lf_road_route_ref(LfRoadRoute *self);

/**
 * lf_road_route_unref:
 * @self: a route
 */
void
lf_road_route_unref(LfRoadRoute *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRoadRoute, lf_road_route_unref)

/**
 * lf_road_route_new:
 * @xs: (array length=n): map pixel X of every point
 * @ys: (array length=n): map pixel Y of every point
 * @kinds: (array length=n) (nullable): the ground of each step onto a
 *   point (the first entry is the start's own); %NULL for open ground
 * @n: number of points, at least 1
 * A route from given points (saved journeys, tests).  Consecutive
 * points must be neighbours.
 * Returns: (transfer full) (nullable): the route, %NULL when @n is 0
 *   or two consecutive points are not neighbours
 */
LfRoadRoute *
lf_road_route_new(
	const gint       *xs,
	const gint       *ys,
	const LfRoadKind *kinds,
	guint             n
);

/**
 * lf_road_route_get_length:
 * @self: a route
 * Returns: the number of points (the start included)
 */
guint
lf_road_route_get_length(LfRoadRoute *self);

/**
 * lf_road_route_get_point:
 * @self: a route
 * @index: a point below lf_road_route_get_length()
 * @out_x: (out) (optional): map pixel X
 * @out_y: (out) (optional): map pixel Y
 * Returns: the ground of the step onto the point
 */
LfRoadKind
lf_road_route_get_point(
	LfRoadRoute *self,
	guint        index,
	gint        *out_x,
	gint        *out_y
);

/**
 * lf_road_route_get_distance:
 * @self: a route
 * Returns: the route's length in map pixels (a diagonal step counts
 *   the square root of two)
 */
gdouble
lf_road_route_get_distance(LfRoadRoute *self);

/**
 * lf_road_route_get_cost:
 * @self: a route
 * Returns: the cost the planner paid (see lf_road_network_find_route())
 */
gdouble
lf_road_route_get_cost(LfRoadRoute *self);

/**
 * lf_road_route_get_road_share:
 * @self: a route
 * Returns: the share (0-1) of the route's distance on roads or tracks
 */
gdouble
lf_road_route_get_road_share(LfRoadRoute *self);

/* ------------------------------------------------------------------ */

#define LF_TYPE_ROAD_NETWORK (lf_road_network_get_type())

G_DECLARE_FINAL_TYPE(LfRoadNetwork, lf_road_network, LF, ROAD_NETWORK, GObject)

/**
 * LfRoadNetwork:
 * Two compass masks over the 1000 x 500 world map (roads and tracks)
 * with the small height map and water they were routed over.  Built
 * once (lf_road_network_build(), lf_road_network_new_from_data(), or
 * read back with lf_road_network_load_cached()) and immutable
 * afterwards, so the terrain workers read it without locks.
 *
 * The build is deterministic: the same settlements and heights give
 * the same bytes.  Routes (lf_road_network_find_route()) prefer roads
 * and tracks and walk the open ground where none goes.
 */

/**
 * lf_road_network_build:
 * @nodes: (array length=n_nodes): the settlements
 * @n_nodes: their number
 * @heights: (array fixed-size=500000): the small height map, map pixel
 *   (x, y) at y * 1000 + x (WOODS.WLD's values)
 * @water: (array fixed-size=500000) (nullable): non-zero where the
 *   map is water; %NULL for heights at or below
 *   %LF_ROADS_WATER_HEIGHT
 * @error: return location for a #GError
 * Generates the network: the road graph (each city or hamlet to its
 * two nearest within 70 map pixels, plus a minimum spanning tree over
 * all of them so none is stranded), routed shortest edge first so
 * later roads merge into earlier ones; then the track web (each track
 * settlement to its two nearest within 24 pixels) and a spur from each
 * track settlement to the nearest path within 20 pixels.  Settlements
 * on different land masses are never joined.
 * Returns: (transfer full) (nullable): the network, or %NULL with
 *   %LF_ERROR_INVALID_DATA when @heights is %NULL
 */
LfRoadNetwork *
lf_road_network_build(
	const LfRoadNode  *nodes,
	guint              n_nodes,
	const guint8      *heights,
	const guint8      *water,
	GError           **error
);

/**
 * lf_road_network_new_from_data:
 * @maps: MAPS.BSA (with its world-data overrides)
 * @woods: WOODS.WLD
 * @error: return location for a #GError
 * lf_road_network_build() over every location of every region and the
 * small height map.
 * Returns: (transfer full) (nullable): the network, or %NULL with the
 *   error of a region that cannot be read
 */
LfRoadNetwork *
lf_road_network_new_from_data(
	LfMapsFile   *maps,
	LfWoodsFile  *woods,
	GError      **error
);

/**
 * lf_road_network_load_cached:
 * @maps: MAPS.BSA
 * @woods: WOODS.WLD
 * @cache_dir: (nullable): the directory of the cache file; %NULL for
 *   `$XDG_CACHE_HOME/librefall`
 * @error: return location for a #GError
 * The network for this data, read from `roads-<key>.bin` in
 * @cache_dir when a valid one exists (the key is a SHA-256 of the
 * settlements and the height map, so changed data or mods build anew),
 * otherwise built with lf_road_network_new_from_data() and written
 * there.  A cache that cannot be written is only logged.
 * Returns: (transfer full) (nullable): the network, or %NULL with the
 *   build's error
 */
LfRoadNetwork *
lf_road_network_load_cached(
	LfMapsFile   *maps,
	LfWoodsFile  *woods,
	const gchar  *cache_dir,
	GError      **error
);

/**
 * lf_road_network_get_key:
 * @self: a network
 * Returns: (transfer none): the SHA-256 (hex) of the inputs it was
 *   built from
 */
const gchar *
lf_road_network_get_key(LfRoadNetwork *self);

/**
 * lf_road_network_get_from_cache:
 * @self: a network
 * Returns: %TRUE when it was read back from a cache file
 */
gboolean
lf_road_network_get_from_cache(LfRoadNetwork *self);

/**
 * lf_road_network_get_stats:
 * @self: a network
 * @out_stats: (out caller-allocates): what the build produced
 */
void
lf_road_network_get_stats(
	LfRoadNetwork *self,
	LfRoadStats   *out_stats
);

/**
 * lf_road_network_get_mask:
 * @self: a network
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @kind: %LF_ROAD_KIND_ROAD or %LF_ROAD_KIND_TRACK
 * Returns: the compass bits of that kind leaving the pixel (0 off the
 *   map or for %LF_ROAD_KIND_NONE)
 */
guint8
lf_road_network_get_mask(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	LfRoadKind     kind
);

/**
 * lf_road_network_get_kind:
 * @self: a network
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * Returns: %LF_ROAD_KIND_ROAD where a road passes, else
 *   %LF_ROAD_KIND_TRACK where a track does, else %LF_ROAD_KIND_NONE
 */
LfRoadKind
lf_road_network_get_kind(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y
);

/**
 * lf_road_network_is_water:
 * @self: a network
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * Returns: %TRUE where the network saw water (and off the map)
 */
gboolean
lf_road_network_is_water(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y
);

/**
 * lf_road_network_find_nearest:
 * @self: a network
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @radius: map pixels to look within
 * @kind: %LF_ROAD_KIND_ROAD for roads only, %LF_ROAD_KIND_TRACK for
 *   roads or tracks
 * @out_x: (out) (optional): the nearest such pixel's X
 * @out_y: (out) (optional): its Y
 * The nearest road (or path) pixel; ties go to the lowest row, then
 * column.
 * Returns: %TRUE when one lies within @radius
 */
gboolean
lf_road_network_find_nearest(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	gint           radius,
	LfRoadKind     kind,
	gint          *out_x,
	gint          *out_y
);

/**
 * lf_road_network_find_route:
 * @self: a network
 * @from_x: start map pixel X
 * @from_y: start map pixel Y
 * @to_x: goal map pixel X
 * @to_y: goal map pixel Y
 * @error: return location for a #GError
 * A* over the map pixels, 8-connected: a step along a road (both ends
 * share the edge) costs 1, along a track 1.25, onto any path pixel 2,
 * across open ground 3 plus 2% per unit of height change, a diagonal
 * the square root of two times that; water is never crossed.  The
 * search box around both ends grows (24, 96 pixels of margin, then the
 * whole map) when it walls the route in.
 * Returns: (transfer full) (nullable): the route, or %NULL with
 *   %LF_ERROR_INVALID_DATA for a pixel off the map or
 *   %LF_ERROR_NOT_FOUND when water separates the ends
 */
LfRoadRoute *
lf_road_network_find_route(
	LfRoadNetwork  *self,
	gint            from_x,
	gint            from_y,
	gint            to_x,
	gint            to_y,
	GError        **error
);

/**
 * lf_road_network_paint:
 * @self: a network
 * @map_x: the map pixel being textured
 * @map_y: its Y
 * @tile_data: (array fixed-size=16641): the pixel's corner ground types
 *   (lf_terrain_tiles_generate_tile_data())
 * @tilemap: (array fixed-size=16384) (inout): the tilemap before
 *   lf_terrain_tiles_assign(); non-zero tiles (a location's) are left
 * @has_rect: whether @rect_x_min .. @rect_y_max hold the location's
 *   rectangle (its padding is paved by a road)
 * @rect_x_min: the location rectangle's west edge (tiles)
 * @rect_x_max: its east edge
 * @rect_y_min: its south edge
 * @rect_y_max: its north edge
 * Basic Roads' PaintPath for roads and tracks: a road is two tiles of
 * record 46 down the pixel's centre on each of its arms (diagonals one
 * tile with 47 / 55 flanks), a track worn dirt over grass and stone
 * (11 / 26, 51 / 52, 12 / 27, 10 / 25); tile 0 water is never paved by
 * a track.  Painted tiles carry the rotate and flip bits.
 * Returns: the tiles painted
 */
guint
lf_road_network_paint(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	const guint8  *tile_data,
	guint8        *tilemap,
	gboolean       has_rect,
	gfloat         rect_x_min,
	gfloat         rect_x_max,
	gfloat         rect_y_min,
	gfloat         rect_y_max
);

/**
 * lf_road_network_smooth:
 * @heights: (array fixed-size=16641) (inout): the pixel's heights,
 *   sample (x, y) at y * 129 + x
 * @tilemap: (array fixed-size=16384): the painted tilemap
 * @has_rect: whether the rectangle below is the location's
 * @rect_x_min: its west edge (tiles)
 * @rect_x_max: its east edge
 * @rect_y_min: its south edge
 * @rect_y_max: its north edge
 * Basic Roads' SmoothRoadsJob: the four corner samples of every road
 * tile (record 46) outside the location rectangle take the mean of
 * themselves and their four neighbours, in scan order.
 * Returns: the samples smoothed
 */
guint
lf_road_network_smooth(
	gfloat       *heights,
	const guint8 *tilemap,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
);

/**
 * lf_road_network_save_masks:
 * @self: a network
 * Returns: (transfer full): the two masks, roads then tracks, 500000
 *   bytes each (for map renderers and tools)
 */
GBytes *
lf_road_network_save_masks(LfRoadNetwork *self);

G_END_DECLS

#endif /* LF_ROADS_H */
