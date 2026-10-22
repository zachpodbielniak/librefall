/*
 * lf-wod-biomes.h - World of Daggerfall - Biomes: the climate map and tile sets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * World of Daggerfall - Biomes (carademono and Kab the Bird Ranger)
 * "diversifies biomes across the Iliac Bay" with a 1000 x 500 climate
 * map and 224 terrain tiles for four ground archives Daggerfall's
 * terrain never draws (TEXTURE.003, 004, 104 and 304).  The mod has no
 * licence: nothing of its code is read.  What the map's colours mean and
 * where the tile sets go is re-derived from the data (the colours
 * compared with CLIMATE.PAK, World of Daggerfall's bridges, the tiles'
 * look) and the bundle's description.  See docs/world/wod-terrain.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WOD_BIOMES_H
#define LF_WOD_BIOMES_H

#include <glib-object.h>
#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "mod/lf-dfmod.h"
#include "formats/lf-maps-file.h"
#include "world/lf-terrain-sampler.h"

G_BEGIN_DECLS

/**
 * LfWodBiome:
 * @LF_WOD_BIOME_NONE: black on the map: the classic climate
 * @LF_WOD_BIOME_SAVANNA: orange (255, 165, 0), drawn over Hammerfell's
 *   subtropical coast: subtropical, on the grassy sand tile set
 *   (TEXTURE.004)
 * @LF_WOD_BIOME_HEATH: aqua (1, 255, 226), drawn over High Rock's western
 *   woodland coast: woodlands, on the brown heath tile set (TEXTURE.304)
 * @LF_WOD_BIOME_RIVER: white, one-pixel lines through the Wrothgarian
 *   mountains, the Dragontail foothills and Wayrest's hinterland, where
 *   World of Daggerfall's bridges stand: a river through the pixel
 *
 * What a pixel of the climate map asks for.  The nicks are stable names.
 */
typedef enum {
	LF_WOD_BIOME_NONE,
	LF_WOD_BIOME_SAVANNA,
	LF_WOD_BIOME_HEATH,
	LF_WOD_BIOME_RIVER
} LfWodBiome;

GType lf_wod_biome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WOD_BIOME (lf_wod_biome_get_type())

/**
 * LF_WOD_BIOME_COUNT:
 *
 * The number of #LfWodBiome values.
 */
#define LF_WOD_BIOME_COUNT (4)

/**
 * LF_WOD_BIOMES_TILE_RECORDS:
 *
 * Records of a ground tile archive (Daggerfall's terrain sets).
 */
#define LF_WOD_BIOMES_TILE_RECORDS (56)

#define LF_TYPE_WOD_BIOMES (lf_wod_biomes_get_type())

G_DECLARE_FINAL_TYPE(LfWodBiomes, lf_wod_biomes, LF, WOD_BIOMES, GObject)

/**
 * LfWodBiomes:
 *
 * World of Daggerfall - Biomes: the climate map and which of its tile
 * archives the mounted bundles replace.  Read-only once loaded, so the
 * terrain workers share it without a lock.
 */

/**
 * lf_wod_biomes_new:
 *
 * Returns: (transfer full): biomes without a map (nothing changes)
 */
LfWodBiomes *
lf_wod_biomes_new(void);

/**
 * lf_wod_biomes_set_climate_map:
 * @self: an #LfWodBiomes
 * @width: pixels across, %LF_MAP_PIXEL_WIDTH
 * @height: pixels down, %LF_MAP_PIXEL_HEIGHT
 * @rgba: RGBA8 pixels, top (north) row first
 * @error: return location for a #GError
 *
 * Reads the climate map, one pixel per map pixel.  A size other than
 * the world map's, pixels that do not fill it, or a colour that is none
 * of the four (black, orange, aqua, white) fail with
 * %LF_ERROR_INVALID_DATA and keep the map as it was.
 *
 * Returns: %TRUE when read
 */
gboolean
lf_wod_biomes_set_climate_map(
	LfWodBiomes  *self,
	guint         width,
	guint         height,
	GBytes       *rgba,
	GError      **error
);

/**
 * lf_wod_biomes_has_climate_map:
 * @self: an #LfWodBiomes
 *
 * Returns: %TRUE once a climate map was read
 */
gboolean
lf_wod_biomes_has_climate_map(LfWodBiomes *self);

/**
 * lf_wod_biomes_get_biome:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * Returns: the map's biome there (%LF_WOD_BIOME_NONE off the map or
 *   without one)
 */
LfWodBiome
lf_wod_biomes_get_biome(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y
);

/**
 * lf_wod_biomes_get_biome_count:
 * @self: an #LfWodBiomes
 * @biome: a biome
 *
 * Returns: the map pixels of @biome
 */
guint
lf_wod_biomes_get_biome_count(
	LfWodBiomes *self,
	LfWodBiome   biome
);

/**
 * lf_wod_biomes_add_tile:
 * @self: an #LfWodBiomes
 * @archive: a ground archive
 * @record: a tile record, 0 .. %LF_WOD_BIOMES_TILE_RECORDS - 1
 *
 * Records that a mounted bundle replaces tile @record of @archive (the
 * texture "AAA_R-0"); out-of-range records are ignored.
 */
