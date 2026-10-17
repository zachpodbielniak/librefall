/*
 * test-roads.c - U10.2: the road and track network
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The generator on a synthetic map (determinism, connectivity, the
 * ridge a road goes round, the island it cannot reach, the tracks),
 * the masks' reciprocity, the travel routes and their cost, the nearest
 * road, the painter and the smoother on a pixel's tilemap, and the
 * cache file (docs/travel/roads.org).
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"

#define W (LF_MAP_PIXEL_WIDTH)
#define H (LF_MAP_PIXEL_HEIGHT)

static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

/* the synthetic map: land at 20, a sea strip in the west, an island
 * ringed by water, and a ridge with one gap between A and B */
static guint8 *
make_heights(void)
{
	guint8 *h;
	gint x;
	gint y;

	h = g_new(guint8, W * H);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			guint8 v;

			v = 20;
			if (x < 5)
				v = 0;
			if (x >= 290 && x <= 320 && y >= 90 && y <= 120)
				v = 0;
			if (x >= 300 && x <= 310 && y >= 100 && y <= 110)
				v = 20;
			if (x == 120 && y >= 80 && y <= 130 && !(y >= 106 && y <= 109))
				v = 200;
			h[y * W + x] = v;
		}
	}
	return h;
}

static const LfRoadNode NODES[] = {
	{ 100, 100, LF_LOCATION_TYPE_TOWN_CITY },     /* A */
	{ 140, 100, LF_LOCATION_TYPE_TOWN_CITY },     /* B */
	{ 100, 140, LF_LOCATION_TYPE_TOWN_HAMLET },   /* C */
	{ 160, 150, LF_LOCATION_TYPE_TOWN_CITY },     /* D */
	{ 305, 105, LF_LOCATION_TYPE_TOWN_CITY },     /* E, on the island */
	{ 108, 117, LF_LOCATION_TYPE_TOWN_VILLAGE },  /* V1, near the roads */
	{ 600, 400, LF_LOCATION_TYPE_TOWN_VILLAGE },  /* V2, far from all */
	{ 150, 110, LF_LOCATION_TYPE_TAVERN },        /* T */
	{ 130, 140, LF_LOCATION_TYPE_DUNGEON_RUIN }   /* a dungeon: no path */
};

static LfRoadNetwork *
build(void)
{
	g_autofree guint8 *heights = NULL;
	g_autoptr(GError) error = NULL;
	LfRoadNetwork *net;

	heights = make_heights();
	net = lf_road_network_build(NODES, G_N_ELEMENTS(NODES), heights, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(net);
	return net;
}

/* every set bit has its reciprocal on the neighbour */
static void
assert_reciprocal(
	LfRoadNetwork *net,
	LfRoadKind     kind
){
	gint x;
	gint y;

	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			guint8 m;
			gint k;

			m = lf_road_network_get_mask(net, x, y, kind);
			for (k = 0; k < 8; k++) {
				if ((m & (1 << (7 - k))) == 0)
					continue;
				g_assert_true((lf_road_network_get_mask(net, x + DX[k], y + DY[k], kind) &
				               (1 << (7 - ((k + 4) % 8)))) != 0);
			}
		}
	}
}

/* map pixels reachable from (x, y) along road bits */
static GHashTable *
reach(
	LfRoadNetwork *net,
	gint           x,
	gint           y,
	LfRoadKind     kind
){
	GHashTable *seen;
	GQueue queue = G_QUEUE_INIT;

	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	g_hash_table_add(seen, GINT_TO_POINTER(y * W + x + 1));
	g_queue_push_tail(&queue, GINT_TO_POINTER(y * W + x));
	while (!g_queue_is_empty(&queue)) {
		gint i;
		gint cx;
		gint cy;
		guint8 m;
		gint k;

		i = GPOINTER_TO_INT(g_queue_pop_head(&queue));
		cx = i % W;
		cy = i / W;
		m = lf_road_network_get_mask(net, cx, cy, LF_ROAD_KIND_ROAD);
		if (kind == LF_ROAD_KIND_TRACK)
			m |= lf_road_network_get_mask(net, cx, cy, LF_ROAD_KIND_TRACK);
		for (k = 0; k < 8; k++) {
			gint n;

			if ((m & (1 << (7 - k))) == 0)
				continue;
			n = (cy + DY[k]) * W + cx + DX[k];
			if (g_hash_table_contains(seen, GINT_TO_POINTER(n + 1)))
				continue;
			g_hash_table_add(seen, GINT_TO_POINTER(n + 1));
			g_queue_push_tail(&queue, GINT_TO_POINTER(n));
		}
	}
	return seen;
}

