/*
 * lf-dump-worlddata.c - lf-dump: blocks and locations as world-data overrides
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand (M9 U9.5), registered in tools/lf-dump.h.  The
 * path is an ARENA2 directory and --location says what to dump:
 *
 *   --location NAME         the town or dungeon NAME (location-R-I.json)
 *   --location R:I          location I of region R
 *   --location NAME.RMB     an RMB block (NAME.RMB.json); NAME.RDB too
 *   ... --record N          with a block: its building N
 *                           (NAME.RMB-I-buildingN.json)
 *
 * in Daggerfall Unity's world-data JSON (or --format yaml), to standard
 * output or, with --out DIR, into DIR under the file name the game looks
 * for: loading the file back as an override builds what the classic data
 * builds, so it is the starting point for an edit.  With --stats the
 * path is a world-data directory instead, and every file in it is
 * loaded and reported (what it overrides, or why it fails).
 */

#include "lf-dump.h"

#include <string.h>

/* writes @text to stdout or to @dir/@file_name */
static gint
emit(
	const gchar *text,
	const gchar *dir,
	const gchar *file_name
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	if (dir == NULL) {
		g_print("%s", text);
		return LF_DUMP_EXIT_OK;
	}
	if (!lf_dump_prepare_out(dir))
		return LF_DUMP_EXIT_ERROR;
	path = g_build_filename(dir, file_name, NULL);
	if (!g_file_set_contents(path, text, -1, &error)) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	g_print("%s\n", path);
	return LF_DUMP_EXIT_OK;
}

/* --stats: every world-data file of @dir, loaded into a fresh registry */
static gint
check_directory(const gchar *dir)
{
	static const LfWorldDataKind kinds[] = {
		LF_WORLD_DATA_KIND_BLOCK, LF_WORLD_DATA_KIND_LOCATION,
		LF_WORLD_DATA_KIND_NEW_LOCATION, LF_WORLD_DATA_KIND_BUILDING,
		LF_WORLD_DATA_KIND_STATIONS
	};
	g_autoptr(LfWorldData) world_data = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *failures;
	gint loaded;
	guint i;

	world_data = lf_world_data_new();
	loaded = lf_world_data_load_directory(world_data, dir, "check", 0, &error);
	if (loaded < 0) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	for (i = 0; i < G_N_ELEMENTS(kinds); i++) {
		g_auto(GStrv) keys = NULL;
		guint j;

		keys = lf_world_data_list(world_data, kinds[i]);
		for (j = 0; keys[j] != NULL; j++)
			g_print("%-13s %s\n", lf_enum_to_nick(LF_TYPE_WORLD_DATA_KIND, (gint)kinds[i]), keys[j]);
	}
	failures = lf_world_data_get_failures(world_data);
	for (i = 0; i < failures->len; i++)
		g_print("FAILED        %s\n", ((GError *)g_ptr_array_index(failures, i))->message);
	g_print("%d file(s) loaded, %u failed\n", loaded, failures->len);
	return failures->len > 0 ? LF_DUMP_EXIT_ERROR : LF_DUMP_EXIT_OK;
}

/* "R:I" as numbers */
static gboolean
parse_region_index(
	const gchar *text,
	guint       *region,
	guint       *index
){
	g_auto(GStrv) parts = NULL;
	guint64 r;
	guint64 i;

	parts = g_strsplit(text, ":", 2);
	if (parts[0] == NULL || parts[1] == NULL ||
	    !g_ascii_string_to_unsigned(parts[0], 10, 0, LF_MAPS_REGION_COUNT - 1, &r, NULL) ||
	    !g_ascii_string_to_unsigned(parts[1], 10, 0, G_MAXINT32, &i, NULL))
		return FALSE;
	*region = (guint)r;
	*index = (guint)i;
	return TRUE;
}

