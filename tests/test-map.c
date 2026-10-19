/*
 * test-map.c - the one map's model, planes, floor plans, ink and held map (M10, U10.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Headless and hermetic: synthetic places, a synthetic political grid
 * and synthetic dungeon geometry (rooms, a ramp, a door, a storey over
 * another) built with lf_automap_geometry_add_triangle().  Covers the
 * tab law of every context, the place filters, the transforms between a
 * tab's plane and its sheet and between tabs, marker projection on every
 * tab, storey extraction (heights, cells, outline, ramps, doors, the
 * reveal filter, ceilings never counted), the canvas, the inked sheets
 * (world, floor plan, inked 3D, town, markers) and the held map's
 * geometry and its inverse.  No game data.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

/* --- synthetic geometry --- */

/* a level quad at @y; @up picks the winding whose normal points up */
static void
level_quad(
	LfAutomapGeometry *g,
	guint              segment,
	gfloat             x0,
	gfloat             z0,
	gfloat             x1,
	gfloat             z1,
	gfloat             y,
	gboolean           up,
	LfAutomapSurface   surface
){
	gfloat a[3] = { 0.0f, 0.0f, 0.0f };
	gfloat b[3] = { 0.0f, 0.0f, 0.0f };
	gfloat c[3] = { 0.0f, 0.0f, 0.0f };
	gfloat d[3] = { 0.0f, 0.0f, 0.0f };

	a[0] = x0; a[1] = y; a[2] = z0;
	b[0] = x0; b[1] = y; b[2] = z1;
	c[0] = x1; c[1] = y; c[2] = z1;
	d[0] = x1; d[1] = y; d[2] = z0;
	if (up) {
		g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, b, c, surface));
		g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, c, d, surface));
	} else {
		g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, c, b, surface));
		g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, d, c, surface));
	}
}

/* a vertical quad along the segment (x0, z0) - (x1, z1) */
static void
wall_quad(
	LfAutomapGeometry *g,
	guint              segment,
	gfloat             x0,
	gfloat             z0,
	gfloat             x1,
	gfloat             z1,
	gfloat             y0,
	gfloat             y1,
	LfAutomapSurface   surface
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	a[0] = x0; a[1] = y0; a[2] = z0;
	b[0] = x1; b[1] = y0; b[2] = z1;
	c[0] = x1; c[1] = y1; c[2] = z1;
	d[0] = x0; d[1] = y1; d[2] = z0;
	g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, b, c, surface));
	g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, c, d, surface));
}

/* a room: floor at @y, ceiling 3 m above, walls round it */
static guint
room(
	LfAutomapGeometry *g,
	gfloat             x0,
	gfloat             z0,
	gfloat             x1,
	gfloat             z1,
	gfloat             y
){
	guint segment;

	segment = lf_automap_geometry_new_segment(g);
	level_quad(g, segment, x0, z0, x1, z1, y, TRUE, LF_AUTOMAP_SURFACE_FLOOR);
	level_quad(g, segment, x0, z0, x1, z1, y + 3.0f, FALSE, LF_AUTOMAP_SURFACE_FLOOR);
	wall_quad(g, segment, x0, z0, x1, z0, y, y + 3.0f, LF_AUTOMAP_SURFACE_WALL);
	wall_quad(g, segment, x0, z1, x1, z1, y, y + 3.0f, LF_AUTOMAP_SURFACE_WALL);
	wall_quad(g, segment, x0, z0, x0, z1, y, y + 3.0f, LF_AUTOMAP_SURFACE_WALL);
	return segment;
}

/* a ramp along X from (x0, y0) to (x1, y1), z0 .. z1 wide */
static guint
ramp(
	LfAutomapGeometry *g,
	gfloat             x0,
	gfloat             x1,
	gfloat             y0,
	gfloat             y1,
	gfloat             z0,
	gfloat             z1
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];
	guint segment;

	segment = lf_automap_geometry_new_segment(g);
	a[0] = x0; a[1] = y0; a[2] = z0;
	b[0] = x0; b[1] = y0; b[2] = z1;
	c[0] = x1; c[1] = y1; c[2] = z1;
	d[0] = x1; d[1] = y1; d[2] = z0;
	g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, b, c, LF_AUTOMAP_SURFACE_FLOOR));
	g_assert_true(lf_automap_geometry_add_triangle(g, segment, a, c, d, LF_AUTOMAP_SURFACE_FLOOR));
	return segment;
}

typedef struct {
	LfAutomapGeometry *geometry;
	guint              room_a;
	guint              room_b;
	guint              ramp;
	guint              door;
	guint              room_c;
} Level;

/*
 * build_level:
 * Room A (0 .. 10, y 0), a ramp (10 .. 20, z 3 .. 7) up to room B
 * (20 .. 30, y 5), a door at A's east side (x 10, z 4 .. 6), and with
 * @stacked room C over A at y 7.5.
 */
static void
build_level(
	Level    *l,
	gboolean  stacked
){
	l->geometry = lf_automap_geometry_new();
	l->room_a = room(l->geometry, 0.0f, 0.0f, 10.0f, 10.0f, 0.0f);
	l->ramp = ramp(l->geometry, 10.0f, 20.0f, 0.0f, 5.0f, 3.0f, 7.0f);
	l->room_b = room(l->geometry, 20.0f, 0.0f, 30.0f, 10.0f, 5.0f);
	l->door = lf_automap_geometry_new_segment(l->geometry);
	wall_quad(l->geometry, l->door, 10.0f, 4.0f, 10.0f, 6.0f, 0.0f, 2.0f, LF_AUTOMAP_SURFACE_DOOR);
	l->room_c = G_MAXUINT;
	if (stacked)
		l->room_c = room(l->geometry, 0.0f, 0.0f, 10.0f, 10.0f, 7.5f);
}

/* --- synthetic world --- */

/* water north of row 100; region 0 west of column 500, region 1 east */
static guint8 *
build_regions(void)
{
	guint8 *grid;
	guint x;
	guint y;

	grid = g_malloc((gsize)LF_MAP_WORLD_WIDTH * LF_MAP_WORLD_HEIGHT);
	for (y = 0; y < LF_MAP_WORLD_HEIGHT; y++)
		for (x = 0; x < LF_MAP_WORLD_WIDTH; x++)
			grid[y * LF_MAP_WORLD_WIDTH + x] = y < 100 ? 255 : (x < 500 ? 0 : 1);
	return grid;
}

static const LfMapPlace test_places[] = {
	{ (gchar *)"Wayrest Test",   0, 0, 200, 300, LF_LOCATION_TYPE_TOWN_CITY, TRUE, TRUE },
	{ (gchar *)"Hidden Hamlet",  0, 1, 210, 300, LF_LOCATION_TYPE_TOWN_HAMLET, FALSE, FALSE },
	{ (gchar *)"Old Crypt",      0, 2, 260, 320, LF_LOCATION_TYPE_DUNGEON_RUIN, TRUE, FALSE },
	{ (gchar *)"The Tankard",    1, 0, 700, 300, LF_LOCATION_TYPE_TAVERN, TRUE, FALSE },
	{ (gchar *)"Shrine of Ink",  1, 1, 720, 340, LF_LOCATION_TYPE_RELIGION_TEMPLE, TRUE, FALSE },
	{ (gchar *)"Bone Field",     1, 2, 740, 360, LF_LOCATION_TYPE_GRAVEYARD, TRUE, FALSE },
	{ (gchar *)"Witches' Ring",  1, 3, 760, 380, LF_LOCATION_TYPE_COVEN, TRUE, FALSE },
	{ (gchar *)"Lone Farm",      1, 4, 780, 400, LF_LOCATION_TYPE_HOME_FARMS, TRUE, FALSE }
};

static LfMapModel *
world_model(void)
{
	g_autofree guint8 *grid = NULL;
	LfMapModel *model;

	model = lf_map_model_new();
	grid = build_regions();
	lf_map_model_set_regions(model, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT,
	                         (gsize)LF_MAP_WORLD_WIDTH * LF_MAP_WORLD_HEIGHT);
	lf_map_model_set_places(model, test_places, G_N_ELEMENTS(test_places));
	return model;
}

/* ======================================================================
 * the tab law
 * ====================================================================== */