static gboolean
reached(
	GHashTable *set,
	gint        x,
	gint        y
){
	return g_hash_table_contains(set, GINT_TO_POINTER(y * W + x + 1));
}

static void
test_determinism(void)
{
	g_autoptr(LfRoadNetwork) a = build();
	g_autoptr(LfRoadNetwork) b = build();
	g_autoptr(GBytes) ma = NULL;
	g_autoptr(GBytes) mb = NULL;
	LfRoadStats s;

	ma = lf_road_network_save_masks(a);
	mb = lf_road_network_save_masks(b);
	g_assert_true(g_bytes_equal(ma, mb));
	g_assert_cmpstr(lf_road_network_get_key(a), ==, lf_road_network_get_key(b));
	g_assert_cmpuint(strlen(lf_road_network_get_key(a)), ==, 64);
	g_assert_false(lf_road_network_get_from_cache(a));
	lf_road_network_get_stats(a, &s);
	g_assert_cmpuint(s.road_nodes, ==, 5);
	g_assert_cmpuint(s.track_nodes, ==, 3);
	g_assert_cmpuint(s.road_pixels, >, 40);
	g_assert_cmpuint(s.track_pixels, >, 0);
}

static void
test_connectivity(void)
{
	g_autoptr(LfRoadNetwork) net = build();
	g_autoptr(GHashTable) roads = NULL;
	g_autoptr(GHashTable) paths = NULL;
	LfRoadStats s;
	gint x;
	gint y;

	assert_reciprocal(net, LF_ROAD_KIND_ROAD);
	assert_reciprocal(net, LF_ROAD_KIND_TRACK);

	/* the mainland towns are joined by roads */
	roads = reach(net, 100, 100, LF_ROAD_KIND_ROAD);
	g_assert_true(reached(roads, 140, 100));
	g_assert_true(reached(roads, 100, 140));
	g_assert_true(reached(roads, 160, 150));
	g_assert_cmpint(lf_road_network_get_kind(net, 100, 100), ==, LF_ROAD_KIND_ROAD);
	/* the island town has no road: the sea is between */
	g_assert_false(reached(roads, 305, 105));
	g_assert_cmpuint(lf_road_network_get_mask(net, 305, 105, LF_ROAD_KIND_ROAD), ==, 0);
	lf_road_network_get_stats(net, &s);
	g_assert_cmpuint(s.unrouted, >=, 1);

	/* the village and the tavern hang off the web; the far village and
	 * the dungeon get nothing */
	paths = reach(net, 100, 100, LF_ROAD_KIND_TRACK);
	g_assert_true(reached(paths, 108, 117));
	g_assert_true(reached(paths, 150, 110));
	g_assert_cmpint(lf_road_network_get_kind(net, 600, 400), ==, LF_ROAD_KIND_NONE);
	g_assert_cmpint(lf_road_network_get_kind(net, 130, 140), ==, LF_ROAD_KIND_NONE);

	/* nothing is laid on the water or over the ridge: the road goes
	 * through the gap */
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++) {
			if (lf_road_network_get_kind(net, x, y) == LF_ROAD_KIND_NONE)
				continue;
			g_assert_false(lf_road_network_is_water(net, x, y));
			g_assert_false(x == 120 && y >= 80 && y <= 130 && !(y >= 106 && y <= 109));
		}
	}
	g_assert_true(lf_road_network_is_water(net, 2, 2));
	g_assert_true(lf_road_network_is_water(net, -1, 2));
	g_assert_cmpuint(lf_road_network_get_mask(net, -1, -1, LF_ROAD_KIND_ROAD), ==, 0);
	g_assert_cmpuint(lf_road_network_get_mask(net, 100, 100, LF_ROAD_KIND_NONE), ==, 0);
}

