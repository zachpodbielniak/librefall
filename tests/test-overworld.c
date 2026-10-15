/*
 * test-overworld.c - terrain sampling, tiles, nature, world time and
 * streaming plan tests (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * WOODS.WLD, MAPS.BSA, CLIMATE.PAK and BLOCKS.BSA are synthesized byte
 * by byte; expected values are derived by hand from Daggerfall Unity's
 * DefaultTerrainSampler, TerrainHelper, TerrainTexturing,
 * DaggerfallDateTime and StreamingWorld formulas.  Only the gradient
 * noise term (Unity's closed-source Mathf.PerlinNoise stand-in) is
 * taken from lf_terrain_get_noise().
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"

#include <math.h>
#include <string.h>

#define EPS (1e-5f)

/* the map pixel holding the test location */
#define LOC_X (4)
#define LOC_Y (4)

/* WOODS world size */
#define WOODS_W (10)
#define WOODS_H (10)

/* ------------------------------------------------------------------ */
/* WOODS.WLD                                                            */

typedef guint8 (*HeightFunc)(gint x, gint y);

/* small heights rise 4 per column eastward: 20 + 4x */
static guint8
height_ramp(
	gint x,
	gint y
){
	(void)y;
	return (guint8)(20 + 4 * x);
}

static guint8
height_zero(
	gint x,
	gint y
){
	(void)x;
	(void)y;
	return 0;
}

/* a single 90 east of the location pixel: a steep location */
static guint8
height_spike(
	gint x,
	gint y
){
	return (x == LOC_X + 1 && y == LOC_Y) ? 90 : 0;
}

/*
 * build_woods:
 * WOODS_W x WOODS_H pixels; small height map from @fn; every pixel's
 * 5 x 5 relief samples equal @large.
 */
static GBytes *
build_woods(
	HeightFunc fn,
	guint8     large
){
	GByteArray *b;
	gsize records;
	gsize height_map;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, WOODS_W * WOODS_H * 4);
	lf_tw_u32(b, WOODS_W);
	lf_tw_u32(b, WOODS_H);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);                 /* height map offset, patched */
	lf_tw_zeros(b, 28 * 4);

	records = 144 + WOODS_W * WOODS_H * 4;
	for (i = 0; i < WOODS_W * WOODS_H; i++)
		lf_tw_u32(b, (guint32)(records + i * 47));
	for (i = 0; i < WOODS_W * WOODS_H; i++) {
		guint k;

		lf_tw_zeros(b, 22);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, large);
	}

	height_map = b->len;
	for (i = 0; i < WOODS_W * WOODS_H; i++)
		lf_tw_u8(b, fn((gint)(i % WOODS_W), (gint)(i / WOODS_W)));
	lf_tw_patch_u32(b, 28, (guint32)height_map);
	return g_byte_array_free_to_bytes(b);
}

static LfWoodsFile *
open_woods(
	HeightFunc fn,
	guint8     large
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfWoodsFile *woods;

	bytes = build_woods(fn, large);
	woods = lf_woods_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return woods;
}

/* ------------------------------------------------------------------ */
/* MAPS.BSA with one location: "Testdale", a 1 x 1 village at (4, 4)    */

static void
write_record_element(
	GByteArray  *b,
	const gchar *name
){
	lf_tw_u32(b, 0);                     /* no doors */
	lf_tw_u32(b, 1);
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u16(b, 0x8000);                /* exterior */
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 77);                    /* location id */
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 26);
	lf_tw_fixed(b, name, 32);
	lf_tw_zeros(b, 9);
}

/* no buildings; one block: index 2 (RESI), number 3 -> RESIAA03.RMB */
static void
write_exterior(
	GByteArray *b,
	gint32      map_id
){
	guint8 index[64];
	guint8 number[64];
	guint8 character[64];

	memset(index, 0, sizeof(index));
	memset(number, 0, sizeof(number));
	memset(character, 0, sizeof(character));
	index[0] = 2;
	number[0] = 3;

	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 5);
	lf_tw_fixed(b, "", 32);
	lf_tw_i32(b, map_id);
	lf_tw_u32(b, 0);
	lf_tw_u8(b, 1);                      /* width */
	lf_tw_u8(b, 1);                      /* height */
	lf_tw_zeros(b, 4);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_bytes(b, index, 64);
	lf_tw_bytes(b, number, 64);
	lf_tw_bytes(b, character, 64);
	lf_tw_zeros(b, 34 + 8 + 1 + 22 * 4 + 40 + 4);
}

static GBytes *
build_maps(void)
{
	static const gchar * const names[4] = {
		"MAPPITEM.000", "MAPDITEM.000", "MAPTABLE.000", "MAPNAMES.000"
	};
	GBytes *records[4];
	GByteArray *b;
	GBytes *result;
	gint32 map_id;
	guint i;

	map_id = LOC_Y * 1000 + LOC_X;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	write_record_element(b, "Testdale");
	write_exterior(b, map_id);
	records[0] = g_byte_array_free_to_bytes(b);

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	records[1] = g_byte_array_free_to_bytes(b);

	/* MAPTABLE: village (type 2), longitude/latitude of the pixel */
	b = g_byte_array_new();
	lf_tw_i32(b, map_id);
	lf_tw_u32(b, ((guint32)(LOC_X * 128) << 8) | (2u << 25));
	lf_tw_i32(b, (gint32)((guint32)((499 - LOC_Y) * 128) << 8));
	lf_tw_u8(b, 255);
	lf_tw_u32(b, 0);
	records[2] = g_byte_array_free_to_bytes(b);

	b = g_byte_array_new();
	lf_tw_u32(b, 1);
	lf_tw_fixed(b, "Testdale", 32);
	records[3] = g_byte_array_free_to_bytes(b);

	result = lf_tw_bsa_names(4, names, records);
	for (i = 0; i < 4; i++)
		g_bytes_unref(records[i]);
	return result;
}

static LfMapsFile *
open_maps(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	bytes = build_maps();
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return maps;
}

static LfBlocksFile *
open_blocks(void)
{
	static const gchar * const names[1] = { "RESIAA03.RMB" };
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *records[1];
	LfBlocksFile *blocks;

	records[0] = lf_tb_rmb(1000, 0, 0, 0);
	bsa = lf_tw_bsa_names(1, names, records);
	g_bytes_unref(records[0]);
	blocks = lf_blocks_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);
	return blocks;
}

/* 1001 x 500 CLIMATE.PAK of @base with one value at map pixel (px, py) */
static LfPakFile *
open_climate_pak(
	guint8 base,
	gint   px,
	gint   py,
	guint8 value
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	guint8 row[LF_PAK_WIDTH];
	LfPakFile *pak;
	guint y;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_PAK_HEIGHT * 4);
	for (y = 0; y < LF_PAK_HEIGHT; y++) {
		guint x;

		lf_tw_patch_u32(b, y * 4, b->len);
		memset(row, base, sizeof(row));
		if ((gint)y == py)
			row[px + 1] = value;
		x = 0;
		while (x < LF_PAK_WIDTH) {
			guint run;

			run = 1;
			while (x + run < LF_PAK_WIDTH && row[x + run] == row[x])
				run++;
			lf_tw_u16(b, (guint16)run);
			lf_tw_u8(b, row[x]);
			x += run;
		}
	}
	bytes = g_byte_array_free_to_bytes(b);
	pak = lf_pak_file_new_from_bytes(bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	return pak;
}

