/*
 * test-physics.c - LfCollisionWorld, LfPlayerMotor and the camera rig's
 * M2 additions on synthetic geometry
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every scene is built here from triangles (a floor, a wall,
 * a ramp, stairs, ledges, boxes); no game data is read.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#define EPS (1e-3f)
#define DT  (1.0f / 60.0f)

/* ========================================================================== */
/*                               Geometry helpers                             */
/* ========================================================================== */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz,
	guint32 tag
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, tag);
}

/* horizontal quad at height h */
static void
floor_quad(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0, gfloat x1, gfloat z1, gfloat h
){
	tri(g, x0, h, z0, x1, h, z0, x1, h, z1, LF_COLLISION_TAG_STATIC);
	tri(g, x0, h, z0, x1, h, z1, x0, h, z1, LF_COLLISION_TAG_STATIC);
}

/* axis-aligned box, twelve triangles */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1,
	guint32 tag
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1, tag);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1, tag);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0, tag);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1, tag);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0, tag);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1, tag);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1, tag);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1, tag);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0, tag);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0, tag);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1, tag);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1, tag);
}

/*
 * The test level (engine units, Y up):
 *
 * - floor y = 0 over x, z in [-20, 20];
 * - a wall box at x in [5, 6] for z in [-20, -2] (ladder tagged);
 * - a 30 degree ramp rising along -X from x = -4 to x = -10, z in [4, 8];
 * - stairs along +Z from z = 10: eight 0.3 high, 0.5 deep steps,
 *   x in [-2, 2];
 * - a 10 unit high block x in [10, 14], z in [10, 14] (a ledge to fall
 *   from).
 */
static LfCollisionGeometry *
make_level(void)
{
	LfCollisionGeometry *g;
	gfloat top;
	guint i;

	g = lf_collision_geometry_new();
	floor_quad(g, -20, -20, 20, 20, 0);
	box(g, 5, 0, -20, 6, 4, -2, LF_COLLISION_TAG_LADDER);

	top = 6.0f * tanf((gfloat)G_PI / 6.0f);
	tri(g, -4, 0, 4, -10, top, 4, -10, top, 8, LF_COLLISION_TAG_STATIC);
	tri(g, -4, 0, 4, -10, top, 8, -4, 0, 8, LF_COLLISION_TAG_STATIC);

	for (i = 0; i < 8; i++)
		box(g, -2, 0, 10.0f + 0.5f * (gfloat)i, 2, 0.3f * (gfloat)(i + 1), 20, LF_COLLISION_TAG_STATIC);

	box(g, 10, 0, 10, 14, 10, 14, LF_COLLISION_TAG_STATIC);
	return g;
}

static LfCollisionWorld *
make_world(void)
{
	g_autoptr(LfCollisionGeometry) level = make_level();
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, level, &error));
	g_assert_no_error(error);
	return world;
}

static void
identity(LfTransform *t)
{
	lf_transform_identity(t);
}

static void
translation(
	LfTransform *t,
	gfloat       x,
	gfloat       y,
	gfloat       z
){
	lf_transform_identity(t);
	t->m[12] = x;
	t->m[13] = y;
	t->m[14] = z;
}

/* a 2 x 1 x 2 box object centred on x/z at its origin, top at y = 1 */
static LfSceneObject *
make_box_object(
	guint64              load_id,
	const LfTransform   *transform,
	LfCollisionGeometry *shape
){
	LfSceneObject *object;
	gfloat bmin[3] = { -1.0f, 0.0f, -1.0f };
	gfloat bmax[3] = { 1.0f, 1.0f, 1.0f };

	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 1234, load_id, transform);
	lf_scene_object_set_local_bounds(object, bmin, bmax);
	if (shape != NULL)
		lf_scene_object_set_collision(object, shape);
	return object;
}

static LfCollisionGeometry *
make_box_shape(void)
{
	LfCollisionGeometry *g;

	g = lf_collision_geometry_new();
	box(g, -1, 0, -1, 1, 1, 1, LF_COLLISION_TAG_STATIC);
	return g;
}

static LfConfig *
make_config(gboolean noclip)
{
	LfConfig *config;

	config = lf_config_new();
	g_object_set(config, "debug-noclip", noclip, NULL);
	return config;
}

/* runs the motor n ticks with one input */
static void
run_motor(
	LfPlayerMotor      *motor,
	const LfMotorInput *input,
	guint               ticks
){
	guint i;

	for (i = 0; i < ticks; i++)
		lf_player_motor_step(motor, input, DT);
}

/* lands from wherever the motor is */
static void
settle(LfPlayerMotor *motor)
{
	LfMotorInput idle;

	memset(&idle, 0, sizeof(idle));
	run_motor(motor, &idle, 60);
}

/* ========================================================================== */
/*                               LfCollisionWorld                             */
/* ========================================================================== */

static void
test_world_empty(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	gfloat origin[3] = { 0, 5, 0 };
	gfloat down[3] = { 0, -1, 0 };
	gfloat motion[3] = { 1, -1, 0 };
	gfloat height;
	LfCollisionHit hit;
	LfCollisionMove move;

	g_assert_false(lf_collision_world_raycast(world, origin, down, 100, &hit));
	g_assert_true(lf_collision_world_move_capsule(world, origin, 0.35f, 1.8f, motion, 0.4f, 45, &move));
	g_assert_cmpfloat_with_epsilon(move.position[0], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(move.position[1], 4.0f, EPS);
	g_assert_false(move.grounded);
	g_assert_false(lf_collision_world_probe_ground(world, origin, 100, &height));
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 0);
	g_assert_cmpuint(lf_collision_world_get_object_count(world), ==, 0);
}

static void
test_world_static_raycast(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(GError) error = NULL;
	gfloat origin[3] = { 0, 5, 0 };
	gfloat down[3] = { 0, -3, 0 };
	gfloat eye[3] = { 0, 1, -10 };
	gfloat east[3] = { 1, 0, 0 };
	LfCollisionHit hit;

	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 2 + 12 + 2 + 8 * 12 + 12);

	g_assert_true(lf_collision_world_raycast(world, origin, down, 100, &hit));
	g_assert_cmpfloat_with_epsilon(hit.distance, 5.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hit.normal[1], 1.0f, EPS);
	g_assert_cmpuint(hit.tag, ==, LF_COLLISION_TAG_STATIC);
	g_assert_cmpuint(hit.object_load_id, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);
	g_assert_false(hit.terrain);

	/* the wall carries its tag */
	g_assert_true(lf_collision_world_raycast(world, eye, east, 100, &hit));
	g_assert_cmpfloat_with_epsilon(hit.distance, 5.0f, EPS);
	g_assert_cmpuint(hit.tag, ==, LF_COLLISION_TAG_LADDER);
	g_assert_cmpfloat_with_epsilon(hit.normal[0], -1.0f, EPS);

	/* out of range, degenerate rays */
	g_assert_false(lf_collision_world_raycast(world, origin, down, 4.9f, NULL));
	down[1] = 0.0f;
	g_assert_false(lf_collision_world_raycast(world, origin, down, 100, NULL));

	/* clearing the static mesh */
	g_assert_true(lf_collision_world_set_static(world, NULL, &error));
	g_assert_no_error(error);
	down[1] = -1.0f;
	g_assert_false(lf_collision_world_raycast(world, origin, down, 100, NULL));
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 0);
}