static void
test_routes(void)
{
	g_autoptr(LfRoadNetwork) net = build();
	g_autoptr(LfRoadRoute) road = NULL;
	g_autoptr(LfRoadRoute) open = NULL;
	g_autoptr(LfRoadRoute) none = NULL;
	g_autoptr(GError) error = NULL;
	gint x;
	gint y;
	guint i;
	gint nx;
	gint ny;
	gint px;
	gint py;

	/* town to town: along the road, cheap */
	road = lf_road_network_find_route(net, 100, 100, 160, 150, &error);
	g_assert_no_error(error);
	g_assert_nonnull(road);
	lf_road_route_get_point(road, 0, &x, &y);
	g_assert_cmpint(x, ==, 100);
	g_assert_cmpint(y, ==, 100);
	lf_road_route_get_point(road, lf_road_route_get_length(road) - 1, &x, &y);
	g_assert_cmpint(x, ==, 160);
	g_assert_cmpint(y, ==, 150);
	g_assert_cmpfloat(lf_road_route_get_road_share(road), >, 0.95);
	g_assert_cmpfloat(lf_road_route_get_cost(road), <=, lf_road_route_get_distance(road) * 1.25 + 1e-6);
	g_assert_cmpfloat(lf_road_route_get_distance(road), >=, hypot(60.0, 50.0) - 1e-6);
	for (i = 1; i < lf_road_route_get_length(road); i++) {
		lf_road_route_get_point(road, i - 1, &px, &py);
		lf_road_route_get_point(road, i, &nx, &ny);
		g_assert_cmpint(ABS(nx - px), <=, 1);
		g_assert_cmpint(ABS(ny - py), <=, 1);
		g_assert_false(nx == px && ny == py);
	}

	/* to open ground: the road as far as it helps, then the field at
	 * three times the price */
	open = lf_road_network_find_route(net, 100, 100, 100, 300, &error);
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_road_route_get_road_share(open), <, 1.0);
	g_assert_cmpfloat(lf_road_route_get_cost(open), >, lf_road_route_get_distance(open));
	g_assert_cmpfloat(lf_road_route_get_cost(open), <=, lf_road_route_get_distance(open) * 3.0 * 1.01 + 1e-6);

	/* the island cannot be walked to; off the map is refused */
	none = lf_road_network_find_route(net, 100, 100, 305, 105, &error);
	g_assert_null(none);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_road_network_find_route(net, 100, 100, 1000, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the nearest road */
	g_assert_true(lf_road_network_find_nearest(net, 100, 103, 5, LF_ROAD_KIND_ROAD, &x, &y));
	g_assert_cmpint(lf_road_network_get_kind(net, x, y), ==, LF_ROAD_KIND_ROAD);
	g_assert_cmpfloat(hypot((gdouble)(x - 100), (gdouble)(y - 103)), <=, 3.0);
	g_assert_false(lf_road_network_find_nearest(net, 600, 300, 10, LF_ROAD_KIND_TRACK, NULL, NULL));

	/* hand-made routes must join up */
	{
		const gint xs[3] = { 1, 2, 4 };
		const gint ys[3] = { 1, 1, 1 };
		g_autoptr(LfRoadRoute) made = NULL;

		g_assert_null(lf_road_route_new(xs, ys, NULL, 3));
		g_assert_null(lf_road_route_new(xs, ys, NULL, 0));
		made = lf_road_route_new(xs, ys, NULL, 2);
		g_assert_nonnull(made);
		g_assert_cmpfloat_with_epsilon(lf_road_route_get_distance(made), 1.0, 1e-9);
		g_assert_cmpfloat_with_epsilon(lf_road_route_get_road_share(made), 0.0, 1e-9);
	}
}

