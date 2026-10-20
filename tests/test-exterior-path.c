/*
 * test-exterior-path.c - the exterior walking planner on synthetic ground
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a height-field terrain and boxes for walls and houses.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

/* flat ground at y = 0, water (no ground) for x < -200 */
static gboolean
flat_terrain(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	(void)z;
	(void)user_data;
	*height = x < -200.0f ? -50.0f : 0.0f;
	return TRUE;
}

static void
tri(
	LfCollisionGeometry *g,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

/* an axis-aligned wall box from (x0, 0, z0) to (x1, h, z1), the four sides and the top */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat h
){
	gfloat p[8][3] = {
		{ x0, 0, z0 }, { x1, 0, z0 }, { x1, 0, z1 }, { x0, 0, z1 },
		{ x0, h, z0 }, { x1, h, z0 }, { x1, h, z1 }, { x0, h, z1 }
	};
	static const gint quads[5][4] = {
		{ 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 }, { 4, 5, 6, 7 }
	};
	gint i;

	for (i = 0; i < 5; i++) {
		tri(g, p[quads[i][0]], p[quads[i][1]], p[quads[i][2]]);
		tri(g, p[quads[i][0]], p[quads[i][2]], p[quads[i][3]]);
	}
}

/* a floating slab (a landing) from (x0, bottom, z0) to (x1, top, z1): the six sides */
static void
slab(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat bottom,
	gfloat top
){
	gfloat p[8][3] = {
		{ x0, bottom, z0 }, { x1, bottom, z0 }, { x1, bottom, z1 }, { x0, bottom, z1 },
		{ x0, top, z0 }, { x1, top, z0 }, { x1, top, z1 }, { x0, top, z1 }
	};
	static const gint quads[6][4] = {
		{ 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 }, { 4, 5, 6, 7 }, { 3, 2, 1, 0 }
	};
	gint i;

	for (i = 0; i < 6; i++) {
		tri(g, p[quads[i][0]], p[quads[i][1]], p[quads[i][2]]);
		tri(g, p[quads[i][0]], p[quads[i][2]], p[quads[i][3]]);
	}
}

static LfCollisionWorld *
make_world(
	const gfloat (*walls)[4],
	guint n_walls
){
	LfCollisionWorld *world;
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	guint i;

	world = lf_collision_world_new();
	lf_collision_world_set_terrain_func(world, flat_terrain, NULL, NULL);
	for (i = 0; i < n_walls; i++)
		box(geometry, walls[i][0], walls[i][1], walls[i][2], walls[i][3], 4.0f);
	if (n_walls > 0)
		g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/* every segment of the path is clear of walls at chest height */
static gboolean
path_is_clear(
	LfCollisionWorld *world,
	const gfloat     *path,
	guint             n_floats
){
	guint i;

	for (i = 0; i + 5 < n_floats; i += 3) {
		gfloat from[3];
		gfloat direction[3];
		gfloat length;

		from[0] = path[i];
		from[1] = 1.2f;
		from[2] = path[i + 2];
		direction[0] = path[i + 3] - path[i];
		direction[1] = 0.0f;
		direction[2] = path[i + 5] - path[i + 2];
		length = hypotf(direction[0], direction[2]);
		if (length <= 0.0f)
			continue;
		direction[0] /= length;
		direction[2] /= length;
		if (lf_collision_world_raycast(world, from, direction, length, NULL))
			return FALSE;
	}
	return TRUE;
}

/* open ground: the straight line, a probe and two rays a cell */
static void
test_straight(void)
{
	g_autoptr(LfCollisionWorld) world = make_world(NULL, 0);
	LfExteriorPathStats stats;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 120, 0, 90 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, &stats);
	g_assert_nonnull(path);
	g_assert_cmpuint(n, ==, 6);
	g_assert_true(stats.straight);
	g_assert_cmpuint(stats.expanded, ==, 0);
	/* 150 m at 2 m cells: about 75 probes and 300 rays (knee, its two sides, chest), far
	 * below a search's thousands */
	g_assert_cmpuint(stats.probes, <=, 80);
	g_assert_cmpuint(stats.rays, <=, 320);
	g_assert_cmpfloat_with_epsilon(path[3], 120.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(path[5], 90.0f, 1e-3f);
}

/* a long wall across the line: the path goes round it and stays clear */
static void
test_around_wall(void)
{
	static const gfloat walls[][4] = { { 40, -30, 44, 40 } };
	g_autoptr(LfCollisionWorld) world = make_world(walls, 1);
	LfExteriorPathStats stats;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 100, 0, 0 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, &stats);
	g_assert_nonnull(path);
	g_assert_false(stats.straight);
	g_assert_cmpuint(n, >, 6);
	g_assert_cmpuint(n, <, 60);
	g_assert_true(path_is_clear(world, path, n));
	g_assert_cmpfloat_with_epsilon(path[n - 3], 100.0f, 1e-3f);
	g_assert_cmpfloat(stats.short_by, <, 3.0f);
}

