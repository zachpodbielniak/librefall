/*
 * lf-test-world.c - a complete synthetic ARENA2 directory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>

/* minimum TEXTURE.nnn count LfInstall validation demands */
#define LF_TL_TEXTURE_FILES (472)

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
}

/* an empty file, unless @name already exists */
static void
touch_file(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	if (!g_file_test(path, G_FILE_TEST_EXISTS))
		g_assert_true(g_file_set_contents(path, "", 0, NULL));
}

/*
 * add_block:
 * Appends @name with @payload unless it is listed already (blocks are
 * shared between locations) or listed in @omit.  @payload is consumed.
 */
static void
add_block(
	GPtrArray           *names,
	GPtrArray           *records,
	const gchar         *name,
	GBytes              *payload,
	const gchar * const *omit
){
	guint i;

	for (i = 0; i < names->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(names, i), name) == 0) {
			g_bytes_unref(payload);
			return;
		}
	}
	if (omit != NULL && g_strv_contains(omit, name)) {
		g_bytes_unref(payload);
		return;
	}
	g_ptr_array_add(names, g_strdup(name));
	g_ptr_array_add(records, payload);
}

/*
 * collect_blocks:
 * Walks every location of every region of @maps and adds the blocks
 * its exterior grid and dungeon reference.  With @interiors the RMB
 * blocks are lf_tb_rmb_interior(TRUE) instead of lf_tb_rmb().
 */
static void
collect_blocks(
	LfMapsFile          *maps,
	GPtrArray           *names,
	GPtrArray           *records,
	const gchar * const *omit,
	gboolean             interiors
){
	guint r;

	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		g_autoptr(GError) error = NULL;
		guint l;

		region = lf_maps_file_get_region(maps, r, &error);
		g_assert_no_error(error);

		for (l = 0; l < lf_region_get_location_count(region); l++) {
			g_autoptr(LfLocation) location = NULL;
			const gchar * const *exterior;
			const LfDungeonBlock *dungeon;
			guint n;
			guint i;

			location = lf_maps_file_get_location(maps, r, l, &error);
			g_assert_no_error(error);

			/* exterior RMB grid */
			exterior = lf_location_get_block_names(location, &n);
			for (i = 0; i < n; i++) {
				add_block(names, records, exterior[i],
				          interiors ? lf_tb_rmb_interior(TRUE) :
				          lf_tb_rmb(1000, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0), omit);
			}

			/* dungeon RDB blocks */
			dungeon = lf_location_get_dungeon_blocks(location, &n);
			for (i = 0; i < n; i++)
				add_block(names, records, dungeon[i].block_name, lf_tb_rdb(1000, 0), omit);
		}
	}
}

gchar *
lf_tl_make_world(
	const gchar         *root,
	const gchar * const *omit
){
	g_autofree gchar *arena2 = NULL;
	g_autoptr(GBytes) maps_bytes = NULL;
	g_autoptr(GBytes) climate = NULL;
	g_autoptr(GBytes) politic = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	/* palette, model 1000, TEXTURE.210/302/504 */
	arena2 = lf_td_make_arena2(root);

	/* map data: the uncorrupted fixture, uniformly temperate */
	maps_bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	climate = lf_tm_build_pak(LF_CLIMATE_WOODLANDS, NULL, 0);
	politic = lf_tm_build_pak(64, lf_tm_politic_points, LF_TM_N_POLITIC_POINTS);
	write_file(arena2, "MAPS.BSA", maps_bytes);
	write_file(arena2, "CLIMATE.PAK", climate);
	write_file(arena2, "POLITIC.PAK", politic);

	/* BLOCKS.BSA: whatever the locations ask for */
	maps = lf_maps_file_new_from_bytes(maps_bytes, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	collect_blocks(maps, names, records, omit, FALSE);
	blocks = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                         (GBytes * const *)records->pdata);
	write_file(arena2, "BLOCKS.BSA", blocks);

	/* placeholders that only install validation looks at */
	touch_file(arena2, "DAGGER.SND");
	touch_file(arena2, "WOODS.WLD");
	for (i = 0; i < LF_TL_TEXTURE_FILES; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("TEXTURE.%03u", i);
		touch_file(arena2, name);
	}

	return (gchar *)g_steal_pointer(&arena2);
}

GBytes *
lf_tl_build_woods(
	guint  width,
	guint  height,
	guint8 base,
	guint8 large
){
	GByteArray *b;
	gsize records;
	gsize height_map;
	guint i;

	/* header: offset size, width, height, null, data section 1 offset,
	 * two unknowns, height map offset (patched), 28 nulls */
	b = g_byte_array_new();
	lf_tw_u32(b, width * height * 4);
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 28 * 4);

	/* pixel record offsets, then 47-byte records (22 bytes, 5 x 5 relief) */
	records = 144 + (gsize)width * height * 4;
	for (i = 0; i < width * height; i++)
		lf_tw_u32(b, (guint32)(records + (gsize)i * 47));
	for (i = 0; i < width * height; i++) {
		guint k;

		lf_tw_zeros(b, 22);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, large);
	}

	height_map = b->len;
	for (i = 0; i < width * height; i++) {
		guint column;

		column = i % width;
		column = column > LF_TL_WOODS_RAMP_START ? column - LF_TL_WOODS_RAMP_START : 0;
		lf_tw_u8(b, (guint8)MIN((guint)base + column, 255u));
	}
	lf_tw_patch_u32(b, 28, (guint32)height_map);
	return g_byte_array_free_to_bytes(b);
}

