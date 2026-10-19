/*
 * test-arena2-living.c - the living world's parties on the painted roads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit (G2).  Opt-in (built by the tests/arena2 pattern rule and
 * run by `make test-arena2`): uses $LIBREFALL_ARENA2 or the autodetected
 * install and skips without one.  Builds the road network from MAPS.BSA
 * and WOODS.WLD, routes between the cities of the Iliac Bay's west
 * (Daggerfall, Wayrest, Sentinel and the towns between) and walks each
 * route the way a living party walks it (lf_living_group_position_at()),
 * sampling its place every sixteenth of a map pixel, along the route
 * the party walks (lf_living_painted_route(): the painted roads' bends).
 * Every sample of a leg the painter draws is compared with the tiles it
 * lays in that pixel (lf_road_network_paint()): the party must stand on
 * a painted tile or beside one (within a tile), which is what "on the
 * road" means to a player; legs the painter does not draw (the route
 * crossing between roads that do not join) are counted as open ground
 * and must stay a small share.  Nothing is written.
 */

#include "librefall.h"
#include "living/lf-living-private.h"

#include <math.h>
#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

static LfMapsFile *
open_maps(LfVfs *vfs)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	bytes = lf_vfs_map_arena2(vfs, "MAPS.BSA", &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return maps;
}

/* the map pixel of a named location */
static void
location_pixel(
	LfMapsFile  *maps,
	const gchar *region_name,
	const gchar *name,
	gint        *x,
	gint        *y
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *summary;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(maps, region_name, name, &r, &l, &error));
	g_assert_no_error(error);
	region = lf_maps_file_get_region(maps, r, &error);
	g_assert_no_error(error);
	summary = lf_region_get_location(region, l);
	g_assert_nonnull(summary);
	*x = summary->map_pixel_x;
	*y = summary->map_pixel_y;
}

/* the painter's tiles of one pixel, cached by pixel */
static const guint8 *
painted(
	LfRoadNetwork *net,
	GHashTable    *cache,
	gint           x,
	gint           y
){
	guint8 *tilemap;
	gint key;

	key = y * 1000 + x;
	tilemap = (guint8 *)g_hash_table_lookup(cache, GINT_TO_POINTER(key));
	if (tilemap == NULL) {
		g_autofree guint8 *tile_data = NULL;

		tile_data = g_new(guint8, 129 * 129);
		memset(tile_data, LF_TERRAIN_TILE_GRASS, 129 * 129);
		tilemap = g_new0(guint8, 128 * 128);
		(void)lf_road_network_paint(net, x, y, tile_data, tilemap, FALSE, 0, 0, 0, 0);
		g_hash_table_insert(cache, GINT_TO_POINTER(key), tilemap);
	}
	return tilemap;
}

/* tiles (Chebyshev) from the tile under (@tx, @ty) to the nearest painted one, up to 8 */
static gint
tiles_off(
	const guint8 *tilemap,
	gdouble       tx,
	gdouble       ty
){
	gint cx;
	gint cy;
	gint r;
	gint dx;
	gint dy;

	cx = CLAMP((gint)floor(tx), 0, 127);
	cy = CLAMP((gint)floor(ty), 0, 127);
	for (r = 0; r <= 8; r++)
		for (dy = -r; dy <= r; dy++)
			for (dx = -r; dx <= r; dx++) {
				gint x;
				gint y;

				if (MAX(ABS(dx), ABS(dy)) != r)
					continue;
				x = cx + dx;
				y = cy + dy;
				if (x < 0 || y < 0 || x > 127 || y > 127)
					continue;
				if (tilemap[y * 128 + x] != 0)
					return r;
			}
	return 9;
}

/* the compass bit of a map step (y grows south) */
static guint8
step_bit(
	gint dx,
	gint dy
){
	static const gint8 steps[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
	                                   { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 } };
	static const guint8 bits[8] = { LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
	                                LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW };
	guint i;

	for (i = 0; i < 8; i++)
		if (steps[i][0] == dx && steps[i][1] == dy)
			return bits[i];
	return 0;
}

/* whether the painter draws the step from (@ax, @ay) to (@bx, @by) */
static gboolean
leg_painted(
	LfRoadNetwork *net,
	gint           ax,
	gint           ay,
	gint           bx,
	gint           by
){
	guint8 a;
	guint8 b;

	a = lf_road_network_get_mask(net, ax, ay, LF_ROAD_KIND_ROAD) |
	    lf_road_network_get_mask(net, ax, ay, LF_ROAD_KIND_TRACK);
	b = lf_road_network_get_mask(net, bx, by, LF_ROAD_KIND_ROAD) |
	    lf_road_network_get_mask(net, bx, by, LF_ROAD_KIND_TRACK);
	return (a & step_bit(bx - ax, by - ay)) != 0 && (b & step_bit(ax - bx, ay - by)) != 0;
}

