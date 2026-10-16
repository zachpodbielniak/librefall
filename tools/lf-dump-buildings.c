/*
 * lf-dump-buildings.c - lf-dump: the building directory of a town
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS) by the M6 contract (U6.0); U6.2 owns it.  The path
 * is an ARENA2 directory, --location the town: one line per building
 * (key, block and record, type, quality, owner faction, opening hours,
 * name) as #LfBuildingDirectory sees it.  Names use the FALL.EXE name
 * pool, NAMEGEN.DAT and TEXT.RSC of the same install.
 */

#include "lf-dump.h"

gint
lf_dump_cmd_buildings(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfFactionTable) factions = NULL;
	g_autoptr(LfBuildingDirectory) directory = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	guint region;
	guint index;
	guint i;

	if (opts->location == NULL) {
		g_printerr("lf-dump: buildings needs --location NAME\n");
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
	if (blocks == NULL ||
	    !lf_maps_file_find_location(maps, NULL, opts->location, &region, &index, &error)) {
		g_printerr("lf-dump: buildings: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	location = lf_maps_file_get_location(maps, region, index, &error);
	if (location == NULL) {
		g_printerr("lf-dump: buildings: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	factions = lf_faction_table_new_from_vfs(vfs, NULL, NULL);

	directory = lf_building_directory_new();
	lf_building_directory_set_data(directory, vfs);
	if (!lf_building_directory_set_location(directory, location, blocks, factions, &error)) {
		g_printerr("lf-dump: buildings: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%s, %s: %u buildings\n", lf_location_get_name(location),
	        lf_location_get_region_name(location), lf_building_directory_get_count(directory));
	for (i = 0; i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;
		gint open_hour;
		gint close_hour;

		info = lf_building_directory_get_building(directory, i);
		if (info == NULL)
			continue;
		if (!lf_building_directory_get_hours(info->building_type, &open_hour, &close_hour)) {
			open_hour = -1;
			close_hour = -1;
		}
		g_print("  %8d  %u,%u:%u  %-16s q%2d  faction %4d  %02d-%02d  %s\n", info->key,
		        info->block_x, info->block_y, info->record,
		        lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type) != NULL
		        ? lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type) : "?",
		        info->quality, info->faction_id, open_hour, close_hour,
		        info->name != NULL ? info->name : "");
	}
	return LF_DUMP_EXIT_OK;
}
