/*
 * test-wod-rivers.c - World of Daggerfall's rivers and the bridges over them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wod-bridges unit (hermetic): LfWodRivers on synthetic river masks
 * and synthetic bridge placements (a span prefab measured by hand, a
 * chain of two parts): the white pixels' lines smoothed (a staircase no
 * longer steps through its corners, the ends kept), a crossing moved to
 * pass under the span's middle square to it, a crossing already there
 * left, a river along a span laid under it, a river past a span's end
 * and a river ending short of one routed under it, a bridge with no
 * river left dry; the paint seamless across pixel edges and the same
 * every build; the corridors levelled to their level and blended back,
 * the lower level where two meet, a town left alone, a part running into
 * a town left out; and on the synthetic overworld of fixtures/
 * lf-test-world, a bridge's pixel and its neighbours sampled: the deck's
 * foot on the levelled ground, no ground over it, the shared edges equal.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-world.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-wod-rivers-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>

#define HD  (LF_TERRAIN_HEIGHTMAP_DIM)
#define TD  (LF_TERRAIN_TILE_DATA_DIM)
#define MW  (LF_MAP_PIXEL_WIDTH)
#define MH  (LF_MAP_PIXEL_HEIGHT)

/* N NE E SE S SW W NW, map y growing south */
static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
static const guint8 BIT[8] = {
	LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
	LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW
};

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

/* links pixel (@x, @y) to its neighbour @d, both ways */
static void
join(
	guint8 *masks,
	gint    x,
	gint    y,
	guint   d
){
	masks[(gsize)y * MW + x] |= BIT[d];
	masks[(gsize)(y + DY[d]) * MW + (x + DX[d])] |= BIT[(d + 4) % 8];
}

/* a river down column @x from row @y0 to row @y1 */
static void
column(
	guint8 *masks,
	gint    x,
	gint    y0,
	gint    y1
){
	gint y;

	for (y = y0; y < y1; y++)
		join(masks, x, y, 4);
}

/* a river along row @y from column @x0 to column @x1 */
static void
row(
	guint8 *masks,
	gint    y,
	gint    x0,
	gint    x1
){
	gint x;

	for (x = x0; x < x1; x++)
		join(masks, x, y, 2);
}

/* world samples of pixel (@mx, @my)'s sample (@x, @y) */
static gdouble
wx(
	gint    mx,
	gdouble x
){
	return (gdouble)mx * 128.0 + x;
}

static gdouble
wy(
	gint    my,
	gdouble y
){
	return (gdouble)(MH - my) * 128.0 + y;
}

/* a span prefab, measured by hand: 4 x 193 cells (x -2 .. 1, y -95 .. 97),
 * the long thin shape of WOD_WoodenBridge_04 */
static void
span_extent(
	LfWodLocations *index,
	const gchar    *prefab,
	gint            half
){
	g_autofree guint8 *mask = NULL;
	gint h;

	h = half * 2 + 1;
	mask = g_malloc((gsize)4 * (gsize)h);
	memset(mask, 1, (gsize)4 * (gsize)h);
	lf_wod_locations_set_extent(index, prefab, -2, -half, 4, h, mask);
}

/* an index with the span prefab and @csv's bridge rows */
static LfWodLocations *
bridges_index(const gchar *csv)
{
	g_autoptr(GError) error = NULL;
	LfWodLocations *index;

	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Span",
		"<locationPrefab><height>128</height><width>8</width></locationPrefab>", -1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_wod_locations_add_placements(index, "Bridges.csv", csv, -1, NULL, &error));
	g_assert_no_error(error);
	(void)lf_wod_locations_get_placement_count(index);
	span_extent(index, "Span", 96);
	return index;
}

/* the bridge of the network built from @masks and @index's only bridge */
static const LfWodBridge *
only_bridge(LfWodRivers *rivers)
{
	g_assert_cmpuint(lf_wod_rivers_get_bridge_count(rivers), ==, 1);
	return lf_wod_rivers_get_bridge(rivers, 0);
}

/* pixel (@mx, @my) painted onto grass, with a flat height field */
static guint8 *
painted(
	LfWodRivers *rivers,
	gint         mx,
	gint         my,
	gfloat     **heights
){
	guint8 *tiles;

	tiles = g_malloc((gsize)TD * TD);
	memset(tiles, LF_TERRAIN_TILE_GRASS, (gsize)TD * TD);
	*heights = g_new0(gfloat, (gsize)HD * HD);
	(void)lf_wod_rivers_paint(rivers, mx, my, tiles, *heights, 0.01f, FALSE, 0.0f, 0.0f, 0.0f, 0.0f);
	return tiles;
}

