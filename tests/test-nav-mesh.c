/*
 * test-nav-mesh.c - the navigation mesh and the navigator interface
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 U12.1.  Hermetic: hand-built collision levels (rooms, corridors,
 * stairs, ledges, water, ladders) and an empty ARENA2 directory for the
 * asset store that door objects need.  Covers baking, the walk-grid
 * semantics of #LfNavigator on the mesh (projection, regions, paths
 * starting after the start, projection near a goal off the floor, path
 * repair), doors as tagged areas (the caller's door function, blocked
 * doors), drops, ladders, failures, equivalence with the walk grid on
 * simple levels, the ai.navigation option, and lf.nav.path honouring its
 * search limit when the door flag is passed.
 */

#include <librefall.h>
#include <libregnum.h>
#include "entity/lf-nav-mesh-private.h"
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* ------------------------------------------------------------------ */
/* Geometry                                                             */

static void
tri(
	LfCollisionGeometry *g,
	guint32 tag,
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
	lf_collision_geometry_append_triangle(g, a, b, c, tag);
}

/* an axis-aligned box of twelve triangles with @tag */
static void
tagged_box(
	LfCollisionGeometry *g,
	guint32 t,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, t, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, t, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, t, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, t, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, t, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, t, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, t, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, t, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, t, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, t, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, t, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, t, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tagged_box(g, LF_COLLISION_TAG_STATIC, x0, y0, z0, x1, y1, z1);
}

/* a closed room: floor top at y = @y, ceiling @height above it */
static void
room(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat y,
	gfloat height
){
	box(g, x0, y - 1.0f, z0, x1, y, z1);
	box(g, x0, y + height, z0, x1, y + height + 1.0f, z1);
	box(g, x0 - 1.0f, y, z0, x0, y + height, z1);
	box(g, x1, y, z0, x1 + 1.0f, y + height, z1);
	box(g, x0, y, z0 - 1.0f, x1, y + height, z0);
	box(g, x0, y, z1, x1, y + height, z1 + 1.0f);
}

/*
 * snake:
 * A 20 x 20 m room split by two walls: one at z = -2 open at its +X
 * end (x 6 .. 10), one at z = +2 open at its -X end (x -10 .. -6).
 * From z = -6 to z = +6 the way snakes right, then left.
 */
static void
snake(LfCollisionGeometry *g)
{
	room(g, -10.0f, -10.0f, 10.0f, 10.0f, 0.0f, 4.0f);
	box(g, -10.0f, 0.0f, -2.25f, 6.0f, 4.0f, -1.75f);
	box(g, -6.0f, 0.0f, 1.75f, 10.0f, 4.0f, 2.25f);
}

static LfCollisionWorld *
collision_of(LfCollisionGeometry *g)
{
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *collision;

	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	return collision;
}

static LfNavMesh *
bake_mesh(
	LfCollisionGeometry *g,
	LfCollisionWorld    *collision,
	LfScene             *scene
){
	g_autoptr(GError) error = NULL;
	LfNavMesh *mesh;

	mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(mesh, g, collision, scene, &error));
	g_assert_no_error(error);
	return mesh;
}

static LfNavGrid *
bake_grid(
	LfCollisionGeometry *g,
	LfCollisionWorld    *collision,
	LfScene             *scene
){
	g_autoptr(GError) error = NULL;
	LfNavGrid *grid;

	grid = lf_nav_grid_new();
	g_assert_true(lf_nav_grid_bake(grid, g, collision, scene, &error));
	g_assert_no_error(error);
	return grid;
}

static gfloat
walk_length(
	const gfloat *start,
	const gfloat *path,
	guint         n_floats
){
	gfloat length;
	gfloat previous[3];
	guint i;

	length = 0.0f;
	memcpy(previous, start, sizeof(previous));
	for (i = 0; i + 2 < n_floats; i += 3) {
		gfloat dx = path[i] - previous[0];
		gfloat dz = path[i + 2] - previous[2];

		length += sqrtf(dx * dx + dz * dz);
		memcpy(previous, &path[i], sizeof(previous));
	}
	return length;
}