static void
test_parties_on_painted_roads(void)
{
	static const struct {
		const gchar *from_region;
		const gchar *from;
		const gchar *to_region;
		const gchar *to;
	} trips[] = {
		{ "Daggerfall", "Daggerfall", "Wayrest", "Wayrest" },
		{ "Daggerfall", "Daggerfall", "Sentinel", "Sentinel" },
		{ "Wayrest", "Wayrest", "Sentinel", "Sentinel" },
	};
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GBytes) woods_bytes = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfRoadNetwork) net = NULL;
	g_autoptr(GHashTable) cache = NULL;
	g_autoptr(GError) error = NULL;
	guint samples;
	guint open;
	guint on;
	guint off;
	gint worst;
	guint t;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	maps = open_maps(vfs);
	woods_bytes = lf_vfs_map_arena2(vfs, "WOODS.WLD", &error);
	g_assert_no_error(error);
	woods = lf_woods_file_new_from_bytes(woods_bytes, &error);
	g_assert_no_error(error);
	net = lf_road_network_load_cached(maps, woods, NULL, &error);
	g_assert_no_error(error);
	cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);

	samples = 0;
	open = 0;
	on = 0;
	off = 0;
	worst = 0;
	for (t = 0; t < G_N_ELEMENTS(trips); t++) {
		g_autoptr(LfRoadRoute) route = NULL;
		g_autoptr(LfRoadRoute) walked_route = NULL;
		g_autoptr(LfLivingGroup) group = NULL;
		gdouble length;
		gdouble step;
		gdouble d;
		gint ax;
		gint ay;
		gint bx;
		gint by;

		location_pixel(maps, trips[t].from_region, trips[t].from, &ax, &ay);
		location_pixel(maps, trips[t].to_region, trips[t].to, &bx, &by);
		route = lf_road_network_find_route(net, ax, ay, bx, by, &error);
		if (route == NULL) {
			g_test_message("%s -> %s: no route: %s", trips[t].from, trips[t].to, error->message);
			g_clear_error(&error);
			continue;
		}
		group = lf_living_group_new_internal();
		{
			g_autoptr(LfRoadRoute) walked = lf_living_painted_route(net, route);

			g_assert_nonnull(walked);
			g_test_message("%s -> %s: %u points painted from %u", trips[t].from, trips[t].to,
			               lf_road_route_get_length(walked), lf_road_route_get_length(route));
			lf_living_group_set_route(group, walked);
			walked_route = lf_road_route_ref(walked);
		}
		length = group->length;   /* world units (the getter answers metres) */
		step = (gdouble)LF_WORLD_MAP_TERRAIN_DIM / 16.0;
		for (d = 0.0; d <= length; d += step) {
			const guint8 *tilemap;
			gdouble wx;
			gdouble wz;
			gdouble tx;
			gdouble ty;
			gint px;
			gint py;
			gint pz;
			gint r;

			lf_living_group_position_at(group, d, &wx, &wz, NULL);
			px = (gint)floor(wx / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
			pz = (gint)floor(wz / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
			py = LF_MAP_PIXEL_HEIGHT - 1 - pz;
			tx = (wx - (gdouble)px * LF_WORLD_MAP_TERRAIN_DIM) / LF_WORLD_MAP_TERRAIN_DIM * 128.0;
			ty = (wz - (gdouble)pz * LF_WORLD_MAP_TERRAIN_DIM) / LF_WORLD_MAP_TERRAIN_DIM * 128.0;
			tilemap = painted(net, cache, px, py);
			/* the leg it walks: open ground when the painter draws no road
			 * along it (the route crosses between roads there) */
			{
				guint k;
				gint ax;
				gint ay;
				gint bx;
				gint by;

				for (k = 0; k + 2 < lf_road_route_get_length(walked_route); k++)
					if (group->cumulative[k + 1] >= d)
						break;
				lf_road_route_get_point(walked_route, k, &ax, &ay);
				lf_road_route_get_point(walked_route, MIN(k + 1, lf_road_route_get_length(walked_route) - 1),
				                        &bx, &by);
				if (!leg_painted(net, ax, ay, bx, by)) {
					open++;
					continue;
				}
			}
			r = tiles_off(tilemap, tx, ty);
			samples++;
			if (r <= 1)
				on++;
			else {
				off++;
			}
			worst = MAX(worst, r);
		}
		g_test_message("%s -> %s: %u points, %.1f pixels", trips[t].from, trips[t].to,
		               lf_road_route_get_length(route), lf_road_route_get_distance(route));
	}
	g_test_message("%u samples on roads: %u on or beside a painted tile, %u off (worst %d tiles); %u on open ground",
	               samples, on, off, worst, open);
	g_assert_cmpuint(samples, >, 100);
	/* every sample of a painted leg on the painted road or beside it, and
	 * the legs across open ground (where the painted roads do not join
	 * within four pixels) a small share */
	g_assert_cmpuint(off, ==, 0);
	g_assert_cmpuint(open * 10, <, samples);
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/living/parties-on-painted-roads", test_parties_on_painted_roads);
	return g_test_run();
}