static void
test_world_static_invalid(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfCollisionGeometry) bad = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat origin[3] = { 0, 5, 0 };
	gfloat down[3] = { 0, -1, 0 };
	gfloat nan_origin[3] = { NAN, 0, 0 };
	guint before;

	tri(bad, 0, 0, 0, 1, 0, 0, 0, NAN, 1, LF_COLLISION_TAG_STATIC);
	before = lf_collision_world_get_triangle_count(world);
	if (lf_collision_geometry_get_triangle_count(bad) > 0) {
		/* a non-finite triangle is rejected and the old mesh stays */
		g_assert_false(lf_collision_world_set_static(world, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpuint(lf_collision_world_add_static(world, bad, NULL, &error), ==, 0);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, before);
	g_assert_true(lf_collision_world_raycast(world, origin, down, 100, NULL));

	/* a non-finite chunk origin is rejected */
	{
		g_autoptr(LfCollisionGeometry) ok = lf_collision_geometry_new();

		floor_quad(ok, 0, 0, 1, 1, 0);
		g_assert_cmpuint(lf_collision_world_add_static(world, ok, nan_origin, &error), ==, 0);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_world_chunks_and_translate(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) pixel = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat origin_a[3] = { 100, 0, 0 };
	gfloat origin_b[3] = { 200, 3, 0 };
	gfloat shift[3] = { -100, 0, 50 };
	gfloat probe_a[3] = { 101, 5, 1 };
	gfloat probe_b[3] = { 201, 5, 1 };
	gfloat moved_a[3] = { 1, 5, 51 };
	gfloat down[3] = { 0, -1, 0 };
	LfCollisionHit hit;
	guint a;
	guint b;

	/* one map pixel's ground in its local frame */
	floor_quad(pixel, 0, 0, 10, 10, 0);
	a = lf_collision_world_add_static(world, pixel, origin_a, &error);
	g_assert_no_error(error);
	b = lf_collision_world_add_static(world, pixel, origin_b, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(a, !=, 0);
	g_assert_cmpuint(b, !=, 0);
	g_assert_cmpuint(a, !=, b);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 4);

	g_assert_true(lf_collision_world_raycast(world, probe_a, down, 10, &hit));
	g_assert_cmpfloat_with_epsilon(hit.position[1], 0.0f, EPS);
	g_assert_true(lf_collision_world_raycast(world, probe_b, down, 10, &hit));
	g_assert_cmpfloat_with_epsilon(hit.position[1], 3.0f, EPS);

	/* floating origin: chunks move */
	lf_collision_world_translate(world, shift);
	g_assert_false(lf_collision_world_raycast(world, probe_a, down, 10, NULL));
	g_assert_true(lf_collision_world_raycast(world, moved_a, down, 10, &hit));
	g_assert_cmpfloat_with_epsilon(hit.position[1], 0.0f, EPS);

	g_assert_true(lf_collision_world_remove_static(world, a));
	g_assert_false(lf_collision_world_remove_static(world, a));
	g_assert_false(lf_collision_world_raycast(world, moved_a, down, 10, NULL));
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 2);

	/* ids are not reused */
	g_assert_cmpuint(lf_collision_world_add_static(world, pixel, NULL, &error), >, b);

	lf_collision_world_clear(world);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 0);
}

static void
test_world_objects(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) shape = make_box_shape();
	g_autoptr(LfSceneObject) a = NULL;
	g_autoptr(LfSceneObject) b = NULL;
	g_autoptr(GError) error = NULL;
	LfTransform t;
	gfloat origin[3] = { 0, 0.5f, -10 };
	gfloat north[3] = { 0, 0, 1 };
	LfCollisionHit hit;

	translation(&t, 0, 0, 0);
	a = make_box_object(11, &t, shape);
	translation(&t, 0, 0, 5);
	b = make_box_object(22, &t, shape);

	g_assert_true(lf_collision_world_add_object(world, a, &error));
	g_assert_true(lf_collision_world_add_object(world, b, &error));
	g_assert_no_error(error);
	/* adding again only refreshes */
	g_assert_true(lf_collision_world_add_object(world, a, &error));
	g_assert_cmpuint(lf_collision_world_get_object_count(world), ==, 2);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 24);

	g_assert_true(lf_collision_world_raycast(world, origin, north, 100, &hit));
	g_assert_cmpuint(hit.object_load_id, ==, 11);
	g_assert_cmpfloat_with_epsilon(hit.distance, 9.0f, EPS);

	/* moving an object needs update_object */
	translation(&t, 10, 0, 0);
	lf_scene_object_set_transform(a, &t);
	g_assert_true(lf_collision_world_raycast(world, origin, north, 100, &hit));
	g_assert_cmpuint(hit.object_load_id, ==, 11);
	lf_collision_world_update_object(world, a);
	g_assert_true(lf_collision_world_raycast(world, origin, north, 100, &hit));
	g_assert_cmpuint(hit.object_load_id, ==, 22);
	g_assert_cmpfloat_with_epsilon(hit.distance, 14.0f, EPS);

	/* floating origin does not move objects */
	{
		gfloat shift[3] = { 0, 0, 100 };

		lf_collision_world_translate(world, shift);
		g_assert_true(lf_collision_world_raycast(world, origin, north, 100, &hit));
		g_assert_cmpuint(hit.object_load_id, ==, 22);
	}

	g_assert_true(lf_collision_world_remove_object(world, b));
	g_assert_false(lf_collision_world_remove_object(world, b));
	g_assert_false(lf_collision_world_raycast(world, origin, north, 100, NULL));
	g_assert_cmpuint(lf_collision_world_get_object_count(world), ==, 1);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 12);

	lf_collision_world_clear(world);
	g_assert_cmpuint(lf_collision_world_get_object_count(world), ==, 0);
}