static gboolean
wet(
	const guint8 *tiles,
	gint          x,
	gint          y
){
	return tiles[(gsize)y * TD + x] == LF_TERRAIN_TILE_WATER;
}

/* ------------------------------------------------------------------ */
/* the lines                                                          */
/* ------------------------------------------------------------------ */

/* a staircase of white pixels (east, north, east, north, east) curves
 * instead of stepping through its corners; its ends stay put */
static void
test_smoothing(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autofree guint8 *tiles = NULL;
	g_autofree gfloat *heights = NULL;
	gdouble d;
	gint x;
	gint y;
	guint water;

	masks = g_malloc0((gsize)MW * MH);
	join(masks, 20, 30, 2);
	join(masks, 21, 30, 0);
	join(masks, 21, 29, 2);
	join(masks, 22, 29, 0);
	join(masks, 22, 28, 2);
	rivers = lf_wod_rivers_new(masks, NULL);
	g_assert_cmpuint(lf_wod_rivers_get_line_count(rivers), ==, 1);
	g_assert_cmpuint(lf_wod_rivers_get_segment_count(rivers), >, 20);
	g_assert_cmpuint(lf_wod_rivers_get_bridge_count(rivers), ==, 0);

	/* the ends: the first and last pixels' middles */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(20, 64), wy(30, 64)), <, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(23, 64), wy(28, 64)), <, 1e-6);
	/* the corners are cut: the river passes well inside the corner
	 * pixels' middles, and through the edges between them */
	d = lf_wod_rivers_distance(rivers, wx(21, 64), wy(29, 64));
	g_test_message("the corner pixel (21, 29)'s middle is %.1f samples off the river", d);
	g_assert_cmpfloat(d, >, 8.0);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(21, 64), wy(30, 128)), <, 2.0);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(22, 0), wy(29, 64)), <, 2.0);

	/* painted: the corner pixel holds water, but not at its middle */
	tiles = painted(rivers, 21, 29, &heights);
	g_assert_false(wet(tiles, 64, 64));
	water = 0;
	for (y = 0; y < TD; y++)
		for (x = 0; x < TD; x++)
			if (wet(tiles, x, y))
				water++;
	g_assert_cmpuint(water, >, 128);
	/* the bed is lowered under the water */
	g_assert_cmpfloat(heights[0], ==, 0.0f);
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			if (wet(tiles, x, y))
				g_assert_cmpfloat(heights[(gsize)y * HD + x], <, 0.0f);
}

/* ------------------------------------------------------------------ */
/* the bridges                                                        */
/* ------------------------------------------------------------------ */

/* a span turned 90 degrees (east-west) 13 samples west of a north-south
 * river: the river is moved under its middle, square to it; far up and
 * down stream it runs where it did */
static void
test_crossing(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autofree guint8 *tiles = NULL;
	g_autofree gfloat *heights = NULL;
	const LfWodBridge *b;
	gint y;

	masks = g_malloc0((gsize)MW * MH);
	column(masks, 10, 5, 16);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,90,10,10,51,64\n");
	rivers = lf_wod_rivers_new(masks, index);
	b = only_bridge(rivers);
	g_assert_cmpint(b->kind, ==, LF_WOD_BRIDGE_CROSSING);
	g_assert_true(b->rerouted);
	g_assert_cmpfloat_with_epsilon(b->moved, 13.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(b->ux, 1.0, 1e-9);
	g_assert_cmpfloat(fabs(b->uy), <, 1e-9);
	g_assert_cmpfloat(b->a0, ==, -96.0);
	g_assert_cmpfloat(b->a1, ==, 97.0);

	/* under the middle, north-south (square to the span), the deck's
	 * width and more */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx, b->cy), <, 1e-6);
	for (y = -5; y <= 5; y++)
		g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx, b->cy + (gdouble)y), <, 1e-6);
	/* the old crossing is dry now; far away the course is the same */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(10, 64), wy(10, 64)), >, 10.0);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(10, 64), wy(6, 64)), <, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(10, 64), wy(14, 64)), <, 1e-6);

	tiles = painted(rivers, 10, 10, &heights);
	g_assert_true(wet(tiles, 51, 64));
	g_assert_true(wet(tiles, 51, 60));
	g_assert_true(wet(tiles, 51, 68));
	g_assert_false(wet(tiles, 64, 64));
	g_assert_false(wet(tiles, 56, 64));
}