static gint
dump_block(
	const LfDumpOptions *opts,
	LfBlocksFile        *blocks,
	LfWorldDataFormat    format
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *file_name = NULL;
	const gchar *name;
	guint index;

	name = lf_blocks_file_check_name(blocks, opts->location);
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index)) {
		g_printerr("lf-dump: worlddata: BLOCKS.BSA has no block %s\n", opts->location);
		return LF_DUMP_EXIT_ERROR;
	}

	if (lf_blocks_file_get_block_type(blocks, index) == LF_BLOCK_TYPE_RDB) {
		g_autoptr(LfRdbBlock) rdb = NULL;

		if (opts->record >= 0) {
			g_printerr("lf-dump: worlddata: --record names a building of an RMB block\n");
			return LF_DUMP_EXIT_USAGE;
		}
		rdb = lf_blocks_file_get_rdb(blocks, index, &error);
		text = rdb != NULL ? lf_world_data_dump_rdb(rdb, (gint)index, format, &error) : NULL;
		file_name = lf_world_data_block_file_name(name, format);
	} else {
		g_autoptr(LfRmbBlock) rmb = NULL;

		rmb = lf_blocks_file_get_rmb(blocks, index, &error);
		if (rmb != NULL && opts->record >= 0) {
			text = lf_world_data_dump_building(rmb, (guint)opts->record, format, &error);
			file_name = lf_world_data_building_file_name(name, index, (guint)opts->record, format);
		} else if (rmb != NULL) {
			text = lf_world_data_dump_rmb(rmb, (gint)index, format, &error);
			file_name = lf_world_data_block_file_name(name, format);
		}
	}
	if (text == NULL) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	return emit(text, opts->out, file_name);
}

static gint
dump_location(
	const LfDumpOptions *opts,
	LfMapsFile          *maps,
	LfWorldDataFormat    format
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *file_name = NULL;
	guint region;
	guint index;

	if (!parse_region_index(opts->location, &region, &index) &&
	    !lf_maps_file_find_location(maps, NULL, opts->location, &region, &index, &error)) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	location = lf_maps_file_get_location(maps, region, index, &error);
	text = location != NULL ? lf_world_data_dump_location(location, format, &error) : NULL;
	if (text == NULL) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	file_name = lf_world_data_location_file_name(region, index, format);
	return emit(text, opts->out, file_name);
}

gint
lf_dump_cmd_worlddata(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	LfWorldDataFormat format;
	gint value;

	if (opts->stats)
		return check_directory(path);

	format = LF_WORLD_DATA_FORMAT_JSON;
	if (opts->format != NULL) {
		if (!lf_enum_from_nick(LF_TYPE_WORLD_DATA_FORMAT, opts->format, &value)) {
			g_printerr("lf-dump: worlddata: --format is json or yaml\n");
			return LF_DUMP_EXIT_USAGE;
		}
		format = (LfWorldDataFormat)value;
	}
	if (opts->location == NULL) {
		g_printerr("lf-dump: worlddata needs --location NAME, R:I or BLOCK.RMB (or --stats DIR)\n");
		return LF_DUMP_EXIT_USAGE;
	}

	vfs = lf_vfs_new(path);
	maps_path = lf_vfs_find_arena2(vfs, "MAPS.BSA");
	blocks_path = lf_vfs_find_arena2(vfs, "BLOCKS.BSA");
	if (maps_path == NULL || blocks_path == NULL) {
		g_printerr("lf-dump: %s has no MAPS.BSA or BLOCKS.BSA\n", path);
		return LF_DUMP_EXIT_ERROR;
	}
	maps = lf_maps_file_new_from_file(maps_path, &error);
	blocks = maps != NULL ? lf_blocks_file_new_from_file(blocks_path, &error) : NULL;
	if (blocks == NULL) {
		g_printerr("lf-dump: worlddata: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (lf_block_type_from_name(opts->location) != LF_BLOCK_TYPE_UNKNOWN)
		return dump_block(opts, blocks, format);
	return dump_location(opts, maps, format);
}
