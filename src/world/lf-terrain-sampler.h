/*
 * lf-terrain-sampler.h - per map pixel terrain heights, tiles and locations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TERRAIN_SAMPLER_H
#define LF_TERRAIN_SAMPLER_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-coords.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-woods-file.h"
#include "formats/lf-blocks-file.h"
#include "travel/lf-roads.h"
#include "sea/lf-seabed.h"

G_BEGIN_DECLS

/**
 * LF_TERRAIN_HEIGHTMAP_DIM:
 *
 * Height samples along one side of a map pixel (DefaultTerrainSampler:
 * 128 cells + 1 end vertex).
 */
#define LF_TERRAIN_HEIGHTMAP_DIM (129)

/**
 * LF_TERRAIN_TILEMAP_DIM:
 *
 * Ground tiles along one side of a map pixel (MapsFile.WorldMapTileDim).
 */
#define LF_TERRAIN_TILEMAP_DIM (128)

/**
 * LF_TERRAIN_MAX_HEIGHT:
 *
 * Height in engine units of a normalized sample of 1 before the
 * terrain scale (DefaultTerrainSampler.maxTerrainHeight).
 */
#define LF_TERRAIN_MAX_HEIGHT (1539.0f)

/**
 * LF_TERRAIN_BASE_HEIGHT_SCALE:
 *
 * Weight of the WOODS.WLD small height map.
 */
#define LF_TERRAIN_BASE_HEIGHT_SCALE (8.0f)

/**
 * LF_TERRAIN_NOISE_MAP_SCALE:
 *
 * Weight of the WOODS.WLD per-pixel 5 x 5 relief samples.
 */
#define LF_TERRAIN_NOISE_MAP_SCALE (4.0f)

/**
 * LF_TERRAIN_EXTRA_NOISE_SCALE:
 *
 * Weight of the small-feature gradient noise.
 */
#define LF_TERRAIN_EXTRA_NOISE_SCALE (10.0f)

/**
 * LF_TERRAIN_OCEAN_ELEVATION:
 *
 * Unnormalized height terrain is clamped up to (3.4 * 8).
 */
#define LF_TERRAIN_OCEAN_ELEVATION (3.4f * LF_TERRAIN_BASE_HEIGHT_SCALE)

/**
 * LF_TERRAIN_BEACH_ELEVATION:
 *
 * Unnormalized height of the beach line (5 * 8).
 */
#define LF_TERRAIN_BEACH_ELEVATION (5.0f * LF_TERRAIN_BASE_HEIGHT_SCALE)

/**
 * LF_TERRAIN_DEFAULT_SCALE:
 *
 * Terrain height scale of Daggerfall Unity's game scene
 * (StreamingWorld.TerrainScale = 1.25; the prefab default is 1.5).
 */
#define LF_TERRAIN_DEFAULT_SCALE (1.25f)

/**
 * LF_TERRAIN_SIZE:
 *
 * Side of one map pixel in engine units (32768 Daggerfall units).
 */
#define LF_TERRAIN_SIZE (32768.0f * LF_WORLD_SCALE)

/**
 * LF_TERRAIN_TILE_SIZE:
 *
 * Side of one ground tile in engine units (256 Daggerfall units).
 */
#define LF_TERRAIN_TILE_SIZE (LF_TERRAIN_SIZE / (gfloat)LF_TERRAIN_TILEMAP_DIM)

/**
 * LF_TERRAIN_LOCATION_SAMPLE_POS:
 *
 * Normalized position (on both axes) where StreamingWorld samples the
 * terrain height a location is placed at: heightmap dimension * 0.55
 * heightmap cells, 129 * 0.55 / 128.
 */
#define LF_TERRAIN_LOCATION_SAMPLE_POS (129.0f * 0.55f / 128.0f)

/**
 * LfTerrainRect:
 * @x_min: west edge in tiles
 * @x_max: east edge in tiles
 * @y_min: south edge in tiles (tile rows grow north)
 * @y_max: north edge in tiles
 *
 * A rectangle in the 128 x 128 tile space of one map pixel, like the
 * Unity Rect Daggerfall Unity keeps as MapPixelData.locationRect.
 */