static void
test_contexts(void)
{
	g_autoptr(LfMapModel) model = NULL;
	guint changes;

	g_assert_cmpint(lf_map_context_from_space(LF_SPACE_DUNGEON, TRUE), ==, LF_MAP_CONTEXT_DUNGEON);
	g_assert_cmpint(lf_map_context_from_space(LF_SPACE_INTERIOR, FALSE), ==, LF_MAP_CONTEXT_BUILDING);
	g_assert_cmpint(lf_map_context_from_space(LF_SPACE_EXTERIOR, TRUE), ==, LF_MAP_CONTEXT_TOWN);
	g_assert_cmpint(lf_map_context_from_space(LF_SPACE_EXTERIOR, FALSE), ==, LF_MAP_CONTEXT_WILDERNESS);

	/* inside is inside: the plan only */
	g_assert_cmpuint(lf_map_context_get_tabs(LF_MAP_CONTEXT_DUNGEON), ==, 1u << LF_MAP_TAB_DUNGEON);
	g_assert_cmpuint(lf_map_context_get_tabs(LF_MAP_CONTEXT_BUILDING), ==, 1u << LF_MAP_TAB_DUNGEON);
	g_assert_true(lf_map_context_offers_tab(LF_MAP_CONTEXT_TOWN, LF_MAP_TAB_TOWN));
	g_assert_true(lf_map_context_offers_tab(LF_MAP_CONTEXT_TOWN, LF_MAP_TAB_WORLD));
	g_assert_false(lf_map_context_offers_tab(LF_MAP_CONTEXT_TOWN, LF_MAP_TAB_DUNGEON));
	g_assert_false(lf_map_context_offers_tab(LF_MAP_CONTEXT_WILDERNESS, LF_MAP_TAB_TOWN));
	g_assert_false(lf_map_context_offers_tab(LF_MAP_CONTEXT_WILDERNESS, (LfMapTab)9));

	g_assert_cmpint(lf_map_context_default_tab(LF_MAP_CONTEXT_DUNGEON), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpint(lf_map_context_default_tab(LF_MAP_CONTEXT_TOWN), ==, LF_MAP_TAB_TOWN);
	g_assert_cmpint(lf_map_context_default_tab(LF_MAP_CONTEXT_WILDERNESS), ==, LF_MAP_TAB_REGION);

	/* the travel key asks for the world: honoured outside, dropped inside */
	g_assert_cmpint(lf_map_context_open_on(LF_MAP_CONTEXT_TOWN, LF_MAP_TAB_WORLD), ==, LF_MAP_TAB_WORLD);
	g_assert_cmpint(lf_map_context_open_on(LF_MAP_CONTEXT_DUNGEON, LF_MAP_TAB_WORLD), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpint(lf_map_context_open_on(LF_MAP_CONTEXT_WILDERNESS, -1), ==, LF_MAP_TAB_REGION);
	g_assert_cmpint(lf_map_context_open_on(LF_MAP_CONTEXT_WILDERNESS, 42), ==, LF_MAP_TAB_REGION);

	/* the model follows the law */
	model = lf_map_model_new();
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_REGION);
	g_assert_false(lf_map_model_set_tab(model, LF_MAP_TAB_TOWN));
	g_assert_true(lf_map_model_set_tab(model, LF_MAP_TAB_WORLD));
	changes = lf_map_model_get_serial(model);
	lf_map_model_set_context(model, LF_MAP_CONTEXT_TOWN);
	g_assert_cmpuint(lf_map_model_get_serial(model), >, changes);
	/* the world is offered in a town too: it stays */
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	g_assert_cmpint(lf_map_model_cycle_tab(model, 1), ==, LF_MAP_TAB_REGION);
	g_assert_cmpint(lf_map_model_cycle_tab(model, 1), ==, LF_MAP_TAB_TOWN);
	g_assert_cmpint(lf_map_model_cycle_tab(model, 1), ==, LF_MAP_TAB_WORLD);
	g_assert_cmpint(lf_map_model_cycle_tab(model, -1), ==, LF_MAP_TAB_TOWN);
	/* going into a dungeon takes the tab to the plan */
	lf_map_model_set_context(model, LF_MAP_CONTEXT_DUNGEON);
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpint(lf_map_model_cycle_tab(model, 1), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpuint(lf_map_model_get_tabs(model), ==, 1u << LF_MAP_TAB_DUNGEON);
	/* nonsense contexts are the wilderness */
	lf_map_model_set_context(model, (LfMapContext)77);
	g_assert_cmpint(lf_map_model_get_context(model), ==, LF_MAP_CONTEXT_WILDERNESS);
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_REGION);
}

/* ======================================================================
 * filters and places
 * ====================================================================== */

static void
test_filters(void)
{
	g_autoptr(LfMapModel) model = NULL;
	LfMapTransform transform;
	gdouble x;
	gdouble y;
	gint found;

	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_TOWN_CITY), ==, LF_MAP_PLACE_TOWNS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_TOWN_VILLAGE), ==, LF_MAP_PLACE_TOWNS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_TAVERN), ==, LF_MAP_PLACE_TAVERNS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_RELIGION_CULT), ==, LF_MAP_PLACE_TEMPLES);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_HOME_POOR), ==, LF_MAP_PLACE_HOMES);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_DUNGEON_KEEP), ==, LF_MAP_PLACE_DUNGEONS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_GRAVEYARD), ==, LF_MAP_PLACE_GRAVEYARDS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_COVEN), ==, LF_MAP_PLACE_COVENS);
	g_assert_cmpint(lf_map_place_filter_for_type(LF_LOCATION_TYPE_HOME_YOUR_SHIPS), ==, LF_MAP_PLACE_NONE);
	g_assert_true(lf_map_place_filter_accepts(LF_MAP_PLACE_ALL, LF_LOCATION_TYPE_COVEN));
	g_assert_false(lf_map_place_filter_accepts(LF_MAP_PLACE_TOWNS, LF_LOCATION_TYPE_TAVERN));
	g_assert_false(lf_map_place_filter_accepts(LF_MAP_PLACE_ALL, LF_LOCATION_TYPE_HOME_YOUR_SHIPS));

	model = world_model();
	g_assert_cmpint(lf_map_model_get_filter(model), ==, LF_MAP_PLACE_ALL);
	/* the undiscovered hamlet never shows */
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 7);
	g_assert_false(lf_map_model_place_shown(model, 1, -1));
	g_assert_false(lf_map_model_place_shown(model, 99, -1));

	/* the region tab: the player's region, or the chosen one */
	lf_map_model_set_player(model, 205, 305, "exterior", NULL, 0.0f);
	g_assert_cmpint(lf_map_model_get_region(model), ==, 0);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, 2);
	lf_map_model_set_region(model, 1);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, 5);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_TOWN), ==, 0);

	/* filters: toggling a kind off and on, masking stray bits */
	g_assert_cmpint(lf_map_model_toggle_filter(model, LF_MAP_PLACE_TAVERNS) & LF_MAP_PLACE_TAVERNS, ==, 0);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 6);
	lf_map_model_set_filter(model, (LfMapPlaceFilter)(LF_MAP_PLACE_DUNGEONS | 0x1000));
	g_assert_cmpint(lf_map_model_get_filter(model), ==, LF_MAP_PLACE_DUNGEONS);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 1);
	g_assert_true(lf_map_model_place_shown(model, 2, -1));

	/* picking on the sheet, and a selection the filter hides is dropped */
	lf_map_model_set_filter(model, LF_MAP_PLACE_ALL);
	lf_map_model_get_transform(model, LF_MAP_TAB_WORLD, 1000.0, 500.0, &transform);
	lf_map_transform_apply(&transform, 260.5, 320.5, &x, &y);
	found = lf_map_model_place_at(model, LF_MAP_TAB_WORLD, &transform, x + 1.0, y - 1.0, 4.0);
	g_assert_cmpint(found, ==, 2);
	g_assert_cmpint(lf_map_model_place_at(model, LF_MAP_TAB_WORLD, &transform, 5.0, 5.0, 4.0), ==, -1);
	g_assert_cmpint(lf_map_model_place_at(model, LF_MAP_TAB_TOWN, &transform, x, y, 4.0), ==, -1);
	lf_map_model_set_selected(model, found);
	g_assert_cmpint(lf_map_model_get_selected(model), ==, 2);
	lf_map_model_toggle_filter(model, LF_MAP_PLACE_DUNGEONS);
	g_assert_cmpint(lf_map_model_get_selected(model), ==, -1);
	lf_map_model_set_selected(model, 1000);
	g_assert_cmpint(lf_map_model_get_selected(model), ==, -1);

	g_assert_cmpint(lf_map_model_find_place(model, "the tankard"), ==, 3);
	g_assert_cmpint(lf_map_model_find_place(model, "Nowhere"), ==, -1);

	/* G7 (U10.1): the ports narrowing: only the port town, on any kinds shown */
	lf_map_model_set_filter(model, LF_MAP_PLACE_ALL);
	g_assert_cmpint(lf_map_model_toggle_filter(model, LF_MAP_PLACE_PORTS), ==,
	                LF_MAP_PLACE_ALL | LF_MAP_PLACE_PORTS);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 1);
	g_assert_true(lf_map_model_place_shown(model, 0, -1));
	g_assert_false(lf_map_model_place_shown(model, 3, -1));
	/* towns hidden: the port hides with them */
	lf_map_model_toggle_filter(model, LF_MAP_PLACE_TOWNS);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 0);
	lf_map_model_set_filter(model, LF_MAP_PLACE_ALL);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 7);
}

static void
test_regions(void)
{
	g_autoptr(LfMapModel) model = NULL;
	gdouble rect[4];

	model = world_model();
	g_assert_cmpint(lf_map_model_region_at(model, 10, 10), ==, -1);
	g_assert_cmpint(lf_map_model_region_at(model, 10, 200), ==, 0);
	g_assert_cmpint(lf_map_model_region_at(model, 900, 200), ==, 1);
	g_assert_cmpint(lf_map_model_region_at(model, -1, 200), ==, -1);
	g_assert_cmpint(lf_map_model_region_at(model, 1000, 200), ==, -1);
	g_assert_true(lf_map_model_get_region_bounds(model, 1, rect));
	g_assert_cmpfloat(rect[0], ==, 500.0);
	g_assert_cmpfloat(rect[1], ==, 100.0);
	g_assert_cmpfloat(rect[2], ==, 500.0);
	g_assert_cmpfloat(rect[3], ==, 400.0);
	g_assert_false(lf_map_model_get_region_bounds(model, 7, rect));
	g_assert_false(lf_map_model_get_region_bounds(model, -3, rect));

	/* the region tab's extent: padded, the world without a region */
	g_assert_false(lf_map_model_get_extent(model, LF_MAP_TAB_REGION, rect));
	g_assert_cmpfloat(rect[2], ==, (gdouble)LF_MAP_WORLD_WIDTH);
	lf_map_model_set_region(model, 0);
	g_assert_true(lf_map_model_get_extent(model, LF_MAP_TAB_REGION, rect));
	g_assert_cmpfloat(rect[0], <, 0.0);
	g_assert_cmpfloat(rect[2], >, 500.0);

	/* a wrong grid size is refused, NULL forgets the regions */
	lf_map_model_set_regions(model, (const guint8 *)"ab", 3, 3, 2);
	g_assert_cmpint(lf_map_model_region_at(model, 0, 0), ==, -1);
	lf_map_model_set_regions(model, NULL, 0, 0, 0);
	g_assert_cmpint(lf_map_model_region_at(model, 10, 200), ==, -1);
}