/* a goal in the face of a wall (a door): the path ends at the goal, short of it by a cell or two */
static void
test_door_in_wall(void)
{
	static const gfloat walls[][4] = { { 30, -10, 40, 10 } };
	g_autoptr(LfCollisionWorld) world = make_world(walls, 1);
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 30, 0, 0 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, NULL);
	g_assert_nonnull(path);
	g_assert_cmpfloat_with_epsilon(path[n - 3], 30.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(path[n - 1], 0.0f, 1e-3f);
}

/* a far goal is clamped into the grid, the plan still heads for it */
static void
test_far_goal(void)
{
	g_autoptr(LfCollisionWorld) world = make_world(NULL, 0);
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 1500, 0, 0 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, NULL);
	g_assert_nonnull(path);
	g_assert_cmpuint(n, >=, 6);
	g_assert_cmpfloat(path[n - 3], >, 100.0f);
	g_assert_cmpfloat(path[n - 3], <, 1500.0f);
}

/* a world from a built geometry over the flat terrain */
static LfCollisionWorld *
world_from(LfCollisionGeometry *geometry)
{
	LfCollisionWorld *world;
	g_autoptr(GError) error = NULL;

	world = lf_collision_world_new();
	lf_collision_world_set_terrain_func(world, flat_terrain, NULL, NULL);
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/* every corner within @slack of the ground level (y 0) */
static void
assert_on_ground(
	const gfloat *path,
	guint         n_floats,
	gfloat        slack
){
	guint i;

	for (i = 0; i + 2 < n_floats; i += 3)
		g_assert_cmpfloat(fabsf(path[i + 1]), <=, slack);
}

/*
 * M22 integration (Castle Daggerfall's raised landing, m8-waypoint): a
 * door on a landing 7.7 m over the ground the walker stands on.  The
 * straight line runs under the landing; the plan's last corner (the
 * goal) must be on the walker's level, not over its head.
 */
static void
test_landing_overhead(void)
{
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 10, 7.7f, 0 };
	guint n;

	slab(geometry, 6, -6, 14, 6, 7.0f, 7.7f);
	world = world_from(geometry);
	path = lf_exterior_path_plan(world, feet, goal, &n, NULL);
	g_assert_nonnull(path);
	assert_on_ground(path, n, LF_EXTERIOR_PATH_CELL * 0.5f);
	g_assert_cmpfloat_with_epsilon(path[n - 3], 10.0f, 1e-3f);
}

/* the same with a wall across the line: the grid search's corners and its goal stay on the ground */
static void
test_landing_overhead_search(void)
{
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	LfExteriorPathStats stats;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 12, 7.7f, 0 };
	guint n;

	slab(geometry, 8, -6, 16, 6, 7.0f, 7.7f);
	box(geometry, 3, -4, 4, 4, 4.0f);
	world = world_from(geometry);
	path = lf_exterior_path_plan(world, feet, goal, &n, &stats);
	g_assert_nonnull(path);
	g_assert_false(stats.straight);
	assert_on_ground(path, n, LF_EXTERIOR_PATH_CELL * 0.5f);
}

/* a platform reached by steps is the walker's level: the goal keeps its height */
static void
test_terrace_reached(void)
{
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 15, 2.0f, 0 };
	guint n;

	box(geometry, 3, -6, 5, 6, 0.5f);
	box(geometry, 5, -6, 7, 6, 1.0f);
	box(geometry, 7, -6, 9, 6, 1.5f);
	box(geometry, 9, -6, 20, 6, 2.0f);
	world = world_from(geometry);
	path = lf_exterior_path_plan(world, feet, goal, &n, NULL);
	g_assert_nonnull(path);
	g_assert_cmpfloat_with_epsilon(path[n - 2], 2.0f, 1e-3f);
}

/* no ground under the feet: no path */
static void
test_no_ground(void)
{
	g_autoptr(LfCollisionWorld) world = make_world(NULL, 0);
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { -300, 100, 0 };
	gfloat goal[3] = { 0, 0, 0 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, NULL);
	g_assert_null(path);
	g_assert_cmpuint(n, ==, 0);
}