/* a crossing already under the middle and square to the span is left */
static void
test_crossing_left(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	const LfWodBridge *b;

	masks = g_malloc0((gsize)MW * MH);
	column(masks, 10, 5, 16);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,90,10,10,64,64\n");
	rivers = lf_wod_rivers_new(masks, index);
	b = only_bridge(rivers);
	g_assert_cmpint(b->kind, ==, LF_WOD_BRIDGE_CROSSING);
	g_assert_false(b->rerouted);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx, b->cy), <, 1e-6);
}

/* a river running along a span 6 samples off its axis is laid under it
 * over the span, and back on its course past its ends */
static void
test_along(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autofree guint8 *tiles = NULL;
	g_autofree gfloat *heights = NULL;
	const LfWodBridge *b;
	gint a;
	gint y;

	masks = g_malloc0((gsize)MW * MH);
	column(masks, 10, 5, 16);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,,10,10,70,40\n");
	rivers = lf_wod_rivers_new(masks, index);
	b = only_bridge(rivers);
	g_assert_cmpint(b->kind, ==, LF_WOD_BRIDGE_ALONG);
	g_assert_true(b->rerouted);
	/* the whole span over water (within the painter's half width) */
	for (a = -92; a <= 92; a += 4)
		g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx, b->cy + (gdouble)a), <,
		                  (gdouble)LF_TERRAIN_STREAM_HALF_WIDTH);
	/* back where it was two pixels away */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(10, 64), wy(7, 64)), <, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(10, 64), wy(13, 64)), <, 1e-6);

	tiles = painted(rivers, 10, 10, &heights);
	for (y = 0; y <= 100; y += 10)
		g_assert_true(wet(tiles, 70, y));
}

/* a span whose pixel has no river, the river in the pixel north running
 * east-west 109 samples past the span's north end: routed under it */
static void
test_implied(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	const LfWodBridge *b;

	masks = g_malloc0((gsize)MW * MH);
	row(masks, 9, 4, 17);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,,10,10,64,83\n");
	rivers = lf_wod_rivers_new(masks, index);
	b = only_bridge(rivers);
	g_assert_cmpint(b->kind, ==, LF_WOD_BRIDGE_IMPLIED);
	g_assert_true(b->rerouted);
	g_assert_cmpfloat_with_epsilon(b->moved, 109.0, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx, b->cy), <, 1e-6);
	/* east-west under it */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx - 4.0, b->cy), <, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, b->cx + 4.0, b->cy), <, 1e-6);
	/* the row as it was far from it */
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(5, 64), wy(9, 64)), <, 1e-6);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(16, 64), wy(9, 64)), <, 1e-6);
}

/* two rivers ending a pixel either side of a span, heading for it (a gap
 * in the climate map): joined under its middle; a span with no river in
 * reach stays dry */
static void
test_gap_and_dry(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	const LfWodBridge *gap;
	const LfWodBridge *dry;
	gdouble t;

	masks = g_malloc0((gsize)MW * MH);
	column(masks, 30, 4, 9);
	column(masks, 30, 11, 16);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,90,30,10,64,64\n"
	                      "WOD_Bridge,3,Span,90,60,60,64,64\n");
	rivers = lf_wod_rivers_new(masks, index);
	g_assert_cmpuint(lf_wod_rivers_get_bridge_count(rivers), ==, 2);
	gap = lf_wod_rivers_get_bridge(rivers, 0);
	dry = lf_wod_rivers_get_bridge(rivers, 1);
	g_assert_cmpint(gap->map_x, ==, 30);
	g_assert_cmpint(gap->kind, ==, LF_WOD_BRIDGE_IMPLIED);
	g_assert_true(gap->rerouted);
	/* the two dead ends and the joining line */
	g_assert_cmpuint(lf_wod_rivers_get_line_count(rivers), ==, 3);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, gap->cx, gap->cy), <, 1e-6);
	/* the gap closed all the way: every point between the two ends */
	for (t = 0.0; t <= 1.0; t += 0.0625)
		g_assert_cmpfloat(lf_wod_rivers_distance(rivers, wx(30, 64), wy(11, 64) + t * 256.0), <, 3.0);

	g_assert_cmpint(dry->kind, ==, LF_WOD_BRIDGE_DRY);
	g_assert_false(dry->rerouted);
	g_assert_cmpfloat(lf_wod_rivers_distance(rivers, dry->cx, dry->cy), ==, G_MAXDOUBLE);
	/* a placement that is no span (as wide as long) is no bridge */
	{
		g_autoptr(LfWodLocations) tower = NULL;
		g_autoptr(LfWodRivers) none = NULL;
		g_autoptr(GError) error = NULL;

		tower = lf_wod_locations_new();
		g_assert_true(lf_wod_locations_add_prefab(tower, "Tower",
			"<locationPrefab><height>3</height><width>3</width></locationPrefab>", -1, &error));
		g_assert_true(lf_wod_locations_add_placements(tower, "Bridges.csv",
			"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\nTower,3,Tower,0,30,10,64,64\n",
			-1, NULL, &error));
		g_assert_no_error(error);
		none = lf_wod_rivers_new(masks, tower);
		g_assert_cmpuint(lf_wod_rivers_get_bridge_count(none), ==, 0);
	}
}

