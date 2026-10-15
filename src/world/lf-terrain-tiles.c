/*
 * lf-terrain-tiles.c - terrain ground tiles (marching squares texturing)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Terrain/
 * TerrainTexturing.cs (DefaultTerrainTexturing) and the tile byte
 * conversion of TerrainHelper.UpdateTileMapDataJob, with the tile
 * orientations of Shaders/DaggerfallTilemapTextureArray.shader.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * A tile byte is [flip:1][rotate:1][record:6].  Corner types (water,
 * dirt, grass, stone) come from height and noise; each tile then picks
 * a transition record from its four corners with a 64-entry marching
 * squares table.
 */

#include "librefall.h"
#include "world/lf-terrain-random-private.h"

#define TDIM       (LF_TERRAIN_TILEMAP_DIM)
#define TD_DIM     (LF_TERRAIN_TILE_DATA_DIM)
#define HDIM       (LF_TERRAIN_HEIGHTMAP_DIM)
#define MAX_RECORD (55)

G_DEFINE_ENUM_TYPE(LfTerrainTileType, lf_terrain_tile_type,
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_TILE_WATER, "water"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_TILE_DIRT, "dirt"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_TILE_GRASS, "grass"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_TILE_STONE, "stone"))

G_DEFINE_FLAGS_TYPE(LfTerrainUvVariant, lf_terrain_uv_variant,
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_UV_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_UV_ROTATE, "rotate"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_UV_FLIP_U, "flip-u"),
	G_DEFINE_ENUM_VALUE(LF_TERRAIN_UV_FLIP_V, "flip-v"))

/* --- tile bytes --- */

guint
lf_terrain_tile_get_record(guint8 tile)
{
	return (guint)(tile & LF_TERRAIN_TILE_RECORD_MASK);
}

gboolean
lf_terrain_tile_is_rotated(guint8 tile)
{
	return (tile & LF_TERRAIN_TILE_ROTATE_BIT) != 0;
}

gboolean
lf_terrain_tile_is_flipped(guint8 tile)
{
	return (tile & LF_TERRAIN_TILE_FLIP_BIT) != 0;
}

guint8
lf_terrain_tile_make(
	guint    record,
	gboolean rotate,
	gboolean flip
){
	guint index;

	index = MIN(record, (guint)MAX_RECORD);
	if (rotate)
		index += LF_TERRAIN_TILE_ROTATE_BIT;
	if (flip)
		index += LF_TERRAIN_TILE_FLIP_BIT;
	return (guint8)index;
}

/*
 * lf_terrain_tile_get_atlas_index:
 * DFU computes tile * 4 on the whole byte and truncates to a byte,
 * which drops the two flag bits: the result equals record * 4.
 */
guint
lf_terrain_tile_get_atlas_index(guint8 tile)
{
	guint index;

	if (tile == 0xff)
		return 0;
	index = lf_terrain_tile_get_record(tile) * 4u;
	if (lf_terrain_tile_is_rotated(tile))
		index += 1u;
	if (lf_terrain_tile_is_flipped(tile))
		index += 2u;
	return index;
}

/*
 * lf_terrain_tile_get_uv_variant:
 * The DFU shader's four transforms in Unity texture space (v up):
 * rotate (u, v) -> (v, 1 - u), flip -> (1 - u, 1 - v), both ->
 * (1 - v, u).  In engine cell space (t = 1 - v down, image v = 0 at the
 * top) these become (1 - t, s), (1 - s, 1 - t) and (t, 1 - s): rotate,
 * flip u + flip v, and all three.
 */
guint8
lf_terrain_tile_get_uv_variant(guint8 tile)
{
	guint8 variant;

	/* LrgTerrain rotates (s, t) -> (t, 1 - s), the opposite quarter turn
	 * to Daggerfall Unity's tile shader; both flips add the missing half
	 * turn, so a DFU rotation is ROTATE | FLIP_U | FLIP_V and DFU's
	 * rotate + flip is ROTATE alone */
	variant = LF_TERRAIN_UV_NONE;
	if (lf_terrain_tile_is_rotated(tile))
		variant |= LF_TERRAIN_UV_ROTATE | LF_TERRAIN_UV_FLIP_U | LF_TERRAIN_UV_FLIP_V;
	if (lf_terrain_tile_is_flipped(tile))
		variant ^= LF_TERRAIN_UV_FLIP_U | LF_TERRAIN_UV_FLIP_V;
	return variant;
}

void
lf_terrain_uv_variant_apply(
	guint8  variant,
	gfloat  s,
	gfloat  t,
	gfloat *u,
	gfloat *v
){
	gfloat su;
	gfloat sv;

	g_return_if_fail(u != NULL && v != NULL);

	if ((variant & LF_TERRAIN_UV_ROTATE) != 0) {
		su = t;
		sv = 1.0f - s;
	} else {
		su = s;
		sv = t;
	}
	if ((variant & LF_TERRAIN_UV_FLIP_U) != 0)
		su = 1.0f - su;
	if ((variant & LF_TERRAIN_UV_FLIP_V) != 0)
		sv = 1.0f - sv;
	*u = su;
	*v = sv;
}