/* every leg of @path from @start is clear of static walls at knee height */
static void
assert_clear_legs(
	LfCollisionWorld *collision,
	const gfloat     *start,
	const gfloat     *path,
	guint             n_floats
){
	gfloat from[3];
	guint i;

	memcpy(from, start, sizeof(from));
	for (i = 0; i + 2 < n_floats; i += 3) {
		LfCollisionHit hit;
		gfloat a[3];
		gfloat dir[3];
		gfloat len;

		a[0] = from[0];
		a[1] = MAX(from[1], path[i + 1]) + 0.7f;
		a[2] = from[2];
		dir[0] = path[i] - from[0];
		dir[1] = 0.0f;
		dir[2] = path[i + 2] - from[2];
		len = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
		if (len > 1e-3f) {
			dir[0] /= len;
			dir[2] /= len;
			g_assert_false(lf_collision_world_raycast(collision, a, dir, len, &hit));
		}
		memcpy(from, &path[i], sizeof(from));
	}
}

/* ------------------------------------------------------------------ */
/* Tests                                                                */

/* the snake: both navigators find the same way round both walls */
static void
test_snake_paths(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autofree gfloat *mesh_path = NULL;
	g_autofree gfloat *grid_path = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat start[3] = { -5.0f, 0.0f, -6.0f };
	const gfloat goal[3] = { 5.0f, 0.0f, 6.0f };
	gfloat projected[3];
	gfloat mesh_length;
	gfloat grid_length;
	guint n_mesh;
	guint n_grid;
	guint expanded;
	gboolean right;
	gboolean left;
	guint i;

	snake(g);
	collision = collision_of(g);
	mesh = bake_mesh(g, collision, NULL);
	grid = bake_grid(g, collision, NULL);

	g_assert_cmpint(lf_navigator_get_kind(LF_NAVIGATOR(mesh)), ==, LF_NAVIGATOR_KIND_NAVMESH);
	g_assert_cmpint(lf_navigator_get_kind(LF_NAVIGATOR(grid)), ==, LF_NAVIGATOR_KIND_GRID);
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(mesh)), >, 0);
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(mesh)), <,
	                 lf_navigator_get_node_count(LF_NAVIGATOR(grid)));
	g_assert_cmpfloat(lf_navigator_get_bake_seconds(LF_NAVIGATOR(mesh)), >, 0.0);
	g_assert_cmpuint(lf_nav_mesh_get_door_count(mesh), ==, 0);

	/* projection: the floor under the feet, from above within a step,
	 * from below never, from 2 m above */
	g_assert_true(lf_navigator_project(LF_NAVIGATOR(mesh), start, projected));
	g_assert_cmpfloat_with_epsilon(projected[0], start[0], 0.01);
	g_assert_cmpfloat_with_epsilon(projected[1], 0.0f, 0.15);
	{
		const gfloat high[3] = { -5.0f, 2.0f, -6.0f };
		const gfloat under[3] = { -5.0f, -0.8f, -6.0f };
		const gfloat outside[3] = { 30.0f, 0.0f, 30.0f };

		g_assert_true(lf_navigator_project(LF_NAVIGATOR(mesh), high, projected));
		g_assert_cmpfloat_with_epsilon(projected[1], 0.0f, 0.15);
		g_assert_false(lf_navigator_project(LF_NAVIGATOR(mesh), under, NULL));
		g_assert_false(lf_navigator_project(LF_NAVIGATOR(mesh), outside, NULL));
		g_assert_cmpuint(lf_navigator_get_region(LF_NAVIGATOR(mesh), outside), ==, 0);
	}
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(mesh), start, goal));
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(grid), start, goal));

	mesh_path = lf_navigator_find_path(LF_NAVIGATOR(mesh), start, goal, 0, NULL, NULL, &expanded,
	                                   &n_mesh, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh_path);
	g_assert_cmpuint(expanded, >, 0);
	grid_path = lf_navigator_find_path(LF_NAVIGATOR(grid), start, goal, 0, NULL, NULL, NULL,
	                                   &n_grid, &error);
	g_assert_no_error(error);
	g_assert_nonnull(grid_path);

	/* the waypoints start after the start and end at the goal */
	g_assert_cmpfloat(fabsf(mesh_path[0] - start[0]) + fabsf(mesh_path[2] - start[2]), >, 0.5f);
	g_assert_cmpfloat_with_epsilon(mesh_path[n_mesh - 3], goal[0], 0.01);
	g_assert_cmpfloat_with_epsilon(mesh_path[n_mesh - 1], goal[2], 0.01);
	assert_clear_legs(collision, start, mesh_path, n_mesh);
	/* through both gaps: right end of the first wall, left end of the second */
	right = FALSE;
	left = FALSE;
	for (i = 0; i + 2 < n_mesh; i += 3) {
		if (mesh_path[i] > 5.5f && mesh_path[i + 2] > -3.0f && mesh_path[i + 2] < -1.0f)
			right = TRUE;
		if (mesh_path[i] < -5.5f && mesh_path[i + 2] > 1.0f && mesh_path[i + 2] < 3.0f)
			left = TRUE;
	}
	g_assert_true(right);
	g_assert_true(left);
	/* about as long as the grid's (both straightened) */
	mesh_length = walk_length(start, mesh_path, n_mesh);
	grid_length = walk_length(start, grid_path, n_grid);
	g_test_message("snake: mesh %.2f m in %u points, grid %.2f m in %u points",
	               (gdouble)mesh_length, n_mesh / 3, (gdouble)grid_length, n_grid / 3);
	g_assert_cmpfloat(fabsf(mesh_length - grid_length), <, grid_length * 0.15f);

	/* the search limit */
	{
		g_autofree gfloat *none = NULL;
		guint n = 7;

		none = lf_navigator_find_path(LF_NAVIGATOR(mesh), start, goal, 1, NULL, NULL, NULL, &n, &error);
		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_assert_cmpuint(n, ==, 0);
		g_clear_error(&error);
	}
}

