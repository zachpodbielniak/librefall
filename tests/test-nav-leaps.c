/*
 * test-nav-leaps.c - the navigation mesh's leap links (M24)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A synthetic room on two levels: an upper floor (y 4) whose edge drops
 * 4 m onto a lower floor along a wall, and a balcony (y 4) jutting over
 * the lower floor with open air under it.  The bake adds leap links:
 * the drop off the wall's top with its climb back (asked about as
 * LF_NAV_MESH_LEAP_ID) and the balcony's drop alone (LF_NAV_MESH_DROP_ID,
 * no wall to climb).  A planner that answers no to both (the enemies:
 * the ids are no scene object) finds no route between the levels; one
 * that takes leaps goes down and back up the wall, and with drops too
 * from the balcony to the floor under it and back by the wall.
 *
 * Steps: a dais whose top slopes from 0.9 m down to 0.5 m over the
 * floor, too high to walk up (the climb is 0.42 m).  The bake drops off
 * it one way only; the step links take the player's planner both ways.
 */

#include <librefall.h>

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

typedef struct {
	gboolean leaps;
	gboolean drops;
	gfloat   fall;      /* the highest long fall taken, 0 none */
} Ask;

static gboolean
ask(
	guint64  load_id,
	gpointer user_data
){
	Ask *a = (Ask *)user_data;

	if (load_id == LF_NAV_MESH_LEAP_ID)
		return a->leaps;
	if (load_id == LF_NAV_MESH_DROP_ID)
		return a->leaps && a->drops;
	{
		gfloat height;

		if (lf_nav_mesh_decode_fall(load_id, &height))
			return height <= a->fall;
	}
	return FALSE;
}

static gboolean
routed(
	LfNavMesh    *mesh,
	const gfloat *from,
	const gfloat *to,
	Ask          *a
){
	g_autofree gfloat *path = NULL;
	guint n;

	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), from, to, 0, a != NULL ? ask : NULL, a, NULL, &n, NULL);
	return path != NULL && n >= 3;
}