/* expected unflattened height of the ramp world at pixel (4, 4) */
static gfloat
expected_ramp_height(
	gint   x,
	gint   y,
	gfloat base
){
	gfloat scaled;
	gint noise_x;
	gint noise_y;

	noise_x = LOC_X * 128 + x;
	noise_y = (500 - LOC_Y) * 128 + y;
	scaled = base * 8.0f + 50.0f * 4.0f +
	         lf_terrain_get_noise(noise_x, noise_y, 0.3f, 0.5f, 0.5f, 1) *
	         lf_terrain_get_noise(noise_x, noise_y, 0.9f, 0.5f, 0.5f, 1) * 10.0f;
	if (scaled < 27.2f)
		scaled = 27.2f;
	return scaled / 1539.0f;
}

/* ------------------------------------------------------------------ */
/* Sampler                                                              */

static void
test_noise_and_cubic(void)
{
	gfloat v;
	gint i;

	/* lattice points are exactly 0.5; the range stays near 0..1 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_perlin_noise(3.0f, 7.0f), 0.5f, EPS);
	for (i = 0; i < 1000; i++) {
		v = lf_terrain_perlin_noise((gfloat)i * 0.37f, (gfloat)i * 0.11f + 1000.0f);
		g_assert_cmpfloat(v, >=, 0.0f);
		g_assert_cmpfloat(v, <=, 1.0f);
	}
	/* deterministic */
	g_assert_cmpfloat(lf_terrain_perlin_noise(12.3f, 45.6f), ==, lf_terrain_perlin_noise(12.3f, 45.6f));

	/* CubicInterpolator: f(0) = v1, f(1) = v2, linear data bends */
	g_assert_cmpfloat_with_epsilon(lf_terrain_cubic_interpolate(28, 32, 36, 40, 0.0f), 32.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_terrain_cubic_interpolate(28, 32, 36, 40, 1.0f), 36.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_terrain_cubic_interpolate(28, 32, 36, 40, 0.5f), 34.0f, EPS);
	/* 2d t^3 - 3d t^2 + 2d t + v1 with d = 4, t = 0.25 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_cubic_interpolate(28, 32, 36, 40, 0.25f), 33.375f, EPS);

	/* MakeTerrainKey */
	g_assert_cmpint(lf_terrain_make_key(207, 213), ==, (213 << 16) + 207);
}

static void
test_sampler_heights(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autofree gfloat *heights = NULL;
	gsize n;
	gint y;

	woods = open_woods(height_ramp, 50);
	heights = lf_terrain_generate_heights(woods, LOC_X, LOC_Y, &n);
	g_assert_cmpuint(n, ==, 129 * 129);

	/* x = 0 sits on pixel x - 1 (32), x = 128 on pixel x (36) and the
	 * middle is 34; the relief is a constant 50 everywhere */
	for (y = 0; y <= 128; y += 32) {
		g_assert_cmpfloat_with_epsilon(heights[y * 129 + 0], expected_ramp_height(0, y, 32.0f), EPS);
		g_assert_cmpfloat_with_epsilon(heights[y * 129 + 64], expected_ramp_height(64, y, 34.0f), EPS);
		g_assert_cmpfloat_with_epsilon(heights[y * 129 + 128], expected_ramp_height(128, y, 36.0f), EPS);
		g_assert_cmpfloat_with_epsilon(heights[y * 129 + 32],
		                               expected_ramp_height(32, y, 32.0f + 2.0f * 4.0f * powf(32.0f / 128.0f, 3.0f) -
		                                                    3.0f * 4.0f * powf(32.0f / 128.0f, 2.0f) +
		                                                    2.0f * 4.0f * (32.0f / 128.0f)), EPS);
	}
}

