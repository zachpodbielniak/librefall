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

/* the streams' sources: WOODS heights at or above this (uplands) */
#define LF_TERRAIN_STREAM_SOURCE_HEIGHT (40)
/* about one source in LF_TERRAIN_STREAM_SPACING squared upland pixels */
#define LF_TERRAIN_STREAM_SPACING       (9)
/* tile corners either side of a stream's line that are water */
#define LF_TERRAIN_STREAM_HALF_WIDTH    (1.2f)
/* metres a stream's bed is lowered at its middle */
#define LF_TERRAIN_STREAM_DIP           (1.2f)

/*
 * lf_terrain_streams_build:
 * gaps G8 (U10.2): the stream network of the map from WOODS.WLD's small
 * height map: one compass byte (LF_ROAD_DIR_*) per map pixel, 1000 x 500,
 * row-major by map Y.  Sources are scattered over the uplands (a stable
 * hash, LF_TERRAIN_STREAM_SOURCE_HEIGHT and up); each runs down the
 * steepest neighbour until it reaches the sea (LF_ROADS_WATER_HEIGHT),
 * joins a stream or ends in a hollow after eight pixels or more; shorter
 * runs into a hollow are dropped.  @out_streams (optional) gets the count.
 * Deterministic for one WOODS.WLD.  Free with g_free().
 */
guint8 *
lf_terrain_streams_build(
	LfWoodsFile *woods,
	guint       *out_streams
);

/*
 * lf_terrain_streams_paint:
 * Lays the streams of map pixel (@map_x, @map_y) into its tile corner
 * types (@tile_data, LF_TERRAIN_TILE_DATA_DIM squared, rows north): every
 * corner within LF_TERRAIN_STREAM_HALF_WIDTH of a line from the pixel's
 * middle towards an edge or corner its mask names becomes water, and
 * @heights (nullable, normalized, rows north) are lowered by up to @dip
 * (normalized) along the line and its banks.  Corners inside the location
 * rectangle (tile units) are left alone.  Returns the corners turned to
 * water.
 */
guint
lf_terrain_streams_paint(
	const guint8 *masks,
	gint          map_x,
	gint          map_y,
	guint8       *tile_data,
	gfloat       *heights,
	gfloat        dip,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
);

/*
 * lf_terrain_sampler_set_streams:
 * Paints the generated streams (travel.streams) into samples taken from
 * now on; the network is built on the first call that turns them on.
 */
void
lf_terrain_sampler_set_streams(
	LfTerrainSampler *self,
	gboolean          streams
);

/*
 * lf_terrain_sample_get_river_water:
 * gaps G8: the water level a river bed holds at each height sample
 * (LF_TERRAIN_HEIGHTMAP_DIM squared, laid out like the heights and
 * normalized like them), NaN where no channel runs or inside a location's
 * flattened rectangle; NULL when video.river-beds is 0 or no channel
 * crosses the pixel and no World of Daggerfall dock's pond lies in it
 * (lf_wod_locations_shape_docks() lays a pond's water here, making the
 * array when the pixel has none).  Where the level is above the sample's
 * height the bed holds water.
 */
const gfloat *
lf_terrain_sample_get_river_water(LfTerrainSample *self);

/*
 * lf_terrain_sample_add_dock:
 * The pack-gaps and wod-docks units: World of Daggerfall's dock @index
 * (its place in the pixel's placement list) stands at tile (@x, @y)
 * (moved there to the coast when @moved), its deck on water at @level
 * (normalised), as the terrain was shaped (lf_wod_locations_shape_docks());
 * the scene build and the nature read it back, so they put the dock where
 * its basin was dug.
 */
void
lf_terrain_sample_add_dock(
	LfTerrainSample *self,
	guint            index,
	gint             x,
	gint             y,
	gboolean         moved,
	gfloat           level
);

/* where dock @index was moved to; FALSE when it was not */
gboolean
lf_terrain_sample_get_dock_move(
	LfTerrainSample *self,
	guint            index,
	gint            *x,
	gint            *y
);

/*
 * lf_terrain_sample_add_bridge:
 * The wod-bridges unit: the World of Daggerfall bridge standing at tile
 * (@x, @y) of the sample's pixel stands on @level (normalised), the level
 * its corridor was levelled to, with the parts of its prefab in @skip
 * (bit k: the prefab's object k) left out (they would run into a town);
 * lf_wod_locations_get_ground() and the scene build read it back.
 */
void
lf_terrain_sample_add_bridge(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat           level,
	guint32          skip
);

/* the level and the parts left out of the bridge standing at tile (@x,
 * @y) (either out argument nullable); FALSE when the terrain levelled no
 * bridge there */
gboolean
lf_terrain_sample_get_bridge(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat          *level,
	guint32         *skip
);

/* the water level (normalised) of the dock standing at tile (@x, @y);
 * FALSE when the terrain shaped none there */
gboolean
lf_terrain_sample_get_dock_level(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat          *level
);

G_END_DECLS

#endif /* LF_TERRAIN_RIVERS_PRIVATE_H */
