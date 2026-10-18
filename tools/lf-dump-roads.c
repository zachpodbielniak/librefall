/*
 * lf-dump-roads.c - lf-dump: the road and track network of an ARENA2 directory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand (M10, U10.2).  The path is an ARENA2
 * directory; the network is built from its MAPS.BSA and WOODS.WLD (or
 * read from the cache, $XDG_CACHE_HOME/librefall) and summarised.
 * --location "FROM>TO" also plans the route between two locations
 * (names, any case), --out DIR writes roads.png (1000 x 500: roads
 * brown, tracks tan, water blue, land green).
 *
 * Exit status: 0 on success, 1 when a location is unknown or no route
 * joins them, 2 when the data cannot be read.
 */

#include "lf-dump.h"

#include <string.h>

/* the map pixel of a named location */
static gboolean
find_location(
	LfMapsFile  *maps,
	const gchar *name,
	gint        *x,
	gint        *y
){
	guint r;

	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			if (g_ascii_strcasecmp(list[i].name, name) == 0) {
				*x = list[i].map_pixel_x;
				*y = list[i].map_pixel_y;
				return TRUE;
			}
		}
	}
	return FALSE;
}

static gint
print_route(
	LfRoadNetwork *net,
	LfMapsFile    *maps,
	const gchar   *spec
){
	g_auto(GStrv) ends = NULL;
	g_autoptr(LfRoadRoute) route = NULL;
	g_autoptr(GError) error = NULL;
	gint fx;
	gint fy;
	gint tx;
	gint ty;

	ends = g_strsplit(spec, ">", 2);
	if (g_strv_length(ends) != 2 || !find_location(maps, g_strstrip(ends[0]), &fx, &fy) ||
	    !find_location(maps, g_strstrip(ends[1]), &tx, &ty)) {
		g_printerr("lf-dump roads: --location wants \"FROM>TO\", two known locations\n");
		return 1;
	}
	route = lf_road_network_find_route(net, fx, fy, tx, ty, &error);
	if (route == NULL) {
		g_printerr("lf-dump roads: %s\n", error->message);
		return 1;
	}
	g_print("route %s (%d,%d) > %s (%d,%d): %u pixels, %.1f map pixels long, cost %.1f, %.0f%% on roads\n",
	        ends[0], fx, fy, ends[1], tx, ty, lf_road_route_get_length(route),
	        lf_road_route_get_distance(route), lf_road_route_get_cost(route),
	        lf_road_route_get_road_share(route) * 100.0);
	return 0;
}

static gboolean
write_png(
	LfRoadNetwork *net,
	const gchar   *dir
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint8 *rgba;
	gint x;
	gint y;

	if (!lf_dump_prepare_out(dir))
		return FALSE;
	rgba = g_malloc(LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT * 4);
	for (y = 0; y < LF_MAP_PIXEL_HEIGHT; y++) {
		for (x = 0; x < LF_MAP_PIXEL_WIDTH; x++) {
			guint8 *p;

			p = rgba + (y * LF_MAP_PIXEL_WIDTH + x) * 4;
			p[3] = 255;
			switch (lf_road_network_get_kind(net, x, y)) {
			case LF_ROAD_KIND_ROAD:
				p[0] = 120; p[1] = 70; p[2] = 30;
				break;
			case LF_ROAD_KIND_TRACK:
				p[0] = 210; p[1] = 180; p[2] = 120;
				break;
			case LF_ROAD_KIND_NONE:
			default:
				if (lf_road_network_is_water(net, x, y)) {
					p[0] = 40; p[1] = 70; p[2] = 140;
				} else {
					p[0] = 70; p[1] = 120; p[2] = 60;
				}
				break;
			}
		}
	}
	path = g_build_filename(dir, "roads.png", NULL);
	if (!lf_dump_write_png(LF_MAP_PIXEL_WIDTH, LF_MAP_PIXEL_HEIGHT,
	                       g_bytes_new_take(rgba, LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT * 4), path, &error)) {
		g_printerr("lf-dump roads: %s\n", error->message);
		return FALSE;
	}
	g_print("wrote %s\n", path);
	return TRUE;
}

gint
lf_dump_cmd_roads(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *woods_path = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfRoadNetwork) net = NULL;
	g_autoptr(GError) error = NULL;
	LfRoadStats s;
	gint64 started;
	gint status;

	maps_path = lf_fs_find_child_ci(path, "MAPS.BSA");
	woods_path = lf_fs_find_child_ci(path, "WOODS.WLD");
	if (maps_path == NULL || woods_path == NULL) {
		g_printerr("lf-dump roads: %s needs MAPS.BSA and WOODS.WLD\n", path);
		return LF_DUMP_EXIT_ERROR;
	}
	maps = lf_maps_file_new_from_file(maps_path, &error);
	if (maps != NULL)
		woods = lf_woods_file_new_from_file(woods_path, &error);
	if (maps == NULL || woods == NULL) {
		g_printerr("lf-dump roads: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	/* the session's start-up pass, so the network (and its cache key)
	 * is the game's own (lf-session.c: smooth threshold 20) */
	if (!lf_terrain_smooth_location_neighbourhood(woods, maps, 20, &error)) {
		g_printerr("lf-dump roads: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	started = g_get_monotonic_time();
	net = lf_road_network_load_cached(maps, woods, NULL, &error);
	if (net == NULL) {
		g_printerr("lf-dump roads: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	lf_road_network_get_stats(net, &s);
	g_print("network %s (%s in %.2f s)\n", lf_road_network_get_key(net),
	        lf_road_network_get_from_cache(net) ? "from the cache" : "built",
	        (gdouble)(g_get_monotonic_time() - started) / 1e6);
	g_print("  road nodes   %u (cities and hamlets)\n", s.road_nodes);
	g_print("  track nodes  %u\n", s.track_nodes);
	g_print("  road edges   %u, unrouted %u\n", s.road_edges, s.unrouted);
	g_print("  track links  %u, spurs %u\n", s.track_links, s.track_spurs);
	g_print("  road pixels  %u, track pixels %u\n", s.road_pixels, s.track_pixels);
	status = 0;
	if (opts->location != NULL)
		status = print_route(net, maps, opts->location);
	if (opts->out != NULL && !write_png(net, opts->out))
		status = LF_DUMP_EXIT_ERROR;
	return status;
}