/* Static door triggers: rays hit their (rotated) bounds, capsules pass. */
static void
test_world_trigger_bounds(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) ground = lf_collision_geometry_new();
	g_autoptr(LfSceneObject) door = NULL;
	g_autoptr(GError) error = NULL;
	LfTransform t;
	LfTransform r;
	gfloat bmin[3] = { -0.5f, 0.0f, -0.1f };
	gfloat bmax[3] = { 0.5f, 2.0f, 0.1f };
	gfloat origin[3] = { 3, 1, 0 };
	gfloat west[3] = { -1, 0, 0 };
	gfloat feet[3] = { 3, 0, 0 };
	gfloat motion[3] = { -6, 0, 0 };
	LfCollisionHit hit;
	LfCollisionMove move;

	floor_quad(ground, -10, -10, 10, 10, 0);
	g_assert_true(lf_collision_world_set_static(world, ground, &error));

	/* a door trigger turned 90 degrees about Y: thin along X */
	lf_transform_rotation(1, 90.0f, &r);
	lf_transform_from_unity(&r, &t);
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 99, &t);
	lf_scene_object_set_local_bounds(door, bmin, bmax);
	g_assert_true(lf_collision_world_add_object(world, door, &error));
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==, 2);

	g_assert_true(lf_collision_world_raycast(world, origin, west, 10, &hit));
	g_assert_cmpuint(hit.object_load_id, ==, 99);
	g_assert_cmpfloat_with_epsilon(hit.distance, 2.9f, EPS);
	g_assert_cmpfloat_with_epsilon(hit.normal[0], 1.0f, EPS);

	/* the capsule walks straight through a trigger */
	g_assert_true(lf_collision_world_move_capsule(world, feet, 0.35f, 1.8f, motion, 0.4f, 45, &move));
	g_assert_false(move.hit_wall);
	g_assert_cmpfloat_with_epsilon(move.position[0], -3.0f, 0.02f);
}

static gboolean
slope_terrain(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	(void)z;
	(void)user_data;
	*height = 0.2f * x + 1.0f;
	return TRUE;
}

static void
count_destroy(gpointer data)
{
	(*(gint *)data)++;
}

static void
test_world_terrain(void)
{
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) slab = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat origin[3] = { 0, 10, 0 };
	gfloat down[3] = { 0, -1, 0 };
	gfloat slanted[3] = { 1, -1, 0 };
	gfloat high[3] = { 20, 30, 0 };
	gfloat feet[3] = { 0, 1.5f, 0 };
	gfloat motion[3] = { 2, -0.1f, 0 };
	gfloat height;
	LfCollisionHit hit;
	LfCollisionMove move;
	gint destroyed;

	destroyed = 0;
	lf_collision_world_set_terrain_func(world, slope_terrain, &destroyed, count_destroy);

	g_assert_true(lf_collision_world_raycast(world, origin, down, 100, &hit));
	g_assert_true(hit.terrain);
	g_assert_cmpfloat_with_epsilon(hit.distance, 9.0f, 1e-3f);
	g_assert_cmpfloat(hit.normal[0], <, 0.0f);
	g_assert_cmpfloat(hit.normal[1], >, 0.9f);

	/* a slanted ray crosses the slope: 10 - t = 0.2 t + 1 */
	g_assert_true(lf_collision_world_raycast(world, origin, slanted, 100, &hit));
	g_assert_cmpfloat_with_epsilon(hit.position[0], 7.5f, 0.01f);
	g_assert_cmpfloat_with_epsilon(hit.position[1], 2.5f, 0.01f);

	/* the capsule walks up the terrain */
	g_assert_true(lf_collision_world_move_capsule(world, feet, 0.35f, 1.8f, motion, 0.4f, 45, &move));
	g_assert_true(move.grounded);
	g_assert_cmpfloat_with_epsilon(move.position[1], 1.4f, 0.01f);

	/* the ground probe takes the higher of terrain and mesh */
	g_assert_true(lf_collision_world_probe_ground(world, origin, 100, &height));
	g_assert_cmpfloat_with_epsilon(height, 1.0f, EPS);
	floor_quad(slab, 15, -5, 25, 5, 8);
	g_assert_true(lf_collision_world_set_static(world, slab, &error));
	g_assert_true(lf_collision_world_probe_ground(world, high, 100, &height));
	g_assert_cmpfloat_with_epsilon(height, 8.0f, EPS);
	g_assert_false(lf_collision_world_probe_ground(world, high, 10, &height));

	/* replacing and clearing release the closure */
	lf_collision_world_set_terrain_func(world, slope_terrain, &destroyed, count_destroy);
	g_assert_cmpint(destroyed, ==, 1);
	lf_collision_world_clear(world);
	g_assert_cmpint(destroyed, ==, 2);
	g_assert_false(lf_collision_world_raycast(world, origin, down, 100, NULL));
}

static void
test_world_probe_ground(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	gfloat above_floor[3] = { 0, 3, 0 };
	gfloat on_floor[3] = { 0, 0, 0 };
	gfloat on_block[3] = { 12, 15, 12 };
	gfloat on_ramp[3] = { -7, 10, 6 };
	gfloat height;

	g_assert_true(lf_collision_world_probe_ground(world, above_floor, 5, &height));
	g_assert_cmpfloat_with_epsilon(height, 0.0f, EPS);
	g_assert_false(lf_collision_world_probe_ground(world, above_floor, 2, &height));
	/* ground exactly at the point counts */
	g_assert_true(lf_collision_world_probe_ground(world, on_floor, 0, &height));
	g_assert_true(lf_collision_world_probe_ground(world, on_block, 20, &height));
	g_assert_cmpfloat_with_epsilon(height, 10.0f, EPS);
	/* a 30 degree ramp is walkable */
	g_assert_true(lf_collision_world_probe_ground(world, on_ramp, 20, &height));
	g_assert_cmpfloat_with_epsilon(height, 3.0f * tanf((gfloat)G_PI / 6.0f), 0.01f);
}