static void
test_sampler_ocean(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat *heights;
	const guint8 *tiles;
	gsize n;
	gsize i;

	/* all zero: everything clamps to the ocean elevation and is water */
	woods = open_woods(height_zero, 0);
	maps = open_maps();
	sampler = lf_terrain_sampler_new(woods, maps, NULL);
	sample = lf_terrain_sampler_sample(sampler, 2, 2, &error);
	g_assert_no_error(error);
	g_assert_null(lf_terrain_sample_get_location(sample));

	heights = lf_terrain_sample_get_heights(sample, &n);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat_with_epsilon(heights[i], 27.2f / 1539.0f, EPS);
	tiles = lf_terrain_sample_get_tilemap(sample, &n);
	g_assert_cmpuint(n, ==, 128 * 128);
	for (i = 0; i < n; i++)
		g_assert_cmpuint(tiles[i], ==, 0);

	/* no CLIMATE.PAK: -1 and the temperate woodland defaults */
	g_assert_cmpint(lf_terrain_sample_get_world_climate(sample), ==, -1);
	g_assert_cmpint(lf_terrain_sample_get_ground_archive(sample, FALSE), ==, 302);
	g_assert_cmpint(lf_terrain_sample_get_ground_archive(sample, TRUE), ==, 303);
	g_assert_cmpint(lf_terrain_sample_get_nature_archive(sample, FALSE), ==, 504);
	g_assert_cmpint(lf_terrain_sample_get_nature_archive(sample, TRUE), ==, 505);

	/* outside the map */
	g_assert_null(lf_terrain_sampler_sample(sampler, 1000, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_sampler_location(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *raw = NULL;
	g_autofree gfloat *chunk_heights = NULL;
	g_autofree guint *materials = NULL;
	g_autofree guint8 *variants = NULL;
	LfTerrainRect rect;
	gdouble sum;
	gfloat avg;
	gfloat origin[3];
	gsize n_heights;
	gsize n_cells;
	guint region;
	guint location;
	gint tx;
	gint ty;
	gint x;
	gint y;

	woods = open_woods(height_ramp, 50);
	maps = open_maps();
	blocks = open_blocks();
	sampler = lf_terrain_sampler_new(woods, maps, blocks);
	g_assert_cmpfloat(lf_terrain_sampler_get_terrain_scale(sampler), ==, 1.25f);
	sample = lf_terrain_sampler_sample(sampler, LOC_X, LOC_Y, &error);
	g_assert_no_error(error);

	g_assert_nonnull(lf_terrain_sample_get_location(sample));
	g_assert_cmpstr(lf_location_get_name(lf_terrain_sample_get_location(sample)), ==, "Testdale");
	g_assert_true(lf_terrain_sample_get_location_indices(sample, &region, &location));
	g_assert_cmpuint(region, ==, 0);
	g_assert_cmpuint(location, ==, 0);
	g_assert_cmpint(lf_terrain_sample_get_world_height(sample), ==, 36);

	/* 1 x 1 block centred: tiles 56..71; village clearance 2 */
	lf_terrain_get_location_tile_origin(lf_terrain_sample_get_location(sample), &tx, &ty);
	g_assert_cmpint(tx, ==, 56);
	g_assert_cmpint(ty, ==, 56);
	g_assert_true(lf_terrain_sample_get_location_rect(sample, &rect));
	g_assert_cmpfloat(rect.x_min, ==, 54.0f);
	g_assert_cmpfloat(rect.x_max, ==, 73.0f);
	g_assert_cmpfloat(rect.y_min, ==, 54.0f);
	g_assert_cmpfloat(rect.y_max, ==, 73.0f);

	/* ground tiles: RMB tile (3, 2) = 0xc5 lands at column 59, row
	 * 56 + (15 - 2) = 69 (block rows run south); others record 2 */
	g_assert_cmpuint(lf_terrain_sample_get_tile(sample, 59, 69), ==, 0xc5);
	g_assert_cmpuint(lf_terrain_sample_get_tile(sample, 56, 56), ==, 2);
	g_assert_cmpuint(lf_terrain_sample_get_tile(sample, 71, 71), ==, 2);

	/* average of the unflattened heights */
	raw = lf_terrain_generate_heights(woods, LOC_X, LOC_Y, NULL);
	sum = 0.0;
	for (y = 0; y < 129 * 129; y++)
		sum += raw[y];
	avg = lf_terrain_sample_get_average_height(sample);
	g_assert_cmpfloat_with_epsilon(avg, (gfloat)(sum / (129.0 * 129.0)), 1e-5f);
	g_assert_cmpfloat(lf_terrain_sample_get_max_height(sample), >=, avg);

	/* flattening (BlendLocationTerrainJob) */
	for (y = 54 * 129 / 128 + 1; y < 73 * 129 / 128; y += 3) {
		for (x = 54 * 129 / 128 + 1; x < 73 * 129 / 128; x += 3)
			g_assert_cmpfloat(lf_terrain_sample_get_height(sample, x, y), ==, avg);
	}
	/* pixel corner: strength 0 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(sample, 0, 0), raw[0], EPS);
	/* west band, u = 27/128 = half of x_min: strength 0.5 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(sample, 27, 64),
	                               raw[64 * 129 + 27] + (avg - raw[64 * 129 + 27]) * 0.5f, EPS);
	/* east band: (1 - 101/128) / (1 - 73/128) = 27/55 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(sample, 101, 64),
	                               raw[64 * 129 + 101] + (avg - raw[64 * 129 + 101]) * (27.0f / 55.0f),
	                               EPS);
	/* corner region: bilinear 0.5 * 0.5 */
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(sample, 27, 27),
	                               raw[27 * 129 + 27] + (avg - raw[27 * 129 + 27]) * 0.25f, EPS);

	/* placement: tile origin eastward / northward, flat height + 2/40 */
	g_assert_true(lf_terrain_sample_get_location_origin(sample, origin));
	g_assert_cmpfloat_with_epsilon(origin[0], 56.0f * 6.4f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(origin[1], avg * 1539.0f * 1.25f + 0.05f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(origin[2], -56.0f * 6.4f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_sample_height(sample, 0.5f, 0.5f),
	                               avg * 1539.0f * 1.25f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_steepness(sample, 0.5f, 0.5f), 0.0f, 1e-3f);

	/* engine chunk layout: rows run south */
	lf_terrain_sample_get_chunk_data(sample, &chunk_heights, &n_heights, &materials, &variants, &n_cells);
	g_assert_cmpuint(n_heights, ==, 129 * 129);
	g_assert_cmpuint(n_cells, ==, 128 * 128);
	g_assert_cmpfloat_with_epsilon(chunk_heights[0 * 129 + 5],
	                               lf_terrain_sample_get_height(sample, 5, 128) * 1539.0f * 1.25f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(chunk_heights[128 * 129 + 7],
	                               lf_terrain_sample_get_height(sample, 7, 0) * 1539.0f * 1.25f, 1e-3f);
	g_assert_cmpuint(materials[(127 - 69) * 128 + 59], ==, 5);
	/* tile 0xc5 is DFU rotate + flip: libregnum's rotation alone */
	g_assert_cmpuint(variants[(127 - 69) * 128 + 59], ==, LF_TERRAIN_UV_ROTATE);
	g_assert_cmpuint(materials[(127 - 56) * 128 + 56], ==, 2);
	g_assert_cmpuint(variants[(127 - 56) * 128 + 56], ==, 0);
}

static void
test_sampler_no_blocks(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *raw = NULL;
	LfTerrainRect rect;

	/* without BLOCKS.BSA: location known, no tiles, no flattening */
	woods = open_woods(height_ramp, 50);
	maps = open_maps();
	sampler = lf_terrain_sampler_new(woods, maps, NULL);
	lf_terrain_sampler_set_terrain_scale(sampler, 50.0f);
	g_assert_cmpfloat(lf_terrain_sampler_get_terrain_scale(sampler), ==, 10.0f);
	sample = lf_terrain_sampler_sample(sampler, LOC_X, LOC_Y, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_terrain_sample_get_location(sample));
	g_assert_false(lf_terrain_sample_get_location_rect(sample, &rect));
	g_assert_cmpfloat(rect.x_max, ==, 0.0f);
	raw = lf_terrain_generate_heights(woods, LOC_X, LOC_Y, NULL);
	g_assert_cmpfloat(lf_terrain_sample_get_height(sample, 64, 64), ==, raw[64 * 129 + 64]);
	g_assert_cmpfloat(lf_terrain_sample_get_terrain_scale(sample), ==, 10.0f);
}

static void
test_blend_rejects(void)
{
	gfloat heights[4];
	LfTerrainRect rect = { 10, 20, 10, 20 };

	g_assert_false(lf_terrain_blend_location(heights, 4, &rect, 0.5f));
}

static void
test_smooth_and_dilate(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfPakFile) pak = NULL;
	g_autoptr(GError) error = NULL;
	gint x;
	gint y;

	/* gradient 90 > 20 at the location: its 3 x 3 becomes 90 / 9 */
	woods = open_woods(height_spike, 0);
	maps = open_maps();
	g_assert_true(lf_terrain_smooth_location_neighbourhood(woods, maps, 20, &error));
	g_assert_no_error(error);
	for (y = LOC_Y - 1; y <= LOC_Y + 1; y++) {
		for (x = LOC_X - 1; x <= LOC_X + 1; x++)
			g_assert_cmpuint(lf_woods_file_get_height_value(woods, x, y), ==, 10);
	}
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, LOC_X + 2, LOC_Y), ==, 0);

	/* a threshold above the gradient leaves it alone */
	g_clear_object(&woods);
	woods = open_woods(height_spike, 0);
	g_assert_true(lf_terrain_smooth_location_neighbourhood(woods, maps, 90, &error));
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, LOC_X + 1, LOC_Y), ==, 90);

	/* coastal climate: one land pixel spreads one ring per pass */
	pak = open_climate_pak(223, 10, 10, 230);
	lf_maps_file_set_climate_pak(maps, pak);
	lf_terrain_dilate_coastal_climate(maps, 1);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 9, 9), ==, 230);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 11, 11), ==, 230);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 12, 10), ==, 223);
	lf_terrain_dilate_coastal_climate(maps, 1);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 12, 10), ==, 230);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 13, 10), ==, 223);
}