typedef struct {
	gfloat x_min;
	gfloat x_max;
	gfloat y_min;
	gfloat y_max;
} LfTerrainRect;

/* ------------------------------------------------------------------ */

#define LF_TYPE_TERRAIN_SAMPLE (lf_terrain_sample_get_type())

/**
 * LfTerrainSample:
 *
 * Everything computed for one map pixel, the CPU half of a Daggerfall
 * Unity DaggerfallTerrain: normalized heights, the ground tilemap, the
 * location (if any) with its flattened rectangle, and the climate.
 *
 * Layout: both grids are row-major with rows growing NORTH, as in
 * Daggerfall Unity (heightmapSamples[y, x]): height (x, y) is element
 * y * %LF_TERRAIN_HEIGHTMAP_DIM + x and covers the map pixel from its
 * south-west corner (0, 0) to its north-east corner (128, 128).  Use
 * lf_terrain_sample_get_chunk_data() for the engine (rows growing
 * south) layout.
 *
 * Immutable and reference counted.
 */
typedef struct _LfTerrainSample LfTerrainSample;

GType
lf_terrain_sample_get_type(void) G_GNUC_CONST;

/**
 * lf_terrain_sample_ref:
 * @self: an #LfTerrainSample
 *
 * Returns: (transfer full): @self
 */
LfTerrainSample *
lf_terrain_sample_ref(LfTerrainSample *self);

/**
 * lf_terrain_sample_unref:
 * @self: (transfer full): an #LfTerrainSample
 */