void
lf_wod_biomes_add_tile(
	LfWodBiomes *self,
	gint         archive,
	gint         record
);

/**
 * lf_wod_biomes_get_tile_count:
 * @self: an #LfWodBiomes
 * @archive: a ground archive
 *
 * Returns: the records of @archive the bundles replace
 */
guint
lf_wod_biomes_get_tile_count(
	LfWodBiomes *self,
	gint         archive
);

/**
 * lf_wod_biomes_get_climate:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @world_climate: the pixel's CLIMATE.PAK value
 *
 * The climate the map gives the pixel: subtropical for
 * %LF_WOD_BIOME_SAVANNA, woodlands for %LF_WOD_BIOME_HEATH, else
 * @world_climate.  The ocean stays the ocean.
 *
 * Returns: the climate value
 */
gint
lf_wod_biomes_get_climate(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         world_climate
);

/**
 * lf_wod_biomes_get_ground_archive:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @world_climate: the pixel's climate (after lf_wod_biomes_apply_climate())
 * @winter: %TRUE in the winter season
 *
 * The ground tile archive the biomes give the pixel, when a mounted
 * bundle replaces it: %LF_WOD_BIOME_SAVANNA 004 all year (a desert set:
 * no snow); %LF_WOD_BIOME_HEATH 304, the classic snow 303 in winter;
 * otherwise the hot desert (225) 003 all year and the mountain woods
 * (230) 104, 103 in winter.
 *
 * Returns: the archive, or -1 for the classic one
 */
gint
lf_wod_biomes_get_ground_archive(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         world_climate,
	gboolean     winter
);

/**
 * lf_wod_biomes_get_river_mask:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * The river through a %LF_WOD_BIOME_RIVER pixel as compass bits
 * (%LF_ROAD_DIR_N ...): towards every river neighbour (diagonal only
 * where no shared side neighbour joins them) and towards the sea at a
 * river's mouth.  Symmetric: a pixel names its neighbour exactly when
 * the neighbour names it.
 *
 * Returns: the bits, 0 off a river
 */
guint8
lf_wod_biomes_get_river_mask(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y
);

/**
 * lf_wod_biomes_apply_climate:
 * @self: an #LfWodBiomes
 * @maps: MAPS.BSA with CLIMATE.PAK attached (modified in memory)
 *
 * Writes lf_wod_biomes_get_climate() into the climate of every pixel
 * the map changes, so weather, nature, encounters and everything else
 * that reads the climate agree with the ground.  Run once, after
 * lf_terrain_dilate_coastal_climate() (the map was drawn on the dilated
 * coast).  Does nothing without CLIMATE.PAK.
 *
 * Returns: the pixels changed
 */
guint
lf_wod_biomes_apply_climate(
	LfWodBiomes *self,
	LfMapsFile  *maps
);

/**
 * lf_wod_biomes_load_dfmod:
 * @self: an #LfWodBiomes
 * @mod: a mounted bundle
 * @error: return location for a #GError
 *
 * Reads the bundle's "climate_map" texture and counts its ground tile
 * textures ("003_12-0" ...) of the four archives.
 *
 * Returns: the number of assets read, or -1 with @error set when the
 *   climate map does not read
 */
gint
lf_wod_biomes_load_dfmod(
	LfWodBiomes  *self,
	LfDfmod      *mod,
	GError      **error
);

/**
 * lf_wod_biomes_get_for_vfs:
 * @vfs: the virtual file system with the mounted bundles
 *
 * The biomes of the mounted bundles, cached on @vfs until a bundle is
 * mounted or unmounted.  The pack needs Daggerfall Expanded Textures
 * (its manifest says so): without that bundle mounted, or when the map
 * does not read, it is logged once and does not apply.
 *
 * Returns: (transfer none) (nullable): the biomes, or %NULL (the classic
 *   climates and ground)
 */
LfWodBiomes *
lf_wod_biomes_get_for_vfs(LfVfs *vfs);

/**
 * lf_wod_biomes_apply_for_vfs:
 * @vfs: the virtual file system with the mounted bundles
 * @maps: MAPS.BSA with CLIMATE.PAK attached
 *
 * lf_wod_biomes_apply_climate() with lf_wod_biomes_get_for_vfs(), for
 * the start-up of a world (after the coastal dilation).
 *
 * Returns: the pixels changed (0 without the pack)
 */
guint
lf_wod_biomes_apply_for_vfs(
	LfVfs      *vfs,
	LfMapsFile *maps
);

/**
 * lf_terrain_sampler_set_wod_biomes:
 * @self: an #LfTerrainSampler
 * @biomes: (nullable): the biomes, or %NULL for none
 *
 * Samples taken from now on draw the biomes' ground archives
 * (lf_terrain_sample_get_ground_archive()) and their rivers (water
 * tiles in a lowered bed).  Safe while worker threads sample.
 */
void
lf_terrain_sampler_set_wod_biomes(
	LfTerrainSampler *self,
	LfWodBiomes      *biomes
);

G_END_DECLS

#endif /* LF_WOD_BIOMES_H */