/* ------------------------------------------------------------------ */
/* Tiles                                                                */

static void
test_tile_bytes(void)
{
	const guint8 *table;
	guint n;

	g_assert_cmpuint(lf_terrain_tile_make(5, TRUE, FALSE), ==, 69);
	g_assert_cmpuint(lf_terrain_tile_make(5, FALSE, TRUE), ==, 133);
	g_assert_cmpuint(lf_terrain_tile_make(12, TRUE, TRUE), ==, 204);
	g_assert_cmpuint(lf_terrain_tile_make(99, FALSE, FALSE), ==, 55);

	/* atlas: record * 4 + rotate + 2 * flip; the placeholder is water */
	g_assert_cmpuint(lf_terrain_tile_get_atlas_index(2), ==, 8);
	g_assert_cmpuint(lf_terrain_tile_get_atlas_index(69), ==, 21);
	g_assert_cmpuint(lf_terrain_tile_get_atlas_index(133), ==, 22);
	g_assert_cmpuint(lf_terrain_tile_get_atlas_index(204), ==, 51);
	g_assert_cmpuint(lf_terrain_tile_get_atlas_index(0xff), ==, 0);
	g_assert_cmpuint(lf_terrain_tile_get_record(204), ==, 12);
	g_assert_true(lf_terrain_tile_is_rotated(204));
	g_assert_true(lf_terrain_tile_is_flipped(204));

	g_assert_cmpuint(lf_terrain_tile_get_uv_variant(2), ==, 0);
	g_assert_cmpuint(lf_terrain_tile_get_uv_variant(69), ==, 7);
	g_assert_cmpuint(lf_terrain_tile_get_uv_variant(133), ==, 6);
	g_assert_cmpuint(lf_terrain_tile_get_uv_variant(204), ==, 1);

	/* lookup table spot checks (CreateLookupTable by hand) */
	table = lf_terrain_tiles_get_lookup_table(&n);
	g_assert_cmpuint(n, ==, 64);
	g_assert_cmpuint(table[0], ==, 0);
	g_assert_cmpuint(table[1], ==, 69);    /* 5, rotate */
	g_assert_cmpuint(table[2], ==, 133);   /* 5, flip */
	g_assert_cmpuint(table[6], ==, 48);    /* saddle */
	g_assert_cmpuint(table[15], ==, 1);
	g_assert_cmpuint(table[16], ==, 2);
	g_assert_cmpuint(table[17], ==, 204);  /* 12, rotate + flip */
	g_assert_cmpuint(table[22], ==, 51 + 64);
	g_assert_cmpuint(table[31], ==, 1);
	g_assert_cmpuint(table[32], ==, 2);
	g_assert_cmpuint(table[38], ==, 53);
	g_assert_cmpuint(table[47], ==, 3);
	g_assert_cmpuint(table[48], ==, 3);
	g_assert_cmpuint(table[63], ==, 3);
}

/*
 * The DFU shader's transforms in Unity texture space (v up) must equal
 * lf_terrain_uv_variant_apply() after converting the cell point to
 * Unity (s, 1 - t) and the sampled V back to top-down.
 */