/* the implied river's detour crosses pixel edges: both sides of each
 * edge paint the same water and lower the same bed; the network and its
 * paint are the same every time it is built */
static void
test_seams_and_determinism(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) first = NULL;
	g_autoptr(LfWodRivers) second = NULL;
	gdouble seg_a[4 * 256];
	gdouble seg_b[4 * 256];
	guint na;
	guint nb;
	gint px;
	gint py;
	guint edges;

	masks = g_malloc0((gsize)MW * MH);
	row(masks, 9, 4, 17);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,45,10,10,40,40\n");
	first = lf_wod_rivers_new(masks, index);
	second = lf_wod_rivers_new(masks, index);
	g_assert_cmpint(only_bridge(first)->kind, ==, LF_WOD_BRIDGE_IMPLIED);
	g_assert_cmpuint(lf_wod_rivers_get_segment_count(first), ==, lf_wod_rivers_get_segment_count(second));

	edges = 0;
	for (py = 8; py <= 11; py++) {
		for (px = 7; px <= 13; px++) {
			g_autofree guint8 *tiles = NULL;
			g_autofree gfloat *heights = NULL;
			g_autofree guint8 *again = NULL;
			g_autofree gfloat *again_h = NULL;
			g_autofree guint8 *east = NULL;
			g_autofree gfloat *east_h = NULL;
			g_autofree guint8 *south = NULL;
			g_autofree gfloat *south_h = NULL;
			gint k;

			/* the same network built twice: the same segments and paint */
			na = lf_wod_rivers_collect_segments(first, px, py, 40.0, seg_a, 256);
			nb = lf_wod_rivers_collect_segments(second, px, py, 40.0, seg_b, 256);
			g_assert_cmpuint(na, ==, nb);
			g_assert_cmpmem(seg_a, na * 4 * sizeof(gdouble), seg_b, nb * 4 * sizeof(gdouble));
			tiles = painted(first, px, py, &heights);
			again = painted(second, px, py, &again_h);
			g_assert_cmpmem(tiles, TD * TD, again, TD * TD);
			g_assert_cmpmem(heights, HD * HD * sizeof(gfloat), again_h, HD * HD * sizeof(gfloat));

			/* the east edge: column 128 here, column 0 there; the south
			 * edge: row 0 here, row 128 of the pixel south */
			east = painted(first, px + 1, py, &east_h);
			south = painted(first, px, py + 1, &south_h);
			for (k = 0; k < TD; k++) {
				g_assert_cmpint(wet(tiles, TD - 1, k), ==, wet(east, 0, k));
				g_assert_cmpint(wet(tiles, k, 0), ==, wet(south, k, TD - 1));
				g_assert_cmpfloat(heights[(gsize)k * HD + HD - 1], ==, east_h[(gsize)k * HD]);
				g_assert_cmpfloat(heights[k], ==, south_h[(gsize)(HD - 1) * HD + k]);
				if (wet(tiles, TD - 1, k) || wet(tiles, k, 0))
					edges++;
			}
		}
	}
	g_test_message("%u wet edge corners compared", edges);
	g_assert_cmpuint(edges, >, 0);
}

/* ------------------------------------------------------------------ */
/* the corridors                                                      */
/* ------------------------------------------------------------------ */

/* ground rising east and north: one function of the world sample, so two
 * pixels share their edge samples */
static gfloat
slope_at(
	gdouble x,
	gdouble y
){
	return (gfloat)(0.05 + (x - 1200.0) * 1e-5 + (y - 61000.0) * 4e-6);
}

static gfloat *
slope_heights(
	gint mx,
	gint my
){
	gfloat *h;
	gint x;
	gint y;

	h = g_new(gfloat, (gsize)HD * HD);
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			h[(gsize)y * HD + x] = slope_at(wx(mx, x), wy(my, y));
	return h;
}

typedef struct {
	gfloat  levels[4];
	guint32 kept[4];
	guint   asked;
} Plans;