/* a goal off the floor (a door set in a wall) and path repair */
static void
test_project_near_and_block(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	const gfloat feet[3] = { -5.0f, 0.0f, -6.0f };
	const gfloat in_wall[3] = { -10.2f, 1.1f, -6.0f };
	const gfloat other_room[3] = { 25.0f, 0.0f, 0.0f };
	gfloat near[3];
	gfloat goal[3];
	guint blocked;

	snake(g);
	room(g, 20.0f, -5.0f, 30.0f, 5.0f, 0.0f, 4.0f);
	box(g, 40.0f, -1.0f, -3.0f, 46.0f, 0.0f, 3.0f);
	box(g, 46.0f, -1.0f, -0.5f, 52.0f, 0.0f, 0.5f);
	box(g, 52.0f, -1.0f, -3.0f, 58.0f, 0.0f, 3.0f);
	collision = collision_of(g);
	mesh = bake_mesh(g, collision, NULL);

	/* a point inside the west wall: the floor beside it, in the room */
	g_assert_false(lf_navigator_project(LF_NAVIGATOR(mesh), in_wall, NULL) &&
	               lf_navigator_get_region(LF_NAVIGATOR(mesh), in_wall) == 0);
	g_assert_true(lf_navigator_project_near(LF_NAVIGATOR(mesh), in_wall, feet, 1.5f, near));
	g_assert_cmpfloat(near[0], >, -10.0f);
	g_assert_cmpfloat(near[0], <, -9.0f);
	g_assert_cmpfloat_with_epsilon(near[1], 0.0f, 0.15);
	/* nothing of this region near the other room */
	g_assert_false(lf_navigator_project_near(LF_NAVIGATOR(mesh), other_room, feet, 1.5f, NULL));
	g_assert_true(lf_navigator_project_near(LF_NAVIGATOR(mesh), other_room, NULL, 1.5f, NULL));
	g_assert_false(lf_navigator_is_connected(LF_NAVIGATOR(mesh), feet, other_room));

	/* path repair: two platforms joined by a 1 m bridge; blocking the
	 * way the bridge offers (toward the far platform) cuts them apart */
	blocked = 0;
	for (;;) {
		g_autofree gfloat *path = NULL;
		guint n;
		const gfloat west[3] = { 43.0f, 0.0f, 0.0f };
		const gfloat east[3] = { 55.0f, 0.0f, 0.0f };
		const gfloat on_bridge[3] = { 49.0f, 0.0f, 0.0f };

		path = lf_navigator_find_path(LF_NAVIGATOR(mesh), west, east, 0, NULL, NULL, NULL, &n, NULL);
		if (path == NULL)
			break;
		g_assert_true(lf_navigator_block(LF_NAVIGATOR(mesh), on_bridge, east));
		blocked++;
		g_assert_cmpuint(blocked, <, 20);
	}
	(void)goal;
	g_assert_cmpuint(blocked, >, 0);
}