/* ======================================================================
 * planes and transforms
 * ====================================================================== */

static void
test_transforms(void)
{
	LfMapTransform t;
	LfMapTransform inverse;
	LfMapTransform singular;
	g_autoptr(LfMapTransform) copy = NULL;
	gdouble x;
	gdouble y;
	gdouble mx;
	gdouble my;
	gfloat corner[3];
	gfloat position[3];

	/* the centre lands in the sheet's middle, scaled */
	lf_map_transform_init_view(&t, 100.0, 50.0, 2.0, 0.0, 400.0, 200.0);
	lf_map_transform_apply(&t, 100.0, 50.0, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 200.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(y, 100.0, 1e-9);
	lf_map_transform_apply(&t, 110.0, 50.0, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 220.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_map_transform_get_scale(&t), 2.0, 1e-9);

	/* turning clockwise on a y-down sheet: east goes south */
	lf_map_transform_init_view(&t, 0.0, 0.0, 1.0, 90.0, 0.0, 0.0);
	lf_map_transform_apply(&t, 10.0, 0.0, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 0.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(y, 10.0, 1e-9);

	/* the inverse takes a sheet point back */
	lf_map_transform_init_view(&t, 37.0, -12.0, 3.5, 33.0, 640.0, 480.0);
	g_assert_true(lf_map_transform_invert(&t, &inverse));
	lf_map_transform_apply(&t, 81.25, 7.5, &x, &y);
	g_assert_true(lf_map_transform_unapply(&t, x, y, &mx, &my));
	g_assert_cmpfloat_with_epsilon(mx, 81.25, 1e-9);
	g_assert_cmpfloat_with_epsilon(my, 7.5, 1e-9);
	copy = lf_map_transform_copy(&t);
	g_assert_cmpfloat(copy->x0, ==, t.x0);

	/* a singular map has no inverse */
	memset(&singular, 0, sizeof(singular));
	g_assert_false(lf_map_transform_invert(&singular, &inverse));
	g_assert_cmpfloat(inverse.xx, ==, 1.0);
	g_assert_false(lf_map_transform_unapply(&singular, 1.0, 1.0, &mx, &my));
	/* a bad scale is scale 1 */
	lf_map_transform_init_view(&t, 0.0, 0.0, NAN, 0.0, 0.0, 0.0);
	g_assert_cmpfloat(lf_map_transform_get_scale(&t), ==, 1.0);

	/* fitting: contain */
	g_assert_cmpfloat(lf_map_transform_fit_scale(1000.0, 500.0, 520.0, 520.0, 10.0), ==, 0.5);
	g_assert_cmpfloat(lf_map_transform_fit_scale(0.0, 500.0, 520.0, 520.0, 10.0), ==, 1.0);
	g_assert_cmpfloat(lf_map_transform_fit_scale(10.0, 10.0, 10.0, 10.0, 8.0), ==, 1.0);

	/* the engine to the world map: east adds, north takes from Y */
	corner[0] = 100.0f;
	corner[1] = 0.0f;
	corner[2] = 200.0f;
	position[0] = 100.0f + (gfloat)LF_MAP_PIXEL_METRES * 0.5f;
	position[1] = 3.0f;
	position[2] = 200.0f - (gfloat)LF_MAP_PIXEL_METRES * 0.25f;
	lf_map_engine_to_map_pixel(40, 70, corner, position, &mx, &my);
	g_assert_cmpfloat_with_epsilon(mx, 40.5, 1e-4);
	g_assert_cmpfloat_with_epsilon(my, 70.75, 1e-4);
}

static void
test_views(void)
{
	g_autoptr(LfMapModel) model = NULL;
	LfMapTransform t;
	gdouble cx;
	gdouble cy;
	gdouble x;
	gdouble y;

	model = world_model();
	/* zoom 1: the whole world fits the sheet */
	lf_map_model_get_transform(model, LF_MAP_TAB_WORLD, 400.0, 300.0, &t);
	lf_map_transform_apply(&t, 0.0, 0.0, &x, &y);
	g_assert_cmpfloat(x, >=, 0.0);
	lf_map_transform_apply(&t, 1000.0, 500.0, &x, &y);
	g_assert_cmpfloat(x, <=, 400.0);
	g_assert_cmpfloat(y, <=, 300.0);

	/* zoom is kept between 1 and the most */
	lf_map_model_zoom(model, LF_MAP_TAB_WORLD, 0.1);
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), ==, 1.0);
	lf_map_model_zoom(model, LF_MAP_TAB_WORLD, 1000.0);
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), ==, LF_MAP_ZOOM_MAX);
	lf_map_model_zoom(model, LF_MAP_TAB_WORLD, -2.0);
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), ==, LF_MAP_ZOOM_MAX);
	lf_map_model_zoom(model, (LfMapTab)9, 2.0);
	g_assert_cmpfloat(lf_map_model_get_zoom(model, (LfMapTab)9), ==, 1.0);

	/* panning moves the centre, never off the extent */
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &cx, &cy);
	g_assert_cmpfloat(cx, ==, 500.0);
	lf_map_model_pan(model, LF_MAP_TAB_WORLD, 0.5, 0.0);
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 500.0 + 0.5 * 1000.0 / LF_MAP_ZOOM_MAX, 1e-9);
	lf_map_model_pan(model, LF_MAP_TAB_WORLD, 100.0, -100.0);
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 1000.0 - 500.0 / LF_MAP_ZOOM_MAX, 1e-9);
	g_assert_cmpfloat_with_epsilon(y, 250.0 / LF_MAP_ZOOM_MAX, 1e-9);
	lf_map_model_pan(model, LF_MAP_TAB_WORLD, NAN, 0.0);
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &cx, &cy);
	g_assert_cmpfloat(cx, ==, x);

	/* the centre sits in the sheet's middle */
	lf_map_model_centre_on(model, LF_MAP_TAB_WORLD, 321.0, 123.0);
	lf_map_model_get_transform(model, LF_MAP_TAB_WORLD, 400.0, 300.0, &t);
	lf_map_transform_apply(&t, 321.0, 123.0, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 200.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(y, 150.0, 1e-9);

	/* resetting: zoom 1, the whole world, nothing to pan */
	lf_map_model_set_player(model, 250, 260, "exterior", NULL, 0.0f);
	lf_map_model_reset_view(model, LF_MAP_TAB_WORLD);
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), ==, 1.0);
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &x, &y);
	g_assert_cmpfloat(x, ==, 500.0);
	g_assert_cmpfloat(y, ==, 250.0);
	lf_map_model_pan(model, LF_MAP_TAB_WORLD, 0.3, 0.3);
	lf_map_model_get_centre(model, LF_MAP_TAB_WORLD, &x, &y);
	g_assert_cmpfloat(x, ==, 500.0);
}

/* ======================================================================
 * markers and conversions between tabs
 * ====================================================================== */

static guint source_calls;

static void
count_source(
	LfMapModel *model,
	LfSession  *session,
	gpointer    user_data
){
	(void)model;
	(void)session;
	g_assert_cmpstr((const gchar *)user_data, ==, "data");
	source_calls++;
}