/* --- marching squares lookup (CreateLookupTable) --- */

static guint8 lookup_table[LF_TERRAIN_TILE_LOOKUP_SIZE];

/* AddLookupRange: one transition (16 shapes) at @offset */
static void
add_lookup_range(
	guint    base_start,
	guint    base_end,
	guint    shape_start,
	guint    saddle_index,
	gboolean reverse,
	guint    offset
){
	guint8 *t;

	t = lookup_table + offset;
	if (reverse) {
		/* high > low */
		t[0] = lf_terrain_tile_make(base_start, FALSE, FALSE);
		t[1] = lf_terrain_tile_make(shape_start + 2, TRUE, TRUE);
		t[2] = lf_terrain_tile_make(shape_start + 2, FALSE, FALSE);
		t[3] = lf_terrain_tile_make(shape_start + 1, TRUE, TRUE);
		t[4] = lf_terrain_tile_make(shape_start + 2, FALSE, TRUE);
		t[5] = lf_terrain_tile_make(shape_start + 1, FALSE, TRUE);
		t[6] = lf_terrain_tile_make(saddle_index, TRUE, FALSE);
		t[7] = lf_terrain_tile_make(shape_start, TRUE, TRUE);
		t[8] = lf_terrain_tile_make(shape_start + 2, TRUE, FALSE);
		t[9] = lf_terrain_tile_make(saddle_index, FALSE, FALSE);
		t[10] = lf_terrain_tile_make(shape_start + 1, FALSE, FALSE);
		t[11] = lf_terrain_tile_make(shape_start, FALSE, FALSE);
		t[12] = lf_terrain_tile_make(shape_start + 1, TRUE, FALSE);
		t[13] = lf_terrain_tile_make(shape_start, FALSE, TRUE);
		t[14] = lf_terrain_tile_make(shape_start, TRUE, FALSE);
		t[15] = lf_terrain_tile_make(base_end, FALSE, FALSE);
	} else {
		/* low > high */
		t[0] = lf_terrain_tile_make(base_start, FALSE, FALSE);
		t[1] = lf_terrain_tile_make(shape_start, TRUE, FALSE);
		t[2] = lf_terrain_tile_make(shape_start, FALSE, TRUE);
		t[3] = lf_terrain_tile_make(shape_start + 1, TRUE, FALSE);
		t[4] = lf_terrain_tile_make(shape_start, FALSE, FALSE);
		t[5] = lf_terrain_tile_make(shape_start + 1, FALSE, FALSE);
		t[6] = lf_terrain_tile_make(saddle_index, FALSE, FALSE);
		t[7] = lf_terrain_tile_make(shape_start + 2, TRUE, FALSE);
		t[8] = lf_terrain_tile_make(shape_start, TRUE, TRUE);
		t[9] = lf_terrain_tile_make(saddle_index, TRUE, FALSE);
		t[10] = lf_terrain_tile_make(shape_start + 1, FALSE, TRUE);
		t[11] = lf_terrain_tile_make(shape_start + 2, FALSE, TRUE);
		t[12] = lf_terrain_tile_make(shape_start + 1, TRUE, TRUE);
		t[13] = lf_terrain_tile_make(shape_start + 2, FALSE, FALSE);
		t[14] = lf_terrain_tile_make(shape_start + 2, TRUE, TRUE);
		t[15] = lf_terrain_tile_make(base_end, FALSE, FALSE);
	}
}

/* builds the table once; the result is constant */
static gpointer
build_lookup_table(gpointer data)
{
	(void)data;
	add_lookup_range(0, 1, 5, 48, FALSE, 0);
	add_lookup_range(2, 1, 10, 51, TRUE, 16);
	add_lookup_range(2, 3, 15, 53, FALSE, 32);
	add_lookup_range(3, 3, 15, 53, TRUE, 48);
	return lookup_table;
}

const guint8 *
lf_terrain_tiles_get_lookup_table(guint *n_entries)
{
	static GOnce once = G_ONCE_INIT;

	g_once(&once, build_lookup_table, NULL);
	if (n_entries != NULL)
		*n_entries = LF_TERRAIN_TILE_LOOKUP_SIZE;
	return (const guint8 *)once.retval;
}

/* --- corner types (GenerateTileDataJob) --- */

/* GetNoise of the texturing job: float coordinates offset by the seed */
static gfloat
texture_noise(
	gfloat x,
	gfloat y,
	gfloat frequency,
	gfloat amplitude,
	gfloat persistence,
	gint   octaves
){
	gfloat final_value;
	gint i;

	final_value = 0.0f;
	for (i = 0; i < octaves; i++) {
		final_value += lf_terrain_perlin_noise((gfloat)LF_TERRAIN_TEXTURING_SEED + x * frequency,
		                                       (gfloat)LF_TERRAIN_TEXTURING_SEED + y * frequency) *
		               amplitude;
		frequency *= 2.0f;
		amplitude *= persistence;
	}
	return CLAMP(final_value, -1.0f, 1.0f);
}