static void
test_leaps(void)
{
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	gfloat upper[3] = { 2.0f, 4.0f, 3.0f };
	gfloat lower[3] = { 10.0f, 0.0f, 3.0f };
	gfloat balcony[3] = { 3.0f, 4.0f, 14.0f };
	gfloat under[3] = { 3.0f, 0.0f, 19.0f };
	Ask none = { FALSE, FALSE, 0.0f };
	Ask leaps = { TRUE, FALSE, 0.0f };
	Ask all = { TRUE, TRUE, 0.0f };

	g = lf_collision_geometry_new();
	/* the lower floor and its walls far off */
	box(g, -1.0f, -1.0f, -1.0f, 21.0f, 0.0f, 25.0f);
	box(g, -2.0f, 0.0f, -2.0f, -1.0f, 8.0f, 26.0f);
	box(g, 21.0f, 0.0f, -2.0f, 22.0f, 8.0f, 26.0f);
	box(g, -1.0f, 0.0f, -2.0f, 21.0f, 8.0f, -1.0f);
	box(g, -1.0f, 0.0f, 25.0f, 21.0f, 8.0f, 26.0f);
	/* the upper floor: a solid block 4 m tall (its east face the wall) */
	box(g, -1.0f, 0.0f, -1.0f, 6.0f, 4.0f, 8.0f);
	/* the balcony: a slab 0.3 m thick at 4 m over open floor, joined to
	 * the upper floor */
	box(g, -1.0f, 3.7f, 8.0f, 6.0f, 4.0f, 16.0f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(mesh, g, collision, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_nav_mesh_get_leap_count(mesh), >, 0);

	/* the enemies' answer: the levels stay apart */
	g_assert_false(routed(mesh, upper, lower, NULL));
	g_assert_false(routed(mesh, upper, lower, &none));
	/* the player's second plan: down the wall and back up it */
	g_assert_true(routed(mesh, upper, lower, &leaps));
	g_assert_true(routed(mesh, lower, upper, &leaps));
	/* the balcony and the floor under it */
	g_assert_true(routed(mesh, balcony, under, &all));
	g_assert_true(routed(mesh, under, upper, &all));
}

static void
test_steps(void)
{
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	gfloat top[3] = { 3.0f, 0.7f, 2.0f };
	gfloat floor_[3] = { 3.0f, 0.0f, 8.0f };
	Ask none = { FALSE, FALSE, 0.0f };
	Ask leaps = { TRUE, FALSE, 0.0f };

	g = lf_collision_geometry_new();
	/* the floor and its walls */
	box(g, -1.0f, -1.0f, -1.0f, 11.0f, 0.0f, 13.0f);
	box(g, -2.0f, 0.0f, -2.0f, -1.0f, 4.0f, 14.0f);
	box(g, 11.0f, 0.0f, -2.0f, 12.0f, 4.0f, 14.0f);
	box(g, -1.0f, 0.0f, -2.0f, 11.0f, 4.0f, -1.0f);
	box(g, -1.0f, 0.0f, 13.0f, 11.0f, 4.0f, 14.0f);
	/* the dais: x 0..6, z 0..4, its top 0.9 m at the back down to 0.5 m
	 * at the front, a riser of 0.5 m to the floor */
	tri(g, 0.0f, 0.9f, 0.0f, 6.0f, 0.5f, 4.0f, 6.0f, 0.9f, 0.0f);
	tri(g, 0.0f, 0.9f, 0.0f, 0.0f, 0.5f, 4.0f, 6.0f, 0.5f, 4.0f);
	tri(g, 0.0f, 0.0f, 4.0f, 6.0f, 0.5f, 4.0f, 0.0f, 0.5f, 4.0f);
	tri(g, 0.0f, 0.0f, 4.0f, 6.0f, 0.0f, 4.0f, 6.0f, 0.5f, 4.0f);
	tri(g, 0.0f, 0.0f, 0.0f, 0.0f, 0.9f, 0.0f, 0.0f, 0.5f, 4.0f);
	tri(g, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 4.0f, 0.0f, 0.0f, 4.0f);
	tri(g, 6.0f, 0.0f, 0.0f, 6.0f, 0.5f, 4.0f, 6.0f, 0.9f, 0.0f);
	tri(g, 6.0f, 0.0f, 0.0f, 6.0f, 0.0f, 4.0f, 6.0f, 0.5f, 4.0f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(mesh, g, collision, NULL, &error));
	g_assert_no_error(error);

	/* the enemies: off the dais (the bake's drop) but never up it */
	g_assert_false(routed(mesh, floor_, top, &none));
	/* the player: up the step and down */
	g_assert_true(routed(mesh, floor_, top, &leaps));
	g_assert_true(routed(mesh, top, floor_, &leaps));
}

/*
 * M24: long falls.  A pillar 20 m tall in a wide hall: its top's edge
 * falls onto the floor (no wall to climb back), a one-way link whose id
 * carries its height (lf_nav_mesh_decode_fall()).  A planner that takes
 * falls up to 25 m goes down; one up to 15 m, or one that takes leaps
 * only, does not; nobody comes back up.
 */
static void
test_falls(void)
{
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	gfloat top[3] = { 2.0f, 20.0f, 2.0f };
	gfloat floor_[3] = { 12.0f, 0.0f, 2.0f };
	Ask leaps = { TRUE, TRUE, 0.0f };
	Ask low = { TRUE, TRUE, 15.0f };
	Ask high = { TRUE, TRUE, 25.0f };

	g = lf_collision_geometry_new();
	/* the hall's floor, far walls */
	box(g, -10.0f, -1.0f, -10.0f, 20.0f, 0.0f, 14.0f);
	box(g, -11.0f, 0.0f, -11.0f, -10.0f, 30.0f, 15.0f);
	box(g, 20.0f, 0.0f, -11.0f, 21.0f, 30.0f, 15.0f);
	box(g, -10.0f, 0.0f, -11.0f, 20.0f, 30.0f, -10.0f);
	box(g, -10.0f, 0.0f, 14.0f, 20.0f, 30.0f, 15.0f);
	/* the pillar: a 4 m square column 20 m tall, its side a smooth wall
	 * a climb would not be modelled on (no climb back: one way) */
	box(g, 0.0f, 0.0f, 0.0f, 4.0f, 20.0f, 4.0f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(mesh, g, collision, NULL, &error));
	g_assert_no_error(error);

	g_assert_false(routed(mesh, top, floor_, &leaps));
	g_assert_false(routed(mesh, top, floor_, &low));
	g_assert_true(routed(mesh, top, floor_, &high));
	g_assert_false(routed(mesh, floor_, top, &high));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/nav-leaps/links", test_leaps);
	g_test_add_func("/nav-leaps/steps", test_steps);
	g_test_add_func("/nav-leaps/falls", test_falls);
	return g_test_run();
}
