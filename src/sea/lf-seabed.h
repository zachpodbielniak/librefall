/*
 * lf-seabed.h - deep water: the seabed under Daggerfall's sea, the
 * coastline and the sea regions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/seabed.org).  Daggerfall clamps its terrain up
 * to the ocean elevation, so its sea is a flat tile on flat ground.  The
 * height the clamp hides (WOODS.WLD's own relief under the sea) is the
 * seabed here: its depth below the sea level, the regions (shore,
 * shallows, deep water, abyss) other units ask (M13's deep-sea fishing),
 * the coast of a map pixel from MAPS's climate and the shoreline from
 * the heights.  With sea.deep-water the terrain sampler lowers the sea's
 * ground to this floor (lf_terrain_sampler_set_seabed()).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEABED_H
#define LF_SEABED_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-woods-file.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LfSeaRegion:
 * @LF_SEA_REGION_LAND: dry land (no water)
 * @LF_SEA_REGION_SHORE: the water's edge, under %LF_SEA_SHORE_DEPTH
 * @LF_SEA_REGION_SHALLOWS: wading and small boats, under
 *   %LF_SEA_DEEP_DEPTH
 * @LF_SEA_REGION_DEEP: deep water (the deep-sea fishing grounds), under
 *   %LF_SEA_ABYSS_DEPTH
 * @LF_SEA_REGION_ABYSS: the deepest water
 *
 * The sea by depth (lf_seabed_get_region()).
 */
typedef enum {
	LF_SEA_REGION_LAND,
	LF_SEA_REGION_SHORE,
	LF_SEA_REGION_SHALLOWS,
	LF_SEA_REGION_DEEP,
	LF_SEA_REGION_ABYSS
} LfSeaRegion;

GType lf_sea_region_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_REGION (lf_sea_region_get_type())

/**
 * LfCoastKind:
 * @LF_COAST_INLAND: a land pixel without sea beside it
 * @LF_COAST_SHORE: a land pixel with sea beside it (a coastal town's)
 * @LF_COAST_COASTAL_SEA: a sea pixel with land beside it
 * @LF_COAST_OPEN_SEA: a sea pixel with only sea around it
 *
 * A map pixel's place on the coast (lf_seabed_classify_pixel()).
 */
typedef enum {
	LF_COAST_INLAND,
	LF_COAST_SHORE,
	LF_COAST_COASTAL_SEA,
	LF_COAST_OPEN_SEA
} LfCoastKind;

GType lf_coast_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COAST_KIND (lf_coast_kind_get_type())

/**
 * LF_SEA_SHORE_DEPTH:
 *
 * Metres: shallower water is the shore.
 */
#define LF_SEA_SHORE_DEPTH (1.0)

/**
 * LF_SEA_DEEP_DEPTH:
 *
 * Metres: deeper water is deep water.
 */
#define LF_SEA_DEEP_DEPTH (6.0)

/**
 * LF_SEA_ABYSS_DEPTH:
 *
 * Metres: deeper water is the abyss.
 */
#define LF_SEA_ABYSS_DEPTH (20.0)

/**
 * LF_SEABED_DEPTH_GAIN:
 *
 * How much deeper than the hidden relief the seabed lies: the depth is
 * (ocean elevation - raw height) x this x the terrain scale.
 */
#define LF_SEABED_DEPTH_GAIN (1.6)

/**
 * LF_SEABED_STONE_DEPTH:
 *
 * Metres: lowered tiles deeper than this show stone instead of the
 * water tile.
 */
#define LF_SEABED_STONE_DEPTH (1.5)

/**
 * LF_SEABED_SHELF_CELLS:
 *
 * Height cells: a town's flattened rectangle that reaches into the sea
 * keeps its sea-level shelf this far from its land, sloping down to
 * the floor over this many cells (the gaps unit).
 */
#define LF_SEABED_SHELF_CELLS (6)

#define LF_TYPE_SHORE_POINT (lf_shore_point_get_type())

/**
 * LfShorePoint:
 * @world_x: Daggerfall world X of the land cell at the water's edge
 * @world_z: Daggerfall world Z
 * @toward_sea: yaw (degrees, the camera convention) from the land to
 *   the water
 * @slope: rise in metres over a metre of the ground there
 * @beach: a gentle shore (sand) rather than a bank or cliff
 *
 * One point of a map pixel's shoreline.  A plain value.
 */
typedef struct {
	gdouble  world_x;
	gdouble  world_z;
	gdouble  toward_sea;
	gdouble  slope;
	gboolean beach;
} LfShorePoint;

GType
lf_shore_point_get_type(void) G_GNUC_CONST;