static gboolean
fixed_plan(
	gpointer           user_data,
	const LfWodBridge *bridge,
	LfWodBridgePlan   *plan
){
	Plans *plans = user_data;

	plans->asked++;
	plan->level = plans->levels[MIN(bridge->placement, 3u)];
	plan->kept = plans->kept[MIN(bridge->placement, 3u)];
	return TRUE;
}

/* a span north-south near the north edge of pixel (10, 10), into (10, 9):
 * its corridor at its level in both pixels, the band blending back, the
 * shared edge the same; a town's rectangle left alone */
static void
test_corridor(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autofree gfloat *south = NULL;
	g_autofree gfloat *north = NULL;
	g_autofree gfloat *before = NULL;
	const LfWodBridge *b;
	LfTerrainRect town;
	Plans plans;
	gfloat level;
	gint x;
	gint y;

	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,,10,10,64,100\n");
	rivers = lf_wod_rivers_new(NULL, index);
	b = only_bridge(rivers);
	g_assert_cmpint(b->kind, ==, LF_WOD_BRIDGE_DRY);
	g_assert_cmpuint(b->n_parts, ==, 1);

	/* the level: the median along the span inside its own pixel (along
	 * -96 .. 28: the 62nd of 125, -34) */
	south = slope_heights(10, 10);
	level = lf_wod_rivers_bridge_level(b, lf_wod_rivers_all_parts(b), south);
	g_assert_cmpfloat_with_epsilon(level, slope_at(b->cx, b->cy - 34.0), 1e-6);

	north = slope_heights(10, 9);
	before = (gfloat *)g_memdup2(south, sizeof(gfloat) * HD * HD);
	memset(&plans, 0, sizeof(plans));
	plans.levels[0] = level;
	plans.kept[0] = lf_wod_rivers_all_parts(b);
	/* a town in the south pixel's south-west, partly over the band */
	town.x_min = 40.0f;
	town.x_max = 60.0f;
	town.y_min = 2.0f;
	town.y_max = 20.0f;
	g_assert_cmpuint(lf_wod_rivers_shape_bridges(rivers, 10, 10, south, NULL, &town, fixed_plan, &plans, NULL,
	                                             NULL), ==, 1);
	g_assert_cmpuint(lf_wod_rivers_shape_bridges(rivers, 10, 9, north, NULL, NULL, fixed_plan, &plans, NULL,
	                                             NULL), ==, 1);
	g_assert_cmpuint(plans.asked, ==, 2);

	/* the corridor: x 62 .. 66, y 100 - 96 = 4 .. 100 + 97 = 197 (north
	 * pixel's 69) */
	for (y = 21; y < HD; y++)
		for (x = 62; x <= 66; x++)
			g_assert_cmpfloat(south[(gsize)y * HD + x], ==, level);
	for (y = 0; y <= 69; y++)
		for (x = 62; x <= 66; x++)
			g_assert_cmpfloat(north[(gsize)y * HD + x], ==, level);
	/* the band: part way back 8 samples out, untouched 16 out and more */
	x = 66 + 8;
	g_assert_cmpfloat(south[(gsize)100 * HD + x], !=, before[(gsize)100 * HD + x]);
	g_assert_cmpfloat(fabsf(south[(gsize)100 * HD + x] - level), <,
	                  fabsf(before[(gsize)100 * HD + x] - level));
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			if (x >= 66 + 16 || x <= 62 - 16 || y <= 4 - 16)
				g_assert_cmpfloat(south[(gsize)y * HD + x], ==, before[(gsize)y * HD + x]);
	/* the town untouched */
	for (y = 2; y <= 20; y++)
		for (x = 40; x <= 60; x++)
			g_assert_cmpfloat(south[(gsize)y * HD + x], ==, before[(gsize)y * HD + x]);
	/* the shared edge the same on both sides */
	for (x = 0; x < HD; x++)
		g_assert_cmpfloat(south[(gsize)(HD - 1) * HD + x], ==, north[x]);
}

/* two spans crossing at different levels: the lower one's level where
 * they meet (the higher one's foot over it, never the lower one's under
 * the ground); a river under a span keeps its bed, at most 3 m down */
