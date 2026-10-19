/*
 * test-terrain-rivers.c - cut roads and river beds in the landforms (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a hillside of 129 x 129 heights sloping east with a road tile run
 * across it; the samples beside the road take the road's height halfway, the
 * road's corners, the far hillside and the location rectangle stay, a map with
 * no road changes nothing; the option exists and defaults off.
 */

#include <librefall.h>

#include <string.h>

#include "world/lf-terrain-rivers-private.h"

#define HD (129)
#define TD (128)

static void
test_cut_roads(void)
{
	g_autofree gfloat *heights = g_new(gfloat, HD * HD);
	g_autofree gfloat *before = NULL;
	g_autofree guint8 *tiles = g_new0(guint8, TD * TD);
	guint changed;
	gint x;
	gint y;

	/* a hillside rising 1 metre per sample to the east */
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = (gfloat)x;
	/* a road two tiles wide running north to south at x = 60, 61 */
	for (y = 0; y < TD; y++)
		tiles[y * TD + 60] = tiles[y * TD + 61] = 46;
	before = g_memdup2(heights, HD * HD * sizeof(gfloat));

	changed = lf_terrain_cut_roads(heights, tiles, FALSE, 0, 0, 0, 0);
	g_assert_cmpuint(changed, >, 0);
	/* the road's corners (x = 60 .. 62) did not move */
	for (y = 0; y < HD; y++)
		for (x = 60; x <= 62; x++)
			g_assert_cmpfloat(heights[y * HD + x], ==, before[y * HD + x]);
	/* the samples beside it took half the way to the road's height: west side up, east side down */
	g_assert_cmpfloat_with_epsilon(heights[50 * HD + 59], 59.0f * 0.5f + 60.0f * 0.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(heights[50 * HD + 63], 63.0f * 0.5f + 62.0f * 0.5f, 1e-4f);
	/* the hillside further away is untouched */
	g_assert_cmpfloat(heights[50 * HD + 40], ==, before[50 * HD + 40]);
	g_assert_cmpfloat(heights[50 * HD + 100], ==, before[50 * HD + 100]);
	/* a second pass moves the bank again (the bench widens by repetition only) */
	g_assert_cmpuint(lf_terrain_cut_roads(heights, tiles, FALSE, 0, 0, 0, 0), >, 0);
}

static void
test_no_road_no_change(void)
{
	g_autofree gfloat *heights = g_new(gfloat, HD * HD);
	g_autofree gfloat *before = NULL;
	g_autofree guint8 *tiles = g_new0(guint8, TD * TD);
	gint i;

	for (i = 0; i < HD * HD; i++)
		heights[i] = (gfloat)(i % 7);
	before = g_memdup2(heights, HD * HD * sizeof(gfloat));
	memset(tiles, 3, TD * TD);       /* every tile some other record */
	g_assert_cmpuint(lf_terrain_cut_roads(heights, tiles, FALSE, 0, 0, 0, 0), ==, 0);
	g_assert_cmpint(memcmp(heights, before, HD * HD * sizeof(gfloat)), ==, 0);
}

static void
test_location_is_kept(void)
{
	g_autofree gfloat *heights = g_new(gfloat, HD * HD);
	g_autofree gfloat *before = NULL;
	g_autofree guint8 *tiles = g_new0(guint8, TD * TD);
	gint x;
	gint y;

	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = (gfloat)x;
	for (y = 0; y < TD; y++)
		tiles[y * TD + 60] = 46;
	before = g_memdup2(heights, HD * HD * sizeof(gfloat));
	/* a location's rectangle (the flattened town) covers rows 40 .. 80 across the road */
	lf_terrain_cut_roads(heights, tiles, TRUE, 50.0f, 70.0f, 40.0f, 80.0f);
	g_assert_cmpfloat(heights[60 * HD + 59], ==, before[60 * HD + 59]);
	g_assert_cmpfloat(heights[60 * HD + 62], ==, before[60 * HD + 62]);
	/* outside it the bench is cut */
	g_assert_cmpfloat(heights[10 * HD + 59], !=, before[10 * HD + 59]);
}

/* gaps G8: a stream through a pixel from north to south and on to the east
 * lays water corners along the middle and the eastern half-line, lowers the
 * bed, and leaves the location rectangle and the far corners alone */
static void
test_streams_paint(void)
{
	g_autofree guint8 *masks = g_new0(guint8, (gsize)LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	g_autofree guint8 *tile_data = g_new(guint8, HD * HD);
	g_autofree gfloat *heights = g_new0(gfloat, HD * HD);
	guint painted;

	memset(tile_data, LF_TERRAIN_TILE_GRASS, HD * HD);
	masks[10 * LF_MAP_PIXEL_WIDTH + 20] = LF_ROAD_DIR_N | LF_ROAD_DIR_E;
	painted = lf_terrain_streams_paint(masks, 20, 10, tile_data, heights, 0.01f, TRUE,
	                                   0.0f, 10.0f, 0.0f, 10.0f);
	g_assert_cmpuint(painted, >, 0);
	/* north: the middle column from the centre to the north edge */
	g_assert_cmpuint(tile_data[120 * HD + 64], ==, LF_TERRAIN_TILE_WATER);
	g_assert_cmpuint(tile_data[128 * HD + 64], ==, LF_TERRAIN_TILE_WATER);
	g_assert_cmpfloat(heights[120 * HD + 64], <, 0.0f);
	/* east: the middle row to the east edge */
	g_assert_cmpuint(tile_data[64 * HD + 128], ==, LF_TERRAIN_TILE_WATER);
	/* no stream to the south or the west */
	g_assert_cmpuint(tile_data[10 * HD + 64], ==, LF_TERRAIN_TILE_GRASS);
	g_assert_cmpuint(tile_data[64 * HD + 10], ==, LF_TERRAIN_TILE_GRASS);
	g_assert_cmpfloat(heights[10 * HD + 64], ==, 0.0f);
	/* far from the lines: dry */
	g_assert_cmpuint(tile_data[100 * HD + 100], ==, LF_TERRAIN_TILE_GRASS);
	/* a pixel without a stream, and one off the map */
	g_assert_cmpuint(lf_terrain_streams_paint(masks, 21, 10, tile_data, NULL, 0.01f, FALSE,
	                                          0, 0, 0, 0), ==, 0);
	g_assert_cmpuint(lf_terrain_streams_paint(masks, -1, 10, tile_data, NULL, 0.01f, FALSE,
	                                          0, 0, 0, 0), ==, 0);
}

static void
test_option(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	gdouble depth;

	depth = 5.0;
	g_object_get(config, "video-river-beds", &depth, NULL);
	g_assert_cmpfloat(depth, ==, 0.0);
	g_object_set(config, "video-river-beds", 12.0, NULL);
	g_object_get(config, "video-river-beds", &depth, NULL);
	g_assert_cmpfloat_with_epsilon(depth, 12.0, 1e-9);
	{
		gboolean streams;

		streams = TRUE;
		g_object_get(config, "travel-streams", &streams, NULL);
		g_assert_false(streams);
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/terrain-rivers/cut-roads", test_cut_roads);
	g_test_add_func("/terrain-rivers/no-road", test_no_road_no_change);
	g_test_add_func("/terrain-rivers/location", test_location_is_kept);
	g_test_add_func("/terrain-rivers/option", test_option);
	g_test_add_func("/terrain-rivers/streams-paint", test_streams_paint);
	return g_test_run();
}
