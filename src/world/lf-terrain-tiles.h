/*
 * lf-terrain-tiles.h - terrain ground tiles (marching squares texturing)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TERRAIN_TILES_H
#define LF_TERRAIN_TILES_H

#include <glib-object.h>
#include "world/lf-terrain-sampler.h"

G_BEGIN_DECLS

/**
 * LF_TERRAIN_TILE_DATA_DIM:
 *
 * Side of the per-corner tile type grid the marching squares read
 * (tilemap side + 1).
 */
#define LF_TERRAIN_TILE_DATA_DIM (LF_TERRAIN_TILEMAP_DIM + 1)

/**
 * LF_TERRAIN_TILE_RECORD_MASK:
 *
 * Bits of a tile byte holding the ground texture record (0-55).
 */
#define LF_TERRAIN_TILE_RECORD_MASK (0x3f)

/**
 * LF_TERRAIN_TILE_ROTATE_BIT:
 *
 * Tile byte bit: the tile is rotated (TerrainHelper.rotBit).
 */
#define LF_TERRAIN_TILE_ROTATE_BIT (0x40)

/**
 * LF_TERRAIN_TILE_FLIP_BIT:
 *
 * Tile byte bit: the tile is flipped (TerrainHelper.flipBit).
 */
#define LF_TERRAIN_TILE_FLIP_BIT (0x80)

/**
 * LF_TERRAIN_TEXTURING_SEED:
 *
 * Noise seed of DefaultTerrainTexturing; the same everywhere so tiles
 * continue across map pixels.
 */
#define LF_TERRAIN_TEXTURING_SEED (417028)

/**
 * LF_TERRAIN_TILE_LOOKUP_SIZE:
 *
 * Entries in the marching squares lookup table (4 transitions x 16
 * corner shapes).
 */
#define LF_TERRAIN_TILE_LOOKUP_SIZE (64)

/**
 * LfTerrainTileType:
 * @LF_TERRAIN_TILE_WATER: water (record 0)
 * @LF_TERRAIN_TILE_DIRT: dirt (record 1; snow in the winter set)
 * @LF_TERRAIN_TILE_GRASS: grass (record 2)
 * @LF_TERRAIN_TILE_STONE: stone (record 3)
 *
 * The four base ground records the texturing pass places; the
 * marching squares then pick transition records between them.
 */
typedef enum {
	LF_TERRAIN_TILE_WATER = 0,
	LF_TERRAIN_TILE_DIRT = 1,
	LF_TERRAIN_TILE_GRASS = 2,
	LF_TERRAIN_TILE_STONE = 3
} LfTerrainTileType;

GType lf_terrain_tile_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TERRAIN_TILE_TYPE (lf_terrain_tile_type_get_type())

/**
 * LfTerrainUvVariant:
 * @LF_TERRAIN_UV_NONE: the tile image as stored
 * @LF_TERRAIN_UV_ROTATE: a cell point (s, t) samples the image at
 *   (1 - t, s) before the flips: the image turns 90 degrees
 *   counter-clockwise seen from above with north up (its top edge
 *   moves to the west side of the cell)
 * @LF_TERRAIN_UV_FLIP_U: after the rotation, u becomes 1 - u
 * @LF_TERRAIN_UV_FLIP_V: after the rotation, v becomes 1 - v
 *
 * Per-cell texture orientation in the bit layout libregnum's
 * LrgTerrain consumes.  Cell coordinates are engine space: s grows
 * east (+X) and t grows south (+Z) across the cell, and the image is
 * addressed top row first (v = 0 is the image's top), so the
 * unrotated image has its top edge on the north side, as in Daggerfall
 * Unity.  lf_terrain_uv_variant_apply() is the reference
 * implementation.
 *
 * Daggerfall Unity's two tile bits map as: rotate (0x40) to
 * %LF_TERRAIN_UV_ROTATE, flip (0x80, both axes) to
 * %LF_TERRAIN_UV_FLIP_U | %LF_TERRAIN_UV_FLIP_V, both to all three.
 */
typedef enum {
	LF_TERRAIN_UV_NONE = 0,
	LF_TERRAIN_UV_ROTATE = 1 << 0,
	LF_TERRAIN_UV_FLIP_U = 1 << 1,
	LF_TERRAIN_UV_FLIP_V = 1 << 2
} LfTerrainUvVariant;

GType lf_terrain_uv_variant_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TERRAIN_UV_VARIANT (lf_terrain_uv_variant_get_type())

/**
 * lf_terrain_tile_get_record:
 * @tile: a tile byte
 *
 * Returns: the ground texture record, @tile &amp; 0x3f
 */
guint
lf_terrain_tile_get_record(guint8 tile);

/**
 * lf_terrain_tile_is_rotated:
 * @tile: a tile byte
 *
 * Returns: %TRUE when the rotate bit (0x40) is set
 */
gboolean
lf_terrain_tile_is_rotated(guint8 tile);

/**
 * lf_terrain_tile_is_flipped:
 * @tile: a tile byte
 *
 * Returns: %TRUE when the flip bit (0x80) is set
 */
