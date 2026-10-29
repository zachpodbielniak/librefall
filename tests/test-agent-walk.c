/*
 * test-agent-walk.c - the agent walker's collision tests (M24)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pieces of LfAgent's dungeon walker that only ask the collision
 * world (src/agent/lf-agent-private.h), against synthetic rooms:
 *
 *   sight     a path corner is turned to early only when the player's
 *             capsule walks straight to the next one: a wall, a closed
 *             doorway, a bevel taller than the motor's step and a wall
 *             end the shoulder clips hide it; a kerb under the step and
 *             open floor do not
 *   lean      walking along a ledge, the walker leans toward the side
 *             that has floor; with floor (or none) on both sides it
 *             walks straight
 *
 * The rest of the walker (doors opened ahead, locks, the route itself)
 * plays on real data: tests/play/m24-dungeon-walk.lua.
 */

#include <librefall.h>

#include <math.h>

#include "agent/lf-agent-private.h"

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

/* an axis-aligned solid box */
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
world_of(LfCollisionGeometry *geometry)
{
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/*
 * The sight test.  A floor 20 x 20 m at y = 0 and, along x = 0:
 *   - a wall 3 m tall from z = 2 to z = 4 (the closed doorway's slab);
 *   - a bevel 0.6 m tall from z = -4 to z = -2 (taller than the step);
 *   - a kerb 0.2 m tall from z = -8 to z = -6 (under the step);
 *   - a wall end at x = 5.2 .. 6, z = 6 .. 9 (the corner a shoulder clips).
 */
static void
test_sight(void)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(LfCollisionWorld) world = NULL;
	gfloat feet[3];
	gfloat corner[3];

	geometry = lf_collision_geometry_new();
	box(geometry, -10.0f, -1.0f, -10.0f, 10.0f, 0.0f, 10.0f);
	box(geometry, -0.1f, 0.0f, 2.0f, 0.1f, 3.0f, 4.0f);
	box(geometry, -0.3f, 0.0f, -4.0f, 0.3f, 0.6f, -2.0f);
	box(geometry, -0.3f, 0.0f, -8.0f, 0.3f, 0.2f, -6.0f);
	box(geometry, 5.2f, 0.0f, 6.0f, 6.0f, 3.0f, 9.0f);
	world = world_of(geometry);

	/* --- open floor: in sight --- */
	feet[0] = -3.0f; feet[1] = 0.0f; feet[2] = -9.0f;
	corner[0] = 3.0f; corner[1] = 0.0f; corner[2] = -9.0f;
	g_assert_true(lf_agent_sight_clear(world, feet, corner));
	/* the same point: nothing to look past */
	g_assert_true(lf_agent_sight_clear(world, feet, feet));

	/* --- through the slab: hidden --- */
	feet[2] = corner[2] = 3.0f;
	g_assert_false(lf_agent_sight_clear(world, feet, corner));

	/* --- over the 0.6 m bevel: hidden (the motor steps 0.4 m) --- */
	feet[2] = corner[2] = -3.0f;
	g_assert_false(lf_agent_sight_clear(world, feet, corner));

	/* --- over the 0.2 m kerb: in sight (it is stepped over) --- */
	feet[2] = corner[2] = -7.0f;
	g_assert_true(lf_agent_sight_clear(world, feet, corner));

	/* --- past a wall end: the middle ray misses it by 0.3 m, the
	 * shoulder does not (the capsule's radius is 0.35 m) --- */
	feet[0] = 4.9f; feet[2] = 5.0f;
	corner[0] = 4.9f; corner[2] = 9.5f;
	g_assert_false(lf_agent_sight_clear(world, feet, corner));
	/* a metre clear of it: in sight */
	feet[0] = corner[0] = 4.0f;
	g_assert_true(lf_agent_sight_clear(world, feet, corner));
}

/*
 * The lean.  A ledge: floor x < 0 at y = 0, a drop to y = -3 for x > 0.
 * Walking north (+z, yaw 0) the motor's right is -x: the floor is on the
 * right near the edge.
 */
static void
test_lean(void)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(LfCollisionWorld) world = NULL;
	gfloat feet[3];
	gfloat lean;

	geometry = lf_collision_geometry_new();
	box(geometry, -10.0f, -1.0f, -10.0f, 0.0f, 0.0f, 10.0f);
	box(geometry, 0.0f, -4.0f, -10.0f, 10.0f, -3.0f, 10.0f);
	world = world_of(geometry);

	/* --- at the edge walking north: floor on the right (-x), none on
	 * the left (+x): lean right --- */
	feet[0] = -0.2f; feet[1] = 0.0f; feet[2] = 0.0f;
	lean = lf_agent_edge_lean(world, feet, 0.0);
	g_assert_cmpfloat(lean, >, 0.0f);

	/* --- walking south (yaw 180) the sides swap: lean left --- */
	lean = lf_agent_edge_lean(world, feet, 180.0);
	g_assert_cmpfloat(lean, <, 0.0f);

	/* --- well inside the floor: straight --- */
	feet[0] = -5.0f;
	g_assert_cmpfloat(lf_agent_edge_lean(world, feet, 0.0), ==, 0.0f);

	/* --- walking toward the edge (east): both sides alike, straight --- */
	feet[0] = -0.2f;
	g_assert_cmpfloat(lf_agent_edge_lean(world, feet, 90.0), ==, 0.0f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/agent-walk/sight", test_sight);
	g_test_add_func("/agent-walk/lean", test_lean);
	return g_test_run();
}
