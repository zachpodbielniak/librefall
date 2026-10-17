/*
 * test-flight-path.c - routes through free space for a flying capsule
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lf_flight_path_find(), lf_flight_path_reach() and
 * lf_flight_path_is_clear() over synthetic
 * collision: an open floor, a chasm, a wall with a window high up, a
 * sealed room, and bad arguments.  See docs/physics/flight-path.org.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#define RADIUS (0.35f)
#define HEIGHT (1.8f)

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

/* axis-aligned box, twelve triangles */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

static LfCollisionWorld *
world_of(LfCollisionGeometry *g)
{
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, g, &error));
	g_assert_no_error(error);
	return world;
}

/*
 * The test level (engine units, Y up):
 *
 * - two floor slabs (top y = 0), x in [-10, -2] and [4, 12], z in
 *   [-4, 4], with a chasm between them (its bottom 20 m down);
 * - a wall at x in [12, 13], 120 m high and wide around the far end,
 *   with a window at y in [6, 9], z in [-1, 1];
 * - a landing behind the wall: floor x in [13, 20], top y = 0;
 * - a sealed box room (walls, floor, roof) around x, z in [30, 36].
 */
static LfCollisionWorld *
make_world(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();

	box(g, -10, -1, -4, -2, 0, 4);
	box(g, 4, -1, -4, 12, 0, 4);
	box(g, -10, -21, -4, 20, -20, 4);
	/* the wall with its window: 120 m square, so a way around it is a
	 * long detour the search does not take */
	box(g, 12, -60, -60, 13, 6, 60);
	box(g, 12, 9, -60, 13, 60, 60);
	box(g, 12, 6, -60, 13, 9, -1);
	box(g, 12, 6, 1, 13, 9, 60);
	box(g, 13, -1, -4, 20, 0, 4);
	/* the sealed room */
	box(g, 30, -1, 30, 36, 0, 36);
	box(g, 30, 4, 30, 36, 5, 36);
	box(g, 29, -1, 29, 30, 5, 37);
	box(g, 36, -1, 29, 37, 5, 37);
	box(g, 30, -1, 29, 36, 5, 30);
	box(g, 30, -1, 36, 36, 5, 37);
	return world_of(g);
}

/* every leg of @points flies clear; returns the highest waypoint */
static gfloat
check_legs(
	LfCollisionWorld *world,
	const gfloat     *points,
	guint             n_floats
){
	gfloat top;
	guint i;

	g_assert_cmpuint(n_floats % 3, ==, 0);
	g_assert_cmpuint(n_floats, >=, 6);
	top = points[1];
	for (i = 0; i + 3 < n_floats; i += 3) {
		g_assert_true(lf_flight_path_is_clear(world, points + i, points + i + 3, RADIUS, HEIGHT));
		top = MAX(top, points[i + 4]);
	}
	return top;
}

static void
test_clear(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	gfloat on_floor[3] = { -8, 0, 0 };
	gfloat along[3] = { -3, 0, 2 };
	gfloat into_wall[3] = { 14, 0, 0 };
	gfloat up[3] = { -8, 3, 0 };

	/* standing on a floor, flying along it and up from it is clear */
	g_assert_true(lf_flight_path_is_clear(world, on_floor, along, RADIUS, HEIGHT));
	g_assert_true(lf_flight_path_is_clear(world, on_floor, up, RADIUS, HEIGHT));
	/* through the wall is not */
	g_assert_false(lf_flight_path_is_clear(world, along, into_wall, RADIUS, HEIGHT));
}