/* the painter: a straight east-west road through the pixel's centre */
static void
test_paint(void)
{
	g_autoptr(LfRoadNetwork) net = build();
	g_autofree guint8 *tile_data = NULL;
	g_autofree guint8 *tilemap = NULL;
	g_autofree gfloat *heights = NULL;
	gint px;
	gint py;
	gint x;
	gint y;
	guint painted;
	guint smoothed;
	gboolean found;

	/* a pixel whose road runs straight east-west */
	found = FALSE;
	px = 0;
	py = 0;
	for (y = 0; y < H && !found; y++) {
		for (x = 0; x < W && !found; x++) {
			if (lf_road_network_get_mask(net, x, y, LF_ROAD_KIND_ROAD) == (LF_ROAD_DIR_E | LF_ROAD_DIR_W) &&
			    lf_road_network_get_mask(net, x, y, LF_ROAD_KIND_TRACK) == 0 &&
			    lf_road_network_get_mask(net, x - 1, y, LF_ROAD_KIND_ROAD) != 0) {
				px = x;
				py = y;
				found = TRUE;
			}
		}
	}
	g_assert_true(found);

	tile_data = g_new(guint8, 129 * 129);
	memset(tile_data, LF_TERRAIN_TILE_GRASS, 129 * 129);
	tilemap = g_new0(guint8, 128 * 128);
	painted = lf_road_network_paint(net, px, py, tile_data, tilemap, FALSE, 0, 0, 0, 0);
	g_assert_cmpuint(painted, ==, 2 * 128);
	/* two rows of record 46 turned east-west, the north row flipped */
	for (x = 0; x < 128; x++) {
		g_assert_cmpuint(tilemap[63 * 128 + x], ==, 46 | LF_TERRAIN_TILE_ROTATE_BIT);
		g_assert_cmpuint(tilemap[64 * 128 + x], ==, 46 | LF_TERRAIN_TILE_ROTATE_BIT | LF_TERRAIN_TILE_FLIP_BIT);
	}
	g_assert_cmpuint(tilemap[10 * 128 + 10], ==, 0);
	/* a location's own tiles are left alone */
	memset(tilemap, 0, 128 * 128);
	tilemap[63 * 128 + 5] = 7;
	painted = lf_road_network_paint(net, px, py, tile_data, tilemap, FALSE, 0, 0, 0, 0);
	g_assert_cmpuint(painted, ==, 2 * 128 - 1);
	g_assert_cmpuint(tilemap[63 * 128 + 5], ==, 7);
	/* a pixel without paths paints nothing */
	memset(tilemap, 0, 128 * 128);
	g_assert_cmpuint(lf_road_network_paint(net, 600, 300, tile_data, tilemap, FALSE, 0, 0, 0, 0), ==, 0);

	/* the smoother levels a spike under the road, and nothing else */
	memset(tilemap, 0, 128 * 128);
	(void)lf_road_network_paint(net, px, py, tile_data, tilemap, FALSE, 0, 0, 0, 0);
	heights = g_new0(gfloat, 129 * 129);
	heights[64 * 129 + 40] = 1.0f;
	heights[10 * 129 + 10] = 1.0f;
	smoothed = lf_road_network_smooth(heights, tilemap, FALSE, 0, 0, 0, 0);
	g_assert_cmpuint(smoothed, >, 0);
	g_assert_cmpfloat(heights[64 * 129 + 40], <, 1.0f);
	g_assert_cmpfloat(heights[10 * 129 + 10], ==, 1.0f);
	/* inside the location rect nothing moves */
	memset(heights, 0, sizeof(gfloat) * 129 * 129);
	heights[64 * 129 + 40] = 1.0f;
	(void)lf_road_network_smooth(heights, tilemap, TRUE, 30.0f, 50.0f, 50.0f, 70.0f);
	g_assert_cmpfloat(heights[64 * 129 + 40], ==, 1.0f);
}

/* the cache: built and written once, then read back; a broken file is
 * rebuilt */
static void
test_cache(void)
{
	LfTsWorld world;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *woods_path = NULL;
	g_autofree gchar *cache = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *name = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfRoadNetwork) first = NULL;
	g_autoptr(LfRoadNetwork) second = NULL;
	g_autoptr(LfRoadNetwork) third = NULL;
	g_autoptr(GBytes) m1 = NULL;
	g_autoptr(GBytes) m2 = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&world);
	maps_path = g_build_filename(world.arena2, "MAPS.BSA", NULL);
	woods_path = g_build_filename(world.arena2, "WOODS.WLD", NULL);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	cache = g_build_filename(world.root, "cache", NULL);

	first = lf_road_network_load_cached(maps, woods, cache, &error);
	g_assert_no_error(error);
	g_assert_false(lf_road_network_get_from_cache(first));
	name = g_strdup_printf("roads-%s.bin", lf_road_network_get_key(first));
	file = g_build_filename(cache, name, NULL);
	g_assert_true(g_file_test(file, G_FILE_TEST_EXISTS));

	second = lf_road_network_load_cached(maps, woods, cache, &error);
	g_assert_no_error(error);
	g_assert_true(lf_road_network_get_from_cache(second));
	m1 = lf_road_network_save_masks(first);
	m2 = lf_road_network_save_masks(second);
	g_assert_true(g_bytes_equal(m1, m2));

	/* a broken cache is built again */
	g_assert_true(g_file_set_contents(file, "LFRD broken", -1, NULL));
	third = lf_road_network_load_cached(maps, woods, cache, &error);
	g_assert_no_error(error);
	g_assert_false(lf_road_network_get_from_cache(third));

	/* no height map: refused */
	g_assert_null(lf_road_network_build(NULL, 0, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);

	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/roads/determinism", test_determinism);
	g_test_add_func("/roads/connectivity", test_connectivity);
	g_test_add_func("/roads/routes", test_routes);
	g_test_add_func("/roads/paint", test_paint);
	g_test_add_func("/roads/cache", test_cache);
	return g_test_run();
}