static void
test_corridors_meet(void)
{
	g_autofree guint8 *masks = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autofree gfloat *h = NULL;
	Plans plans;
	gfloat metre;
	gint y;

	/* a river east-west along row 60 of the pixel (64 - 4 = 60 is off the
	 * spans' middles so neither is rerouted onto it) */
	masks = g_malloc0((gsize)MW * MH);
	row(masks, 10, 2, 9);
	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,,20,20,64,64\n"
	                      "WOD_Bridge,3,Span,90,20,20,64,64\n");
	rivers = lf_wod_rivers_new(masks, index);
	g_assert_cmpuint(lf_wod_rivers_get_bridge_count(rivers), ==, 2);
	metre = 1.0f / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	h = g_new(gfloat, (gsize)HD * HD);
	for (y = 0; y < HD * HD; y++)
		h[y] = 0.2f;
	memset(&plans, 0, sizeof(plans));
	plans.levels[0] = 0.2f + 10.0f * metre;
	plans.levels[1] = 0.2f - 5.0f * metre;
	plans.kept[0] = plans.kept[1] = 1;
	(void)lf_wod_rivers_shape_bridges(rivers, 20, 20, h, NULL, NULL, fixed_plan, &plans, NULL, NULL);
	/* the meeting: the lower level */
	g_assert_cmpfloat(h[(gsize)64 * HD + 64], ==, plans.levels[1]);
	/* along the north-south span away from the meeting: its own level */
	g_assert_cmpfloat(h[(gsize)110 * HD + 64], ==, plans.levels[0]);
	g_assert_cmpfloat(h[(gsize)20 * HD + 64], ==, plans.levels[0]);
	/* along the east-west one: its own */
	g_assert_cmpfloat(h[(gsize)64 * HD + 20], ==, plans.levels[1]);

	/* the river under the raised span keeps its bed, 3 m down at most */
	{
		g_autofree guint8 *river_masks = NULL;
		g_autoptr(LfWodRivers) with_river = NULL;
		g_autoptr(LfWodLocations) one = NULL;
		gfloat level;

		river_masks = g_malloc0((gsize)MW * MH);
		row(river_masks, 30, 20, 40);
		one = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
		                    "WOD_Bridge,3,Span,,30,30,64,64\n");
		with_river = lf_wod_rivers_new(river_masks, one);
		g_assert_cmpint(only_bridge(with_river)->kind, ==, LF_WOD_BRIDGE_CROSSING);
		for (y = 0; y < HD * HD; y++)
			h[y] = 0.2f;
		memset(&plans, 0, sizeof(plans));
		level = 0.2f + 10.0f * metre;
		plans.levels[0] = level;
		plans.kept[0] = 1;
		(void)lf_wod_rivers_shape_bridges(with_river, 30, 30, h, NULL, NULL, fixed_plan, &plans, NULL, NULL);
		g_assert_cmpfloat_with_epsilon(h[(gsize)64 * HD + 64], level - 3.0f * metre, 1e-6f);
		g_assert_cmpfloat(h[(gsize)100 * HD + 64], ==, level);
	}
}

/* a chain of two parts: the part running into a town is left out, the
 * level is the kept part's, the skip names the left part's object */
static void
test_parts(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *h = NULL;
	const LfWodBridge *b;
	gdouble a0[4];
	gdouble a1[4];
	guint part[4];
	guint32 kept;
	gfloat level;

	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Piece",
		"<locationPrefab><height>1</height><width>1</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_prefab(index, "Chain",
		"<locationPrefab><height>64</height><width>8</width>"
		"<object><type>2</type><objectID>0</objectID><name>199.19</name>"
		"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
		"<object><type>3</type><objectID>1</objectID><name>Piece</name>"
		"<posX>0</posX><posY>0</posY><posZ>-102.4</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
		"<object><type>3</type><objectID>2</objectID><name>Piece</name>"
		"<posX>0</posX><posY>0</posY><posZ>102.4</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
		"</locationPrefab>", -1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_wod_locations_add_placements(index, "Bridges.csv",
		"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\nWOD_Bridge,3,Chain,,40,40,64,64\n",
		-1, NULL, &error));
	g_assert_no_error(error);
	(void)lf_wod_locations_get_placement_count(index);
	/* unmeasured parts: no parts */
	g_assert_cmpuint(lf_wod_locations_get_span_parts(index, "Chain", a0, a1, part, 4), ==, 0);
	span_extent(index, "Piece", 16);
	span_extent(index, "Chain", 32);
	g_assert_cmpuint(lf_wod_locations_get_span_parts(index, "Chain", a0, a1, part, 4), ==, 2);
	g_assert_cmpfloat_with_epsilon(a0[0], -16.0 - 16.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(a1[1], 16.0 + 17.0, 1e-6);
	g_assert_cmpuint(part[0], ==, 1);
	g_assert_cmpuint(part[1], ==, 2);
	g_assert_cmpuint(lf_wod_locations_get_span_parts(index, "Chain", a0, a1, part, 1), ==, 0);

	rivers = lf_wod_rivers_new(NULL, index);
	b = only_bridge(rivers);
	g_assert_cmpuint(b->n_parts, ==, 2);
	g_assert_cmpuint(lf_wod_rivers_all_parts(b), ==, 3);
	/* no towns: both kept */
	g_assert_cmpuint(lf_wod_rivers_bridge_kept(b, NULL, NULL), ==, 3);
	g_assert_cmpuint(lf_wod_rivers_bridge_skip(b, 3), ==, 0);
	kept = 1;
	g_assert_cmpuint(lf_wod_rivers_bridge_skip(b, kept), ==, 1u << 2);
	/* the level of the kept (south) part: the median of its samples
	 * (along -32 .. 1: the 17th of 34, -15) */
	h = slope_heights(40, 40);
	level = lf_wod_rivers_bridge_level(b, kept, h);
	g_assert_cmpfloat(level, <, slope_at(b->cx, b->cy));
	g_assert_cmpfloat_with_epsilon(level, slope_at(b->cx, b->cy - 15.0), 1e-6);
	/* a sample on the left-out part is in no corridor */
	g_assert_cmpfloat(lf_wod_rivers_corridor_distance(b, kept, b->cx, b->cy + 20.0), >, 0.0);
	g_assert_cmpfloat(lf_wod_rivers_corridor_distance(b, kept, b->cx, b->cy - 20.0), ==, 0.0);
}