static void
test_uv_variants(void)
{
	static const gfloat rot[4][4] = {
		{ 1, 0, 0, 1 }, { 0, 1, -1, 0 }, { -1, 0, 0, -1 }, { 0, -1, 1, 0 }
	};
	static const gfloat trans[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	guint transform;

	for (transform = 0; transform < 4; transform++) {
		guint8 tile;
		gint i;

		tile = lf_terrain_tile_make(7, (transform & 1) != 0, (transform & 2) != 0);
		for (i = 0; i < 9; i++) {
			gfloat s;
			gfloat t;
			gfloat uu;
			gfloat uv;
			gfloat du;
			gfloat dv;
			gfloat u;
			gfloat v;

			s = (gfloat)(i % 3) * 0.5f;
			t = (gfloat)(i / 3) * 0.25f;
			uu = s;
			uv = 1.0f - t;
			du = rot[transform][0] * uu + rot[transform][1] * uv + trans[transform][0];
			dv = rot[transform][2] * uu + rot[transform][3] * uv + trans[transform][1];
			lf_terrain_uv_variant_apply(lf_terrain_tile_get_uv_variant(tile), s, t, &u, &v);
			g_assert_cmpfloat_with_epsilon(u, du, EPS);
			g_assert_cmpfloat_with_epsilon(v, 1.0f - dv, EPS);
		}
	}
}

static void
test_tile_assign(void)
{
	g_autofree guint8 *data = NULL;
	g_autofree guint8 *map = NULL;
	g_autofree gfloat *heights = NULL;
	g_autofree guint8 *again = NULL;
	gsize n;
	gsize i;

	data = g_new(guint8, 129 * 129);
	map = g_new0(guint8, 128 * 128);

	/* uniform grass: shape 0, ring 2 -> entry 32 = grass */
	memset(data, LF_TERRAIN_TILE_GRASS, 129 * 129);
	g_assert_true(lf_terrain_tiles_assign(data, 129 * 129, map, 128 * 128, TRUE));
	g_assert_cmpuint(map[0], ==, 2);

	/* one dirt corner at (0, 0): shape 1, ring (1 + 6) >> 2 = 1 -> 204 */
	memset(map, 0, 128 * 128);
	data[0] = LF_TERRAIN_TILE_DIRT;
	map[5] = 0xff;                       /* a location placeholder */
	g_assert_true(lf_terrain_tiles_assign(data, 129 * 129, map, 128 * 128, TRUE));
	g_assert_cmpuint(map[0], ==, 204);
	g_assert_cmpuint(map[1], ==, 2);
	g_assert_cmpuint(map[5], ==, 0xff);

	/* uniform stone and dirt */
	memset(data, LF_TERRAIN_TILE_STONE, 129 * 129);
	memset(map, 0, 128 * 128);
	lf_terrain_tiles_assign(data, 129 * 129, map, 128 * 128, TRUE);
	g_assert_cmpuint(map[100], ==, 3);
	memset(data, LF_TERRAIN_TILE_DIRT, 129 * 129);
	memset(map, 0, 128 * 128);
	lf_terrain_tiles_assign(data, 129 * 129, map, 128 * 128, TRUE);
	g_assert_cmpuint(map[100], ==, 1);

	/* without marching the south-west corner type is copied */
	data[129 + 1] = LF_TERRAIN_TILE_STONE;
	memset(map, 0, 128 * 128);
	lf_terrain_tiles_assign(data, 129 * 129, map, 128 * 128, FALSE);
	g_assert_cmpuint(map[128 + 1], ==, 3);
	g_assert_cmpuint(map[0], ==, 1);

	g_assert_false(lf_terrain_tiles_assign(data, 10, map, 128 * 128, TRUE));

	/* corner types: below 38.5 always beach dirt, ocean below 27.2 */
	heights = g_new(gfloat, 129 * 129);
	for (i = 0; i < 129 * 129; i++)
		heights[i] = 38.0f / 1539.0f;
	g_free(data);
	data = lf_terrain_tiles_generate_tile_data(heights, 129 * 129, 10, 10, &n);
	g_assert_cmpuint(n, ==, 129 * 129);
	for (i = 0; i < n; i++)
		g_assert_cmpuint(data[i], ==, LF_TERRAIN_TILE_DIRT);
	for (i = 0; i < 129 * 129; i++)
		heights[i] = 27.0f / 1539.0f;
	g_free(data);
	data = lf_terrain_tiles_generate_tile_data(heights, 129 * 129, 10, 10, &n);
	for (i = 0; i < n; i++)
		g_assert_cmpuint(data[i], ==, LF_TERRAIN_TILE_WATER);

	/* above the beach: noise picks dirt/grass/stone, deterministically */
	for (i = 0; i < 129 * 129; i++)
		heights[i] = 0.5f;
	g_free(data);
	data = lf_terrain_tiles_generate_tile_data(heights, 129 * 129, 300, 200, &n);
	again = lf_terrain_tiles_generate_tile_data(heights, 129 * 129, 300, 200, &n);
	g_assert_cmpmem(data, n, again, n);
	for (i = 0; i < n; i++) {
		g_assert_cmpuint(data[i], >=, LF_TERRAIN_TILE_DIRT);
		g_assert_cmpuint(data[i], <=, LF_TERRAIN_TILE_STONE);
	}
	g_assert_null(lf_terrain_tiles_generate_tile_data(heights, 7, 0, 0, &n));
}

/* ------------------------------------------------------------------ */
/* Nature                                                               */

static void
test_nature(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) town = NULL;
	g_autoptr(LfTerrainSample) wild = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree LfNatureFlat *a = NULL;
	g_autofree LfNatureFlat *b = NULL;
	g_autofree LfNatureFlat *c = NULL;
	g_autofree LfNatureFlat *d = NULL;
	guint na;
	guint nb;
	guint nc;
	guint nd;
	guint i;

	woods = open_woods(height_ramp, 50);
	maps = open_maps();
	blocks = open_blocks();
	sampler = lf_terrain_sampler_new(woods, maps, blocks);
	town = lf_terrain_sampler_sample(sampler, LOC_X, LOC_Y, &error);
	g_assert_no_error(error);
	wild = lf_terrain_sampler_sample(sampler, LOC_X + 1, LOC_Y, &error);
	g_assert_no_error(error);

	/* same pixel, same flats */
	a = lf_world_nature_layout(town, FALSE, &na);
	b = lf_world_nature_layout(town, FALSE, &nb);
	g_assert_cmpuint(na, >, 100);
	g_assert_cmpuint(na, ==, nb);
	g_assert_cmpmem(a, na * sizeof(LfNatureFlat), b, nb * sizeof(LfNatureFlat));

	for (i = 0; i < na; i++) {
		guint8 tile;

		g_assert_cmpuint(a[i].archive, ==, 504);
		g_assert_cmpuint(a[i].record, >=, 1);
		g_assert_cmpuint(a[i].record, <=, 31);
		/* clear of the location rect grown by 4: [50, 77) */
		g_assert_false(a[i].tile_x >= 50 && a[i].tile_x < 77 &&
		               a[i].tile_y >= 50 && a[i].tile_y < 77);
		tile = lf_terrain_sample_get_tile(town, a[i].tile_x, a[i].tile_y) & 0x3f;
		g_assert_true(tile >= 1 && tile <= 3);
		g_assert_cmpfloat_with_epsilon(a[i].position[0], (gfloat)a[i].tile_x * 6.4f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(a[i].position[2], -(gfloat)a[i].tile_y * 6.4f, 1e-3f);
		g_assert_cmpfloat(a[i].position[1], <=,
		                  lf_terrain_sample_sample_height(town, (gfloat)a[i].tile_x / 128.0f,
		                                                  (gfloat)a[i].tile_y / 128.0f));
	}

	/* winter swaps the archive but keeps the layout */
	c = lf_world_nature_layout(town, TRUE, &nc);
	g_assert_cmpuint(nc, ==, na);
	g_assert_cmpuint(c[0].archive, ==, 505);
	g_assert_cmpuint(c[0].record, ==, a[0].record);

	/* another pixel is seeded differently (and has no clearance) */
	d = lf_world_nature_layout(wild, FALSE, &nd);
	g_assert_cmpuint(nd, >, 0);
	g_assert_false(nd == na && memcmp(a, d, na * sizeof(LfNatureFlat)) == 0);
}

static void
test_nature_scene(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	LfNatureFlat flat;
	const gfloat origin[3] = { 819.2f, 10.0f, -819.2f };
	gfloat pos[3];
	guint archive;
	guint record;

	root = g_dir_make_tmp("lf-overworld-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);

	memset(&flat, 0, sizeof(flat));
	flat.archive = 504;
	flat.record = 2;
	flat.position[0] = 6.4f;
	flat.position[1] = 1.0f;
	flat.position[2] = -12.8f;
	g_assert_true(lf_world_nature_add_to_scene(scene, &flat, 1, origin, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_scene_get_flat_count(scene), ==, 1);
	g_assert_true(lf_scene_get_flat(scene, 0, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 504);
	g_assert_cmpuint(record, ==, 2);
	g_assert_cmpfloat_with_epsilon(pos[0], 825.6f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(pos[1], 11.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(pos[2], -832.0f, 1e-3f);

	/* a record the archive lacks fails cleanly */
	flat.record = 30;
	g_assert_false(lf_world_nature_add_to_scene(scene, &flat, 1, origin, &error));
	g_assert_nonnull(error);

	g_clear_object(&scene);
	g_clear_object(&assets);
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* World time                                                           */

static void
test_time_calendar(void)
{
	g_autoptr(LfWorldTime) t = NULL;

	t = lf_world_time_new();
	/* DaggerfallDateTime defaults: 12:00 1st Midyear 405 */
	g_assert_cmpint(lf_world_time_get_year(t), ==, 405);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 5);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 0);
	g_assert_cmpint(lf_world_time_get_hour(t), ==, 12);
	g_assert_cmpint(lf_world_time_get_season(t), ==, LF_WORLD_SEASON_SUMMER);

	/* classic start: 523530 minutes -> 13:30 4th Morning Star 405 */
	lf_world_time_set_classic_start(t);
	g_assert_cmpint(lf_world_time_get_year(t), ==, 405);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 0);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 3);
	g_assert_cmpint(lf_world_time_get_hour(t), ==, 13);
	g_assert_cmpint(lf_world_time_get_minute(t), ==, 30);
	g_assert_cmpuint(lf_world_time_to_classic(t), ==, 523530);
	g_assert_cmpuint(lf_world_time_to_seconds(t), ==, G_GUINT64_CONSTANT(12566016000) + 523530u * 60u);
	g_assert_cmpint(lf_world_time_get_day_of_month(t), ==, 4);
	g_assert_cmpint(lf_world_time_get_day_of_year(t), ==, 4);
	g_assert_cmpint(lf_world_time_get_weekday(t), ==, LF_WORLD_WEEKDAY_MIDDAS);
	g_assert_cmpint(lf_world_time_get_month_value(t), ==, LF_WORLD_MONTH_MORNING_STAR);
	g_assert_cmpint(lf_world_time_get_season(t), ==, LF_WORLD_SEASON_WINTER);
	g_assert_cmpint(lf_world_time_get_climate_season(t), ==, LF_CLIMATE_SEASON_WINTER);

	/* every unit rolls over: 23:59:30 30th Evening Star 405 + 45 s */
	lf_world_time_set(t, 405, 11, 29, 23, 59, 30.0);
	lf_world_time_raise_time(t, 45.0);
	g_assert_cmpint(lf_world_time_get_year(t), ==, 406);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 0);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 0);
	g_assert_cmpint(lf_world_time_get_hour(t), ==, 0);
	g_assert_cmpint(lf_world_time_get_minute(t), ==, 0);
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_second(t), 15.0, 1e-9);

	/* large jumps carry in one go: 40 days */
	lf_world_time_raise_time(t, 40.0 * 86400.0);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 1);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 10);
	g_assert_cmpint(lf_world_time_get_weekday(t), ==, LF_WORLD_WEEKDAY_MIDDAS);

	/* set() normalizes overflowing fields */
	lf_world_time_set(t, 405, 13, 0, 25, 0, 0.0);
	g_assert_cmpint(lf_world_time_get_year(t), ==, 406);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 1);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 1);
	g_assert_cmpint(lf_world_time_get_hour(t), ==, 1);

	/* seconds round trip */
	lf_world_time_set(t, 407, 8, 17, 9, 41, 12.5);
	lf_world_time_from_seconds(t, lf_world_time_to_seconds(t));
	g_assert_cmpint(lf_world_time_get_year(t), ==, 407);
	g_assert_cmpint(lf_world_time_get_month(t), ==, 8);
	g_assert_cmpint(lf_world_time_get_day(t), ==, 17);
	g_assert_cmpint(lf_world_time_get_hour(t), ==, 9);
	g_assert_cmpint(lf_world_time_get_minute(t), ==, 41);
	g_assert_cmpfloat(lf_world_time_get_second(t), ==, 12.0);
}