/* GetWeightedRecord with the default grass spread 0.5 - 0.95 */
static guint8
weighted_record(gfloat weight)
{
	if (weight < 0.5f)
		return LF_TERRAIN_TILE_DIRT;
	if (weight > 0.95f)
		return LF_TERRAIN_TILE_STONE;
	return LF_TERRAIN_TILE_GRASS;
}

/*
 * lf_terrain_tiles_generate_tile_data:
 * DFU names the world tile X "latitude" and the north-counting tile Y
 * "longitude"; only the values matter.
 */
guint8 *
lf_terrain_tiles_generate_tile_data(
	const gfloat *heights,
	gsize         n_heights,
	gint          map_pixel_x,
	gint          map_pixel_y,
	gsize        *n_tile_data
){
	guint8 *data;
	gint index;

	g_return_val_if_fail(heights != NULL, NULL);

	if (n_heights != (gsize)HDIM * HDIM)
		return NULL;

	data = g_new(guint8, (gsize)TD_DIM * TD_DIM);
	for (index = 0; index < TD_DIM * TD_DIM; index++) {
		LfMathRandom rng;
		gint x;
		gint y;
		gint hx;
		gint hy;
		gfloat height;
		gint tile_x;
		gint tile_y;

		x = index % TD_DIM;
		y = index / TD_DIM;

		/* height sample for ocean and beach */
		hx = (gint)CLAMP((gfloat)HDIM * ((gfloat)x / (gfloat)TD_DIM), 0.0f, (gfloat)(HDIM - 1));
		hy = (gint)CLAMP((gfloat)HDIM * ((gfloat)y / (gfloat)TD_DIM), 0.0f, (gfloat)(HDIM - 1));
		height = heights[hy * HDIM + hx] * LF_TERRAIN_MAX_HEIGHT;
		if (height <= LF_TERRAIN_OCEAN_ELEVATION) {
			data[index] = LF_TERRAIN_TILE_WATER;
			continue;
		}

		/* beach line jittered so it is not too regular */
		lf_math_random_init_from_index(&rng, (guint32)index);
		if (height <= LF_TERRAIN_BEACH_ELEVATION + lf_math_random_next_float_range(&rng, -1.5f, 1.5f)) {
			data[index] = LF_TERRAIN_TILE_DIRT;
			continue;
		}

		/* weighted noise over world tile coordinates */
		tile_x = map_pixel_x * LF_TERRAIN_TILEMAP_DIM + x;
		tile_y = LF_MAX_WORLD_TILE_COORD_Z - map_pixel_y * LF_TERRAIN_TILEMAP_DIM + y;
		data[index] = weighted_record(texture_noise((gfloat)tile_x, (gfloat)tile_y,
		                                            0.05f, 0.9f, 0.4f, 3));
	}

	if (n_tile_data != NULL)
		*n_tile_data = (gsize)TD_DIM * TD_DIM;
	return data;
}

/* --- tile assignment (AssignTilesJob) --- */

gboolean
lf_terrain_tiles_assign(
	const guint8 *tile_data,
	gsize         n_tile_data,
	guint8       *tilemap,
	gsize         n_tilemap,
	gboolean      march
){
	const guint8 *lookup;
	gint index;

	g_return_val_if_fail(tile_data != NULL, FALSE);
	g_return_val_if_fail(tilemap != NULL, FALSE);

	if (n_tile_data != (gsize)TD_DIM * TD_DIM || n_tilemap != (gsize)TDIM * TDIM)
		return FALSE;

	lookup = lf_terrain_tiles_get_lookup_table(NULL);
	for (index = 0; index < TDIM * TDIM; index++) {
		gint x;
		gint y;
		gint td;

		/* location tiles (and their 0xff placeholders) stay */
		if (tilemap[index] != 0)
			continue;

		x = index % TDIM;
		y = index / TDIM;
		td = x + y * TD_DIM;
		if (march) {
			gint b0;
			gint b1;
			gint b2;
			gint b3;
			gint shape;
			gint ring;

			b0 = tile_data[td];
			b1 = tile_data[td + 1];
			b2 = tile_data[td + TD_DIM];
			b3 = tile_data[td + TD_DIM + 1];
			shape = (b0 & 1) | (b1 & 1) << 1 | (b2 & 1) << 2 | (b3 & 1) << 3;
			ring = (b0 + b1 + b2 + b3) >> 2;
			tilemap[index] = lookup[(shape | ring << 4) & (LF_TERRAIN_TILE_LOOKUP_SIZE - 1)];
		} else {
			tilemap[index] = tile_data[td];
		}
	}
	return TRUE;
}