/**
 * lf_shore_point_copy:
 * @self: a point
 *
 * Returns: (transfer full): a copy
 */
LfShorePoint *
lf_shore_point_copy(const LfShorePoint *self);

/**
 * lf_shore_point_free:
 * @self: (transfer full): a point
 */
void
lf_shore_point_free(LfShorePoint *self);

/**
 * LF_SEABED_TILE:
 *
 * Daggerfall world units: the seabed's props are laid out per tile of
 * this size (an eighth of a map pixel, about 102 m).
 */
#define LF_SEABED_TILE (4096.0)

/**
 * LfSeabedPropKind:
 * @LF_SEABED_PROP_ROCK: a cluster of boulders
 * @LF_SEABED_PROP_KELP: a bed of kelp, rooted on the floor and reaching up
 *
 * What lies on the seabed (lf_seabed_get_props()).  Value nicks ("rock",
 * "kelp") are stable.  Sunken wrecks are the chart's
 * (lf_sea_chart_feature_at_pixel()).
 */
typedef enum {
	LF_SEABED_PROP_ROCK,
	LF_SEABED_PROP_KELP
} LfSeabedPropKind;

GType lf_seabed_prop_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEABED_PROP_KIND (lf_seabed_prop_kind_get_type())

#define LF_TYPE_SEABED_PROP (lf_seabed_prop_get_type())

/**
 * LfSeabedProp:
 * @kind: what it is
 * @world_x: Daggerfall world X of its middle
 * @world_z: Daggerfall world Z
 * @depth: metres of water over the floor there
 * @size: metres: a rock cluster's radius, a kelp bed's height
 * @yaw: degrees about the vertical, for the shape
 * @variant: picks the shape's details (stable per prop)
 *
 * One thing on the seabed.  A plain value.
 */
typedef struct {
	LfSeabedPropKind kind;
	gdouble          world_x;
	gdouble          world_z;
	gdouble          depth;
	gdouble          size;
	gdouble          yaw;
	guint            variant;
} LfSeabedProp;

GType
lf_seabed_prop_get_type(void) G_GNUC_CONST;

/**
 * lf_seabed_prop_copy:
 * @self: a prop
 *
 * Returns: (transfer full): a copy
 */
LfSeabedProp *
lf_seabed_prop_copy(const LfSeabedProp *self);

/**
 * lf_seabed_prop_free:
 * @self: (transfer full): a prop
 */
void
lf_seabed_prop_free(LfSeabedProp *self);

#define LF_TYPE_SEABED (lf_seabed_get_type())

G_DECLARE_FINAL_TYPE(LfSeabed, lf_seabed, LF, SEABED, GObject)

/**
 * LfSeabed:
 *
 * The seabed of the whole map from WOODS.WLD (and MAPS.BSA's climate for
 * the coast).  Immutable but for a small cache of raw height grids
 * behind a lock, so worker threads sampling terrain may share it.
 */

/**
 * lf_seabed_new:
 * @woods: WOODS.WLD
 * @maps: (nullable): MAPS.BSA with its climate (the coast's sea pixels);
 *   %NULL classifies pixels by their heights alone
 * @terrain_scale: the terrain's height scale (the sampler's)
 *
 * Returns: (transfer full): the seabed
 */
LfSeabed *
lf_seabed_new(
	LfWoodsFile *woods,
	LfMapsFile  *maps,
	gfloat       terrain_scale
);

/**
 * lf_seabed_get_terrain_scale:
 * @self: a seabed
 *
 * Returns: the terrain scale it was made for
 */
gfloat
lf_seabed_get_terrain_scale(LfSeabed *self);

/**
 * lf_seabed_get_sea_level:
 * @self: a seabed
 *
 * Returns: the sea's surface, absolute metres (the ocean elevation x
 *   the terrain scale; engine Y = this - the streaming origin's height)
 */
gdouble
lf_seabed_get_sea_level(LfSeabed *self);

/**
 * lf_seabed_depth_from_raw:
 * @raw: a raw height (lf_terrain_generate_raw_heights())
 * @terrain_scale: the terrain scale
 *
 * The law: (%LF_TERRAIN_OCEAN_ELEVATION - @raw) x
 * %LF_SEABED_DEPTH_GAIN x @terrain_scale, never under 0 and never more
 * than 95 per cent of the sea level (the floor stays above the map's
 * zero).
 *
 * Returns: metres of water
 */
gdouble
lf_seabed_depth_from_raw(
	gfloat raw,
	gfloat terrain_scale
);

/**
 * lf_seabed_get_depth_at_pixel:
 * @self: a seabed
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @u: 0 (west edge) .. 1 (east edge)
 * @v: 0 (south edge) .. 1 (north edge)
 *
 * Returns: metres of water there (bilinear over the 129 x 129 raw
 *   heights), 0 on land or off the map
 */