static void
test_time_seasons_and_moons(void)
{
	g_autoptr(LfWorldTime) t = NULL;
	static const LfWorldSeason seasons[12] = {
		LF_WORLD_SEASON_WINTER, LF_WORLD_SEASON_WINTER, LF_WORLD_SEASON_SPRING,
		LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SUMMER,
		LF_WORLD_SEASON_SUMMER, LF_WORLD_SEASON_SUMMER, LF_WORLD_SEASON_FALL,
		LF_WORLD_SEASON_FALL, LF_WORLD_SEASON_FALL, LF_WORLD_SEASON_WINTER
	};
	gint m;

	t = lf_world_time_new();
	for (m = 0; m < 12; m++) {
		lf_world_time_set(t, 405, m, 15, 12, 0, 0.0);
		g_assert_cmpint(lf_world_time_get_season(t), ==, seasons[m]);
		g_assert_cmpint(lf_world_time_get_sky_index(t, 16), ==, 16 + (gint)seasons[m]);
	}

	/* Masser: (day of year + year * 360 + 3) % 32; 405 * 360 = 145800
	 * (% 32 = 8), so day of year 21 gives 0 (full) and 5 gives 16 (new) */
	lf_world_time_set(t, 405, 0, 20, 0, 0, 0.0);
	g_assert_cmpint(lf_world_time_get_lunar_phase(t, TRUE), ==, LF_LUNAR_PHASE_FULL);
	g_assert_cmpint(lf_world_time_get_lunar_phase(t, FALSE), ==, LF_LUNAR_PHASE_HALF_WAX);
	lf_world_time_set(t, 405, 0, 4, 0, 0, 0.0);
	g_assert_cmpint(lf_world_time_get_lunar_phase(t, TRUE), ==, LF_LUNAR_PHASE_NEW);
	lf_world_time_set(t, 405, 0, 6, 0, 0, 0.0);
	g_assert_cmpint(lf_world_time_get_lunar_phase(t, TRUE), ==, LF_LUNAR_PHASE_ONE_WAX);
	lf_world_time_set(t, -1, 0, 6, 0, 0, 0.0);
	g_assert_cmpint(lf_world_time_get_lunar_phase(t, TRUE), ==, LF_LUNAR_PHASE_NONE);
}