static void
test_world_move_capsule(void)
{
	g_autoptr(LfCollisionWorld) world = make_world();
	gfloat feet[3] = { 3, 0, -5 };
	gfloat east[3] = { 3, -0.01f, 0 };
	gfloat on_stairs[3] = { 0, 0, 9.5f };
	gfloat north[3] = { 0, -0.01f, 0.3f };
	LfCollisionMove move;
	guint i;
	gboolean stepped;

	/* the wall at x = 5 */
	g_assert_true(lf_collision_world_move_capsule(world, feet, 0.35f, 1.8f, east, 0.4f, 45, &move));
	g_assert_true(move.hit_wall);
	g_assert_true(move.grounded);
	g_assert_cmpfloat(move.position[0], <=, 5.0f - 0.35f);
	g_assert_cmpfloat(move.position[0], >, 5.0f - 0.4f);

	/* climbing the stairs */
	stepped = FALSE;
	for (i = 0; i < 30; i++) {
		g_assert_true(lf_collision_world_move_capsule(world, on_stairs, 0.35f, 1.8f, north, 0.4f, 45, &move));
		memcpy(on_stairs, move.position, sizeof(on_stairs));
		stepped = stepped || move.stepped;
	}
	g_assert_true(stepped);
	g_assert_true(move.grounded);
	g_assert_cmpfloat_with_epsilon(on_stairs[1], 2.4f, 0.02f);
}

/* ========================================================================== */
/*                                 LfPlayerMotor                              */
/* ========================================================================== */

static void
test_motor_speeds(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat walk;

	g_assert_cmpint(lf_player_motor_get_speed_attribute(motor), ==, LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE);

	/* PlayerSpeedChanger at Speed 50: (50 + 150 - 25) / 39.5 */
	walk = (50.0f + 150.0f - 25.0f) / 39.5f;
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK), walk, EPS);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_RUN),
	                               200.0f / 39.5f * 1.6f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_SNEAK),
	                               walk / 2.0f - 1.0f / 39.5f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_CROUCH),
	                               100.0f / 39.5f, EPS);
	g_assert_cmpfloat(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_JUMP), ==, 0.0f);

	/* drag uses at least 30 */
	lf_player_motor_set_speed_attribute(motor, 10);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK),
	                               (10.0f + 150.0f - 35.0f) / 39.5f, EPS);
	lf_player_motor_set_speed_attribute(motor, 500);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(motor), ==, 100);
	lf_player_motor_set_speed_attribute(motor, -5);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(motor), ==, 1);
}

static void
test_motor_walk_directions(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat start[3] = { 0, 0, -10 };
	gfloat p[3];
	gfloat walk;
	LfMotorInput in;

	lf_player_motor_set_collision_world(motor, world);
	g_assert_true(lf_player_motor_get_collision_world(motor) == world);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_IDLE);
	walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);

	/* yaw 0 walks along +Z for one second */
	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	run_motor(motor, &in, 60);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[2], -10.0f + walk, 0.02f);
	g_assert_cmpfloat_with_epsilon(p[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_WALK);
	{
		gfloat v[3];

		lf_player_motor_get_velocity(motor, v);
		g_assert_cmpfloat_with_epsilon(v[2], walk, 0.01f);
	}

	/* yaw 90 strafing right goes +Z too (right = (-cos, 0, sin)) */
	lf_player_motor_set_position(motor, start);
	in.forward = 0.0f;
	in.right = 1.0f;
	in.yaw = 90.0f;
	run_motor(motor, &in, 60);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[2], -10.0f + walk, 0.02f);

	/* diagonal input keeps roughly the walking speed */
	lf_player_motor_set_position(motor, start);
	in.forward = 1.0f;
	in.right = 1.0f;
	in.yaw = 0.0f;
	run_motor(motor, &in, 60);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(sqrtf((p[0]) * (p[0]) + (p[2] + 10.0f) * (p[2] + 10.0f)),
	                               walk * 0.7071f * sqrtf(2.0f), 0.03f);

	/* running and sneaking */
	lf_player_motor_set_position(motor, start);
	in.right = 0.0f;
	in.run = TRUE;
	run_motor(motor, &in, 60);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_RUN);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[2], -10.0f + lf_player_motor_get_speed(motor, LF_MOTOR_STATE_RUN), 0.05f);

	lf_player_motor_set_position(motor, start);
	in.sneak = TRUE;
	run_motor(motor, &in, 60);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_SNEAK);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[2], -10.0f + lf_player_motor_get_speed(motor, LF_MOTOR_STATE_SNEAK), 0.03f);
}

static void
test_motor_wall_and_stairs(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat start[3] = { 3, 0, -5 };
	gfloat stairs[3] = { 0, 0, 8 };
	gfloat p[3];
	LfMotorInput in;

	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);
	settle(motor);

	/* walking east into the wall stops at it */
	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	in.yaw = 90.0f;
	run_motor(motor, &in, 120);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[0], <=, 5.0f - LF_PLAYER_MOTOR_RADIUS);
	g_assert_cmpfloat(p[0], >, 5.0f - LF_PLAYER_MOTOR_RADIUS - 0.05f);

	/* up the stairs (yaw 0 = +Z) */
	lf_player_motor_set_position(motor, stairs);
	settle(motor);
	in.yaw = 0.0f;
	run_motor(motor, &in, 120);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.4f, 0.02f);
	g_assert_true(lf_player_motor_is_grounded(motor));

	/* up the ramp (yaw 270 = -X) */
	{
		gfloat ramp[3] = { -3, 0, 6 };

		lf_player_motor_set_position(motor, ramp);
		settle(motor);
		in.yaw = 270.0f;
		run_motor(motor, &in, 60);
		lf_player_motor_get_position(motor, p);
		g_assert_cmpfloat(p[0], <, -5.0f);
		g_assert_cmpfloat(p[1], >, 0.5f);
		g_assert_true(lf_player_motor_is_grounded(motor));
	}
}

typedef struct {
	guint   count;
	gdouble fall;
	gint64  damage;
	gdouble y;
} Landing;

static gboolean
on_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	Landing *landing;

	landing = (Landing *)user_data;
	landing->count++;
	landing->fall = lf_hook_event_get_double(event, "fall-distance", -1.0);
	landing->damage = lf_hook_event_get_int(event, "damage", -1);
	landing->y = lf_hook_event_get_double(event, "y", -1000.0);
	return FALSE;
}

