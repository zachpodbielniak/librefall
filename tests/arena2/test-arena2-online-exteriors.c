/*
 * test-arena2-online-exteriors.c - a server-run exterior's plan and walk
 *                                  grid on real data (the gaps pass G1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in: uses $LIBREFALL_ARENA2 or the autodetected install; every test
 * skips without data.  The session source plans the city of Daggerfall's
 * map pixel and a wilderness pixel beside it: the ground grid, the town's
 * area and the walk grid rasterized from the pixel scene's walls; the
 * time of the plan and of walks across the city (outside its walls to
 * its middle, one side to the other) is measured and printed, and the
 * walks are found through the gates (no straight line crosses the walls).
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "online/lf-walk-grid-private.h"

static gchar *arena2 = NULL;

typedef struct {
	gdouble  plan_ms;
	guint    blocked;
	guint    water;
	guint    size;
	LfWalkGrid *grid;
	gdouble  rect[4];
	gboolean has_rect;
} Measured;

static void
measure(
	LfServerSessionSource *source,
	const gchar           *key,
	Measured              *out
){
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) walk = NULL;
	g_autoptr(GVariant) cells = NULL;
	g_autoptr(GVariant) exterior = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gdouble cell;
	guint32 size;
	gint64 start;
	gsize n;
	gsize i;

	memset(out, 0, sizeof(*out));
	start = g_get_monotonic_time();
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), key, &error);
	out->plan_ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0;
	g_assert_no_error(error);
	g_assert_true(lf_server_world_check_plan(plan, &error));
	g_assert_no_error(error);
	walk = g_variant_lookup_value(plan, "walk", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(walk);
	cells = g_variant_lookup_value(walk, "cells", G_VARIANT_TYPE_BYTESTRING);
	g_assert_true(g_variant_lookup(walk, "cell", "d", &cell));
	g_assert_true(g_variant_lookup(walk, "size", "u", &size));
	data = (const guint8 *)g_variant_get_data(cells);
	n = g_variant_get_size(cells);
	for (i = 0; i < n; i++) {
		if (data[i] == LF_WALK_GRID_BLOCKED)
			out->blocked++;
		else if (data[i] == LF_WALK_GRID_WATER)
			out->water++;
	}
	out->size = size;
	out->grid = lf_walk_grid_new(size, cell, data, n);
	exterior = g_variant_lookup_value(plan, "exterior", G_VARIANT_TYPE_VARDICT);
	out->has_rect = g_variant_lookup(exterior, "location", "(dddd)", &out->rect[0], &out->rect[1], &out->rect[2],
	                                 &out->rect[3]);
}

/* a walk across the grid, timed; NULL when there is no way */
static gfloat *
timed_walk(
	LfWalkGrid    *grid,
	const gdouble *from,
	const gdouble *to,
	guint         *n,
	guint         *expanded,
	gdouble       *ms
){
	gfloat *path;
	gint64 start;

	start = g_get_monotonic_time();
	path = lf_walk_grid_find_path(grid, from, to, LF_WALK_GRID_MAX_EXPANDED, n, expanded);
	*ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0;
	return path;
}

static void
test_daggerfall(void)
{
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *city = NULL;
	g_autofree gchar *wild = NULL;
	g_autofree gfloat *across = NULL;
	g_autofree gfloat *inwards = NULL;
	LfMapsFile *maps;
	LfLocation *location;
	Measured town;
	Measured wilds;
	guint region;
	guint index;
	guint n;
	guint expanded;
	gdouble ms;
	gdouble south[3];
	gdouble middle[3];
	gdouble west[3];
	gdouble east[3];
	gint x;
	gint y;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	maps = lf_server_session_source_get_maps(source);
	g_assert_true(lf_maps_file_find_location(maps, "Daggerfall", "Daggerfall", &region, &index, &error));
	location = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	x = lf_location_get_summary(location)->map_pixel_x;
	y = lf_location_get_summary(location)->map_pixel_y;
	lf_location_unref(location);
	city = g_strdup_printf("exterior:%d,%d", x, y);
	wild = g_strdup_printf("exterior:%d,%d", x, y + 3);

	measure(source, city, &town);
	measure(source, wild, &wilds);
	g_printerr("# %s (Daggerfall): plan %.1f ms, grid %u x %u, %u blocked, %u water\n", city, town.plan_ms,
	           town.size, town.size, town.blocked, town.water);
	g_printerr("# %s (wilderness): plan %.1f ms, %u blocked, %u water\n", wild, wilds.plan_ms, wilds.blocked,
	           wilds.water);
	g_assert_true(town.has_rect);
	/* a city's buildings and walls block many cells; the wilds few */
	g_assert_cmpuint(town.blocked, >, 2000u);
	g_assert_cmpuint(town.blocked, >, wilds.blocked * 4u);

	/* from outside the south wall to the middle, from west to east: through the gates */
	south[0] = (town.rect[0] + town.rect[2]) * 0.5;
	south[1] = 0.0;
	south[2] = MIN(town.rect[3] + 20.0, -2.0);
	middle[0] = south[0];
	middle[1] = 0.0;
	middle[2] = (town.rect[1] + town.rect[3]) * 0.5;
	west[0] = MAX(town.rect[0] - 20.0, 2.0);
	west[1] = 0.0;
	west[2] = middle[2];
	east[0] = MIN(town.rect[2] + 20.0, LF_TERRAIN_SIZE - 2.0);
	east[1] = 0.0;
	east[2] = middle[2];
	g_printerr("# town area x %.0f .. %.0f, z %.0f .. %.0f; west cell %u, east cell %u, middle %u\n",
	           town.rect[0], town.rect[2], town.rect[1], town.rect[3], lf_walk_grid_get(town.grid, west[0], west[2]),
	           lf_walk_grid_get(town.grid, east[0], east[2]), lf_walk_grid_get(town.grid, middle[0], middle[2]));
	g_assert_false(lf_walk_grid_line_clear(town.grid, west, east));
	inwards = timed_walk(town.grid, south, middle, &n, &expanded, &ms);
	g_printerr("# south gate to the middle: %s, %u points, %u cells expanded, %.2f ms\n",
	           inwards != NULL ? "found" : "none", n, expanded, ms);
	across = timed_walk(town.grid, west, east, &n, &expanded, &ms);
	g_printerr("# west to east across the city: %s, %u points, %u cells expanded, %.2f ms\n",
	           across != NULL ? "found" : "none", n, expanded, ms);
	g_assert_nonnull(across);
	/* every leg of the way is clear of the walls */
	{
		guint i;

		for (i = 0; i + 1 < n; i++) {
			gdouble a[3] = { across[i * 3], 0.0, across[i * 3 + 2] };
			gdouble b[3] = { across[(i + 1) * 3], 0.0, across[(i + 1) * 3 + 2] };

			g_assert_true(lf_walk_grid_line_clear(town.grid, a, b));
		}
	}
	lf_walk_grid_free(town.grid);
	lf_walk_grid_free(wilds.grid);
}

int
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-exteriors/daggerfall", test_daggerfall);
	return g_test_run();
}