static void
test_markers(void)
{
	g_autoptr(LfMapModel) model = NULL;
	g_autoptr(LfMapMarker) quest = NULL;
	g_autoptr(LfMapMarker) note = NULL;
	g_autoptr(LfMapMarker) elsewhere = NULL;
	g_autoptr(LfMapMarker) pin = NULL;
	Level level;
	GPtrArray *markers;
	gfloat feet[3] = { 5.0f, 0.0f, 5.0f };
	gfloat spot[3] = { 25.0f, 5.0f, 2.0f };
	gdouble x;
	gdouble y;

	model = world_model();
	build_level(&level, FALSE);
	lf_map_model_set_context(model, LF_MAP_CONTEXT_DUNGEON);
	lf_map_model_set_dungeon(model, level.geometry, NULL, 101, 200);
	lf_map_model_set_player(model, 101, 200, "dungeon:101,200", feet, 90.0f);

	/* the player leads the list, and is replaced, never doubled */
	markers = lf_map_model_get_markers(model);
	g_assert_cmpuint(markers->len, ==, 1);
	g_assert_cmpint(((LfMapMarker *)g_ptr_array_index(markers, 0))->kind, ==, LF_MAP_MARKER_PLAYER);
	lf_map_model_set_player(model, 101, 200, "dungeon:101,200", feet, 45.0f);
	g_assert_cmpuint(markers->len, ==, 1);
	g_assert_cmpfloat(((LfMapMarker *)g_ptr_array_index(markers, 0))->heading, ==, 45.0f);

	/* a quest site on the world, a note in this dungeon, one in another */
	quest = lf_map_marker_new(LF_MAP_MARKER_QUEST, "Find the ring");
	lf_map_marker_set_map_point(quest, 700.5, 300.5);
	note = lf_map_marker_new(LF_MAP_MARKER_NOTE, "lever");
	lf_map_marker_set_position(note, "dungeon:101,200", spot);
	elsewhere = lf_map_marker_new(LF_MAP_MARKER_NOTE, "far");
	lf_map_marker_set_position(elsewhere, "dungeon:5,5", spot);
	pin = lf_map_marker_new(LF_MAP_MARKER_PIN, "camp");
	lf_map_marker_set_map_point(pin, NAN, 3.0);
	g_assert_false(pin->has_map_point);
	lf_map_model_add_marker(model, quest);
	lf_map_model_add_marker(model, note);
	lf_map_model_add_marker(model, elsewhere);
	lf_map_model_add_marker(model, pin);

	/* every tab places what it can */
	g_assert_true(lf_map_model_marker_point(model, quest, LF_MAP_TAB_WORLD, &x, &y));
	g_assert_cmpfloat(x, ==, 700.5);
	g_assert_true(lf_map_model_marker_point(model, quest, LF_MAP_TAB_REGION, &x, &y));
	g_assert_false(lf_map_model_marker_point(model, quest, LF_MAP_TAB_DUNGEON, &x, &y));
	g_assert_false(lf_map_model_marker_point(model, quest, LF_MAP_TAB_TOWN, &x, &y));
	g_assert_true(lf_map_model_marker_point(model, note, LF_MAP_TAB_DUNGEON, &x, &y));
	g_assert_cmpfloat(x, ==, 25.0);
	g_assert_cmpfloat(y, ==, 2.0);
	g_assert_false(lf_map_model_marker_point(model, elsewhere, LF_MAP_TAB_DUNGEON, &x, &y));
	g_assert_false(lf_map_model_marker_point(model, note, LF_MAP_TAB_WORLD, &x, &y));
	g_assert_false(lf_map_model_marker_point(model, pin, LF_MAP_TAB_WORLD, &x, &y));

	g_assert_cmpuint(lf_map_model_count_markers(model, -1, -1), ==, 5);
	g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_NOTE, -1), ==, 2);
	g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_NOTE, LF_MAP_TAB_DUNGEON), ==, 1);
	/* the player on the world and in its own dungeon */
	g_assert_cmpuint(lf_map_model_count_markers(model, -1, LF_MAP_TAB_WORLD), ==, 2);
	g_assert_cmpuint(lf_map_model_count_markers(model, -1, LF_MAP_TAB_DUNGEON), ==, 2);

	/* clearing keeps the player */
	lf_map_model_clear_markers(model);
	g_assert_cmpuint(lf_map_model_count_markers(model, -1, -1), ==, 1);

	/* conversions: the dungeon is its pixel on the world, not back */
	g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_DUNGEON, 3.0, 4.0, LF_MAP_TAB_WORLD, &x, &y));
	g_assert_cmpfloat(x, ==, 101.5);
	g_assert_cmpfloat(y, ==, 200.5);
	g_assert_false(lf_map_model_convert(model, LF_MAP_TAB_WORLD, 101.5, 200.5, LF_MAP_TAB_DUNGEON, &x, &y));
	g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_WORLD, 12.0, 34.0, LF_MAP_TAB_REGION, &x, &y));
	g_assert_cmpfloat(x, ==, 12.0);
	g_assert_cmpfloat(y, ==, 34.0);
	g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_DUNGEON, 1.0, 2.0, LF_MAP_TAB_DUNGEON, &x, &y));
	g_assert_cmpfloat(y, ==, 2.0);
	g_assert_false(lf_map_model_convert(model, LF_MAP_TAB_TOWN, 1.0, 2.0, LF_MAP_TAB_WORLD, &x, &y));
	g_assert_false(lf_map_model_convert(model, LF_MAP_TAB_WORLD, NAN, 2.0, LF_MAP_TAB_REGION, &x, &y));

	/* sources: added, replaced by name, removed */
	source_calls = 0;
	lf_map_model_add_source(model, "test", count_source, (gpointer)"data", NULL);
	lf_map_model_add_source(model, "test", count_source, (gpointer)"data", NULL);
	g_assert_true(lf_map_model_remove_source(model, "test"));
	g_assert_false(lf_map_model_remove_source(model, "test"));
	g_assert_cmpuint(source_calls, ==, 0);

	/* without a dungeon nothing is placed on its tab */
	lf_map_model_set_dungeon(model, NULL, NULL, -1, -1);
	g_assert_false(lf_map_model_convert(model, LF_MAP_TAB_DUNGEON, 1.0, 1.0, LF_MAP_TAB_WORLD, &x, &y));
	g_assert_cmpuint(lf_map_model_count_markers(model, -1, LF_MAP_TAB_DUNGEON), ==, 0);
	g_assert_null(lf_map_model_get_floor_plan(model));
	g_assert_cmpint(lf_map_model_get_floor(model), ==, -1);
	g_object_unref(level.geometry);
}

/* ======================================================================
 * floor plans
 * ====================================================================== */

static void
test_floors_two_storeys(void)
{
	g_autoptr(LfMapFloorPlan) plan = NULL;
	LfMapFloor floor;
	Level level;
	const gfloat *outline;
	gfloat bounds[4];
	gfloat cell;
	guint cols;
	guint rows;
	guint n;
	guint i;

	build_level(&level, FALSE);
	plan = lf_map_floor_plan_new(level.geometry, NULL, 1.0f);
	/* the two floors vote; the ceilings at 3 and 8 do not */
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), ==, 2);
	g_assert_true(lf_map_floor_plan_get_floor(plan, 0, &floor));
	g_assert_cmpfloat_with_epsilon(floor.height, 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(floor.area, 100.0f, 1e-2f);
	g_assert_cmpuint(floor.cells, >, 100);
	g_assert_true(lf_map_floor_plan_get_floor(plan, 1, &floor));
	g_assert_cmpfloat_with_epsilon(floor.height, 5.0f, 1e-4f);
	g_assert_false(lf_map_floor_plan_get_floor(plan, 2, &floor));

	/* which storey a body is on */
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, 0.1f), ==, 0);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, 2.0f), ==, 0);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, 4.6f), ==, 1);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, 5.2f), ==, 1);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, -5.0f), ==, 0);

	/* the cells: rooms on their storeys, the ramp on both, the door */
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 5.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 1, 5.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 1, 25.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 25.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 15.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 1, 15.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 10.2f, 5.0f), ==, LF_MAP_FLOOR_CELL_DOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 1, 10.2f, 5.0f), !=, LF_MAP_FLOOR_CELL_DOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 15.0f, 9.5f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, NAN, 1.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 9, 5.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, -500.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);

	/* the grid covers everything; cells per storey */
	lf_map_floor_plan_get_grid(plan, NULL, NULL, &cols, &rows, &cell);
	g_assert_cmpfloat(cell, ==, 1.0f);
	g_assert_cmpuint(cols, >=, 30);
	g_assert_cmpuint(rows, >=, 10);
	g_assert_nonnull(lf_map_floor_plan_get_cells(plan, 0, &n));
	g_assert_cmpuint(n, ==, cols * rows);
	g_assert_null(lf_map_floor_plan_get_cells(plan, 5, &n));
	g_assert_cmpuint(n, ==, 0);

	/* the outline: axis-aligned segments on the cell grid, the room's
	 * west wall among them */
	outline = lf_map_floor_plan_get_outline(plan, 0, &n);
	g_assert_nonnull(outline);
	g_assert_cmpuint(n % 4, ==, 0);
	g_assert_cmpuint(n, >=, 16);
	{
		gboolean west;

		west = FALSE;
		for (i = 0; i < n; i += 4) {
			g_assert_true(outline[i] == outline[i + 2] || outline[i + 1] == outline[i + 3]);
			if (outline[i] == outline[i + 2] && fabsf(outline[i]) < 1.01f &&
			    fabsf(outline[i + 3] - outline[i + 1]) >= 9.0f)
				west = TRUE;
		}
		g_assert_true(west);
	}
	g_assert_null(lf_map_floor_plan_get_outline(plan, 7, &n));

	g_assert_true(lf_map_floor_plan_get_bounds(plan, bounds));
	g_assert_cmpfloat(bounds[0], <=, 0.0f);
	g_assert_cmpfloat(bounds[2], >=, 30.0f);
	g_assert_cmpuint(lf_map_floor_plan_get_source_faces(plan), ==,
	                 lf_automap_geometry_get_triangle_count(level.geometry));
	g_object_unref(level.geometry);
}

static void
test_floors_stacked(void)
{
	g_autoptr(LfMapFloorPlan) plan = NULL;
	LfMapFloor floor;
	Level level;

	/* room C over A: A's ceiling and C's floor have open space on both
	 * sides, the winding tells them apart */
	build_level(&level, TRUE);
	plan = lf_map_floor_plan_new(level.geometry, NULL, 0.5f);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), ==, 3);
	g_assert_true(lf_map_floor_plan_get_floor(plan, 2, &floor));
	g_assert_cmpfloat_with_epsilon(floor.height, 7.5f, 1e-4f);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 2, 5.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	/* the ramp reaches 5, not C */
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 2, 15.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(plan, 7.6f), ==, 2);
	g_object_unref(level.geometry);
}