static void
test_motor_jump(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat start[3] = { 0, 0, -10 };
	gfloat p[3];
	gfloat apex;
	LfMotorInput in;
	Landing landing;
	guint i;
	gboolean saw_jump;
	gboolean saw_fall;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);

	/* a jump right after a teleport is refused (0.1 s on the ground) */
	memset(&in, 0, sizeof(in));
	in.jump = TRUE;
	lf_player_motor_step(motor, &in, DT);
	g_assert_true(lf_player_motor_is_grounded(motor));
	settle(motor);
	g_assert_cmpuint(landing.count, ==, 0);

	/* jump: apex v^2 / 2g, JUMP then FALL then landed */
	apex = 0.0f;
	saw_jump = FALSE;
	saw_fall = FALSE;
	lf_player_motor_step(motor, &in, DT);
	in.jump = FALSE;
	for (i = 0; i < 120; i++) {
		LfMotorState state;

		state = lf_player_motor_get_state(motor);
		saw_jump = saw_jump || state == LF_MOTOR_STATE_JUMP;
		saw_fall = saw_fall || state == LF_MOTOR_STATE_FALL;
		lf_player_motor_get_position(motor, p);
		apex = MAX(apex, p[1]);
		lf_player_motor_step(motor, &in, DT);
	}
	g_assert_true(saw_jump);
	g_assert_true(saw_fall);
	g_assert_cmpfloat_with_epsilon(apex, LF_PLAYER_MOTOR_JUMP_SPEED * LF_PLAYER_MOTOR_JUMP_SPEED /
	                               (2.0f * LF_PLAYER_MOTOR_GRAVITY), 0.08f);
	g_assert_true(lf_player_motor_is_grounded(motor));
	/*
	 * AcrobatMotor measures a fall from where the body left the ground
	 * (CheckInitFall on the first airborne tick), not from the apex, so
	 * a jump on flat ground lands with a fall distance close to zero.
	 */
	g_assert_cmpuint(landing.count, ==, 1);
	g_assert_cmpfloat(landing.fall, >=, 0.0);
	g_assert_cmpfloat(landing.fall, <, 0.2);
	g_assert_cmpint(landing.damage, ==, 0);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_last_fall_distance(motor), landing.fall, EPS);
}

static void
test_motor_fall_damage(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat top[3] = { 13, 10, 12 };
	gfloat p[3];
	LfMotorInput in;
	Landing landing;
	guint i;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, top);
	settle(motor);
	g_assert_cmpuint(landing.count, ==, 0);

	/* walk off the east edge of the 10 high block */
	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	in.yaw = 90.0f;
	for (i = 0; i < 180 && landing.count == 0; i++)
		lf_player_motor_step(motor, &in, DT);

	g_assert_cmpuint(landing.count, ==, 1);
	/* the capsule's rounded bottom rolls over the edge before it drops */
	g_assert_cmpfloat(landing.fall, >, 9.5);
	g_assert_cmpfloat(landing.fall, <=, 10.01);
	g_assert_cmpint(landing.damage, ==, (gint64)(5.0f * ((gfloat)landing.fall - 5.0f)));
	g_assert_cmpint(landing.damage, >=, 22);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon((gfloat)landing.y, p[1], 0.02f);
}

static void
test_motor_crouch(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) level = lf_collision_geometry_new();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(GError) error = NULL;
	gfloat start[3] = { 0, 0, 0 };
	gfloat p[3];
	gfloat eye[3];
	LfMotorInput in;

	/* floor and a 1.2 high crawl space over z in [2, 6] */
	floor_quad(level, -10, -10, 10, 10, 0);
	box(level, -10, 1.2f, 2, 10, 3, 6, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(world, level, &error));
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);
	settle(motor);

	lf_player_motor_get_eye_position(motor, eye);
	g_assert_cmpfloat_with_epsilon(eye[1], LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET, 0.02f);

	/* crouching lowers the capsule over 0.1 s */
	memset(&in, 0, sizeof(in));
	in.crouch = TRUE;
	lf_player_motor_step(motor, &in, DT);
	g_assert_cmpfloat(lf_player_motor_get_height(motor), <, LF_PLAYER_MOTOR_STANDING_HEIGHT);
	g_assert_cmpfloat(lf_player_motor_get_height(motor), >, LF_PLAYER_MOTOR_CROUCH_HEIGHT);
	run_motor(motor, &in, 10);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_CROUCH_HEIGHT, EPS);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_CROUCH);
	lf_player_motor_get_eye_position(motor, eye);
	g_assert_cmpfloat_with_epsilon(eye[1], LF_PLAYER_MOTOR_CROUCH_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET, 0.02f);

	/* crawl under the low ceiling at crouch speed */
	in.forward = 1.0f;
	run_motor(motor, &in, 90);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[2], >, 3.0f);
	g_assert_cmpfloat(p[2], <, 4.0f);

	/* releasing crouch under it keeps the player crouched */
	in.forward = 0.0f;
	in.crouch = FALSE;
	run_motor(motor, &in, 30);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_CROUCH_HEIGHT, EPS);

	/* out in the open the player stands up */
	in.forward = 1.0f;
	run_motor(motor, &in, 90);
	in.forward = 0.0f;
	run_motor(motor, &in, 20);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[2], >, 6.4f);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor), LF_PLAYER_MOTOR_STANDING_HEIGHT, EPS);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_IDLE);
}

static void
test_motor_noclip(void)
{
	g_autoptr(LfConfig) config = make_config(TRUE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat start[3] = { 3, 0, -5 };
	gfloat p[3];
	LfMotorInput in;

	/* debug.noclip seeds the flag */
	g_assert_true(lf_player_motor_get_noclip(motor));
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_NOCLIP);
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);

	/* flies east through the wall and up */
	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	in.yaw = 90.0f;
	run_motor(motor, &in, 120);
	in.forward = 0.0f;
	in.up = 1.0f;
	run_motor(motor, &in, 60);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat(p[0], >, 7.0f);
	g_assert_cmpfloat(p[1], >, 3.0f);
	g_assert_false(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_NOCLIP);

	/* leaving noclip falls back to the floor */
	lf_player_motor_set_noclip(motor, FALSE);
	g_assert_false(lf_player_motor_get_noclip(motor));
	memset(&in, 0, sizeof(in));
	run_motor(motor, &in, 120);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/*
 * debug.noclip set while the motor runs (a script's lf.config_set, the
 * console): the motor follows the option at once, hovering where it was
 * put instead of falling, and falls back to the floor when it is cleared.
 */
static void
test_motor_noclip_option(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	gfloat start[3] = { 3, 0, -5 };
	gfloat high[3] = { 3, 30, -5 };
	gfloat p[3];
	LfMotorInput in;

	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);
	settle(motor);
	g_assert_false(lf_player_motor_get_noclip(motor));

	/* turned on while playing: put 30 units up, it stays there */
	g_object_set(config, "debug-noclip", TRUE, NULL);
	g_assert_true(lf_player_motor_get_noclip(motor));
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_NOCLIP);
	lf_player_motor_set_position(motor, high);
	memset(&in, 0, sizeof(in));
	run_motor(motor, &in, 120);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 30.0f, 0.001f);
	g_assert_false(lf_player_motor_is_grounded(motor));

	/* the same value again changes nothing */
	g_object_set(config, "debug-noclip", TRUE, NULL);
	g_assert_cmpint(lf_player_motor_get_state(motor), ==, LF_MOTOR_STATE_NOCLIP);

	/* turned off: it falls back to the floor */
	g_object_set(config, "debug-noclip", FALSE, NULL);
	g_assert_false(lf_player_motor_get_noclip(motor));
	run_motor(motor, &in, 240);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* Without a collision world the motor walks on a plane at its height. */