/* stairs between two floors, a ledge with a one-way drop, water */
static void
test_stairs_drop_water(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autofree gfloat *up = NULL;
	g_autofree gfloat *down = NULL;
	const gfloat low[3] = { 3.0f, 0.0f, 3.0f };
	const gfloat high[3] = { 3.0f, 2.1f, 17.0f };
	const gfloat ledge[3] = { 14.0f, 2.1f, 12.0f };
	const gfloat under_ledge[3] = { 14.0f, 0.0f, 8.0f };
	const gfloat pool[3] = { 30.0f, 0.0f, 3.0f };
	guint n;
	guint i;
	gboolean stairs;
	LrgNavPolyMesh *poly;

	/* lower floor 0..16 x 0..10, upper floor 2.1 m up, 0..16 x 10..20 */
	box(g, 0.0f, -1.0f, 0.0f, 16.0f, 0.0f, 10.0f);
	box(g, 0.0f, -1.0f, 10.0f, 16.0f, 2.1f, 20.0f);
	/* stairs at x 0..4 up the lower floor's north end: 7 steps of 0.3 m */
	for (i = 0; i < 7; i++) {
		gfloat z0 = 6.5f + (gfloat)i * 0.5f;

		box(g, 0.0f, 0.0f, z0, 4.0f, 0.3f * (gfloat)(i + 1), z0 + 0.5f);
	}
	/* a pool floor whose surface is water: walked on its floor only */
	box(g, 26.0f, -3.0f, 0.0f, 34.0f, -2.0f, 6.0f);
	tri(g, LF_COLLISION_TAG_WATER, 26.0f, 0.0f, 0.0f, 34.0f, 0.0f, 0.0f, 34.0f, 0.0f, 6.0f);
	tri(g, LF_COLLISION_TAG_WATER, 26.0f, 0.0f, 0.0f, 34.0f, 0.0f, 6.0f, 26.0f, 0.0f, 6.0f);
	collision = collision_of(g);
	mesh = bake_mesh(g, collision, NULL);
	grid = bake_grid(g, collision, NULL);
	poly = lf_nav_mesh_get_poly_mesh(mesh);
	g_assert_cmpuint(lrg_nav_poly_mesh_get_drop_link_count(poly), >, 0);

	/* up the stairs (the grid agrees they connect) */
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(grid), low, high));
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(mesh), low, high));
	up = lf_navigator_find_path(LF_NAVIGATOR(mesh), low, high, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_nonnull(up);
	/* straight up the stairs (x 0 .. 4): never east of them */
	stairs = TRUE;
	for (i = 0; i + 2 < n; i += 3)
		if (up[i] > 4.5f)
			stairs = FALSE;
	g_assert_true(stairs);
	g_assert_cmpfloat(walk_length(low, up, n), <, 15.0f);
	g_assert_cmpfloat_with_epsilon(up[n - 2], 2.1f, 0.15);
	g_clear_pointer(&up, g_free);

	/* down off the ledge in one hop; back up only by the stairs */
	down = lf_navigator_find_path(LF_NAVIGATOR(mesh), ledge, under_ledge, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_nonnull(down);
	for (i = 0; i + 2 < n; i += 3)
		g_assert_cmpfloat(down[i], >, 5.0f);
	g_assert_cmpfloat(walk_length(ledge, down, n), <, 6.0f);
	up = lf_navigator_find_path(LF_NAVIGATOR(mesh), under_ledge, ledge, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_nonnull(up);
	g_assert_cmpfloat(walk_length(under_ledge, up, n), >, 15.0f);

	/* the water surface is no floor; the pool's bottom is (2 m down) */
	g_assert_true(lf_navigator_project(LF_NAVIGATOR(mesh), pool, NULL));
	{
		gfloat p[3];

		g_assert_true(lf_navigator_project(LF_NAVIGATOR(mesh), pool, p));
		g_assert_cmpfloat_with_epsilon(p[1], -2.0f, 0.15);
		g_assert_true(lf_navigator_project(LF_NAVIGATOR(grid), pool, p));
		g_assert_cmpfloat_with_epsilon(p[1], -2.0f, 0.15);
	}
}

/* a ladder between two floors: a link, off until enabled */
static void
test_ladder(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autofree gfloat *path = NULL;
	const gfloat low[3] = { 3.0f, 0.0f, 3.0f };
	const gfloat high[3] = { 3.0f, 4.0f, 15.0f };
	guint n;

	/* a pit 4 m deep in front of a wall, a gallery above, a ladder up the wall */
	box(g, 0.0f, -1.0f, 0.0f, 6.0f, 0.0f, 10.0f);
	box(g, 0.0f, 0.0f, 10.0f, 6.0f, 4.0f, 18.0f);
	tagged_box(g, LF_COLLISION_TAG_LADDER, 2.5f, 0.0f, 9.8f, 3.5f, 4.0f, 10.0f);
	collision = collision_of(g);
	mesh = bake_mesh(g, collision, NULL);
	g_assert_cmpuint(lf_nav_mesh_get_ladder_count(mesh), ==, 1);
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(mesh), low, high));
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), low, high, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_null(path);
	lf_nav_mesh_set_ladders_enabled(mesh, TRUE);
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), low, high, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_nonnull(path);
	g_assert_cmpfloat_with_epsilon(path[n - 2], 4.0f, 0.15);
	g_clear_pointer(&path, g_free);
	/* down the ladder too (the 4 m drop is beyond LF_NAV_MESH_MAX_DROP) */
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), high, low, 0, NULL, NULL, NULL, &n, NULL);
	g_assert_nonnull(path);
}