static void
test_floors_reveal_and_edges(void)
{
	g_autoptr(LfMapFloorPlan) plan = NULL;
	g_autoptr(LfMapFloorPlan) empty = NULL;
	g_autoptr(LfMapFloorPlan) slopes = NULL;
	g_autoptr(LfAutomapGeometry) nothing = NULL;
	g_autoptr(LfAutomapGeometry) slope = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	LfMapFloor floor;
	Level level;
	gfloat entrance[3] = { 1.0f, 0.0f, 1.0f };
	gfloat bounds[4];
	gfloat cell;

	/* only the revealed room is drawn */
	build_level(&level, FALSE);
	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:101,200", level.geometry, entrance);
	lf_automap_hide_all(automap);
	g_assert_true(lf_automap_reveal_segment(automap, level.room_a));
	plan = lf_map_floor_plan_new(level.geometry, automap, NAN);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), ==, 1);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 5.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_assert_cmpint(lf_map_floor_plan_get_cell(plan, 0, 15.0f, 5.0f), ==, LF_MAP_FLOOR_CELL_EMPTY);
	lf_map_floor_plan_get_grid(plan, NULL, NULL, NULL, NULL, &cell);
	g_assert_cmpfloat(cell, ==, LF_MAP_FLOOR_CELL_SIZE);
	g_assert_cmpuint(lf_map_floor_plan_get_source_faces(plan), <,
	                 lf_automap_geometry_get_triangle_count(level.geometry));

	/* nothing to draw: no storey */
	nothing = lf_automap_geometry_new();
	empty = lf_map_floor_plan_new(nothing, NULL, 1.0f);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(empty), ==, 0);
	g_assert_cmpint(lf_map_floor_plan_floor_for_height(empty, 0.0f), ==, -1);
	g_assert_false(lf_map_floor_plan_get_bounds(empty, bounds));

	/* a level of slopes only still gives a storey */
	slope = lf_automap_geometry_new();
	ramp(slope, 0.0f, 10.0f, 0.0f, 4.0f, 0.0f, 4.0f);
	slopes = lf_map_floor_plan_new(slope, NULL, 1.0f);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(slopes), ==, 1);
	g_assert_true(lf_map_floor_plan_get_floor(slopes, 0, &floor));
	g_assert_cmpfloat(floor.height, >, 0.0f);
	g_assert_cmpint(lf_map_floor_plan_get_cell(slopes, 0, 5.0f, 2.0f), ==, LF_MAP_FLOOR_CELL_FLOOR);
	g_object_unref(level.geometry);
}

/* the model rebuilds its plan when the reveal changes */
static void
test_floors_model(void)
{
	g_autoptr(LfMapModel) model = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	LfMapFloorPlan *plan;
	Level level;
	gfloat entrance[3] = { 1.0f, 0.0f, 1.0f };
	gfloat feet[3] = { 25.0f, 5.0f, 5.0f };

	build_level(&level, FALSE);
	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:101,200", level.geometry, entrance);
	lf_automap_hide_all(automap);
	lf_automap_reveal_segment(automap, level.room_a);
	model = lf_map_model_new();
	lf_map_model_set_context(model, LF_MAP_CONTEXT_DUNGEON);
	lf_map_model_set_dungeon(model, level.geometry, automap, 101, 200);
	lf_map_model_set_player(model, 101, 200, "dungeon:101,200", feet, 0.0f);
	plan = lf_map_model_get_floor_plan(model);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), ==, 1);
	g_assert_true(lf_map_model_get_floor_plan(model) == plan);
	lf_automap_reveal_all(automap);
	plan = lf_map_model_get_floor_plan(model);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), ==, 2);

	/* the storey follows the player, then the choice, kept in range */
	g_assert_cmpint(lf_map_model_get_floor(model), ==, 1);
	g_assert_cmpint(lf_map_model_step_floor(model, -1), ==, 0);
	g_assert_cmpint(lf_map_model_step_floor(model, -1), ==, 0);
	g_assert_cmpint(lf_map_model_step_floor(model, 1), ==, 1);
	g_assert_cmpint(lf_map_model_step_floor(model, 1), ==, 1);
	lf_map_model_set_floor(model, 9);
	g_assert_cmpint(lf_map_model_get_floor(model), ==, 1);
	lf_map_model_set_floor(model, -1);
	g_assert_cmpint(lf_map_model_get_floor(model), ==, 1);

	/* the floor style's extent is the plan's */
	lf_map_model_set_dungeon_style(model, LF_DUNGEON_MAP_STYLE_FLOOR);
	{
		gdouble rect[4];

		g_assert_true(lf_map_model_get_extent(model, LF_MAP_TAB_DUNGEON, rect));
		g_assert_cmpfloat(rect[2], >=, 30.0);
	}
	lf_map_model_set_dungeon_style(model, (LfDungeonMapStyle)9);
	g_assert_cmpint(lf_map_model_get_dungeon_style(model), ==, LF_DUNGEON_MAP_STYLE_CLASSIC);

	/* ink angles: turned round, tilt kept in range */
	lf_map_model_turn_ink(model, -30.0f, 100.0f);
	{
		gfloat yaw;
		gfloat pitch;

		lf_map_model_get_ink_angles(model, &yaw, &pitch);
		g_assert_cmpfloat(yaw, ==, 330.0f);
		g_assert_cmpfloat(pitch, ==, 90.0f);
		lf_map_model_turn_ink(model, 0.0f, -500.0f);
		lf_map_model_get_ink_angles(model, NULL, &pitch);
		g_assert_cmpfloat(pitch, ==, 10.0f);
	}
	g_object_unref(level.geometry);
}

/* ======================================================================
 * the canvas
 * ====================================================================== */

static gboolean
near_color(
	const guint8 *p,
	const guint8 *want,
	guint         tolerance
){
	return (guint)ABS((gint)p[0] - (gint)want[0]) <= tolerance &&
	       (guint)ABS((gint)p[1] - (gint)want[1]) <= tolerance &&
	       (guint)ABS((gint)p[2] - (gint)want[2]) <= tolerance;
}

/* pixels darker than @limit in every channel */
static guint
count_dark(
	LfMapCanvas *canvas,
	guint        limit
){
	const guint8 *data;
	gsize n;
	gsize i;
	guint count;

	data = lf_map_canvas_get_data(canvas, &n);
	count = 0;
	for (i = 0; i < n; i += 4)
		if (data[i] < limit && data[i + 1] < limit && data[i + 2] < limit)
			count++;
	return count;
}

static void
test_canvas(void)
{
	g_autoptr(LfMapCanvas) canvas = NULL;
	g_autoptr(LfMapCanvas) other = NULL;
	g_autoptr(GBytes) a = NULL;
	g_autoptr(GBytes) b = NULL;
	static const guint8 white[4] = { 255, 255, 255, 255 };
	static const guint8 black[4] = { 0, 0, 0, 255 };
	static const guint8 red[4] = { 255, 0, 0, 255 };
	guint8 p[4];
	guint serial;
	guint solid;
	gdouble tri[6] = { 10.0, 10.0, 40.0, 10.0, 10.0, 40.0 };
	gint glyph;

	canvas = lf_map_canvas_new(0, 99999);
	g_assert_cmpuint(lf_map_canvas_get_width(canvas), ==, 1);
	g_assert_cmpuint(lf_map_canvas_get_height(canvas), ==, LF_MAP_CANVAS_MAX_SIDE);
	lf_map_canvas_resize(canvas, 64, 48);
	g_assert_cmpuint(lf_map_canvas_get_width(canvas), ==, 64);
	g_assert_false(lf_map_canvas_get_pixel(canvas, 64, 0, p));
	g_assert_cmpuint(p[3], ==, 0);

	serial = lf_map_canvas_get_serial(canvas);
	lf_map_canvas_clear(canvas, white);
	g_assert_cmpuint(lf_map_canvas_get_serial(canvas), !=, serial);
	g_assert_cmpuint(lf_map_canvas_count_near(canvas, white, 0), ==, 64 * 48);

	/* a line inks along its length, a dashed one leaves gaps */
	lf_map_canvas_draw_line(canvas, 2.0, 5.0, 60.0, 5.0, 1.0, 0.0, black);
	solid = lf_map_canvas_count_near(canvas, black, 10);
	g_assert_cmpuint(solid, >=, 55);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 30, 20, p));
	g_assert_true(near_color(p, white, 0));
	lf_map_canvas_clear(canvas, white);
	lf_map_canvas_draw_line(canvas, 2.0, 5.0, 60.0, 5.0, 1.0, 4.0, black);
	g_assert_cmpuint(lf_map_canvas_count_near(canvas, black, 10), >, solid * 3 / 10);
	g_assert_cmpuint(lf_map_canvas_count_near(canvas, black, 10), <, solid * 3 / 4);
	/* nonsense is ignored */
	lf_map_canvas_clear(canvas, white);
	lf_map_canvas_draw_line(canvas, NAN, 0.0, 10.0, 10.0, 1.0, 0.0, black);
	lf_map_canvas_draw_line(canvas, 0.0, 0.0, 1e6, 0.0, 1.0, 0.0, black);
	lf_map_canvas_draw_line(canvas, -50.0, -50.0, -40.0, -40.0, 1.0, 0.0, black);
	lf_map_canvas_fill_circle(canvas, 10.0, 10.0, -1.0, black);
	lf_map_canvas_fill_rect(canvas, 0.0, 0.0, -5.0, 5.0, black);
	lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_DOT, 10.0, 10.0, NAN, black, NULL);
	g_assert_cmpuint(lf_map_canvas_count_near(canvas, white, 0), ==, 64 * 48);

	/* fills */
	lf_map_canvas_fill_triangle(canvas, tri, red);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 15, 15, p));
	g_assert_true(near_color(p, red, 0));
	g_assert_true(lf_map_canvas_get_pixel(canvas, 38, 38, p));
	g_assert_true(near_color(p, white, 0));
	lf_map_canvas_fill_rect(canvas, 50.0, 30.0, 4.0, 4.0, black);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 51, 31, p));
	g_assert_true(near_color(p, black, 0));
	lf_map_canvas_fill_circle(canvas, 30.0, 40.0, 3.0, black);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 30, 40, p));
	g_assert_true(near_color(p, black, 0));

	/* every glyph marks its spot */
	for (glyph = LF_MAP_GLYPH_DOT; glyph <= LF_MAP_GLYPH_RING; glyph++) {
		lf_map_canvas_clear(canvas, white);
		lf_map_canvas_draw_glyph(canvas, (LfMapGlyph)glyph, 32.0, 24.0, 10.0, red, black);
		g_assert_cmpuint(64 * 48 - lf_map_canvas_count_near(canvas, white, 0), >, 8);
	}

	/* the parchment: warm, the same for a seed, another for another */
	lf_map_canvas_paint_parchment(canvas, 3);
	a = lf_map_canvas_get_bytes(canvas);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 32, 24, p));
	g_assert_cmpuint(p[0], >, p[2]);
	g_assert_cmpuint(p[3], ==, 255);
	other = lf_map_canvas_new(64, 48);
	lf_map_canvas_paint_parchment(other, 3);
	b = lf_map_canvas_get_bytes(other);
	g_assert_true(g_bytes_equal(a, b));
	lf_map_canvas_paint_parchment(other, 4);
	g_clear_pointer(&b, g_bytes_unref);
	b = lf_map_canvas_get_bytes(other);
	g_assert_false(g_bytes_equal(a, b));
	g_assert_cmpfloat(lf_map_canvas_noise(1, 2, 3), ==, lf_map_canvas_noise(1, 2, 3));
	g_assert_cmpfloat(lf_map_canvas_noise(1, 2, 3), >=, 0.0);
	g_assert_cmpfloat(lf_map_canvas_noise(1, 2, 3), <=, 1.0);
}