void
lf_tl_add_sea(
	const gchar *arena2,
	gint         sea_row
){
	g_autoptr(GArray) points = NULL;
	g_autoptr(GBytes) climate = NULL;
	GByteArray *b;
	GBytes *woods;
	gsize records;
	gsize height_map;
	guint width;
	guint height;
	guint i;
	gint x;
	gint y;

	width = LF_TL_WOODS_WIDTH;
	height = LF_TL_WOODS_HEIGHT;
	b = g_byte_array_new();
	lf_tw_u32(b, width * height * 4);
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 28 * 4);
	records = 144 + (gsize)width * height * 4;
	for (i = 0; i < width * height; i++)
		lf_tw_u32(b, (guint32)(records + (gsize)i * 47));
	for (i = 0; i < width * height; i++) {
		guint k;

		lf_tw_zeros(b, 22);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, (gint)(i / width) >= sea_row ? 0 : 10);
	}
	height_map = b->len;
	for (i = 0; i < width * height; i++) {
		guint column;
		guint row;

		column = i % width;
		row = i / width;
		/* land north; the sea floor south of it rises and falls from pixel to pixel */
		lf_tw_u8(b, (gint)row >= sea_row ? (guint8)(1u + (column * 7u + row * 13u) % 3u) : 10);
	}
	lf_tw_patch_u32(b, 28, (guint32)height_map);
	woods = g_byte_array_free_to_bytes(b);
	write_file(arena2, "WOODS.WLD", woods);
	g_bytes_unref(woods);

	points = g_array_new(FALSE, FALSE, sizeof(LfTmPakPoint));
	for (y = sea_row + 1; y <= sea_row + 6; y++) {
		for (x = 90; x <= 110; x++) {
			LfTmPakPoint point;

			point.x = x;
			point.y = y;
			point.value = LF_CLIMATE_OCEAN;
			g_array_append_val(points, point);
		}
	}
	climate = lf_tm_build_pak(LF_CLIMATE_WOODLANDS, (const LfTmPakPoint *)points->data, points->len);
	write_file(arena2, "CLIMATE.PAK", climate);
}

gchar *
lf_tl_make_overworld(const gchar *root)
{
	g_autoptr(GBytes) woods = NULL;
	g_autoptr(GBytes) nature = NULL;
	gchar *arena2;

	arena2 = lf_tl_make_world(root, NULL);
	woods = lf_tl_build_woods(LF_TL_WOODS_WIDTH, LF_TL_WOODS_HEIGHT,
	                          LF_TL_WOODS_BASE, LF_TL_WOODS_LARGE);
	nature = lf_td_texture_archive(LF_TL_NATURE_RECORDS, 8, 16);
	write_file(arena2, "WOODS.WLD", woods);
	write_file(arena2, "TEXTURE.504", nature);
	return arena2;
}

gchar *
lf_tl_make_spaces_world(const gchar *root)
{
	return lf_tl_make_spaces_world_with(root, NULL, NULL);
}

gchar *
lf_tl_make_spaces_world_with(
	const gchar *root,
	const gchar *extra_name,
	GBytes      *extra_block
){
	g_autoptr(GBytes) maps_bytes = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) arch3d = NULL;
	g_autoptr(GBytes) plain = NULL;
	g_autoptr(GBytes) door = NULL;
	g_autoptr(GBytes) prop = NULL;
	g_autoptr(GBytes) action_door = NULL;
	g_autoptr(GBytes) wall = NULL;
	guint32 ids[6];
	GBytes *models[6];
	gchar *arena2;

	/* the overworld, then the interior models and flats */
	arena2 = lf_tl_make_overworld(root);
	lf_td_add_interior_data(arena2);

	/* ARCH3D.BSA of lf_td_add_interior_data() plus model 31000, which
	 * lf_tb_rmb_interior() places and only blocks named ARMRGL01.RMB
	 * filter out */
	plain = lf_td_quad_model(210, 1, 8, 4);
	door = lf_td_quad_model(74, 0, 8, 8);
	prop = lf_td_quad_model_at(64, 0, 8, 8, 5.0f);
	action_door = lf_td_quad_model(210, 2, 8, 4);
	ids[0] = 1000;
	ids[1] = 2000;
	ids[2] = 3000;
	ids[3] = 9001;
	ids[4] = 31000;
	/* and 41811, the estate's chest: a solid wall a metre and a half wide and one high */
	wall = lf_td_wall_model(210, 1, 8, 4, 60, 40);
	ids[5] = 41811;
	models[0] = plain;
	models[1] = door;
	models[2] = prop;
	models[3] = action_door;
	models[4] = plain;
	models[5] = wall;
	arch3d = lf_tw_bsa_numbers(6, ids, models);
	write_file(arena2, "ARCH3D.BSA", arch3d);

	/* BLOCKS.BSA again, every RMB with building interiors */
	maps_bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(maps_bytes, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	collect_blocks(maps, names, records, NULL, TRUE);
	/* the pack-gaps unit: one more block a test names itself */
	if (extra_name != NULL && extra_block != NULL) {
		g_ptr_array_add(names, g_strdup(extra_name));
		g_ptr_array_add(records, g_bytes_ref(extra_block));
	}
	blocks = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                         (GBytes * const *)records->pdata);
	write_file(arena2, "BLOCKS.BSA", blocks);
	return arena2;
}