/* ------------------------------------------------------------------ */
/* Doors                                                                */

typedef struct {
	gchar          *root;
	LfHookBus      *hooks;
	LfVfs          *vfs;
	LfAssets       *assets;
	LfScene        *scene;
	LfSceneObject  *door;
} Doors;

/* two rooms joined by a doorway (x -0.6 .. 0.6) in the wall at z = 0, a door in it */
static void
doors_init(
	Doors               *d,
	LfCollisionGeometry *g
){
	static const gfloat min[3] = { 0.0f, 0.0f, -0.1f };
	static const gfloat max[3] = { 1.2f, 2.5f, 0.1f };
	g_autoptr(LfSceneObject) object = NULL;
	g_autoptr(LfCollisionGeometry) slab = NULL;
	LfSceneObjectDoor door;
	LfTransform placement;

	memset(d, 0, sizeof(*d));
	d->root = g_dir_make_tmp("lf-nav-mesh-XXXXXX", NULL);
	g_assert_nonnull(d->root);
	d->hooks = lf_hook_bus_new();
	d->vfs = lf_vfs_new(d->root);
	d->assets = lf_assets_new(d->vfs, d->hooks);
	d->scene = lf_scene_new(d->assets, d->hooks);

	room(g, -6.0f, -8.0f, 6.0f, 8.0f, 0.0f, 4.0f);
	box(g, -6.0f, 0.0f, -0.25f, -0.6f, 4.0f, 0.25f);
	box(g, 0.6f, 0.0f, -0.25f, 6.0f, 4.0f, 0.25f);
	box(g, -0.6f, 2.5f, -0.25f, 0.6f, 4.0f, 0.25f);

	lf_transform_identity(&placement);
	placement.m[12] = -0.6f;
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_DOOR, 9001,
	                             lf_scene_object_make_load_id("LFTEST01.RDB", 0, 777), &placement);
	lf_scene_object_set_local_bounds(object, min, max);
	slab = lf_collision_geometry_new();
	box(slab, min[0], min[1], min[2], max[0], max[1], max[2]);
	lf_scene_object_set_collision(object, slab);
	memset(&door, 0, sizeof(door));
	door.open_angle = 90.0f;
	door.open_duration = 1.5f;
	door.hinge[0] = -0.6f;
	lf_scene_object_set_door(object, &door);
	lf_scene_add_object(d->scene, object);
	d->door = object;
}

static void
doors_clear(Doors *d)
{
	g_clear_object(&d->scene);
	g_clear_object(&d->assets);
	g_clear_object(&d->vfs);
	g_clear_object(&d->hooks);
	if (d->root != NULL) {
		g_rmdir(d->root);
		g_free(d->root);
	}
}

static gboolean
door_open(
	guint64  load_id,
	gpointer user_data
){
	guint64 *asked;

	asked = (guint64 *)user_data;
	asked[0] = load_id;
	return asked[1] != 0;
}