/* ======================================================================
 * the inked sheets
 * ====================================================================== */

static void
test_ink_world(void)
{
	g_autoptr(LfMapCanvas) canvas = NULL;
	g_autofree guint8 *grid = NULL;
	g_autofree guint8 *one = NULL;
	LfMapTransform t;
	guint8 land[4];
	guint8 sea[4];
	guint8 faded[4];
	gdouble x;
	gdouble y;
	guint borders;
	guint plain;
	guint lettered;
	gsize n;

	grid = build_regions();
	n = (gsize)LF_MAP_WORLD_WIDTH * LF_MAP_WORLD_HEIGHT;
	lf_map_transform_init_view(&t, 500.0, 250.0, 0.4, 0.0, 400.0, 200.0);
	canvas = lf_map_canvas_new(400, 200);

	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, -1);
	/* the sea darker than the land, the coast inked across the sheet */
	lf_map_transform_apply(&t, 250.0, 50.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, sea));
	lf_map_transform_apply(&t, 250.0, 300.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, land));
	g_assert_cmpint((gint)sea[0], <, (gint)land[0] - 20);
	borders = count_dark(canvas, 130);
	g_assert_cmpuint(borders, >=, 380);

	/* one region: no border dashes */
	one = (guint8 *)g_memdup2(grid, n);
	{
		gsize i;

		for (i = 0; i < n; i++)
			if (one[i] == 1)
				one[i] = 0;
	}
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, one, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, -1);
	plain = count_dark(canvas, 180);
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, -1);
	g_assert_cmpuint(count_dark(canvas, 180), >, plain);

	/* the highlighted region full, the other faded */
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, 0);
	lf_map_transform_apply(&t, 250.0, 300.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, land));
	lf_map_transform_apply(&t, 750.0, 300.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, faded));
	g_assert_cmpint((gint)faded[0] + (gint)faded[1] + (gint)faded[2], >,
	                (gint)land[0] + (gint)land[1] + (gint)land[2]);

	/* G7: the regions' names are lettered over the land in a stroke font of our own;
	 * a region that is not on the grid, or not highlighted, has none */
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, -1);
	plain = count_dark(canvas, 180);
	lf_map_ink_paint_region_names(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, -1);
	lettered = count_dark(canvas, 180);
	g_assert_cmpuint(lettered, >, plain + 60);
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, -1);
	lf_map_ink_paint_region_names(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, 40);
	g_assert_cmpuint(count_dark(canvas, 180), ==, plain);
	lf_map_canvas_paint_parchment(canvas, 1);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n, 0);
	plain = count_dark(canvas, 180);
	lf_map_ink_paint_region_names(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, 0);
	g_assert_cmpuint(count_dark(canvas, 180), >, plain);

	/* a grid of the wrong size paints nothing */
	lf_map_canvas_paint_parchment(canvas, 1);
	plain = count_dark(canvas, 130);
	lf_map_ink_paint_world(canvas, &t, grid, LF_MAP_WORLD_WIDTH, LF_MAP_WORLD_HEIGHT, n - 1, -1);
	g_assert_cmpuint(count_dark(canvas, 130), ==, plain);

	g_assert_cmpint(lf_map_ink_place_glyph(LF_LOCATION_TYPE_TOWN_CITY), ==, LF_MAP_GLYPH_SQUARE);
	g_assert_cmpint(lf_map_ink_place_glyph(LF_LOCATION_TYPE_DUNGEON_RUIN), ==, LF_MAP_GLYPH_TRIANGLE);
	g_assert_cmpint(lf_map_ink_place_glyph(LF_LOCATION_TYPE_COVEN), ==, LF_MAP_GLYPH_STAR);
	g_assert_cmpint(lf_map_ink_place_glyph(LF_LOCATION_TYPE_NONE), ==, LF_MAP_GLYPH_DOT);

	/* zoom bands: cities far out, towns and great dungeons closer, then all */
	g_assert_cmpuint(lf_map_ink_place_band(LF_LOCATION_TYPE_TOWN_CITY), ==, 0);
	g_assert_cmpuint(lf_map_ink_place_band(LF_LOCATION_TYPE_TOWN_VILLAGE), ==, 1);
	g_assert_cmpuint(lf_map_ink_place_band(LF_LOCATION_TYPE_DUNGEON_KEEP), ==, 1);
	g_assert_cmpuint(lf_map_ink_place_band(LF_LOCATION_TYPE_HOME_POOR), ==, 2);
	g_assert_cmpuint(lf_map_ink_band_for_scale(0.4), ==, 0);
	g_assert_cmpuint(lf_map_ink_band_for_scale(NAN), ==, 0);
	g_assert_cmpuint(lf_map_ink_band_for_scale(LF_MAP_INK_BAND_TOWNS), ==, 1);
	g_assert_cmpuint(lf_map_ink_band_for_scale(LF_MAP_INK_BAND_ALL + 1.0), ==, 2);
}

static void
test_ink_floor_and_dungeon(void)
{
	g_autoptr(LfMapFloorPlan) plan = NULL;
	g_autoptr(LfMapCanvas) canvas = NULL;
	LfMapInkCamera camera;
	LfMapTransform t;
	Level level;
	guint8 floor_ink[4];
	guint8 p[4];
	gdouble x;
	gdouble y;
	gdouble depth;
	gdouble near_depth;
	guint before;
	guint drawn;
	gfloat point[3];

	build_level(&level, FALSE);
	plan = lf_map_floor_plan_new(level.geometry, NULL, 1.0f);
	canvas = lf_map_canvas_new(320, 160);

	/* the floor plan: the room washed, its walls inked */
	lf_map_transform_init_view(&t, 15.0, 5.0, 9.0, 0.0, 320.0, 160.0);
	lf_map_canvas_paint_parchment(canvas, 2);
	before = count_dark(canvas, 120);
	lf_map_ink_paint_floor(canvas, &t, plan, 0, TRUE);
	g_assert_cmpuint(count_dark(canvas, 120), >, before + 100);
	lf_map_transform_apply(&t, 5.0, 5.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, p));
	lf_map_ink_get_color(LF_MAP_INK_FLOOR, floor_ink);
	g_assert_true(near_color(p, floor_ink, 24));
	/* room B is on the other storey */
	lf_map_transform_apply(&t, 25.0, 5.0, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, p));
	g_assert_false(near_color(p, floor_ink, 6));
	before = count_dark(canvas, 120);
	lf_map_ink_paint_floor(canvas, &t, plan, 9, TRUE);
	g_assert_cmpuint(count_dark(canvas, 120), ==, before);

	/* the inked 3D map: straight down, the pivot at the sheet's centre */
	memset(&camera, 0, sizeof(camera));
	camera.yaw = 0.0f;
	camera.pitch = 90.0f;
	camera.pivot[0] = 15.0f;
	camera.pivot[1] = 0.0f;
	camera.pivot[2] = 5.0f;
	camera.scale = 9.0f;
	camera.slice_y = 2.0f;
	lf_map_ink_camera_project(&camera, 320.0, 160.0, camera.pivot, &x, &y, NULL);
	g_assert_cmpfloat_with_epsilon(x, 160.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(y, 80.0, 1e-6);
	/* plan view: east is right, south is down, higher is nearer */
	point[0] = 16.0f;
	point[1] = 0.0f;
	point[2] = 6.0f;
	lf_map_ink_camera_project(&camera, 320.0, 160.0, point, &x, &y, &depth);
	g_assert_cmpfloat_with_epsilon(x, 169.0, 1e-4);
	g_assert_cmpfloat_with_epsilon(y, 89.0, 1e-4);
	point[1] = 1.0f;
	lf_map_ink_camera_project(&camera, 320.0, 160.0, point, NULL, NULL, &near_depth);
	g_assert_cmpfloat(near_depth, <, depth);
	/* a quarter turn takes east to south */
	camera.yaw = 90.0f;
	point[0] = 16.0f;
	point[1] = 0.0f;
	point[2] = 5.0f;
	lf_map_ink_camera_project(&camera, 320.0, 160.0, point, &x, &y, NULL);
	g_assert_cmpfloat_with_epsilon(x, 160.0, 1e-4);
	g_assert_cmpfloat_with_epsilon(y, 89.0, 1e-4);
	camera.yaw = 0.0f;

	lf_map_canvas_paint_parchment(canvas, 2);
	before = count_dark(canvas, 120);
	drawn = lf_map_ink_paint_dungeon(canvas, level.geometry, NULL, &camera);
	g_assert_cmpuint(drawn, >, 8);
	/* outlines and creases inked */
	g_assert_cmpuint(count_dark(canvas, 120), >, before + 60);
	/* room A's floor washed pale; the ceiling cut away by the slice */
	point[0] = 5.0f;
	point[1] = 0.0f;
	point[2] = 5.0f;
	lf_map_ink_camera_project(&camera, 320.0, 160.0, point, &x, &y, NULL);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)x, (gint)y, p));
	g_assert_cmpuint(p[0], >, 200);
	g_assert_cmpuint(p[2], >, 150);

	/* nothing below a slice under the floors */
	camera.slice_y = -10.0f;
	g_assert_cmpuint(lf_map_ink_paint_dungeon(canvas, level.geometry, NULL, &camera), ==, 0);

	/* a tilted view still draws the level, walls showing */
	camera.slice_y = 9.0f;
	camera.pitch = 40.0f;
	camera.yaw = 30.0f;
	lf_map_canvas_paint_parchment(canvas, 2);
	g_assert_cmpuint(lf_map_ink_paint_dungeon(canvas, level.geometry, NULL, &camera), >, drawn);
	g_object_unref(level.geometry);
}