static void
test_time_sun(void)
{
	g_autoptr(LfWorldTime) t = NULL;
	gfloat dir[3];

	t = lf_world_time_new();

	/* dawn: sun rising in the east, light travels west */
	lf_world_time_set(t, 405, 5, 0, 6, 0, 0.0);
	g_assert_true(lf_world_time_is_day(t));
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_day_fraction(t), 0.0f, EPS);
	lf_world_time_get_sun_direction(t, dir);
	g_assert_cmpfloat_with_epsilon(dir[0], -1.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(dir[1], 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(dir[2], 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_daylight_scale(t), 0.0f, EPS);
	g_assert_cmpint(lf_world_time_get_sky_frame(t), ==, 0);

	/* midday: straight down, light curve 0.96, sky frame 32 */
	lf_world_time_set(t, 405, 5, 0, 12, 0, 0.0);
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_sun_pitch(t), 90.0f, EPS);
	lf_world_time_get_sun_direction(t, dir);
	g_assert_cmpfloat_with_epsilon(dir[0], 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(dir[1], -1.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_daylight_scale(t), 0.96f, EPS);
	g_assert_cmpint(lf_world_time_get_sky_frame(t), ==, 32);
	g_assert_false(lf_world_time_is_city_lights_on(t));

	/* 07:48 is the 0.15 light key (0.65) */
	lf_world_time_set(t, 405, 5, 0, 7, 48, 0.0);
	g_assert_cmpfloat_with_epsilon(lf_world_time_get_daylight_scale(t), 0.65f, 1e-4f);

	/* night: sun off, sky frame 0, lights on */
	lf_world_time_set(t, 405, 5, 0, 18, 0, 0.0);
	g_assert_true(lf_world_time_is_night(t));
	g_assert_true(lf_world_time_is_city_lights_on(t));
	g_assert_cmpfloat(lf_world_time_get_daylight_scale(t), ==, 0.0f);
	g_assert_cmpint(lf_world_time_get_sky_frame(t), ==, 0);
	lf_world_time_set(t, 405, 5, 0, 5, 59, 0.0);
	g_assert_true(lf_world_time_is_night(t));
	g_assert_true(lf_world_time_is_city_lights_on(t));
}

static void
test_time_changes(void)
{
	g_autoptr(LfWorldTime) t = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfWorldTime) bound = NULL;
	LfWorldTimeChange changes;

	t = lf_world_time_new();
	g_assert_cmpfloat(lf_world_time_get_time_scale(t), ==, 12.0);
	lf_world_time_set(t, 405, 5, 0, 5, 59, 0.0);
	g_assert_cmpint(lf_world_time_poll_changes(t), ==, LF_WORLD_TIME_CHANGE_NONE);

	/* 5 real seconds at 12x = 60 game seconds: dawn */
	lf_world_time_update(t, 5.0);
	changes = lf_world_time_poll_changes(t);
	g_assert_cmpint(changes, ==, LF_WORLD_TIME_CHANGE_HOUR | LF_WORLD_TIME_CHANGE_DAWN);
	g_assert_cmpint(lf_world_time_poll_changes(t), ==, LF_WORLD_TIME_CHANGE_NONE);

	/* within the hour nothing changes */
	lf_world_time_update(t, 1.0);
	g_assert_cmpint(lf_world_time_poll_changes(t), ==, LF_WORLD_TIME_CHANGE_NONE);

	/* midnight into a new year */
	lf_world_time_set(t, 405, 11, 29, 23, 59, 59.0);
	lf_world_time_raise_time(t, 1.0);
	changes = lf_world_time_poll_changes(t);
	g_assert_cmpint(changes, ==, LF_WORLD_TIME_CHANGE_HOUR | LF_WORLD_TIME_CHANGE_MIDNIGHT |
	                LF_WORLD_TIME_CHANGE_DAY | LF_WORLD_TIME_CHANGE_MONTH | LF_WORLD_TIME_CHANGE_YEAR);

	/* lights on at 17:00 */
	lf_world_time_set(t, 405, 3, 3, 16, 59, 0.0);
	lf_world_time_raise_time(t, 60.0);
	g_assert_cmpint(lf_world_time_poll_changes(t), ==,
	                LF_WORLD_TIME_CHANGE_HOUR | LF_WORLD_TIME_CHANGE_LIGHTS_ON);

	/* time scale follows world.time-scale */
	config = lf_config_new();
	bound = lf_world_time_new_from_config(config);
	g_assert_cmpfloat(lf_world_time_get_time_scale(bound), ==, 12.0);
	g_object_set(config, "world-time-scale", 30.0, NULL);
	g_assert_cmpfloat(lf_world_time_get_time_scale(bound), ==, 30.0);
	lf_world_time_set(bound, 405, 0, 0, 0, 0, 0.0);
	lf_world_time_update(bound, 2.0);
	g_assert_cmpint(lf_world_time_get_minute(bound), ==, 1);
}

/* ------------------------------------------------------------------ */
/* Streaming plan                                                       */

/* engine position of the centre of map pixel (x, y) for origin (ox, oy) */
static void
pixel_centre(
	gint    x,
	gint    y,
	gint    ox,
	gint    oy,
	gfloat *out
){
	out[0] = ((gfloat)(x - ox) + 0.5f) * 819.2f;
	out[1] = 0.0f;
	out[2] = ((gfloat)(y - oy) - 0.5f) * 819.2f;
}

static gboolean
contains(
	const LfMapPixel *pixels,
	guint             n,
	gint              x,
	gint              y
){
	guint i;

	for (i = 0; i < n; i++) {
		if (pixels[i].x == x && pixels[i].y == y)
			return TRUE;
	}
	return FALSE;
}

static void
test_streaming_movement(void)
{
	g_autoptr(LfStreamingPlan) plan = NULL;
	const LfMapPixel *pixels;
	gfloat pos[3];
	guint n;
	guint i;
	gint x;
	gint y;

	plan = lf_streaming_plan_new(2);
	lf_streaming_plan_reset(plan, 100, 200);

	/* first update: the whole 5 x 5 square, the player's pixel first */
	pixel_centre(100, 200, 100, 200, pos);
	g_assert_true(lf_streaming_plan_update(plan, pos));
	pixels = lf_streaming_plan_get_loads(plan, &n);
	g_assert_cmpuint(n, ==, 25);
	g_assert_cmpint(pixels[0].x, ==, 100);
	g_assert_cmpint(pixels[0].y, ==, 200);
	for (i = 1; i < 9; i++)
		g_assert_cmpint(MAX(ABS(pixels[i].x - 100), ABS(pixels[i].y - 200)), ==, 1);
	/* the first ring starts north-west */
	g_assert_cmpint(pixels[1].x, ==, 99);
	g_assert_cmpint(pixels[1].y, ==, 199);
	lf_streaming_plan_get_unloads(plan, &n);
	g_assert_cmpuint(n, ==, 0);
	g_assert_true(lf_streaming_plan_is_loaded(plan, 102, 198));
	g_assert_false(lf_streaming_plan_is_loaded(plan, 103, 200));

	/* standing still changes nothing */
	pos[0] += 100.0f;
	g_assert_false(lf_streaming_plan_update(plan, pos));
	lf_streaming_plan_get_loads(plan, &n);
	g_assert_cmpuint(n, ==, 0);

	/* one pixel east: column 103 in, column 98 out */
	pixel_centre(101, 200, 100, 200, pos);
	g_assert_true(lf_streaming_plan_update(plan, pos));
	lf_streaming_plan_get_current_map_pixel(plan, &x, &y);
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	lf_streaming_plan_get_previous_map_pixel(plan, &x, &y);
	g_assert_cmpint(x, ==, 100);
	pixels = lf_streaming_plan_get_loads(plan, &n);
	g_assert_cmpuint(n, ==, 5);
	for (i = 0; i < n; i++)
		g_assert_cmpint(pixels[i].x, ==, 103);
	pixels = lf_streaming_plan_get_unloads(plan, &n);
	g_assert_cmpuint(n, ==, 5);
	for (i = 0; i < n; i++)
		g_assert_cmpint(pixels[i].x, ==, 98);
	g_assert_cmpint(lf_streaming_plan_get_terrain_distance(plan, 103, 198), ==, 2);

	/* one pixel north (engine -Z): row 197 in, row 202 out */
	pixel_centre(101, 199, 100, 200, pos);
	g_assert_true(lf_streaming_plan_update(plan, pos));
	pixels = lf_streaming_plan_get_loads(plan, &n);
	g_assert_cmpuint(n, ==, 5);
	for (i = 0; i < n; i++)
		g_assert_cmpint(pixels[i].y, ==, 197);
	pixels = lf_streaming_plan_get_unloads(plan, &n);
	g_assert_true(contains(pixels, n, 99, 202));
	pixels = lf_streaming_plan_get_loaded(plan, &n);
	g_assert_cmpuint(n, ==, 25);

	/* a smaller view distance unloads the outer ring */
	lf_streaming_plan_set_view_distance(plan, 1);
	g_assert_false(lf_streaming_plan_update(plan, pos));
	lf_streaming_plan_get_unloads(plan, &n);
	g_assert_cmpuint(n, ==, 16);
	lf_streaming_plan_get_loaded(plan, &n);
	g_assert_cmpuint(n, ==, 9);

	/* the map corner clips the square */
	lf_streaming_plan_set_view_distance(plan, 2);
	lf_streaming_plan_reset(plan, 0, 0);
	pixel_centre(0, 0, 0, 0, pos);
	g_assert_true(lf_streaming_plan_update(plan, pos));
	lf_streaming_plan_get_loads(plan, &n);
	g_assert_cmpuint(n, ==, 9);
	/* the reset dropped everything loaded before */
	lf_streaming_plan_get_unloads(plan, &n);
	g_assert_cmpuint(n, ==, 9);

	/* walking off the map clamps to the edge pixel */
	pos[0] = -5000.0f;
	g_assert_false(lf_streaming_plan_engine_to_map_pixel(plan, pos, &x, &y));
	g_assert_cmpint(x, ==, 0);
	g_assert_false(lf_streaming_plan_update(plan, pos));
}