static void
test_straight(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *points = NULL;
	gfloat start[3] = { -8, 0, 0 };
	gfloat goal[3] = { 8, 0, 1 };
	guint n;

	/* across the chasm in one leg, a hand's breadth over the floors */
	start[1] = 0.2f;
	goal[1] = 0.2f;
	points = lf_flight_path_find(world, start, goal, RADIUS, HEIGHT, 0.0f, 0, &n, &error);
	g_assert_no_error(error);
	g_assert_nonnull(points);
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpfloat(points[0], ==, start[0]);
	g_assert_cmpfloat(points[5], ==, goal[2]);
	g_clear_pointer(&points, g_free);

	/* from feet sunk in the floor: lifted out first, then flown */
	start[1] = -0.04f;
	goal[1] = 0.0f;
	points = lf_flight_path_find(world, start, goal, RADIUS, HEIGHT, 0.0f, 0, &n, &error);
	g_assert_no_error(error);
	g_assert_nonnull(points);
	g_assert_cmpfloat(points[1], ==, start[1]);
	g_assert_cmpfloat(points[4], >, start[1]);
	g_assert_cmpfloat(points[n - 1], ==, goal[2]);
}

static void
test_window(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *points = NULL;
	gfloat start[3] = { -8, 0, 0 };
	gfloat goal[3] = { 17, 0, 0 };
	guint n;

	/* over the chasm, up to the window, through it, down to the landing */
	points = lf_flight_path_find(world, start, goal, RADIUS, HEIGHT, 0.0f, 0, &n, &error);
	g_assert_no_error(error);
	g_assert_nonnull(points);
	g_assert_cmpfloat(check_legs(world, points, n), >=, 6.0f - HEIGHT);
	g_assert_cmpfloat(points[n - 3], ==, goal[0]);
	/* shortened: a handful of legs, not a lattice walk */
	g_assert_cmpuint(n / 3, <=, 8);
}

static void
test_sealed(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *points = NULL;
	gfloat start[3] = { -8, 0, 0 };
	gfloat inside[3] = { 33, 0, 33 };
	guint n;

	points = lf_flight_path_find(world, start, inside, RADIUS, HEIGHT, 0.0f, 20000, &n, &error);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_null(points);
	g_assert_cmpuint(n, ==, 0);
}

static void
test_invalid(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	gfloat start[3] = { -8, 0, 0 };
	gfloat goal[3] = { 8, 0, 0 };
	gfloat far[3] = { 3.0e6f, 0, 0 };
	gfloat nan_goal[3] = { 0, 0, 0 };
	guint n;

	nan_goal[1] = NAN;
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_flight_path_find(world, start, goal, 0.0f, HEIGHT, 0.0f, 0, &n, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_flight_path_find(world, start, goal, RADIUS, 0.5f, 0.0f, 0, &n, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_flight_path_find(world, start, goal, RADIUS, HEIGHT, 0.05f, 0, &n, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_flight_path_find(world, start, far, RADIUS, HEIGHT, 1.0f, 0, &n, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_flight_path_find(world, start, nan_goal, RADIUS, HEIGHT, 0.0f, 0, &n, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_reach(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	gfloat start[3] = { -8, 0, 0 };
	/* the landing behind the window, inside the sealed room, the far
	 * slab, and one buried in the far slab deeper than any lift */
	gfloat goals[12] = { 17, 0, 0, 33, 0, 33, 8, 0, 0, 8, -0.95f, 0 };
	gboolean reached[4];
	gint count;

	count = lf_flight_path_reach(world, start, goals, 12, RADIUS, HEIGHT, 0.0f, 0, reached, &error);
	g_assert_no_error(error);
	g_assert_cmpint(count, ==, 2);
	g_assert_true(reached[0]);
	g_assert_false(reached[1]);
	g_assert_true(reached[2]);
	g_assert_false(reached[3]);

	/* no goals: nothing, no error */
	g_assert_cmpint(lf_flight_path_reach(world, start, NULL, 0, RADIUS, HEIGHT, 0.0f, 0, NULL, &error),
	                ==, 0);
	g_assert_no_error(error);

	/* goals not in threes */
	g_assert_cmpint(lf_flight_path_reach(world, start, goals, 4, RADIUS, HEIGHT, 0.0f, 0, reached,
	                                     &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/flight-path/clear", test_clear);
	g_test_add_func("/flight-path/straight", test_straight);
	g_test_add_func("/flight-path/window", test_window);
	g_test_add_func("/flight-path/sealed", test_sealed);
	g_test_add_func("/flight-path/invalid", test_invalid);
	g_test_add_func("/flight-path/reach", test_reach);
	return g_test_run();
}