static void
test_ink_town_and_markers(void)
{
	g_autoptr(LfMapCanvas) canvas = NULL;
	LfMapTransform t;
	guint8 layout[16 * 16 * 4];
	guint8 p[4];
	guint8 ink[4];
	guint x;
	guint y;
	gint kind;

	/* a 16 x 16 layout with one red building in its middle */
	memset(layout, 0, sizeof(layout));
	for (y = 4; y < 12; y++) {
		for (x = 4; x < 12; x++) {
			guint8 *q = &layout[(y * 16 + x) * 4];

			q[0] = 200;
			q[1] = 40;
			q[2] = 40;
			q[3] = 255;
		}
	}
	canvas = lf_map_canvas_new(160, 160);
	lf_map_transform_init_view(&t, 8.0, 8.0, 10.0, 0.0, 160.0, 160.0);
	lf_map_canvas_paint_parchment(canvas, 5);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 10, 10, ink));
	lf_map_ink_paint_town(canvas, &t, layout, 16, 16, sizeof(layout));
	/* the street is paper; the building a sepia wash, outlined */
	g_assert_true(lf_map_canvas_get_pixel(canvas, 10, 10, p));
	g_assert_true(near_color(p, ink, 0));
	g_assert_true(lf_map_canvas_get_pixel(canvas, 80, 80, p));
	g_assert_cmpuint(p[0], >=, p[1]);
	g_assert_cmpuint(p[1], >=, p[2]);
	g_assert_cmpuint(p[0], <, 200);
	lf_map_ink_get_color(LF_MAP_INK_LINE, ink);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 40, 80, p));
	g_assert_true(near_color(p, ink, 30));
	/* a short buffer paints nothing */
	lf_map_canvas_paint_parchment(canvas, 5);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 80, 80, ink));
	lf_map_ink_paint_town(canvas, &t, layout, 16, 16, sizeof(layout) - 4);
	g_assert_true(lf_map_canvas_get_pixel(canvas, 80, 80, p));
	g_assert_true(near_color(p, ink, 0));

	/* every marker in its ink */
	for (kind = LF_MAP_MARKER_PLAYER; kind <= LF_MAP_MARKER_ENTRANCE; kind++) {
		static const LfMapInk inks[] = {
			LF_MAP_INK_PLAYER, LF_MAP_INK_QUEST, LF_MAP_INK_PIN, LF_MAP_INK_NOTE, LF_MAP_INK_ENTRANCE
		};

		lf_map_canvas_paint_parchment(canvas, 5);
		lf_map_ink_paint_marker(canvas, (LfMapMarkerKind)kind, 80.0, 80.0, 14.0, 0.0);
		lf_map_ink_get_color(inks[kind], ink);
		g_assert_cmpuint(lf_map_canvas_count_near(canvas, ink, 12), >, 4);
	}
}

/* the whole sheet of the model: places, markers, the selection */
static void
test_ink_sheet(void)
{
	g_autoptr(LfMapModel) model = NULL;
	g_autoptr(LfMapCanvas) canvas = NULL;
	g_autoptr(LfMapMarker) quest = NULL;
	g_autoptr(LfMapMarker) note = NULL;
	LfMapTransform t;
	Level level;
	guint8 gold[4];
	guint8 p[4];
	gdouble x;
	gdouble y;
	gfloat feet[3] = { 5.0f, 0.0f, 5.0f };
	gfloat spot[3] = { 25.0f, 5.0f, 5.0f };

	model = world_model();
	lf_map_model_set_context(model, LF_MAP_CONTEXT_WILDERNESS);
	lf_map_model_set_player(model, 300, 300, "exterior", feet, 0.0f);
	quest = lf_map_marker_new(LF_MAP_MARKER_QUEST, "Quest");
	lf_map_marker_set_map_point(quest, 700.5, 300.5);
	lf_map_model_add_marker(model, quest);
	canvas = lf_map_canvas_new(400, 200);

	/* the world: the player and the quest */
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_WORLD, canvas), ==, 2);
	lf_map_model_get_transform(model, LF_MAP_TAB_WORLD, 400.0, 200.0, &t);
	lf_map_transform_apply(&t, 700.5, 300.5, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)lround(x), (gint)lround(y), p));
	lf_map_ink_get_color(LF_MAP_INK_QUEST, gold);
	g_assert_true(near_color(p, gold, 12));
	/* the region (the player's: 0) cannot place the quest across the border
	 * only when it is off the sheet: zoomed in on region 0 it is */
	lf_map_model_zoom(model, LF_MAP_TAB_REGION, 8.0);
	lf_map_model_centre_on(model, LF_MAP_TAB_REGION, 300.5, 300.5);
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_REGION, canvas), ==, 1);
	/* nothing in a town without a town */
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_TOWN, canvas), ==, 0);

	/* the dungeon, floor and inked: the player and a note */
	build_level(&level, FALSE);
	lf_map_model_set_context(model, LF_MAP_CONTEXT_DUNGEON);
	lf_map_model_set_dungeon(model, level.geometry, NULL, 101, 200);
	lf_map_model_set_player(model, 101, 200, "dungeon:101,200", feet, 0.0f);
	note = lf_map_marker_new(LF_MAP_MARKER_NOTE, "lever");
	lf_map_marker_set_position(note, "dungeon:101,200", spot);
	lf_map_model_add_marker(model, note);
	lf_map_model_set_dungeon_style(model, LF_DUNGEON_MAP_STYLE_FLOOR);
	lf_map_model_reset_view(model, LF_MAP_TAB_DUNGEON);
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_DUNGEON, canvas), ==, 2);
	lf_map_model_set_dungeon_style(model, LF_DUNGEON_MAP_STYLE_INKED);
	lf_map_model_reset_view(model, LF_MAP_TAB_DUNGEON);
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_DUNGEON, canvas), ==, 2);
	/* the classic style leaves the 3D to the GPU: markers on parchment */
	lf_map_model_set_dungeon_style(model, LF_DUNGEON_MAP_STYLE_CLASSIC);
	g_assert_cmpuint(lf_map_ink_paint_sheet(model, LF_MAP_TAB_DUNGEON, canvas), ==, 2);
	g_object_unref(level.geometry);
}

/*
 * M10 (U10.5): U10.2's roads on the world and region sheets.  Two
 * cities 40 map pixels apart on flat land get one road; the model inks
 * it between them, the sheet without a network has no road ink.
 */