gboolean
lf_terrain_tile_is_flipped(guint8 tile);

/**
 * lf_terrain_tile_make:
 * @record: a ground record, 0-55
 * @rotate: set the rotate bit
 * @flip: set the flip bit
 *
 * DefaultTerrainTexturing.MakeLookup.  Records above 55 are clamped to
 * 55 (Daggerfall Unity throws).
 *
 * Returns: the tile byte
 */
guint8
lf_terrain_tile_make(
	guint    record,
	gboolean rotate,
	gboolean flip
);

/**
 * lf_terrain_tile_get_atlas_index:
 * @tile: a tile byte
 *
 * TerrainHelper.UpdateTileMapDataJob: the index into Daggerfall
 * Unity's tile atlas, which holds four variants per record:
 * record * 4 + 1 for rotate + 2 for flip.  The 0xff placeholder of an
 * unassigned location tile gives 0 (water), as in DFU.
 *
 * Returns: the atlas index, 0-223
 */
guint
lf_terrain_tile_get_atlas_index(guint8 tile);

/**
 * lf_terrain_tile_get_uv_variant:
 * @tile: a tile byte
 *
 * Returns: the #LfTerrainUvVariant bits equivalent to the tile's
 *   rotate and flip bits (0, 1, 6 or 7)
 */
guint8
lf_terrain_tile_get_uv_variant(guint8 tile);

/**
 * lf_terrain_uv_variant_apply:
 * @variant: #LfTerrainUvVariant bits
 * @s: position across the cell, 0 at the west edge, 1 at the east
 * @t: position across the cell, 0 at the north edge, 1 at the south
 * @u: (out): image u, 0 at the left column
 * @v: (out): image v, 0 at the top row
 *
 * Where a cell point samples its tile image.
 */
void
lf_terrain_uv_variant_apply(
	guint8  variant,
	gfloat  s,
	gfloat  t,
	gfloat *u,
	gfloat *v
);

/**
 * lf_terrain_tiles_get_lookup_table:
 * @n_entries: (out): %LF_TERRAIN_TILE_LOOKUP_SIZE
 *
 * DefaultTerrainTexturing.CreateLookupTable: tile bytes indexed by
 * shape | ring &lt;&lt; 4, where shape has one bit per corner whose type is
 * odd (dirt or stone) and ring is the mean corner type.
 *
 * Returns: (transfer none) (array length=n_entries): the table
 */
const guint8 *
lf_terrain_tiles_get_lookup_table(guint *n_entries);

/**
 * lf_terrain_tiles_generate_tile_data:
 * @heights: (array length=n_heights): normalized heights,
 *   %LF_TERRAIN_HEIGHTMAP_DIM squared, sample (x, y) at
 *   y * %LF_TERRAIN_HEIGHTMAP_DIM + x with y growing north
 * @n_heights: number of heights
 * @map_pixel_x: map pixel X (positions the texture noise)
 * @map_pixel_y: map pixel Y
 * @n_tile_data: (out): %LF_TERRAIN_TILE_DATA_DIM squared
 *
 * DefaultTerrainTexturing.GenerateTileDataJob: a #LfTerrainTileType per
 * tile corner.  Water at or below the ocean elevation, dirt up to the
 * beach line (jittered by +/- 1.5 with Unity.Mathematics.Random seeded
 * by the corner index), otherwise dirt, grass or stone from fractal
 * noise over the world tile coordinates.
 *
 * Returns: (transfer full) (array length=n_tile_data) (nullable): the
 *   corner types, corner (x, y) at y * %LF_TERRAIN_TILE_DATA_DIM + x,
 *   or %NULL when @n_heights is wrong; free with g_free()
 */
guint8 *
lf_terrain_tiles_generate_tile_data(
	const gfloat *heights,
	gsize         n_heights,
	gint          map_pixel_x,
	gint          map_pixel_y,
	gsize        *n_tile_data
);

/**
 * lf_terrain_tiles_assign:
 * @tile_data: (array length=n_tile_data): corner types from
 *   lf_terrain_tiles_generate_tile_data()
 * @n_tile_data: number of corners
 * @tilemap: (array length=n_tilemap) (inout): the
 *   %LF_TERRAIN_TILEMAP_DIM squared tilemap, tile (x, y) at
 *   y * %LF_TERRAIN_TILEMAP_DIM + x; non-zero entries (location tiles)
 *   are left alone
 * @n_tilemap: number of tiles
 * @march: %TRUE for marching squares transitions, %FALSE to copy each
 *   tile's south-west corner type
 *
 * DefaultTerrainTexturing.AssignTilesJob.
 *
 * Returns: %TRUE, or %FALSE when an array has the wrong size
 */
gboolean
lf_terrain_tiles_assign(
	const guint8 *tile_data,
	gsize         n_tile_data,
	guint8       *tilemap,
	gsize         n_tilemap,
	gboolean      march
);

G_END_DECLS

#endif /* LF_TERRAIN_TILES_H */