static void
test_motor_flat_plane(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat start[3] = { 1, 7, 1 };
	gfloat shift[3] = { 10, -2, 0 };
	gfloat p[3];
	LfMotorInput in;
	Landing landing;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = lf_player_motor_new(config, hooks);
	g_assert_null(lf_player_motor_get_collision_world(motor));
	lf_player_motor_set_position(motor, start);

	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	run_motor(motor, &in, 60);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 7.0f, EPS);
	g_assert_cmpfloat(p[2], >, 5.0f);

	/* a jump lands back on the plane and reports it */
	in.forward = 0.0f;
	in.jump = TRUE;
	lf_player_motor_step(motor, &in, DT);
	in.jump = FALSE;
	run_motor(motor, &in, 90);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 7.0f, EPS);
	g_assert_cmpuint(landing.count, ==, 1);

	/* floating origin moves the plane too */
	lf_player_motor_translate(motor, shift);
	run_motor(motor, &in, 10);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 5.0f, EPS);
	g_assert_cmpfloat_with_epsilon(p[0], 11.0f, EPS);

	/* bad input is ignored */
	lf_player_motor_step(motor, &in, NAN);
	lf_player_motor_step(motor, &in, -1.0f);
	in.forward = NAN;
	lf_player_motor_step(motor, &in, DT);
	lf_player_motor_get_position(motor, p);
	g_assert_true(isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]));
}

/* PlayerGroundMotor: standing on a moving object carries the player. */
static void
test_motor_platform(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfCollisionGeometry) shape = make_box_shape();
	g_autoptr(LfSceneObject) lift = NULL;
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(GError) error = NULL;
	gfloat on_top[3] = { -10, 1.5f, -10 };
	gfloat p[3];
	LfTransform t;
	LfMotorInput in;
	guint i;

	translation(&t, -10, 0, -10);
	lift = make_box_object(4242, &t, shape);
	g_assert_true(lf_collision_world_add_object(world, lift, &error));
	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, on_top);
	settle(motor);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 1.0f, 0.02f);

	/* the lift slides 2 units east and rises 1 over 60 ticks */
	memset(&in, 0, sizeof(in));
	for (i = 1; i <= 60; i++) {
		translation(&t, -10.0f + 2.0f * (gfloat)i / 60.0f, 1.0f * (gfloat)i / 60.0f, -10);
		lf_scene_object_set_transform(lift, &t);
		lf_collision_world_update_object(world, lift);
		lf_player_motor_step(motor, &in, DT);
	}
	lf_player_motor_step(motor, &in, DT);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[0], -8.0f, 0.03f);
	g_assert_cmpfloat_with_epsilon(p[1], 2.0f, 0.03f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/*
 * M7 acceptance: the motor's contacts (lf_player_motor_get_contacts()):
 * the action object stood on, the one a blocked move runs into; the
 * session turns them into walk-on and walk-into triggers.
 */
static void
test_motor_contacts(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfCollisionGeometry) shape = make_box_shape();
	g_autoptr(LfSceneObject) pad = NULL;
	g_autoptr(LfSceneObject) block = NULL;
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(GError) error = NULL;
	gfloat on_pad[3] = { -10, 1.5f, -10 };
	gfloat before_block[3] = { -10, 0.0f, 3.0f };
	guint64 ground;
	guint64 wall;
	LfTransform t;
	LfMotorInput in;

	translation(&t, -10, 0, -10);
	pad = make_box_object(4243, &t, shape);
	g_assert_true(lf_collision_world_add_object(world, pad, &error));
	translation(&t, -10, 0, 5);
	block = make_box_object(4244, &t, shape);
	g_assert_true(lf_collision_world_add_object(world, block, &error));
	lf_player_motor_set_collision_world(motor, world);

	/* standing on the pad: it is the ground contact, nothing walked into */
	lf_player_motor_set_position(motor, on_pad);
	settle(motor);
	memset(&in, 0, sizeof(in));
	in.forward = 0.2f;
	lf_player_motor_step(motor, &in, DT);
	lf_player_motor_get_contacts(motor, &ground, &wall);
	g_assert_cmpuint(ground, ==, 4243);
	g_assert_cmpuint(wall, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);

	/* on the floor, walking into the 1 m block (too high to step on) */
	lf_player_motor_set_position(motor, before_block);
	settle(motor);
	lf_player_motor_get_contacts(motor, &ground, &wall);
	g_assert_cmpuint(ground, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);
	in.forward = 1.0f;
	in.yaw = 0.0f;   /* towards +Z */
	run_motor(motor, &in, 60);
	lf_player_motor_get_contacts(motor, &ground, &wall);
	g_assert_cmpuint(wall, ==, 4244);
	g_assert_cmpuint(ground, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);

	/* a teleport forgets the contacts */
	lf_player_motor_set_position(motor, before_block);
	lf_player_motor_get_contacts(motor, &ground, &wall);
	g_assert_cmpuint(wall, ==, LF_SCENE_OBJECT_LOAD_ID_NONE);
}

static void
test_motor_teleport_and_translate(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = NULL;
	gfloat high[3] = { 0, 3, 0 };
	gfloat floor_pos[3] = { 0, 0, 0 };
	gfloat shift[3] = { 0, 2, 0 };
	gfloat p[3];
	LfMotorInput in;
	Landing landing;

	memset(&landing, 0, sizeof(landing));
	lf_hook_bus_connect(hooks, LF_HOOK_PLAYER_LANDED, on_landed, &landing, NULL, 0);
	motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(motor, world);

	/* teleporting onto the floor: no landing */
	lf_player_motor_set_position(motor, floor_pos);
	settle(motor);
	g_assert_cmpuint(landing.count, ==, 0);

	/* teleporting into the air: a fall from there */
	lf_player_motor_set_position(motor, high);
	settle(motor);
	g_assert_cmpuint(landing.count, ==, 1);
	g_assert_cmpfloat_with_epsilon(landing.fall, 3.0, 0.03);

	/* a floating origin shift during a fall keeps its distance */
	lf_player_motor_set_position(motor, high);
	memset(&in, 0, sizeof(in));
	run_motor(motor, &in, 5);
	lf_player_motor_translate(motor, shift);
	lf_collision_world_translate(world, shift);
	run_motor(motor, &in, 60);
	g_assert_cmpuint(landing.count, ==, 2);
	g_assert_cmpfloat_with_epsilon(landing.fall, 3.0, 0.03);
	lf_player_motor_get_position(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.0f, 0.02f);
}