static void
test_ink_roads(void)
{
	static const LfRoadNode nodes[] = {
		{ 280, 300, LF_LOCATION_TYPE_TOWN_CITY },
		{ 320, 300, LF_LOCATION_TYPE_TOWN_CITY }
	};
	g_autoptr(LfMapModel) model = NULL;
	g_autoptr(LfMapCanvas) canvas = NULL;
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *heights = NULL;
	gfloat feet[3] = { 5.0f, 0.0f, 5.0f };
	LfMapTransform t;
	guint8 brown[4];
	guint8 p[4];
	gdouble x;
	gdouble y;
	guint bare;
	guint inked;

	heights = g_new(guint8, 1000 * 500);
	memset(heights, 20, 1000 * 500);
	roads = lf_road_network_build(nodes, G_N_ELEMENTS(nodes), heights, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(roads);
	g_assert_cmpuint(lf_road_network_get_kind(roads, 300, 300), ==, LF_ROAD_KIND_ROAD);

	model = world_model();
	lf_map_model_set_context(model, LF_MAP_CONTEXT_WILDERNESS);
	lf_map_model_set_player(model, 100, 100, "exterior", feet, 0.0f);
	lf_map_ink_get_color(LF_MAP_INK_ROAD, brown);
	canvas = lf_map_canvas_new(400, 200);
	lf_map_model_zoom(model, LF_MAP_TAB_REGION, 8.0);
	lf_map_model_centre_on(model, LF_MAP_TAB_REGION, 300.5, 300.5);

	g_assert_null(lf_map_model_get_roads(model));
	lf_map_ink_paint_sheet(model, LF_MAP_TAB_REGION, canvas);
	bare = lf_map_canvas_count_near(canvas, brown, 16);

	lf_map_model_set_roads(model, roads);
	g_assert_true(lf_map_model_get_roads(model) == roads);
	lf_map_ink_paint_sheet(model, LF_MAP_TAB_REGION, canvas);
	inked = lf_map_canvas_count_near(canvas, brown, 40);
	g_assert_cmpuint(inked, >, bare + 40);
	/* the road passes under the midpoint between the cities */
	lf_map_model_get_transform(model, LF_MAP_TAB_REGION, 400.0, 200.0, &t);
	lf_map_transform_apply(&t, 300.5, 300.5, &x, &y);
	g_assert_true(lf_map_canvas_get_pixel(canvas, (gint)lround(x), (gint)lround(y), p));
	g_assert_true(near_color(p, brown, 60));
	/* the whole world draws it too, and edges off the sheet are skipped */
	lf_map_ink_paint_sheet(model, LF_MAP_TAB_WORLD, canvas);
	lf_map_model_get_transform(model, LF_MAP_TAB_WORLD, 400.0, 200.0, &t);
	g_assert_cmpuint(lf_map_ink_paint_roads(canvas, &t, roads), >, 30);

	lf_map_model_set_roads(model, NULL);
	g_assert_null(lf_map_model_get_roads(model));
}

/* ======================================================================
 * the held map
 * ====================================================================== */

static void
test_held_map(void)
{
	g_autoptr(LfHeldMap) held = NULL;
	gdouble q[8];
	gdouble u;
	gdouble v;
	gdouble x;
	gdouble y;
	gdouble u0;
	gdouble v0;
	gdouble u1;
	gdouble v1;

	held = lf_held_map_new();
	g_assert_false(lf_held_map_get_held(held));
	g_assert_false(lf_held_map_is_visible(held));
	/* lowered: the paper is below the view */
	lf_held_map_get_quad(held, 1280.0, 720.0, q);
	g_assert_cmpfloat(q[1], >, 720.0);

	/* raised over LF_HELD_MAP_RAISE_SECONDS */
	g_assert_true(lf_held_map_toggle(held));
	lf_held_map_update(held, LF_HELD_MAP_RAISE_SECONDS * 0.5);
	g_assert_cmpfloat_with_epsilon(lf_held_map_get_raise(held), 0.5, 1e-9);
	g_assert_true(lf_held_map_is_visible(held));
	lf_held_map_update(held, NAN);
	lf_held_map_update(held, -3.0);
	g_assert_cmpfloat_with_epsilon(lf_held_map_get_raise(held), 0.5, 1e-9);
	lf_held_map_update(held, 10.0);
	g_assert_cmpfloat(lf_held_map_get_raise(held), ==, 1.0);

	/* raised: on the screen, the far edge narrower, centred */
	lf_held_map_get_quad(held, 1280.0, 720.0, q);
	g_assert_cmpfloat(q[1], >, 0.0);
	g_assert_cmpfloat(q[7], <=, 720.0);
	g_assert_cmpfloat(q[2] - q[0], <, q[4] - q[6]);
	g_assert_cmpfloat_with_epsilon((q[2] - q[0]) / (q[4] - q[6]), LF_HELD_MAP_TILT, 1e-9);
	g_assert_cmpfloat_with_epsilon((q[0] + q[2]) * 0.5, 640.0, 1280.0 * 0.005);

	/* the inverse: the paper's middle is the sheet's middle at zoom 1 */
	g_assert_true(lf_held_map_screen_to_sheet(held, 1280.0, 720.0, (q[0] + q[2] + q[4] + q[6]) / 4.0,
	                                          (q[1] + q[7]) / 2.0, &u, &v));
	g_assert_cmpfloat_with_epsilon(u, 0.5, 1e-6);
	g_assert_cmpfloat_with_epsilon(v, 0.5, 1e-6);
	g_assert_false(lf_held_map_screen_to_sheet(held, 1280.0, 720.0, 2.0, 2.0, &u, &v));
	g_assert_false(lf_held_map_screen_to_sheet(held, 1280.0, 720.0, NAN, 300.0, &u, &v));

	/* zoomed and panned: there and back again */
	lf_held_map_zoom(held, 3.0);
	lf_held_map_pan(held, 0.25, -0.1);
	lf_held_map_get_window(held, &u0, &v0, &u1, &v1);
	g_assert_cmpfloat_with_epsilon(u1 - u0, 1.0 / 3.0, 1e-9);
	g_assert_true(lf_held_map_sheet_to_screen(held, 1280.0, 720.0, u0 + 0.1, v0 + 0.2, &x, &y));
	g_assert_true(lf_held_map_screen_to_sheet(held, 1280.0, 720.0, x, y, &u, &v));
	g_assert_cmpfloat_with_epsilon(u, u0 + 0.1, 1e-9);
	g_assert_cmpfloat_with_epsilon(v, v0 + 0.2, 1e-9);
	/* a sheet point outside the window is not drawn */
	g_assert_false(lf_held_map_sheet_to_screen(held, 1280.0, 720.0, u1 + 0.05, v0 + 0.1, &x, &y));

	/* clamps: zoom, and the window never leaves the sheet */
	lf_held_map_zoom(held, 100.0);
	g_assert_cmpfloat(lf_held_map_get_zoom(held), ==, LF_HELD_MAP_ZOOM_MAX);
	lf_held_map_pan(held, 50.0, 50.0);
	lf_held_map_get_window(held, NULL, NULL, &u1, &v1);
	g_assert_cmpfloat_with_epsilon(u1, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(v1, 1.0, 1e-9);
	lf_held_map_centre_on(held, -4.0, 0.5);
	lf_held_map_get_window(held, &u0, NULL, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(u0, 0.0, 1e-9);
	lf_held_map_zoom(held, 0.0);
	lf_held_map_zoom(held, NAN);
	g_assert_cmpfloat(lf_held_map_get_zoom(held), ==, LF_HELD_MAP_ZOOM_MAX);
	lf_held_map_reset(held);
	g_assert_cmpfloat(lf_held_map_get_zoom(held), ==, 1.0);

	/* lowered again over the same time */
	lf_held_map_set_held(held, FALSE);
	lf_held_map_update(held, LF_HELD_MAP_RAISE_SECONDS);
	g_assert_false(lf_held_map_is_visible(held));
}

/* ======================================================================
 * the enums' names
 * ====================================================================== */

/* the value of a nick, -1 for none */
static gint
nick(
	GType        type,
	const gchar *name
){
	gint value;

	if (!lf_enum_from_nick(type, name, &value))
		return -1;
	return value;
}

static void
test_nicks(void)
{
	g_assert_cmpint(nick(LF_TYPE_MAP_TAB, "dungeon"), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpint(nick(LF_TYPE_MAP_CONTEXT, "building"), ==, LF_MAP_CONTEXT_BUILDING);
	g_assert_cmpint(nick(LF_TYPE_MAP_WINDOW_STYLE, "unified"), ==, LF_MAP_WINDOW_STYLE_UNIFIED);
	g_assert_cmpint(nick(LF_TYPE_DUNGEON_MAP_STYLE, "inked"), ==, LF_DUNGEON_MAP_STYLE_INKED);
	g_assert_cmpint(nick(LF_TYPE_MAP_MARKER_KIND, "pin"), ==, LF_MAP_MARKER_PIN);
	g_assert_cmpint(nick(LF_TYPE_MAP_GLYPH, "flag"), ==, LF_MAP_GLYPH_FLAG);
	g_assert_cmpint(nick(LF_TYPE_MAP_INK, "sea"), ==, LF_MAP_INK_SEA);
	g_assert_cmpint(nick(LF_TYPE_MAP_FLOOR_CELL, "door"), ==, LF_MAP_FLOOR_CELL_DOOR);
	g_assert_cmpint(nick(LF_TYPE_UI_WINDOW_KIND, "map"), ==, LF_UI_WINDOW_KIND_MAP);
	g_assert_cmpint(nick(LF_TYPE_MAP_TAB, "attic"), ==, -1);
	g_assert_true(G_TYPE_IS_FLAGS(LF_TYPE_MAP_PLACE_FILTER));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/map/contexts", test_contexts);
	g_test_add_func("/map/filters", test_filters);
	g_test_add_func("/map/regions", test_regions);
	g_test_add_func("/map/transforms", test_transforms);
	g_test_add_func("/map/views", test_views);
	g_test_add_func("/map/markers", test_markers);
	g_test_add_func("/map/floors/two-storeys", test_floors_two_storeys);
	g_test_add_func("/map/floors/stacked", test_floors_stacked);
	g_test_add_func("/map/floors/reveal-and-edges", test_floors_reveal_and_edges);
	g_test_add_func("/map/floors/model", test_floors_model);
	g_test_add_func("/map/canvas", test_canvas);
	g_test_add_func("/map/ink/world", test_ink_world);
	g_test_add_func("/map/ink/floor-and-dungeon", test_ink_floor_and_dungeon);
	g_test_add_func("/map/ink/town-and-markers", test_ink_town_and_markers);
	g_test_add_func("/map/ink/sheet", test_ink_sheet);
	g_test_add_func("/map/ink/roads", test_ink_roads);
	g_test_add_func("/map/held", test_held_map);
	g_test_add_func("/map/nicks", test_nicks);
	return g_test_run();
}