gdouble
lf_seabed_get_depth_at_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y,
	gdouble   u,
	gdouble   v
);

/**
 * lf_seabed_get_depth:
 * @self: a seabed
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: metres of water at the point, 0 on land or off the map
 */
gdouble
lf_seabed_get_depth(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
);

/**
 * lf_seabed_get_ground_height:
 * @self: a seabed
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: the ground's absolute height in metres: the seabed under
 *   the sea, the unflattened land elsewhere
 */
gdouble
lf_seabed_get_ground_height(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
);

/**
 * lf_seabed_region_for_depth:
 * @depth: metres of water
 *
 * Returns: the region of that depth
 */
LfSeaRegion
lf_seabed_region_for_depth(gdouble depth);

/**
 * lf_seabed_get_region:
 * @self: a seabed
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * The deep-water region API (M13's deep-sea fishing asks it).
 *
 * Returns: the sea region at the point
 */
LfSeaRegion
lf_seabed_get_region(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
);

/**
 * lf_seabed_is_deep_water:
 * @self: a seabed
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: %TRUE in %LF_SEA_REGION_DEEP or %LF_SEA_REGION_ABYSS
 */
gboolean
lf_seabed_is_deep_water(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
);

/**
 * lf_seabed_is_sea_pixel:
 * @self: a seabed
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * Returns: %TRUE when the pixel is sea: MAPS's ocean climate when the
 *   seabed has MAPS, else most of its heights under the sea level
 */
gboolean
lf_seabed_is_sea_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y
);

/**
 * lf_seabed_classify_pixel:
 * @self: a seabed
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * Shoreline detection from the map data: a pixel and its eight
 * neighbours, sea or land (lf_seabed_is_sea_pixel()).  A land pixel
 * whose own heights dip under the sea level counts as a shore too.
 *
 * Returns: the pixel's place on the coast
 */
LfCoastKind
lf_seabed_classify_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y
);

/**
 * lf_seabed_find_shore:
 * @self: a seabed
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @step: cells between the points sampled (1 .. 16)
 *
 * The pixel's shoreline: every land cell (on a @step grid of the 129 x
 * 129 heights) with water beside it, the way to the water and whether
 * it is a beach (the ground stays within Daggerfall's beach band, under
 * %LF_TERRAIN_BEACH_ELEVATION, for three cells inland).
 *
 * Returns: (transfer full) (element-type LfShorePoint): the points,
 *   west to east, south to north
 */
GArray *
lf_seabed_find_shore(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y,
	guint     step
);

/**
 * lf_seabed_lower_terrain:
 * @self: a seabed
 * @raw: (array fixed-size=16641): the pixel's raw heights
 * @heights: (array fixed-size=16641) (inout): its normalized heights
 * @tilemap: (array fixed-size=16384) (inout) (nullable): its tiles
 * @keep: (array fixed-size=4) (nullable): a rectangle in tiles (x min,
 *   x max, y min, y max) not to lower (a town's flattened ground)
 *
 * What the terrain sampler does with a seabed: each height the ocean
 * clamp raised goes down to its floor (the raw height deepened by
 * %LF_SEABED_DEPTH_GAIN), and each tile whose four corners are deeper
 * than %LF_SEABED_STONE_DEPTH shows stone (record 3).  The sea cells of
 * @keep (a town's flattened rectangle reaching into the sea) are not
 * kept flat: they hold a shelf at the sea level within a cell of the
 * rectangle's land and slope down to the floor over
 * %LF_SEABED_SHELF_CELLS cells.
 */
void
lf_seabed_lower_terrain(
	LfSeabed     *self,
	const gfloat *raw,
	gfloat       *heights,
	guint8       *tilemap,
	const gfloat *keep
);

/**
 * lf_seabed_get_props:
 * @self: a seabed
 * @tile_x: the tile's X (the world X over %LF_SEABED_TILE, floored)
 * @tile_z: the tile's Z
 *
 * The gaps unit (G6): what lies on the floor in one tile, our own
 * rocks and kelp, deterministic (the same WOODS.WLD and tile always
 * give the same props, in the same order): up to three boulder
 * clusters where the water is at least 1.5 m deep and up to two kelp
 * beds in 2.5 .. 24 m, never within 3 m of the tile's edge.  Props
 * are placed on the floor only where the seabed has water.
 *
 * Returns: (transfer full) (element-type LfSeabedProp): the props
 */
GPtrArray *
lf_seabed_get_props(
	LfSeabed *self,
	gint      tile_x,
	gint      tile_z
);

G_END_DECLS

#endif /* LF_SEABED_H */