/* the town callback: one town in pixel (40, 40) north of the middle */
static gboolean
north_town(
	gpointer       user_data,
	gint           map_x,
	gint           map_y,
	LfTerrainRect *out
){
	(void)user_data;
	if (map_x != 40 || map_y != 40)
		return FALSE;
	out->x_min = 56.0f;
	out->x_max = 72.0f;
	out->y_min = 90.0f;
	out->y_max = 120.0f;
	return TRUE;
}

static void
test_parts_town(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfWodRivers) rivers = NULL;
	g_autoptr(GError) error = NULL;
	const LfWodBridge *b;

	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Piece",
		"<locationPrefab><height>1</height><width>1</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_prefab(index, "Chain",
		"<locationPrefab><height>64</height><width>8</width>"
		"<object><type>3</type><objectID>0</objectID><name>Piece</name>"
		"<posX>0</posX><posY>0</posY><posZ>-102.4</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
		"<object><type>3</type><objectID>1</objectID><name>Piece</name>"
		"<posX>0</posX><posY>0</posY><posZ>102.4</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
		"</locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "Bridges.csv",
		"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\nWOD_Bridge,3,Chain,,40,40,64,64\n",
		-1, NULL, &error));
	g_assert_no_error(error);
	(void)lf_wod_locations_get_placement_count(index);
	span_extent(index, "Piece", 16);
	span_extent(index, "Chain", 32);
	rivers = lf_wod_rivers_new(NULL, index);
	b = only_bridge(rivers);
	g_assert_cmpuint(b->n_parts, ==, 2);
	g_assert_cmpuint(lf_wod_rivers_bridge_kept(b, north_town, NULL), ==, 1);
	g_assert_cmpuint(lf_wod_rivers_bridge_skip(b, 1), ==, 1u << 1);
}

/* ------------------------------------------------------------------ */
/* in the sampler                                                     */
/* ------------------------------------------------------------------ */

/* a span east-west across the synthetic overworld's eastward ramp (map
 * pixel (100, 100)), its east end in the pixel east: sampled, the
 * corridor stands at the bridge's level in both pixels, the deck's foot
 * (lf_wod_locations_get_ground()) on it with no ground over it, the
 * nature kept off its span, and the shared edge the same on both sides */
