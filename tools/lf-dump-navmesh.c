/*
 * lf-dump-navmesh.c - lf-dump: a dungeon's navigation mesh
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand (M12 U12.1).  The path is an ARENA2 directory;
 * --location NAME picks a dungeon (default: the opening's Privateer's
 * Hold).  A headless quick-start game is started (nothing is saved),
 * the dungeon entered and its navigation mesh baked; it prints the
 * mesh's statistics (polygons, portals, walkable cells, links, drops,
 * doors, ladders, regions, bake time) and, with --stats, the walk
 * grid's of the same dungeon beside it.  --out DIR writes the mesh as
 * DIR/<location>.obj (Wavefront OBJ, polygons by region, links as
 * lines).
 *
 * Exit status: 0 when the mesh baked, 2 otherwise.
 */

#include "lf-dump.h"

#include <glib/gstdio.h>
#include <string.h>

/* the session's world in the named dungeon (the start's without a name) */
static LfSession *
open_dungeon(
	const gchar  *arena2,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfLocation) location = NULL;
	LfWorld *world;
	guint region;
	guint index;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, error);
	if (session == NULL)
		return NULL;
	options = lf_new_game_options_new_from_config(config);
	if (!lf_new_game_start(session, options, error))
		return NULL;
	world = lf_session_get_world(session);
	if (name == NULL || g_ascii_strcasecmp(name, "Privateer's Hold") == 0)
		return (LfSession *)g_steal_pointer(&session);
	if (!lf_maps_file_find_location(lf_world_get_maps(world), NULL, name, &region, &index, error))
		return NULL;
	location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, error);
	if (location == NULL)
		return NULL;
	if (!lf_location_has_dungeon(location)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no dungeon", name);
		return NULL;
	}
	if (!lf_world_enter_dungeon(world, location, FALSE, error))
		return NULL;
	return (LfSession *)g_steal_pointer(&session);
}

gint
lf_dump_cmd_navmesh(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	LrgNavPolyMesh *poly;
	LfWorld *world;
	LfScene *scene;
	const gchar *name;

	name = opts->location != NULL ? opts->location : "Privateer's Hold";
	session = open_dungeon(path, opts->location, &error);
	if (session == NULL) {
		g_printerr("lf-dump navmesh: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	world = lf_session_get_world(session);
	scene = lf_world_get_scene(world);

	/* a fresh bake (not the attached one), so the time is the bake's own */
	mesh = lf_nav_mesh_new();
	if (!lf_nav_mesh_bake(mesh, lf_scene_get_collision_geometry(scene), lf_world_get_collision(world), scene,
	                      &error)) {
		g_printerr("lf-dump navmesh: %s: %s\n", name, error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	poly = lf_nav_mesh_get_poly_mesh(mesh);
	g_print("%s: navigation mesh\n", name);
	g_print("  triangles      %u\n", lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(scene)));
	g_print("  polygons       %u\n", lrg_nav_poly_mesh_get_polygon_count(poly));
	g_print("  portals        %u\n", lrg_nav_poly_mesh_get_portal_count(poly));
	g_print("  cells          %u\n", lrg_nav_poly_mesh_get_span_count(poly));
	g_print("  links          %u (%u drops, %u ladders connected)\n", lrg_nav_poly_mesh_get_link_count(poly),
	        lrg_nav_poly_mesh_get_drop_link_count(poly), lf_nav_mesh_get_ladder_count(mesh));
	g_print("  doors          %u\n", lf_nav_mesh_get_door_count(mesh));
	g_print("  regions        %u\n", lrg_nav_poly_mesh_get_region_count(poly));
	g_print("  bake           %.3f s\n", lrg_nav_poly_mesh_get_bake_seconds(poly));

	if (opts->stats) {
		g_autoptr(LfNavGrid) grid = NULL;

		grid = lf_nav_grid_new();
		if (lf_nav_grid_bake(grid, lf_scene_get_collision_geometry(scene), lf_world_get_collision(world), scene,
		                     &error)) {
			g_print("%s: walk grid\n", name);
			g_print("  samples        %u\n", lf_nav_grid_get_sample_count(grid));
			g_print("  links          %u (%u through doors)\n", lf_nav_grid_get_link_count(grid),
			        lf_nav_grid_get_door_link_count(grid));
			g_print("  bake           %.3f s\n", lf_nav_grid_get_bake_seconds(grid));
		} else {
			g_print("%s: walk grid: %s\n", name, error->message);
			g_clear_error(&error);
		}
	}

	if (opts->out != NULL) {
		g_autofree gchar *obj = NULL;
		g_autofree gchar *file = NULL;
		g_autofree gchar *base = NULL;
		gchar *c;

		if (!lf_dump_prepare_out(opts->out))
			return LF_DUMP_EXIT_ERROR;
		base = g_strdup(name);
		for (c = base; *c != '\0'; c++)
			if (!g_ascii_isalnum(*c))
				*c = '_';
		file = g_strdup_printf("%s/%s.obj", opts->out, base);
		obj = lrg_nav_poly_mesh_to_obj(poly);
		if (!g_file_set_contents(file, obj, -1, &error)) {
			g_printerr("lf-dump navmesh: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("  wrote          %s\n", file);
	}
	return LF_DUMP_EXIT_OK;
}