static void
test_doors(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat south[3] = { 0.0f, 0.0f, -5.0f };
	const gfloat north[3] = { 0.5f, 0.0f, 5.0f };
	guint64 asked[2] = { 0, 0 };
	gfloat *path;
	guint n;
	Doors d;
	guint i;

	doors_init(&d, g);
	collision = collision_of(g);
	lf_collision_world_add_object(collision, d.door, NULL);
	mesh = bake_mesh(g, collision, d.scene);
	grid = bake_grid(g, collision, d.scene);
	g_assert_cmpuint(lf_nav_mesh_get_door_count(mesh), ==, 1);
	g_assert_cmpuint(lf_nav_grid_get_door_link_count(grid), >, 0);
	/* the doorway joins both rooms in one region for both navigators */
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(mesh), south, north));
	g_assert_true(lf_navigator_is_connected(LF_NAVIGATOR(grid), south, north));

	/* without a door function neither crosses the door */
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), south, north, 0, NULL, NULL, NULL, &n, &error);
	g_assert_null(path);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	path = lf_navigator_find_path(LF_NAVIGATOR(grid), south, north, 0, NULL, NULL, NULL, &n, &error);
	g_assert_null(path);
	g_clear_error(&error);

	/* a closed door the walker cannot open: asked with the door's load id */
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), south, north, 0, door_open, asked, NULL, &n, NULL);
	g_assert_null(path);
	g_assert_cmpuint(asked[0], ==, lf_scene_object_get_load_id(d.door));
	/* one it opens: through the doorway, for both */
	asked[1] = 1;
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), south, north, 0, door_open, asked, NULL, &n, NULL);
	g_assert_nonnull(path);
	for (i = 0; i + 2 < n; i += 3) {
		if (fabsf(path[i + 2]) < 0.3f) {
			g_assert_cmpfloat(path[i], >, -0.6f);
			g_assert_cmpfloat(path[i], <, 0.6f);
		}
	}
	g_assert_cmpfloat(walk_length(south, path, n), <, 11.5f);
	g_free(path);
	path = lf_navigator_find_path(LF_NAVIGATOR(grid), south, north, 0, door_open, asked, NULL, &n, NULL);
	g_assert_nonnull(path);
	g_free(path);

	/* a dynamic obstacle: blocked for every query, then opened again */
	g_assert_true(lf_nav_mesh_set_door_blocked(mesh, lf_scene_object_get_load_id(d.door), TRUE));
	g_assert_false(lf_nav_mesh_set_door_blocked(mesh, 12345, TRUE));
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), south, north, 0, door_open, asked, NULL, &n, NULL);
	g_assert_null(path);
	g_assert_true(lf_nav_mesh_set_door_blocked(mesh, lf_scene_object_get_load_id(d.door), FALSE));
	path = lf_navigator_find_path(LF_NAVIGATOR(mesh), south, north, 0, door_open, asked, NULL, &n, NULL);
	g_assert_nonnull(path);
	g_free(path);

	/* the attachment: the mesh wins a lookup over the grid */
	g_assert_null(lf_navigator_lookup(collision, NULL));
	lf_nav_grid_attach(grid, collision, NULL);
	g_assert_true(lf_navigator_lookup(collision, NULL) == LF_NAVIGATOR(grid));
	lf_nav_mesh_attach(mesh, collision, d.scene);
	g_assert_true(lf_navigator_lookup(collision, NULL) == LF_NAVIGATOR(mesh));
	g_assert_true(lf_navigator_lookup(collision, d.scene) == LF_NAVIGATOR(mesh));
	g_assert_true(lf_nav_mesh_lookup(collision, d.scene) == mesh);
	doors_clear(&d);
}