static void
test_sampled(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) own = NULL;
	g_autoptr(LfTerrainSample) east = NULL;
	g_autoptr(LfTerrainSample) again = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *woods_path = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree guint8 *clear = NULL;
	LfTerrainRect rect;
	const LfWodPlacement *list;
	gfloat level;
	gfloat scale;
	gfloat ground;
	guint32 skip;
	guint n;
	gint x;

	root = g_dir_make_tmp("lf-wod-rivers-XXXXXX", NULL);
	arena2 = lf_tl_make_overworld(root);
	woods_path = g_build_filename(arena2, "WOODS.WLD", NULL);
	maps_path = g_build_filename(arena2, "MAPS.BSA", NULL);
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);

	index = bridges_index("name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
	                      "WOD_Bridge,3,Span,90,100,100,64,64\n");
	sampler = lf_terrain_sampler_new(woods, maps, NULL);
	lf_terrain_sampler_set_wod_locations(sampler, index);
	own = lf_terrain_sampler_sample(sampler, 100, 100, &error);
	g_assert_no_error(error);
	east = lf_terrain_sampler_sample(sampler, 101, 100, &error);
	g_assert_no_error(error);
	g_assert_false(lf_terrain_sample_get_location_rect(own, &rect));
	g_assert_false(lf_terrain_sample_get_location_rect(east, &rect));

	/* the level recorded at the bridge's tile, nothing left out */
	g_assert_true(lf_terrain_sample_get_bridge(own, 64, 64, &level, &skip));
	g_assert_cmpuint(skip, ==, 0);
	g_assert_false(lf_terrain_sample_get_bridge(east, 64, 64, NULL, NULL));
	g_assert_false(lf_terrain_sample_get_dock_level(own, 64, 64, NULL));
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(own);
	list = lf_wod_locations_get_placements(index, 100, 100, &n);
	g_assert_cmpuint(n, ==, 1);
	ground = lf_wod_locations_get_ground(index, &list[0], own);
	g_assert_cmpfloat_with_epsilon(ground, level * scale, 1e-3f);
	g_test_message("bridge at (100, 100): level %.2f m", ground);

	/* the span (x 64 - 96 .. 64 + 97, the east pixel's 33) at the level:
	 * no ground over the deck's foot anywhere along it */
	for (x = 0; x < HD; x++)
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(own, x, 64), level, 1e-6f);
	for (x = 0; x <= 33; x++)
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(east, x, 64), level, 1e-6f);
	/* the ramp rises east: beyond the band the ground is above the level */
	g_assert_cmpfloat(lf_terrain_sample_get_height(east, 70, 64), >, level);
	/* seamless */
	for (x = 0; x < HD; x++)
		g_assert_cmpfloat(lf_terrain_sample_get_height(own, HD - 1, x), ==,
		                  lf_terrain_sample_get_height(east, 0, x));
	/* deterministic: the east pixel sampled by a new sampler */
	{
		g_autoptr(LfTerrainSampler) other = NULL;
		const gfloat *ha;
		const gfloat *hb;

		other = lf_terrain_sampler_new(woods, maps, NULL);
		lf_terrain_sampler_set_wod_locations(other, index);
		again = lf_terrain_sampler_sample(other, 101, 100, &error);
		g_assert_no_error(error);
		ha = lf_terrain_sample_get_heights(east, NULL);
		hb = lf_terrain_sample_get_heights(again, NULL);
		g_assert_cmpmem(ha, HD * HD * sizeof(gfloat), hb, HD * HD * sizeof(gfloat));
	}
	/* no nature on the span: its cells, not the footprint's turned box */
	clear = g_malloc0((gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	g_assert_true(lf_wod_locations_clearance(index, own, clear));
	g_assert_cmpuint(clear[(gsize)64 * LF_TERRAIN_TILEMAP_DIM + 10], !=, 0);
	g_assert_cmpuint(clear[(gsize)64 * LF_TERRAIN_TILEMAP_DIM + 120], !=, 0);
	g_assert_cmpuint(clear[(gsize)70 * LF_TERRAIN_TILEMAP_DIM + 64], ==, 0);
	g_assert_cmpuint(clear[(gsize)10 * LF_TERRAIN_TILEMAP_DIM + 64], ==, 0);

	g_clear_object(&sampler);
	lf_td_rm_rf(root);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/wod-rivers/lines/smoothing", test_smoothing);
	g_test_add_func("/wod-rivers/bridges/crossing", test_crossing);
	g_test_add_func("/wod-rivers/bridges/crossing-left", test_crossing_left);
	g_test_add_func("/wod-rivers/bridges/along", test_along);
	g_test_add_func("/wod-rivers/bridges/implied", test_implied);
	g_test_add_func("/wod-rivers/bridges/gap-and-dry", test_gap_and_dry);
	g_test_add_func("/wod-rivers/paint/seams-and-determinism", test_seams_and_determinism);
	g_test_add_func("/wod-rivers/corridor/level", test_corridor);
	g_test_add_func("/wod-rivers/corridor/meet", test_corridors_meet);
	g_test_add_func("/wod-rivers/corridor/parts", test_parts);
	g_test_add_func("/wod-rivers/corridor/parts-town", test_parts_town);
	g_test_add_func("/wod-rivers/sampler/bridge", test_sampled);
	return g_test_run();
}