void
lf_terrain_sample_unref(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_map_pixel:
 * @self: an #LfTerrainSample
 * @map_pixel_x: (out) (optional): map pixel X
 * @map_pixel_y: (out) (optional): map pixel Y
 */
void
lf_terrain_sample_get_map_pixel(
	LfTerrainSample *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
);

/**
 * lf_terrain_sample_get_world_height:
 * @self: an #LfTerrainSample
 *
 * Returns: the WOODS.WLD small height map byte of the pixel
 */
gint
lf_terrain_sample_get_world_height(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_world_climate:
 * @self: an #LfTerrainSample
 *
 * Returns: the CLIMATE.PAK value (lf_maps_file_get_climate_index()), or
 *   -1 without CLIMATE.PAK
 */
gint
lf_terrain_sample_get_world_climate(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_world_politic:
 * @self: an #LfTerrainSample
 *
 * Returns: the POLITIC.PAK value, or -1 without POLITIC.PAK
 */
gint
lf_terrain_sample_get_world_politic(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_climate_settings:
 * @self: an #LfTerrainSample
 * @out_settings: (out caller-allocates): the climate settings of the
 *   world climate (MapsFile.GetWorldClimateSettings)
 */
void
lf_terrain_sample_get_climate_settings(
	LfTerrainSample   *self,
	LfClimateSettings *out_settings
);

/**
 * lf_terrain_sample_get_terrain_scale:
 * @self: an #LfTerrainSample
 *
 * Returns: the height scale the sample was made with
 */
gfloat
lf_terrain_sample_get_terrain_scale(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_heights:
 * @self: an #LfTerrainSample
 * @n_heights: (out): %LF_TERRAIN_HEIGHTMAP_DIM squared
 *
 * Returns: (transfer none) (array length=n_heights): normalized heights
 *   (0-1, multiply by %LF_TERRAIN_MAX_HEIGHT and the terrain scale for
 *   engine units), rows growing north
 */
const gfloat *
lf_terrain_sample_get_heights(
	LfTerrainSample *self,
	gsize           *n_heights
);

/**
 * lf_terrain_sample_get_height:
 * @self: an #LfTerrainSample
 * @x: sample column, clamped to 0-128
 * @y: sample row (north), clamped to 0-128
 *
 * Returns: the normalized height
 */
gfloat
lf_terrain_sample_get_height(
	LfTerrainSample *self,
	gint             x,
	gint             y
);

/**
 * lf_terrain_sample_get_tilemap:
 * @self: an #LfTerrainSample
 * @n_tiles: (out): %LF_TERRAIN_TILEMAP_DIM squared
 *
 * Returns: (transfer none) (array length=n_tiles): tile bytes (record
 *   | 0x40 rotate | 0x80 flip, see lf-terrain-tiles.h), rows growing
 *   north
 */
const guint8 *
lf_terrain_sample_get_tilemap(
	LfTerrainSample *self,
	gsize           *n_tiles
);

/**
 * lf_terrain_sample_get_tile:
 * @self: an #LfTerrainSample
 * @x: tile column, clamped to 0-127
 * @y: tile row (north), clamped to 0-127
 *
 * Returns: the tile byte
 */
guint8
lf_terrain_sample_get_tile(
	LfTerrainSample *self,
	gint             x,
	gint             y
);

/**
 * lf_terrain_sample_get_average_height:
 * @self: an #LfTerrainSample
 *
 * Mean normalized height before flattening (only computed for pixels
 * with a location, 0 otherwise; the flattening target).
 *
 * Returns: the average height
 */
gfloat
lf_terrain_sample_get_average_height(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_max_height:
 * @self: an #LfTerrainSample
 *
 * Returns: the largest normalized height before flattening (pixels with
 *   a location only, otherwise 0)
 */
gfloat
lf_terrain_sample_get_max_height(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_location:
 * @self: an #LfTerrainSample
 *
 * Returns: (transfer none) (nullable): the location in this map pixel
 */
LfLocation *
lf_terrain_sample_get_location(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_location_indices:
 * @self: an #LfTerrainSample
 * @region: (out) (optional): region index
 * @location: (out) (optional): location index in the region
 *
 * Returns: %TRUE when the pixel has a location
 */
gboolean
lf_terrain_sample_get_location_indices(
	LfTerrainSample *self,
	guint           *region,
	guint           *location
);

/**
 * lf_terrain_sample_get_roads:
 * @self: an #LfTerrainSample
 *
 * Returns: (transfer none) (nullable): the road network painted into
 *   the sample (lf_terrain_sampler_set_roads() when it was taken), or
 *   %NULL
 */
LfRoadNetwork *
lf_terrain_sample_get_roads(LfTerrainSample *self);

/**
 * lf_terrain_sample_get_location_rect:
 * @self: an #LfTerrainSample
 * @out_rect: (out caller-allocates): the flattened area including the
 *   extra clearance (3 tiles for cities, 2 otherwise)
 *
 * Returns: %TRUE when the pixel has a location with ground tiles; the
 *   rectangle is zeroed otherwise
 */
gboolean
lf_terrain_sample_get_location_rect(
	LfTerrainSample *self,
	LfTerrainRect   *out_rect
);

/**
 * lf_terrain_sample_get_location_origin:
 * @self: an #LfTerrainSample
 * @out_origin: (out caller-allocates) (array fixed-size=3): engine
 *   position of the location's block (0, 0) origin relative to the map
 *   pixel origin (its south-west corner, see #LfStreamingPlan)
 *
 * StreamingWorld.CreateLocationGameObject + UpdateLocation: the tile
 * origin from lf_terrain_get_location_tile_origin() times the tile size
 * eastward and northward (engine -Z), at the terrain height sampled at
 * %LF_TERRAIN_LOCATION_SAMPLE_POS plus 2 Daggerfall units.  A scene
 * built by lf_location_builder_build() is placed by translating it by
 * map pixel origin + @out_origin.
 *
 * Returns: %TRUE when the pixel has a location (zeros otherwise)
 */
gboolean
lf_terrain_sample_get_location_origin(
	LfTerrainSample *self,
	gfloat          *out_origin
);

/**
 * lf_terrain_sample_sample_height:
 * @self: an #LfTerrainSample
 * @u: east position across the pixel, 0-1 (clamped)
 * @v: north position across the pixel, 0-1 (clamped)
 *
 * Terrain.SampleHeight stand-in: bilinear interpolation of the
 * heightmap, in engine units (normalized height * max height * terrain
 * scale) above the map pixel origin.
 *
 * Returns: the height
 */
gfloat
lf_terrain_sample_sample_height(
	LfTerrainSample *self,
	gfloat           u,
	gfloat           v
);

/**
 * lf_terrain_sample_get_steepness:
 * @self: an #LfTerrainSample
 * @u: east position across the pixel, 0-1
 * @v: north position across the pixel, 0-1
 *
 * TerrainData.GetSteepness stand-in: the slope angle of the scaled
 * heightfield from central differences one heightmap cell apart.
 *
 * Returns: the slope in degrees, 0 (flat) to 90
 */
gfloat
lf_terrain_sample_get_steepness(
	LfTerrainSample *self,
	gfloat           u,
	gfloat           v
);

/**
 * lf_terrain_sample_get_ground_archive:
 * @self: an #LfTerrainSample
 * @winter: %TRUE in the winter season
 *
 * TerrainMaterialProvider.GetClimateInfo: the climate's ground archive,
 * plus one for snow in winter unless the climate is a desert.
 *
 * Returns: the TEXTURE archive whose records the tiles index
 */
gint
lf_terrain_sample_get_ground_archive(
	LfTerrainSample *self,
	gboolean         winter
);

/**
 * lf_terrain_sample_get_nature_archive:
 * @self: an #LfTerrainSample
 * @winter: %TRUE in the winter season
 *
 * ClimateSwaps.GetNatureArchive for the world climate's nature set.
 *
 * Returns: the TEXTURE archive of nature billboards
 */
gint
lf_terrain_sample_get_nature_archive(
	LfTerrainSample *self,
	gboolean         winter
);

/**
 * lf_terrain_sample_get_chunk_data:
 * @self: an #LfTerrainSample
 * @heights: (out) (array length=n_heights) (transfer full): heights in
 *   engine units, rows growing SOUTH: element j * 129 + i is sample
 *   (x = i, y = 128 - j)
 * @n_heights: (out): %LF_TERRAIN_HEIGHTMAP_DIM squared
 * @materials: (out) (array length=n_cells) (transfer full): per cell
 *   ground texture record (tile &amp; 0x3f), rows growing south
 * @variants: (out) (array length=n_cells) (transfer full): per cell
 *   #LfTerrainUvVariant bits, rows growing south
 * @n_cells: (out): %LF_TERRAIN_TILEMAP_DIM squared
 *
 * The map pixel as one libregnum LrgTerrain chunk of resolution 128 and
 * size %LF_TERRAIN_SIZE: chunk (cx, cz) = (map pixel X, map pixel Y)
 * covers X from its west edge and Z from its NORTH edge, i along +X and
 * j along +Z.  Materials index the archive from
 * lf_terrain_sample_get_ground_archive().
 */
void
lf_terrain_sample_get_chunk_data(
	LfTerrainSample  *self,
	gfloat          **heights,
	gsize            *n_heights,
	guint           **materials,
	guint8          **variants,
	gsize            *n_cells
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTerrainSample, lf_terrain_sample_unref)

/* ------------------------------------------------------------------ */

#define LF_TYPE_TERRAIN_SAMPLER (lf_terrain_sampler_get_type())

G_DECLARE_FINAL_TYPE(LfTerrainSampler, lf_terrain_sampler, LF, TERRAIN_SAMPLER, GObject)

/**
 * LfTerrainSampler:
 *
 * Daggerfall Unity's terrain data pipeline for one map pixel at a time
 * (TerrainHelper.GetMapPixelData, DefaultTerrainSampler, location tiles,
 * flattening, DefaultTerrainTexturing), headless and synchronous.
 *
 * Reads WOODS.WLD, MAPS.BSA (with CLIMATE/POLITIC.PAK) and, for
 * location ground tiles, BLOCKS.BSA.  Sampling only reads its inputs;
 * the start-up passes lf_terrain_smooth_location_neighbourhood() and
 * lf_terrain_dilate_coastal_climate() modify them and are the caller's
 * choice, as StreamingWorld runs them once.
 */

/**
 * lf_terrain_sampler_new:
 * @woods: WOODS.WLD
 * @maps: MAPS.BSA
 * @blocks: (nullable): BLOCKS.BSA; without it locations keep their
 *   terrain unflattened and have no ground tiles
 *
 * Returns: (transfer full): a sampler with terrain scale
 *   %LF_TERRAIN_DEFAULT_SCALE
 */
LfTerrainSampler *
lf_terrain_sampler_new(
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks
);

/**
 * lf_terrain_sampler_get_terrain_scale:
 * @self: an #LfTerrainSampler
 *
 * Returns: the height scale applied to new samples
 */
gfloat
lf_terrain_sampler_get_terrain_scale(LfTerrainSampler *self);

/**
 * lf_terrain_sampler_set_terrain_scale:
 * @self: an #LfTerrainSampler
 * @scale: height scale, 1-10 (TerrainHelper's range; clamped)
 */
void
lf_terrain_sampler_set_terrain_scale(
	LfTerrainSampler *self,
	gfloat            scale
);

/**
 * lf_terrain_sampler_set_roads:
 * @self: an #LfTerrainSampler
 * @roads: (nullable): the road network to paint, %NULL for none
 *
 * M10 (U10.2): samples taken from now on paint @roads into their
 * tilemap (lf_road_network_paint(), between the ground classification
 * and the marching squares) and smooth the heights under road tiles
 * (lf_road_network_smooth()).  Safe while worker threads sample.
 */
void
lf_terrain_sampler_set_roads(
	LfTerrainSampler *self,
	LfRoadNetwork    *roads
);

/**
 * LF_TERRAIN_MAX_LANDFORM_RELIEF:
 *
 * The most landform relief (metres) lf_terrain_sampler_set_landform_relief()
 * takes.
 */
#define LF_TERRAIN_MAX_LANDFORM_RELIEF (40.0)

/**
 * lf_terrain_sampler_set_landform_relief:
 * @self: an #LfTerrainSampler
 * @relief: the landform detail's amplitude in metres (0 = off, the
 *   classic heights; at most %LF_TERRAIN_MAX_LANDFORM_RELIEF)
 *
 * M14 (U14.3, video.landforms): samples taken from now on add
 * deterministic landform detail (libregnum's #LrgTerrainDetail, seed
 * %LF_WORLD_LOOK_LANDFORM_SEED) to their heights.  The detail fades in
 * above the ocean elevation, so water and beach tiles stay; the ground
 * tiles and a location's average height come from the classic
 * heights, and a location is flattened as before, so towns, roads'
 * tiles and dungeon entrances are unchanged.  Only the wilderness
 * relief changes, and the terrain mesh, the ground the player walks on
 * and the nature placement all read the same detailed heights.  Safe
 * while worker threads sample.
 */
void
lf_terrain_sampler_set_landform_relief(
	LfTerrainSampler *self,
	gdouble           relief
);

/**
 * lf_terrain_sampler_get_landform_relief:
 * @self: an #LfTerrainSampler
 *
 * Returns: the landform relief in metres (0 = off)
 */
gdouble
lf_terrain_sampler_get_landform_relief(LfTerrainSampler *self);

/**
 * lf_terrain_sampler_get_woods:
 * @self: an #LfTerrainSampler
 *
 * Returns: (transfer none): the WOODS.WLD the sampler reads
 */
LfWoodsFile *
lf_terrain_sampler_get_woods(LfTerrainSampler *self);

/**
 * lf_terrain_sampler_get_roads:
 * @self: an #LfTerrainSampler
 *
 * Returns: (transfer full) (nullable): the road network painted, or
 *   %NULL
 */
LfRoadNetwork *
lf_terrain_sampler_get_roads(LfTerrainSampler *self);

/**
 * lf_terrain_sampler_set_seabed:
 * @self: an #LfTerrainSampler
 * @seabed: (nullable): the seabed to lower the sea to, %NULL for
 *   Daggerfall's flat sea
 *
 * M15 (U15.1, sea.deep-water): samples taken from now on keep the sea's
 * depth: every height cell the ocean clamp raised (outside a location's
 * flattened rectangle) is lowered to lf_seabed_lower_terrain()'s floor,
 * and the deep tiles show stone instead of the water tile.  Safe while
 * worker threads sample.
 */
void
lf_terrain_sampler_set_seabed(
	LfTerrainSampler *self,
	LfSeabed         *seabed
);

/**
 * lf_terrain_sampler_get_seabed:
 * @self: an #LfTerrainSampler
 *
 * Returns: (transfer full) (nullable): the seabed applied, or %NULL
 */
LfSeabed *
lf_terrain_sampler_get_seabed(LfTerrainSampler *self);

/**
 * lf_terrain_sampler_sample:
 * @self: an #LfTerrainSampler
 * @map_pixel_x: map pixel X, 0-999
 * @map_pixel_y: map pixel Y, 0-499
 * @error: return location for a #GError
 *
 * Runs DaggerfallTerrain.BeginMapPixelDataUpdate: samples heights; when
 * the pixel has a location, records its ground tiles from its RMB
 * blocks, computes the average and maximum height and flattens the
 * location rectangle to the average with a blend towards the pixel
 * edges; then textures the remaining tiles.
 *
 * Blocks that are missing from BLOCKS.BSA or fail to parse are skipped,
 * as Daggerfall Unity skips blocks its GetBlock() cannot read.
 *
 * Returns: (transfer full) (nullable): the sample, or %NULL with
 *   %LF_ERROR_NOT_FOUND outside the map or %LF_ERROR_INVALID_DATA for a
 *   malformed MAPS region or location record
 */
LfTerrainSample *
lf_terrain_sampler_sample(
	LfTerrainSampler  *self,
	gint               map_pixel_x,
	gint               map_pixel_y,
	GError           **error
);

/* ------------------------------------------------------------------ */
/* TerrainHelper building blocks                                        */

/**
 * lf_terrain_perlin_noise:
 * @x: X coordinate
 * @y: Y coordinate
 *
 * Mathf.PerlinNoise stand-in: improved gradient noise remapped from
 * [-1, 1] to [0, 1].  Unity's implementation is closed source, so
 * values (not the character) differ from Daggerfall Unity.
 *
 * Returns: the noise value, about 0-1
 */
gfloat
lf_terrain_perlin_noise(
	gfloat x,
	gfloat y
);

/**
 * lf_terrain_get_noise:
 * @x: X coordinate
 * @y: Y coordinate
 * @frequency: first octave frequency
 * @amplitude: first octave amplitude
 * @persistence: amplitude factor per octave (frequency doubles)
 * @octaves: number of octaves
 *
 * TerrainHelper.GetNoise (seed 0): fractal noise clamped to 0-1.
 *
 * Returns: the noise value
 */
gfloat
lf_terrain_get_noise(
	gint   x,
	gint   y,
	gfloat frequency,
	gfloat amplitude,
	gfloat persistence,
	gint   octaves
);

/**
 * lf_terrain_cubic_interpolate:
 * @v0: sample before @v1
 * @v1: sample at fraction 0
 * @v2: sample at fraction 1
 * @v3: sample after @v2
 * @fraction: position between @v1 and @v2
 *
 * TerrainHelper.CubicInterpolator (not Catmull-Rom: linear data
 * comes out slightly curved, as in Daggerfall Unity).
 *
 * Returns: the interpolated value
 */
gfloat
lf_terrain_cubic_interpolate(
	gfloat v0,
	gfloat v1,
	gfloat v2,
	gfloat v3,
	gfloat fraction
);

/**
 * lf_terrain_generate_heights:
 * @woods: WOODS.WLD
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @n_heights: (out): %LF_TERRAIN_HEIGHTMAP_DIM squared
 *
 * DefaultTerrainSampler.GenerateSamplesJob: bicubic small height map
 * (pixels x - 2 .. x + 1, y - 2 .. y + 1) * 8, bicubic large relief
 * (pixels x - 1 .. x + 1 northward from y, 9 x 9 samples) * 4, plus
 * low * high frequency noise * 10; clamped up to the ocean elevation
 * and normalized by %LF_TERRAIN_MAX_HEIGHT.
 *
 * Returns: (transfer full) (array length=n_heights): normalized
 *   heights, rows growing north; free with g_free()
 */
gfloat *
lf_terrain_generate_heights(
	LfWoodsFile *woods,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gsize       *n_heights
);

/**
 * lf_terrain_generate_raw_heights:
 * @woods: WOODS.WLD
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @n_heights: (out): %LF_TERRAIN_HEIGHTMAP_DIM squared
 *
 * lf_terrain_generate_heights() before the ocean clamp and the
 * normalization (M15: the seabed's floor is what the clamp hides).
 *
 * Returns: (transfer full) (array length=n_heights): heights in
 *   unnormalized units (compare with %LF_TERRAIN_OCEAN_ELEVATION), rows
 *   growing north; free with g_free()
 */
gfloat *
lf_terrain_generate_raw_heights(
	LfWoodsFile *woods,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gsize       *n_heights
);

/**
 * lf_terrain_get_location_tile_origin:
 * @location: a location
 * @tile_x: (out) (optional): first tile column of block (0, 0)
 * @tile_y: (out) (optional): first tile row of block (0, 0), counted
 *   northward
 *
 * TerrainHelper.GetLocationTerrainTileOrigin: centred,
 * (128 - width * 16) / 2 on each axis, except custom-positioned 1 x 1
 * locations which use (72, 55).
 */
void
lf_terrain_get_location_tile_origin(
	LfLocation *location,
	gint       *tile_x,
	gint       *tile_y
);

/**
 * lf_terrain_blend_location:
 * @heights: (array length=n_heights) (inout): normalized heights, rows
 *   growing north
 * @n_heights: %LF_TERRAIN_HEIGHTMAP_DIM squared
 * @rect: the location rectangle in tiles
 * @target_height: the height to flatten to (the average)
 *
 * TerrainHelper.BlendLocationTerrainJob: heights inside @rect become
 * @target_height; outside, they move towards it by a strength falling
 * linearly to 0 at the pixel edges (bilinear in the corner regions).
 *
 * Returns: %TRUE, or %FALSE when @n_heights is wrong
 */
gboolean
lf_terrain_blend_location(
	gfloat              *heights,
	gsize                n_heights,
	const LfTerrainRect *rect,
	gfloat               target_height
);

/**
 * lf_terrain_make_key:
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * TerrainHelper.MakeTerrainKey: (y &lt;&lt; 16) + x of the 16-bit values;
 * also the per-pixel nature seed.
 *
 * Returns: the key
 */
gint
lf_terrain_make_key(
	gint map_pixel_x,
	gint map_pixel_y
);

/**
 * lf_terrain_smooth_location_neighbourhood:
 * @woods: WOODS.WLD (its in-memory height map is modified)
 * @maps: MAPS.BSA
 * @threshold: gradient threshold (Daggerfall Unity uses 20)
 * @error: return location for a #GError
 *
 * TerrainHelper.SmoothLocationNeighbourhood: for each map pixel with a
 * location (scanned row by row, in place) whose |dx| + |dy| height
 * gradient exceeds @threshold, sets its 3 x 3 neighbourhood to the
 * truncated mean.
 *
 * Returns: %TRUE, or %FALSE when a MAPS region is malformed
 */
gboolean
lf_terrain_smooth_location_neighbourhood(
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	gint          threshold,
	GError      **error
);

/**
 * lf_terrain_dilate_coastal_climate:
 * @maps: MAPS.BSA with CLIMATE.PAK attached (modified in memory)
 * @passes: number of passes (Daggerfall Unity uses 2)
 *
 * TerrainHelper.DilateCoastalClimate: copies each land pixel's climate
 * into ocean (223) pixels of its Moore neighbourhood, reading the
 * climate as it was at the start of each pass.  Does nothing without
 * CLIMATE.PAK.
 */
void
lf_terrain_dilate_coastal_climate(
	LfMapsFile *maps,
	guint       passes
);

G_END_DECLS

#endif /* LF_TERRAIN_SAMPLER_H */
