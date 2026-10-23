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
 * licence.  Its scripts (WODTerrainMaterialProvider.cs,
 * WODClimates.cs, WODBiomes.cs) were read as a behaviour reference
 * only: nothing was copied.  See docs/world/wod-terrain.org.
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
 * @LF_WOD_BIOME_NONE: black on the map: the classic climate and ground
 * @LF_WOD_BIOME_SAVANNA: orange (255, 165, 0).  Nature archive 501 on
 *   this pixel becomes 10030 (Maquis).  It does not change the climate
 *   or the ground set
 * @LF_WOD_BIOME_HEATH: aqua (1, 255, 226).  Parsed so an unknown colour
 *   is still rejected.  It selects no climate and no archive.  The nick
 *   stays "heath"
 * @LF_WOD_BIOME_RIVER: white, one-pixel lines through the Wrothgarian
 *   mountains, the Dragontail foothills and Wayrest's hinterland, where
 *   World of Daggerfall's bridges stand: a river through the pixel.
 *   The biomes scripts do not define this; it is librefall's river
 *   network
 *
 * What a pixel of the climate map asks for.  The nicks are stable names.
 * Ground archives follow the world climate, not these colours.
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

/**
 * LF_WOD_BIOMES_SUBTROPICAL_NATURE:
 *
 * TEXTURE archive of subtropical nature billboards.  On an orange
 * climate-map pixel this becomes %LF_WOD_BIOMES_MAQUIS_NATURE.
 */
#define LF_WOD_BIOMES_SUBTROPICAL_NATURE (501)

/**
 * LF_WOD_BIOMES_MAQUIS_NATURE:
 *
 * TEXTURE archive of the Maquis flora shipped by Daggerfall Expanded
 * Textures.  A nature billboard whose archive resolved to
 * %LF_WOD_BIOMES_SUBTROPICAL_NATURE draws this on an orange pixel.
 */
#define LF_WOD_BIOMES_MAQUIS_NATURE (10030)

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
 * The pixel's own climate.  The climate map does not rewrite it: orange,
 * aqua, white and black all leave @world_climate as it is, ocean
 * included.  Kept so a sampler started without the old start-up step
 * still has one call.
 *
 * Returns: @world_climate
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
 * @world_climate: the pixel's CLIMATE.PAK value
 * @winter: %TRUE in the winter season
 *
 * lf_wod_biomes_get_ground_archive_for_region() with a region of -1, so
 * a mountain is classic (Hammerfell's set needs the pixel's region).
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
 * lf_wod_biomes_get_ground_archive_for_region:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X (unused; the climate decides)
 * @map_y: map pixel Y (unused)
 * @world_climate: the pixel's CLIMATE.PAK value
 * @region_index: the pixel's region (politic minus 128), or -1
 * @winter: %TRUE in the winter season
 *
 * The ground archive for @world_climate when a mounted bundle replaces
 * its summer tiles: subtropical (229) is 004 all year, desert2 (225) is
 * 003 all year, haunted woodlands (232) are 304 and the classic snow
 * 303 in winter, and mountain (226) is 104 (103 in winter) only when
 * @region_index is one of Alik'r Desert, Dragontail Mountains,
 * Dak'fron, Lainlyn, Tigonus, Ephesus and Santaki.  Every other
 * climate, including mountain outside those seven and mountain woods,
 * is classic.  The climate map's colour does not choose a set.  The
 * summer archive's tiles must be present, or both seasons stay classic.
 *
 * Returns: the archive, or -1 for the classic one
 */
gint
lf_wod_biomes_get_ground_archive_for_region(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         world_climate,
	gint         region_index,
	gboolean     winter
);

/**
 * lf_wod_biomes_swap_nature_archive:
 * @self: an #LfWodBiomes
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @archive: the nature archive about to be drawn
 *
 * On an orange pixel, %LF_WOD_BIOMES_SUBTROPICAL_NATURE becomes
 * %LF_WOD_BIOMES_MAQUIS_NATURE.  Every other archive, and 501 off an
 * orange pixel, is unchanged.  Subtropical nature does not change
 * archive in winter, so both seasons swap.
 *
 * Returns: the archive to draw
 */
gint
lf_wod_biomes_swap_nature_archive(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         archive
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
 * Does not write CLIMATE.PAK.  The climate map no longer changes a
 * pixel's climate; start-up still calls this after the coastal dilation
 * and gets 0.  @maps is checked and left as it was.
 *
 * Returns: 0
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