/* a maze of houses: the search stays within its budget on a 200 m walk */
static void
test_cost(void)
{
	static const gfloat walls[][4] = {
		{ 20, -40, 24, 30 }, { 50, -30, 54, 40 }, { 80, -40, 84, 30 }, { 110, -30, 114, 40 },
		{ 140, -40, 144, 30 }, { 170, -30, 174, 40 }
	};
	g_autoptr(LfCollisionWorld) world = make_world(walls, G_N_ELEMENTS(walls));
	LfExteriorPathStats stats;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 200, 0, 0 };
	guint n;

	path = lf_exterior_path_plan(world, feet, goal, &n, &stats);
	g_assert_nonnull(path);
	g_assert_true(path_is_clear(world, path, n));
	g_assert_cmpfloat_with_epsilon(path[n - 3], 200.0f, 1e-3f);
	g_assert_cmpuint(stats.expanded, <, 12000);
	g_assert_cmpuint(stats.probes + stats.rays, <, 120000);
}

/* a slit narrower than the walker's capsule between two walls: the one
 * centre ray would pass, the side rays at the knee see the walls */
static void
test_slit(void)
{
	static const gfloat walls[][4] = { { 40, -40, 44, -0.2f }, { 40, 0.2f, 44, 40 } };
	g_autoptr(LfCollisionWorld) world = make_world(walls, G_N_ELEMENTS(walls));
	LfExteriorPathStats stats;
	g_autofree gfloat *path = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat goal[3] = { 100, 0, 0 };
	gfloat from[3] = { 0, 0.55f, 0 };
	gfloat direction[3] = { 1, 0, 0 };
	guint n;
	guint i;

	/* the centre line itself is open */
	g_assert_false(lf_collision_world_raycast(world, from, direction, 100.0f, NULL));
	path = lf_exterior_path_plan(world, feet, goal, &n, &stats);
	g_assert_nonnull(path);
	g_assert_false(stats.straight);
	g_assert_true(path_is_clear(world, path, n));
	/* the path goes round the walls' ends, not through the slit */
	for (i = 0; i + 2 < n; i += 3) {
		if (path[i] > 38.0f && path[i] < 46.0f)
			g_assert_cmpfloat(fabsf(path[i + 2]), >, 39.0f);
	}
	g_assert_cmpfloat_with_epsilon(path[n - 3], 100.0f, 1e-3f);
}

/* the next corner: the first not reached, and a passed corner stays passed */
static void
test_next_corner(void)
{
	static const gfloat path[] = { 0, 0, 0, 10, 0, 0, 10, 0, 10, 20, 0, 10 };
	gfloat feet[3] = { 0, 0, 0 };
	guint reached;
	guint corner;

	reached = 0;
	/* at the start: the start is reached, the second corner is next */
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 3);
	g_assert_cmpuint(reached, ==, 3);

	/* at the second corner: the third */
	feet[0] = 9.5f;
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 6);
	g_assert_cmpuint(reached, ==, 6);

	/* stepping back to the edge of the second corner's circle (nearest
	 * to it, just outside): the third stays the corner, no flicker */
	feet[0] = 8.5f;
	feet[2] = -0.2f;
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 6);
	/* back at the very start: still the third, the index only grows */
	feet[0] = 0.0f;
	feet[2] = 0.0f;
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 6);
	g_assert_cmpuint(reached, ==, 6);

	/* past every corner: the goal (the last), even within its radius */
	feet[0] = 20.0f;
	feet[2] = 10.0f;
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 9);
	/* a stale index past the end is clamped to the last corner */
	reached = 99;
	corner = lf_exterior_path_next_corner(path, G_N_ELEMENTS(path), feet, 1.4f, &reached);
	g_assert_cmpuint(corner, ==, 9);
	g_assert_cmpuint(reached, ==, 9);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/exterior-path/straight", test_straight);
	g_test_add_func("/exterior-path/around-wall", test_around_wall);
	g_test_add_func("/exterior-path/door-in-wall", test_door_in_wall);
	g_test_add_func("/exterior-path/far-goal", test_far_goal);
	g_test_add_func("/exterior-path/no-ground", test_no_ground);
	g_test_add_func("/exterior-path/cost", test_cost);
	g_test_add_func("/exterior-path/slit", test_slit);
	g_test_add_func("/exterior-path/next-corner", test_next_corner);
	g_test_add_func("/exterior-path/landing-overhead", test_landing_overhead);
	g_test_add_func("/exterior-path/landing-overhead-search", test_landing_overhead_search);
	g_test_add_func("/exterior-path/terrace-reached", test_terrace_reached);
	return g_test_run();
}