/* ========================================================================== */
/*                                 LfCameraRig                                */
/* ========================================================================== */

static LfCameraRig *
make_rig(LfCameraMode mode)
{
	g_autoptr(LfConfig) config = NULL;

	config = lf_config_new();
	lf_config_set_camera_mode(config, mode);
	g_object_set(config,
	             "camera-distance", 4.0,
	             "camera-shoulder-offset", 0.0,
	             NULL);
	return lf_camera_rig_new(config, NULL);
}

static void
test_rig_body_driven(void)
{
	g_autoptr(LfCameraRig) rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON);
	gfloat feet[3] = { 1, 2, 3 };
	gfloat p[3];
	gfloat eye[3];
	LfRigInput walk = { 1.0f, 0.0f, 0.0f, FALSE, FALSE };

	lf_camera_rig_set_look(rig, 0.0f, 0.0f);
	lf_camera_rig_set_body_driven(rig, TRUE);
	lf_camera_rig_set_player_position(rig, feet);
	lf_camera_rig_update(rig, &walk, 1.0f);
	lf_camera_rig_get_player_position(rig, p);
	g_assert_cmpfloat_with_epsilon(p[2], 3.0f, EPS);

	/* crouching lowers the eye */
	lf_camera_rig_set_eye_height(rig, 0.81f);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[1], 2.81f, EPS);
	lf_camera_rig_set_eye_height(rig, NAN);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[1], 2.81f, EPS);

	/* the free camera still flies */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FREE);
	lf_camera_rig_update(rig, &walk, 1.0f);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat(eye[2], >, 3.0f + 1.0f);

	/* not driven: the M1 viewer behaviour */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	lf_camera_rig_set_body_driven(rig, FALSE);
	lf_camera_rig_update(rig, &walk, 1.0f);
	lf_camera_rig_get_player_position(rig, p);
	g_assert_cmpfloat_with_epsilon(p[2], 3.0f + LF_CAMERA_RIG_WALK_SPEED, EPS);
}

static void
test_rig_spring_arm(void)
{
	g_autoptr(LfCameraRig) rig = make_rig(LF_CAMERA_MODE_THIRD_PERSON);
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) walls = lf_collision_geometry_new();
	g_autoptr(LfSceneObject) trigger = NULL;
	g_autoptr(GError) error = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat eye[3];
	gfloat free_eye[3];
	gfloat bmin[3] = { -2, 0, -2.5f };
	gfloat bmax[3] = { 2, 3, -1.5f };
	LfRigInput idle = { 0.0f, 0.0f, 0.0f, FALSE, FALSE };
	LfTransform t;
	guint i;

	lf_camera_rig_set_body_driven(rig, TRUE);
	lf_camera_rig_set_player_position(rig, feet);
	lf_camera_rig_set_look(rig, 0.0f, 0.0f);   /* looking +Z: the camera sits at -Z */

	/* without a world: the full arm */
	lf_camera_rig_get_eye(rig, free_eye);
	g_assert_cmpfloat_with_epsilon(free_eye[2], -4.0f, EPS);

	/* a trigger box behind the player does not pull the camera in */
	identity(&t);
	trigger = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 7, &t);
	lf_scene_object_set_local_bounds(trigger, bmin, bmax);
	g_assert_true(lf_collision_world_add_object(world, trigger, &error));
	lf_camera_rig_set_collision_world(rig, world);
	lf_camera_rig_update(rig, &idle, DT);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], -4.0f, EPS);

	/* a wall at z = -2 behind the player: the arm shrinks at once */
	tri(walls, -5, -1, -2, 5, -1, -2, 5, 5, -2, LF_COLLISION_TAG_STATIC);
	tri(walls, -5, -1, -2, 5, 5, -2, -5, 5, -2, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(world, walls, &error));
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], -2.0f + LF_CAMERA_RIG_CLEARANCE, 0.02f);
	g_assert_cmpfloat_with_epsilon(eye[1], LF_CAMERA_RIG_EYE_HEIGHT, EPS);
	lf_camera_rig_update(rig, &idle, DT);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], -2.0f + LF_CAMERA_RIG_CLEARANCE, 0.02f);
	g_assert_cmpfloat(lf_camera_rig_get_clearance(rig, 2.0f), >=, LF_CAMERA_RIG_CLEARANCE);

	/* the wall goes away: the arm eases back out, not in one frame */
	g_assert_true(lf_collision_world_set_static(world, NULL, &error));
	lf_camera_rig_update(rig, &idle, DT);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat(eye[2], <, -2.0f + LF_CAMERA_RIG_CLEARANCE + 0.02f);
	g_assert_cmpfloat(eye[2], >, -2.0f);
	for (i = 0; i < 60; i++)
		lf_camera_rig_update(rig, &idle, DT);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], -4.0f, EPS);

	/* the target stays on the player */
	{
		gfloat target[3];

		lf_camera_rig_get_target(rig, target);
		g_assert_cmpfloat_with_epsilon(target[2], 0.0f, EPS);
		g_assert_cmpfloat_with_epsilon(target[1], LF_CAMERA_RIG_EYE_HEIGHT, EPS);
	}

	/* first person ignores the arm */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], 0.0f, EPS);
	lf_camera_rig_set_collision_world(rig, NULL);
}

/*
 * M7 acceptance: walls beside the arm.  The centre ray misses a wall
 * parallel to the arm, yet the near plane would cut it; the arm keeps
 * LF_CAMERA_RIG_CLEARANCE of room around the eye, and an arm squeezed
 * below a metre moves the eye into the head and hides the body.
 */