static void
test_streaming_coords_and_rebase(void)
{
	g_autoptr(LfStreamingPlan) plan = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfStreamingPlan) bound = NULL;
	gfloat pos[3];
	gfloat origin[3];
	gfloat offset[3];
	gfloat back[3];
	gdouble abs_origin[3];
	gdouble wx;
	gdouble wz;
	gdouble wx2;
	gdouble wz2;
	gint x;
	gint y;

	plan = lf_streaming_plan_new(2);
	lf_streaming_plan_reset(plan, 100, 200);

	/* engine origin = south-west corner of (100, 200) */
	pos[0] = 0.0f;
	pos[1] = 0.0f;
	pos[2] = 0.0f;
	lf_streaming_plan_engine_to_world(plan, pos, &wx, &wz);
	g_assert_cmpfloat(wx, ==, 100.0 * 32768.0);
	g_assert_cmpfloat(wz, ==, (499.0 - 200.0) * 32768.0);
	pos[0] = 10.0f;
	pos[2] = -20.0f;
	lf_streaming_plan_engine_to_world(plan, pos, &wx, &wz);
	g_assert_cmpfloat_with_epsilon(wx, 100.0 * 32768.0 + 400.0, 1e-3);
	g_assert_cmpfloat_with_epsilon(wz, 299.0 * 32768.0 + 800.0, 1e-3);
	lf_streaming_plan_world_to_engine(plan, wx, wz, back);
	g_assert_cmpfloat_with_epsilon(back[0], 10.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(back[2], -20.0f, 1e-3f);
	g_assert_true(lf_streaming_plan_engine_to_map_pixel(plan, pos, &x, &y));
	g_assert_cmpint(x, ==, 100);
	g_assert_cmpint(y, ==, 200);

	/* pixel origins: east +X, south +Z */
	lf_streaming_plan_get_map_pixel_origin(plan, 102, 201, origin);
	g_assert_cmpfloat_with_epsilon(origin[0], 1638.4f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(origin[2], 819.2f, 1e-3f);
	lf_streaming_plan_get_absolute_origin(plan, abs_origin);
	g_assert_cmpfloat_with_epsilon(abs_origin[0], 100.0 * 819.2, 1e-3);
	g_assert_cmpfloat_with_epsilon(abs_origin[2], 201.0 * 819.2, 1e-3);

	/* nothing to rebase in the origin pixel */
	pixel_centre(100, 200, 100, 200, pos);
	lf_streaming_plan_update(plan, pos);
	g_assert_false(lf_streaming_plan_rebase(plan, pos, offset));

	/* walk to (101, 199), then rebase: the player's pixel moves to 0 */
	pixel_centre(101, 199, 100, 200, pos);
	lf_streaming_plan_update(plan, pos);
	lf_streaming_plan_engine_to_world(plan, pos, &wx, &wz);
	g_assert_true(lf_streaming_plan_rebase(plan, pos, offset));
	g_assert_cmpfloat_with_epsilon(offset[0], -819.2f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(offset[1], 0.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(offset[2], 819.2f, 1e-3f);
	lf_streaming_plan_get_origin_map_pixel(plan, &x, &y);
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 199);
	pos[0] += offset[0];
	pos[1] += offset[1];
	pos[2] += offset[2];
	lf_streaming_plan_engine_to_world(plan, pos, &wx2, &wz2);
	g_assert_cmpfloat_with_epsilon(wx2, wx, 1e-2);
	g_assert_cmpfloat_with_epsilon(wz2, wz, 1e-2);
	g_assert_false(lf_streaming_plan_update(plan, pos));
	lf_streaming_plan_get_map_pixel_origin(plan, 101, 199, origin);
	g_assert_cmpfloat(origin[0], ==, 0.0f);
	g_assert_cmpfloat(origin[2], ==, 0.0f);

	/* vertical threshold */
	pos[1] = 600.0f;
	g_assert_true(lf_streaming_plan_rebase(plan, pos, offset));
	g_assert_cmpfloat(offset[0], ==, 0.0f);
	g_assert_cmpfloat(offset[1], ==, -600.0f);
	g_assert_cmpfloat(lf_streaming_plan_get_origin_height(plan), ==, -600.0f);
	pos[1] = 0.0f;
	g_assert_false(lf_streaming_plan_rebase(plan, pos, offset));

	/* view distance follows world.view-distance */
	config = lf_config_new();
	bound = lf_streaming_plan_new_from_config(config);
	g_assert_cmpint(lf_streaming_plan_get_view_distance(bound), ==, 2);
	g_object_set(config, "world-view-distance", 4, NULL);
	g_assert_cmpint(lf_streaming_plan_get_view_distance(bound), ==, 4);
	lf_streaming_plan_set_view_distance(bound, 99);
	g_assert_cmpint(lf_streaming_plan_get_view_distance(bound), ==, 10);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/overworld/sampler/noise-and-cubic", test_noise_and_cubic);
	g_test_add_func("/overworld/sampler/heights", test_sampler_heights);
	g_test_add_func("/overworld/sampler/ocean", test_sampler_ocean);
	g_test_add_func("/overworld/sampler/location", test_sampler_location);
	g_test_add_func("/overworld/sampler/no-blocks", test_sampler_no_blocks);
	g_test_add_func("/overworld/sampler/blend-rejects", test_blend_rejects);
	g_test_add_func("/overworld/sampler/smooth-and-dilate", test_smooth_and_dilate);
	g_test_add_func("/overworld/tiles/bytes", test_tile_bytes);
	g_test_add_func("/overworld/tiles/uv-variants", test_uv_variants);
	g_test_add_func("/overworld/tiles/assign", test_tile_assign);
	g_test_add_func("/overworld/nature/layout", test_nature);
	g_test_add_func("/overworld/nature/scene", test_nature_scene);
	g_test_add_func("/overworld/time/calendar", test_time_calendar);
	g_test_add_func("/overworld/time/seasons-and-moons", test_time_seasons_and_moons);
	g_test_add_func("/overworld/time/sun", test_time_sun);
	g_test_add_func("/overworld/time/changes", test_time_changes);
	g_test_add_func("/overworld/streaming/movement", test_streaming_movement);
	g_test_add_func("/overworld/streaming/coords-and-rebase", test_streaming_coords_and_rebase);

	return g_test_run();
}