/* failures keep the previous mesh */
static void
test_failures(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionGeometry) empty = lf_collision_geometry_new();
	g_autoptr(LfCollisionGeometry) walls = lf_collision_geometry_new();
	g_autoptr(LfNavMesh) mesh = NULL;
	g_autoptr(LfNavMesh) fresh = lf_nav_mesh_new();
	g_autoptr(GError) error = NULL;
	const gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	guint polygons;
	guint n = 5;
	gfloat *path;

	/* an empty mesh answers nothing */
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(fresh)), ==, 0);
	g_assert_false(lf_navigator_project(LF_NAVIGATOR(fresh), feet, NULL));
	g_assert_cmpuint(lf_navigator_get_region(LF_NAVIGATOR(fresh), feet), ==, 0);
	path = lf_navigator_find_path(LF_NAVIGATOR(fresh), feet, feet, 0, NULL, NULL, NULL, &n, &error);
	g_assert_null(path);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpuint(n, ==, 0);
	g_clear_error(&error);
	g_assert_false(lf_navigator_block(LF_NAVIGATOR(fresh), feet, feet));

	room(g, -4.0f, -4.0f, 4.0f, 4.0f, 0.0f, 3.0f);
	mesh = bake_mesh(g, NULL, NULL);
	polygons = lf_navigator_get_node_count(LF_NAVIGATOR(mesh));
	g_assert_false(lf_nav_mesh_bake(mesh, empty, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* only walls: nothing walkable */
	box(walls, 0.0f, 0.0f, 0.0f, 0.2f, 3.0f, 4.0f);
	box(walls, 1.0f, 0.0f, 0.0f, 1.2f, 3.0f, 4.0f);
	g_assert_false(lf_nav_mesh_bake(mesh, walls, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(mesh)), ==, polygons);
	g_assert_true(lf_navigator_project(LF_NAVIGATOR(mesh), feet, NULL));
}

/* ai.navigation: the option, its nicks, the default */
static void
test_option(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	static const gchar yaml[] = "ai:\n  navigation: navmesh\n";
	static const gchar bad[] = "ai:\n  navigation: teleport\n";
	LfNavigatorKind kind;
	gint value;

	g_object_get(config, "ai-navigation", &kind, NULL);
	g_assert_cmpint(kind, ==, LF_NAVIGATOR_KIND_GRID);
	g_assert_true(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_no_error(error);
	g_object_get(config, "ai-navigation", &kind, NULL);
	g_assert_cmpint(kind, ==, LF_NAVIGATOR_KIND_NAVMESH);
	g_assert_false(lf_config_load_yaml_data(config, bad, -1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_object_get(config, "ai-navigation", &kind, NULL);
	g_assert_cmpint(kind, ==, LF_NAVIGATOR_KIND_NAVMESH);
	g_assert_true(lf_enum_from_nick(LF_TYPE_NAVIGATOR_KIND, "grid", &value));
	g_assert_cmpint(value, ==, LF_NAVIGATOR_KIND_GRID);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_NAVIGATOR_KIND, LF_NAVIGATOR_KIND_NAVMESH), ==, "navmesh");
	/* without a world the grid */
	g_assert_cmpint(lf_navigator_get_configured_kind(NULL), ==, LF_NAVIGATOR_KIND_GRID);
}

/* the bake cache: the same input loads the cached bake, the same mesh */
static void
test_bake_cache(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionGeometry) other = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LrgNavPolyMeshCache) cache = lrg_nav_poly_mesh_cache_new(LF_NAV_MESH_CACHE_ENTRIES);
	g_autoptr(LfNavMesh) baked = lf_nav_mesh_new();
	g_autoptr(LfNavMesh) loaded = lf_nav_mesh_new();
	g_autoptr(LfNavMesh) moved = lf_nav_mesh_new();
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *p1 = NULL;
	g_autofree gfloat *p2 = NULL;
	const gfloat start[3] = { -5.0f, 0.0f, -6.0f };
	const gfloat goal[3] = { 5.0f, 0.0f, 6.0f };
	guint n1;
	guint n2;

	snake(g);
	collision = collision_of(g);
	g_assert_true(lf_nav_mesh_bake_with_cache(baked, g, collision, NULL, cache, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_nav_poly_mesh_cache_get_misses(cache), ==, 1);
	g_assert_true(lf_nav_mesh_bake_with_cache(loaded, g, collision, NULL, cache, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_nav_poly_mesh_cache_get_hits(cache), ==, 1);
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(loaded)), ==,
	                 lf_navigator_get_node_count(LF_NAVIGATOR(baked)));
	p1 = lf_navigator_find_path(LF_NAVIGATOR(baked), start, goal, 0, NULL, NULL, NULL, &n1, &error);
	g_assert_no_error(error);
	p2 = lf_navigator_find_path(LF_NAVIGATOR(loaded), start, goal, 0, NULL, NULL, NULL, &n2, &error);
	g_assert_no_error(error);
	g_assert_nonnull(p1);
	g_assert_cmpmem(p1, n1 * sizeof(gfloat), p2, n2 * sizeof(gfloat));

	/* other geometry: a miss and a bake of its own */
	room(other, -10.0f, -10.0f, 10.0f, 10.0f, 0.0f, 4.0f);
	g_assert_true(lf_nav_mesh_bake_with_cache(moved, other, NULL, NULL, cache, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_nav_poly_mesh_cache_get_misses(cache), ==, 2);
	g_assert_cmpuint(lrg_nav_poly_mesh_cache_get_size(cache), ==, 2);
	g_assert_cmpuint(lf_navigator_get_node_count(LF_NAVIGATOR(moved)), <,
	                 lf_navigator_get_node_count(LF_NAVIGATOR(baked)));
}

/*
 * test_script_path_limit:
 * An 8-argument lf.nav.path is (limit, doors).  Reading the limit only
 * when there were exactly 7 arguments searched the navigator's default
 * on every door-crossing call, so a cap of 1 still found this snake.
 */
static void
test_script_path_limit(void)
{
	static const gchar source[] =
		"local sx, sy, sz = -5, 0, -6\n"
		"local gx, gy, gz = 5, 0, 6\n"
		"local function classify(ok, result)\n"
		"  if not ok then return 'error:' .. tostring(result) end\n"
		"  if result == nil then return 'nil' end\n"
		"  return 'path'\n"
		"end\n"
		"six = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz))\n"
		"seven = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz, 100000))\n"
		"seven_bad = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz, 1e20))\n"
		"eight_cap = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz, 1, true))\n"
		"eight = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz, 100000, true))\n"
		"eight_bad = classify(pcall(lf.nav.path, sx, sy, sz, gx, gy, gz, 1e20, true))\n";
	static const gfloat start[3] = { -5.0f, 0.0f, -6.0f };
	static const gfloat goal[3] = { 5.0f, 0.0f, 6.0f };
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gfloat *none = NULL;
	LfTsWorld world;
	LfWorld *game;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;
	const gchar *text;
	guint n;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	/* the snake, baked on its own collision, then hung on the game's
	 * world so lf.nav.path searches it instead of the synthetic dungeon */
	g = lf_collision_geometry_new();
	snake(g);
	collision = collision_of(g);
	grid = bake_grid(g, collision, NULL);
	n = 7;
	none = lf_navigator_find_path(LF_NAVIGATOR(grid), start, goal, 1, NULL, NULL, NULL, &n, &error);
	g_assert_null(none);
	g_assert_cmpuint(n, ==, 0);
	g_clear_error(&error);

	memset(&world, 0, sizeof(world));
	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "debug-seed", 3, "saves-dir", saves, "saves-autosave", FALSE, NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	game = lf_session_get_world(session);
	g_assert_cmpint(lf_world_get_space(game), ==, LF_SPACE_DUNGEON);
	g_assert_nonnull(lf_world_get_collision(game));
	g_assert_nonnull(lf_world_get_scene(game));
	lf_nav_grid_attach(grid, lf_world_get_collision(game), lf_world_get_scene(game));

	host = lf_mod_host_new(world.config, world.hooks, NULL);
	lf_mod_host_set_session(host, session);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "nav-path.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	g_assert_no_error(error);
	owner = lf_mod_host_load_script_file(host, path, &error);
	if (owner == NULL)
		g_error("nav-path.lua failed to load: %s", error->message);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define CHECK_PREFIX(name, prefix) \
	g_assert_true(lrg_scripting_get_global(scripting, (name), &value, &error)); \
	g_assert_no_error(error); \
	g_assert_true(G_VALUE_HOLDS_STRING(&value)); \
	text = g_value_get_string(&value); \
	g_assert_true(g_str_has_prefix(text, (prefix))); \
	g_value_unset(&value)

	CHECK_PREFIX("six", "path");
	CHECK_PREFIX("seven", "path");
	CHECK_PREFIX("seven_bad", "error:");
	g_assert_true(lrg_scripting_get_global(scripting, "seven_bad", &value, &error));
	g_assert_true(g_strstr_len(g_value_get_string(&value), -1, "10000000") != NULL);
	g_value_unset(&value);
	CHECK_PREFIX("eight_cap", "nil");
	CHECK_PREFIX("eight", "path");
	CHECK_PREFIX("eight_bad", "error:");
	g_assert_true(lrg_scripting_get_global(scripting, "eight_bad", &value, &error));
	g_assert_true(g_strstr_len(g_value_get_string(&value), -1, "10000000") != NULL);
	g_value_unset(&value);
#undef CHECK_PREFIX

	g_clear_object(&host);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/nav-mesh/snake-paths", test_snake_paths);
	g_test_add_func("/nav-mesh/project-near-and-block", test_project_near_and_block);
	g_test_add_func("/nav-mesh/stairs-drop-water", test_stairs_drop_water);
	g_test_add_func("/nav-mesh/ladder", test_ladder);
	g_test_add_func("/nav-mesh/doors", test_doors);
	g_test_add_func("/nav-mesh/failures", test_failures);
	g_test_add_func("/nav-mesh/option", test_option);
	g_test_add_func("/nav-mesh/bake-cache", test_bake_cache);
	g_test_add_func("/nav-mesh/script-path-limit", test_script_path_limit);
	return g_test_run();
}