static void
test_rig_spring_arm_clearance(void)
{
	g_autoptr(LfCameraRig) rig = make_rig(LF_CAMERA_MODE_THIRD_PERSON);
	g_autoptr(LfCollisionWorld) world = lf_collision_world_new();
	g_autoptr(LfCollisionGeometry) side = lf_collision_geometry_new();
	g_autoptr(LfCollisionGeometry) trench = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat feet[3] = { 0, 0, 0 };
	gfloat eye[3];
	gfloat target[3];
	LfRigInput idle = { 0.0f, 0.0f, 0.0f, FALSE, FALSE };
	guint i;

	lf_camera_rig_set_body_driven(rig, TRUE);
	lf_camera_rig_set_player_position(rig, feet);
	lf_camera_rig_set_look(rig, 0.0f, 0.0f);   /* the camera sits at -Z */
	lf_camera_rig_set_collision_world(rig, world);
	g_assert_true(lf_camera_rig_get_body_visible(rig));

	/* a wall at x = 0.25 beside the far end of the arm only: the arm
	 * stops before it, with room around the eye, the body in view */
	tri(side, 0.25f, -1, -4.5f, 0.25f, -1, -2.5f, 0.25f, 5, -2.5f, LF_COLLISION_TAG_STATIC);
	tri(side, 0.25f, -1, -4.5f, 0.25f, 5, -2.5f, 0.25f, 5, -4.5f, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(world, side, &error));
	g_assert_no_error(error);
	for (i = 0; i < 4; i++)
		lf_camera_rig_update(rig, &idle, DT);
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat(eye[2], >, -2.5f);
	g_assert_cmpfloat(eye[2], <, -1.3f);
	g_assert_cmpfloat(lf_camera_rig_get_clearance(rig, 2.0f), >=, LF_CAMERA_RIG_CLEARANCE);
	g_assert_true(lf_camera_rig_get_body_visible(rig));

	/* a trench as narrow as the body (walls at x = +-0.2 along the
	 * whole arm): no arm has room, the eye goes into the head and looks
	 * ahead, the body is hidden */
	tri(trench, 0.2f, -1, -10, 0.2f, -1, 10, 0.2f, 5, 10, LF_COLLISION_TAG_STATIC);
	tri(trench, 0.2f, -1, -10, 0.2f, 5, 10, 0.2f, 5, -10, LF_COLLISION_TAG_STATIC);
	tri(trench, -0.2f, -1, -10, -0.2f, -1, 10, -0.2f, 5, 10, LF_COLLISION_TAG_STATIC);
	tri(trench, -0.2f, -1, -10, -0.2f, 5, 10, -0.2f, 5, -10, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(world, trench, &error));
	g_assert_no_error(error);
	lf_camera_rig_update(rig, &idle, DT);
	g_assert_false(lf_camera_rig_get_body_visible(rig));
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(eye[1], LF_CAMERA_RIG_EYE_HEIGHT, EPS);
	g_assert_cmpfloat_with_epsilon(eye[2], 0.0f, EPS);
	lf_camera_rig_get_target(rig, target);
	g_assert_cmpfloat(target[2], >, 0.5f);

	/* out of the trench: the arm grows back and the body returns */
	g_assert_true(lf_collision_world_set_static(world, NULL, &error));
	for (i = 0; i < 120; i++)
		lf_camera_rig_update(rig, &idle, DT);
	g_assert_true(lf_camera_rig_get_body_visible(rig));
	lf_camera_rig_get_eye(rig, eye);
	g_assert_cmpfloat_with_epsilon(eye[2], -4.0f, EPS);

	/* first person never shows the body */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_false(lf_camera_rig_get_body_visible(rig));
	lf_camera_rig_set_collision_world(rig, NULL);
}

/* The rig follows the motor every frame, as LfGame drives it. */
static void
test_rig_follows_motor(void)
{
	g_autoptr(LfConfig) config = make_config(FALSE);
	g_autoptr(LfCollisionWorld) world = make_world();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(LfCameraRig) rig = make_rig(LF_CAMERA_MODE_FIRST_PERSON);
	gfloat start[3] = { 0, 0, 8 };
	gfloat feet[3];
	gfloat eye[3];
	gfloat motor_eye[3];
	LfMotorInput in;
	LfRigInput none = { 0.0f, 0.0f, 0.0f, FALSE, FALSE };
	guint i;

	lf_player_motor_set_collision_world(motor, world);
	lf_player_motor_set_position(motor, start);
	lf_camera_rig_set_body_driven(rig, TRUE);
	lf_camera_rig_set_collision_world(rig, world);

	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	for (i = 0; i < 90; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_player_motor_get_position(motor, feet);
		lf_camera_rig_set_player_position(rig, feet);
		lf_camera_rig_set_eye_height(rig, lf_player_motor_get_height(motor) - LF_PLAYER_MOTOR_EYE_OFFSET);
		lf_camera_rig_update(rig, &none, DT);
	}
	lf_camera_rig_get_eye(rig, eye);
	lf_player_motor_get_eye_position(motor, motor_eye);
	g_assert_cmpfloat_with_epsilon(eye[0], motor_eye[0], EPS);
	g_assert_cmpfloat_with_epsilon(eye[1], motor_eye[1], EPS);
	g_assert_cmpfloat_with_epsilon(eye[2], motor_eye[2], EPS);
	g_assert_cmpfloat(feet[1], >, 1.0f);   /* on the stairs */
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/physics/world/empty", test_world_empty);
	g_test_add_func("/physics/world/static-raycast", test_world_static_raycast);
	g_test_add_func("/physics/world/static-invalid", test_world_static_invalid);
	g_test_add_func("/physics/world/chunks-translate", test_world_chunks_and_translate);
	g_test_add_func("/physics/world/objects", test_world_objects);
	g_test_add_func("/physics/world/trigger-bounds", test_world_trigger_bounds);
	g_test_add_func("/physics/world/terrain", test_world_terrain);
	g_test_add_func("/physics/world/probe-ground", test_world_probe_ground);
	g_test_add_func("/physics/world/move-capsule", test_world_move_capsule);
	g_test_add_func("/physics/motor/speeds", test_motor_speeds);
	g_test_add_func("/physics/motor/walk-directions", test_motor_walk_directions);
	g_test_add_func("/physics/motor/wall-stairs-ramp", test_motor_wall_and_stairs);
	g_test_add_func("/physics/motor/jump", test_motor_jump);
	g_test_add_func("/physics/motor/fall-damage", test_motor_fall_damage);
	g_test_add_func("/physics/motor/crouch", test_motor_crouch);
	g_test_add_func("/physics/motor/noclip", test_motor_noclip);
	g_test_add_func("/physics/motor/noclip-option", test_motor_noclip_option);
	g_test_add_func("/physics/motor/flat-plane", test_motor_flat_plane);
	g_test_add_func("/physics/motor/platform", test_motor_platform);
	g_test_add_func("/physics/motor/contacts", test_motor_contacts);
	g_test_add_func("/physics/motor/teleport-translate", test_motor_teleport_and_translate);
	g_test_add_func("/physics/rig/body-driven", test_rig_body_driven);
	g_test_add_func("/physics/rig/spring-arm", test_rig_spring_arm);
	g_test_add_func("/physics/rig/spring-arm-clearance", test_rig_spring_arm_clearance);
	g_test_add_func("/physics/rig/follows-motor", test_rig_follows_motor);

	return g_test_run();
}
