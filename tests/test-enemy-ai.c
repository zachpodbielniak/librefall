/*
 * test-enemy-ai.c - enemy navigation and Daggerfall Unity AI parity
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Enemy AI lane.  Hermetic: the built-in enemy table (numbers only, no
 * game data), hand-built collision dungeons, an empty ARENA2 directory
 * for the asset store that scene objects need.  Covers the walk grid
 * (baking, regions, paths, doors), enemies finding their way through a
 * maze, flyers keeping their altitude, fish kept under their water,
 * archers shooting arrows, doors opened and bashed, search memory and
 * giving up, knock-back, fall damage, dormant enemies and the language
 * table.
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

/* DFU MobileTypes of the built-in table */
#define ID_RAT          (0)
#define ID_IMP          (1)
#define ID_ORC          (7)
#define ID_SLAUGHTERFISH (11)
#define ID_GIANT        (16)
#define ID_ARCHER       (141)

#define STEP (1.0f / 60.0f)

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

/* an axis-aligned box of twelve triangles */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	guint32 t;

	t = LF_COLLISION_TAG_STATIC;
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

/* a closed room: floor top at y = 0, ceiling bottom at @height */
static void
room(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat height
){
	box(g, x0, -1.0f, z0, x1, 0.0f, z1);
	box(g, x0, height, z0, x1, height + 1.0f, z1);
	box(g, x0 - 1.0f, 0.0f, z0, x0, height, z1);
	box(g, x1, 0.0f, z0, x1 + 1.0f, height, z1);
	box(g, x0, 0.0f, z0 - 1.0f, x1, height, z0);
	box(g, x0, 0.0f, z1, x1, height, z1 + 1.0f);
}

/*
 * maze:
 * A 20 x 20 m room (floor y = 0, ceiling 4 m) split by two walls: one
 * at z = -2 open at its +X end (x 6 .. 10), one at z = +2 open at its
 * -X end (x -10 .. -6).  From z = -6 to z = +6 the way snakes right,
 * then left.
 */
static void
maze(LfCollisionGeometry *g)
{
	room(g, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	box(g, -10.0f, 0.0f, -2.25f, 6.0f, 4.0f, -1.75f);
	box(g, -6.0f, 0.0f, 1.75f, 10.0f, 4.0f, 2.25f);
}

/* ------------------------------------------------------------------ */
/* The rig                                                              */

typedef struct {
	LfConfig            *config;
	LfHookBus           *hooks;
	LfRandom            *random;
	LfEnemyCatalog      *catalog;
	LfEntityManager     *manager;
	LfPlayer            *player;
	LfCollisionGeometry *geometry;
	LfCollisionWorld    *collision;
	LfNavGrid           *grid;
	LfNavMesh           *mesh;          /* M12: rig_finish_mesh() */
	/* doors */
	gchar               *root;
	LfVfs               *vfs;
	LfAssets            *assets;
	LfScene             *scene;
	LfActionSystem      *actions;
} Rig;

/* everything but the world: call rig_finish() after filling the geometry */
static void
rig_init(Rig *r)
{
	g_autoptr(GError) error = NULL;

	memset(r, 0, sizeof(*r));
	r->config = lf_config_new();
	g_object_set(r->config, "enhancements-enhanced-combat-ai", FALSE, NULL);
	r->hooks = lf_hook_bus_new();
	r->random = lf_random_new(4242);
	r->catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	r->manager = lf_entity_manager_new(r->config, r->hooks, NULL, r->catalog, r->random);
	r->player = lf_player_new("Target", NULL);
	lf_entity_set_hook_bus(LF_ENTITY(r->player), r->hooks);
	/* an armed player is never talked down (no pacification) */
	lf_player_set_weapon_ready(r->player, TRUE);
	lf_entity_manager_set_player(r->manager, r->player);
	r->geometry = lf_collision_geometry_new();
}

/* the scene and action system that doors need (an empty ARENA2) */
static void
rig_doors(Rig *r)
{
	r->root = g_dir_make_tmp("lf-enemy-ai-XXXXXX", NULL);
	g_assert_nonnull(r->root);
	r->vfs = lf_vfs_new(r->root);
	r->assets = lf_assets_new(r->vfs, r->hooks);
	r->scene = lf_scene_new(r->assets, r->hooks);
	r->actions = lf_action_system_new(r->hooks, NULL);
	lf_action_system_set_scene(r->actions, r->scene);
	g_object_set_data(G_OBJECT(r->manager), LF_ENEMY_AI_ACTIONS_KEY, r->actions);
}

/* the collision world and (with @bake) the walk grid of the geometry */
static void
rig_finish(
	Rig      *r,
	gboolean  bake
){
	g_autoptr(GError) error = NULL;
	guint i;

	r->collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(r->collision, r->geometry, &error));
	g_assert_no_error(error);
	if (r->scene != NULL) {
		for (i = 0; i < lf_scene_get_object_count(r->scene); i++)
			lf_collision_world_add_object(r->collision, lf_scene_get_object(r->scene, i), NULL);
		lf_action_system_set_collision_world(r->actions, r->collision);
	}
	lf_entity_manager_set_collision_world(r->manager, r->collision);
	if (bake) {
		r->grid = lf_nav_grid_new();
		g_assert_true(lf_nav_grid_bake(r->grid, r->geometry, r->collision, r->scene, &error));
		g_assert_no_error(error);
		lf_nav_grid_attach(r->grid, r->collision, NULL);
	}
}

/* as rig_finish() with the navigation mesh as the navigator (M12) */
static void
rig_finish_mesh(Rig *r)
{
	g_autoptr(GError) error = NULL;

	rig_finish(r, FALSE);
	r->mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(r->mesh, r->geometry, r->collision, r->scene, &error));
	g_assert_no_error(error);
	lf_nav_mesh_attach(r->mesh, r->collision, NULL);
}

static void
rig_clear(Rig *r)
{
	g_clear_object(&r->manager);
	g_clear_object(&r->actions);
	g_clear_object(&r->scene);
	g_clear_object(&r->assets);
	g_clear_object(&r->vfs);
	if (r->root != NULL) {
		g_rmdir(r->root);
		g_free(r->root);
	}
	g_clear_object(&r->grid);
	g_clear_object(&r->mesh);
	g_clear_object(&r->collision);
	g_clear_object(&r->geometry);
	g_clear_object(&r->player);
	g_clear_object(&r->catalog);
	g_clear_object(&r->random);
	g_clear_object(&r->hooks);
	g_clear_object(&r->config);
}

static void
rig_run(
	Rig    *r,
	gfloat  seconds
){
	guint frames;
	guint i;

	frames = (guint)(seconds / STEP);
	for (i = 0; i < frames; i++) {
		if (r->actions != NULL)
			lf_action_system_update(r->actions, STEP);
		lf_entity_manager_update(r->manager, STEP);
	}
}

static void
place_player(
	Rig    *r,
	gfloat  x,
	gfloat  y,
	gfloat  z
){
	gfloat feet[3];

	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(LF_ENTITY(r->player), feet);
}

static LfEnemy *
spawn(
	Rig    *r,
	gint    mobile_id,
	gfloat  x,
	gfloat  y,
	gfloat  z
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	enemy = lf_entity_manager_spawn_enemy(r->manager, mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

/* the horizontal distance between two entities */
static gfloat
gap(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	return sqrtf((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[2] - pb[2]) * (pa[2] - pb[2]));
}

/* a ray at knee height from @a to @b meets no wall */
static gboolean
clear_between(
	LfCollisionWorld *collision,
	const gfloat     *a,
	const gfloat     *b
){
	gfloat origin[3];
	gfloat direction[3];
	gfloat length;

	origin[0] = a[0];
	origin[1] = MAX(a[1], b[1]) + 0.7f;
	origin[2] = a[2];
	direction[0] = b[0] - a[0];
	direction[1] = 0.0f;
	direction[2] = b[2] - a[2];
	length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	direction[0] /= length;
	direction[2] /= length;
	return !lf_collision_world_raycast(collision, origin, direction, length, NULL);
}

/* ------------------------------------------------------------------ */
/* The walk grid                                                        */

/*
 * The maze bakes into one floor region (plus the islands on the walls'
 * and the ceiling's tops, which nothing reaches); a path from one end
 * to the other goes through both gaps, every leg clear of walls.
 */
static void
test_grid_maze(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *path = NULL;
	Rig r;
	gfloat start[3] = { 0.0f, 0.0f, -6.0f };
	gfloat goal[3] = { 0.0f, 0.0f, 6.0f };
	gfloat previous[3];
	gfloat projected[3];
	gfloat max_x;
	gfloat min_x;
	guint n_floats;
	guint expanded;
	guint i;

	rig_init(&r);
	maze(r.geometry);
	rig_finish(&r, TRUE);

	/* --- the floor: 40 x 40 cells less the walls --- */
	g_assert_cmpuint(lf_nav_grid_get_sample_count(r.grid), >, 1200);
	g_assert_cmpuint(lf_nav_grid_get_link_count(r.grid), >, 2000);
	g_assert_cmpuint(lf_nav_grid_get_door_link_count(r.grid), ==, 0);
	g_assert_cmpfloat(lf_nav_grid_get_bake_seconds(r.grid), >=, 0.0);
	g_assert_true(lf_nav_grid_project(r.grid, start, projected));
	g_assert_cmpfloat_with_epsilon(projected[1], 0.0f, 1e-4f);
	/* nothing projects inside the walls' tops from the floor */
	g_assert_true(lf_nav_grid_is_connected(r.grid, start, goal));

	/* --- the path --- */
	path = lf_nav_grid_find_path(r.grid, start, goal, 0, NULL, NULL, &expanded, &n_floats, &error);
	g_assert_no_error(error);
	g_assert_nonnull(path);
	g_assert_cmpuint(n_floats % 3, ==, 0);
	g_assert_cmpuint(n_floats / 3, >=, 2);
	g_assert_cmpuint(expanded, >, 0);
	memcpy(previous, start, sizeof(previous));
	max_x = -G_MAXFLOAT;
	min_x = G_MAXFLOAT;
	for (i = 0; i < n_floats; i += 3) {
		g_assert_true(clear_between(r.collision, previous, path + i));
		g_assert_cmpfloat_with_epsilon(path[i + 1], 0.0f, 1e-4f);
		max_x = MAX(max_x, path[i]);
		min_x = MIN(min_x, path[i]);
		memcpy(previous, path + i, sizeof(previous));
	}
	/* through the right gap, then the left one, ending at the goal */
	g_assert_cmpfloat(max_x, >, 5.5f);
	g_assert_cmpfloat(min_x, <, -5.5f);
	g_assert_cmpfloat(fabsf(previous[0] - goal[0]), <, 0.5f);
	g_assert_cmpfloat(fabsf(previous[2] - goal[2]), <, 0.5f);

	/* --- a search too small fails cleanly --- */
	g_clear_pointer(&path, g_free);
	path = lf_nav_grid_find_path(r.grid, start, goal, 10, NULL, NULL, NULL, &n_floats, &error);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_null(path);
	g_assert_cmpuint(n_floats, ==, 0);
	rig_clear(&r);
}

/* two closed rooms are two regions; nothing walkable fails to bake */
static void
test_grid_regions(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNavGrid) empty = NULL;
	g_autoptr(LfCollisionGeometry) walls = NULL;
	g_autofree gfloat *path = NULL;
	Rig r;
	gfloat a[3] = { 0.0f, 0.0f, 0.0f };
	gfloat b[3] = { 30.0f, 0.0f, 0.0f };
	gfloat nowhere[3] = { 100.0f, 0.0f, 100.0f };
	guint n_floats;

	rig_init(&r);
	room(r.geometry, -5.0f, -5.0f, 5.0f, 5.0f, 3.0f);
	room(r.geometry, 25.0f, -5.0f, 35.0f, 5.0f, 3.0f);
	rig_finish(&r, TRUE);
	g_assert_true(lf_nav_grid_project(r.grid, a, NULL));
	g_assert_true(lf_nav_grid_project(r.grid, b, NULL));
	g_assert_false(lf_nav_grid_project(r.grid, nowhere, NULL));
	g_assert_false(lf_nav_grid_is_connected(r.grid, a, b));

	/* M8: the floor nearest a point off the grid (a door in the first
	 * room's east wall, 1.5 m up), in the region of a given position */
	{
		gfloat door[3] = { 5.0f, 1.5f, 0.0f };
		gfloat near[3];

		g_assert_true(lf_nav_grid_project_near(r.grid, door, a, 2.0f, near));
		g_assert_cmpfloat(near[0], <=, 5.0f);
		g_assert_cmpfloat(near[0], >=, 3.0f);
		g_assert_cmpfloat(fabsf(near[1]), <, 0.1f);
		g_assert_true(lf_nav_grid_is_connected(r.grid, a, near));
		/* not reachable from the other room; too far for a small radius */
		g_assert_false(lf_nav_grid_project_near(r.grid, door, b, 2.0f, NULL));
		g_assert_false(lf_nav_grid_project_near(r.grid, nowhere, NULL, 2.0f, NULL));
		g_assert_true(lf_nav_grid_project_near(r.grid, door, NULL, 2.0f, NULL));
	}

	path = lf_nav_grid_find_path(r.grid, a, b, 0, NULL, NULL, NULL, &n_floats, &error);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_null(path);
	g_clear_error(&error);

	/* only a wall (two upright triangles): no floor, the old grid stays */
	walls = lf_collision_geometry_new();
	tri(walls, LF_COLLISION_TAG_STATIC, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 3.0f, 10.0f);
	tri(walls, LF_COLLISION_TAG_STATIC, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 10.0f, 0.0f, 0.0f, 10.0f);
	g_assert_false(lf_nav_grid_bake(r.grid, walls, r.collision, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_nav_grid_project(r.grid, a, NULL));
	empty = lf_nav_grid_new();
	g_assert_false(lf_nav_grid_project(empty, a, NULL));

	/* attaching ties a grid to its collision world (and scene) */
	g_assert_true(lf_nav_grid_lookup(r.collision, NULL) == r.grid);
	rig_clear(&r);
}

/* a 0.4 m step up a platform links; a 1.5 m ledge does not */
static void
test_grid_steps(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *path = NULL;
	Rig r;
	gfloat low[3] = { -3.0f, 0.0f, 0.0f };
	gfloat step[3] = { 3.0f, 0.4f, -2.0f };
	gfloat ledge[3] = { 3.0f, 1.5f, 2.5f };
	guint n_floats;

	rig_init(&r);
	room(r.geometry, -5.0f, -5.0f, 5.0f, 5.0f, 4.0f);
	box(r.geometry, 1.0f, 0.0f, -4.0f, 5.0f, 0.4f, 0.0f);
	box(r.geometry, 1.0f, 0.0f, 1.0f, 5.0f, 1.5f, 4.0f);
	rig_finish(&r, TRUE);
	g_assert_true(lf_nav_grid_is_connected(r.grid, low, step));
	g_assert_false(lf_nav_grid_is_connected(r.grid, low, ledge));
	path = lf_nav_grid_find_path(r.grid, low, step, 0, NULL, NULL, NULL, &n_floats, &error);
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(path[n_floats - 2], 0.4f, 1e-4f);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Pursuit through the maze                                             */

/*
 * A rat that knows where the player is (hit, or sensed) cannot see it
 * behind the walls; it follows the walk grid through both gaps and
 * reaches melee range, where it attacks.
 */
static void
path_around_obstacles(gboolean mesh)
{
	Rig r;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat feet[3];
	gfloat max_x;
	gfloat min_x;
	gboolean followed;
	guint i;

	rig_init(&r);
	maze(r.geometry);
	if (mesh)
		rig_finish_mesh(&r);
	else
		rig_finish(&r, TRUE);
	place_player(&r, 0.0f, 0.0f, 6.0f);
	rat = spawn(&r, ID_RAT, 0.0f, 0.0f, -6.0f);
	ai = lf_enemy_get_ai(rat);
	g_assert_false(lf_enemy_ai_can_see(ai, r.manager, LF_ENTITY(r.player)));
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));

	max_x = -G_MAXFLOAT;
	min_x = G_MAXFLOAT;
	followed = FALSE;
	for (i = 0; i < 40 * 60 && gap(LF_ENTITY(rat), LF_ENTITY(r.player)) > LF_ENEMY_AI_MELEE_RANGE + 0.2f;
	     i++) {
		lf_entity_manager_update(r.manager, STEP);
		lf_entity_get_position(LF_ENTITY(rat), feet);
		max_x = MAX(max_x, feet[0]);
		min_x = MIN(min_x, feet[0]);
		if (lf_enemy_ai_get_path_length(ai) > 0) {
			gfloat waypoint[3];

			followed = TRUE;
			g_assert_true(lf_enemy_ai_get_waypoint(ai, 0, waypoint));
			g_assert_false(lf_enemy_ai_get_waypoint(ai, lf_enemy_ai_get_path_length(ai), waypoint));
		}
	}
	g_assert_true(followed);
	g_assert_cmpuint(lf_enemy_ai_get_paths_found(ai), >=, 1);
	g_assert_cmpfloat(gap(LF_ENTITY(rat), LF_ENTITY(r.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.2f);
	/* it went through the right gap and the left one */
	g_assert_cmpfloat(max_x, >, 5.0f);
	g_assert_cmpfloat(min_x, <, -5.0f);
	/* never through a wall: it stays on the floor of the maze */
	lf_entity_get_position(LF_ENTITY(rat), feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 0.0f, 0.05f);
	g_assert_cmpfloat(feet[2], >, 2.25f);
	rig_clear(&r);
}

static void
test_path_around_obstacles(void)
{
	path_around_obstacles(FALSE);
}

/* M12: the same pursuit on the navigation mesh */
static void
test_mesh_around_obstacles(void)
{
	path_around_obstacles(TRUE);
}

/* without the walk grid (pathfinding off) the same rat does not get through */
static void
test_pathfinding_option(void)
{
	Rig r;
	LfEnemy *rat;
	LfEnemyAi *ai;

	rig_init(&r);
	maze(r.geometry);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, 0.0f, 6.0f);
	rat = spawn(&r, ID_RAT, 0.0f, 0.0f, -6.0f);
	ai = lf_enemy_get_ai(rat);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	rig_run(&r, 10.0f);
	g_assert_cmpuint(lf_enemy_ai_get_paths_found(ai), ==, 0);
	g_assert_cmpuint(lf_enemy_ai_get_path_length(ai), ==, 0);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Flyers                                                               */

/*
 * An imp flies the maze along the grid and closes in on the player
 * without ever touching the floor: during pursuit its feet stay well
 * above it, and at the end it hovers with its middle at the top of the
 * player (DFU GetDestination), a metre off the floor (AttemptMove).
 */
static void
test_flyer_altitude(void)
{
	Rig r;
	LfEnemy *imp;
	gfloat feet[3];
	gfloat lowest;
	guint i;

	rig_init(&r);
	maze(r.geometry);
	rig_finish(&r, TRUE);
	place_player(&r, 0.0f, 0.0f, 6.0f);
	imp = spawn(&r, ID_IMP, 0.0f, 2.0f, -6.0f);
	lf_entity_get_position(LF_ENTITY(imp), feet);
	g_assert_cmpfloat(feet[1], ==, 2.0f);
	lf_enemy_ai_set_target(lf_enemy_get_ai(imp), LF_ENTITY(r.player));

	lowest = G_MAXFLOAT;
	for (i = 0; i < 40 * 60 && gap(LF_ENTITY(imp), LF_ENTITY(r.player)) > LF_ENEMY_AI_MELEE_RANGE; i++) {
		lf_entity_manager_update(r.manager, STEP);
		lf_entity_get_position(LF_ENTITY(imp), feet);
		lowest = MIN(lowest, feet[1]);
	}
	g_assert_cmpfloat(gap(LF_ENTITY(imp), LF_ENTITY(r.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.1f);
	g_assert_cmpfloat(lowest, >, 0.5f);
	rig_run(&r, 3.0f);
	lf_entity_get_position(LF_ENTITY(imp), feet);
	g_assert_cmpfloat(feet[1], >, 0.7f);
	g_assert_cmpfloat(feet[1] + 1.6f, <, 4.0f);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Swimmers                                                             */

/*
 * A slaughterfish in a 6 m deep pool (water surface at y = 0) chases a
 * player standing on the edge above: it never rises within 2.5 m of the
 * surface (DFU WaterMove), let alone above it.  Without water it does
 * not move at all.  A water triangle above it is found by itself.
 */
static void
test_fish_confined(void)
{
	Rig r;
	LfEnemy *fish;
	LfEnemyAi *ai;
	gfloat feet[3];
	gfloat start[3];
	gfloat height;
	gfloat highest;
	guint i;

	rig_init(&r);
	/* a pool: floor at y = -6, the room's floor at 0 around it */
	box(r.geometry, -10.0f, -7.0f, -10.0f, 10.0f, -6.0f, 10.0f);
	box(r.geometry, -10.0f, -6.0f, 4.0f, 10.0f, 0.0f, 10.0f);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, 0.0f, 5.0f);
	fish = spawn(&r, ID_SLAUGHTERFISH, 0.0f, -5.0f, -6.0f);
	ai = lf_enemy_get_ai(fish);
	lf_mobile_billboard_get_size(lf_enemy_get_billboard(fish), NULL, &height);

	/* --- no water anywhere: it stays put --- */
	lf_entity_get_position(LF_ENTITY(fish), start);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	rig_run(&r, 3.0f);
	lf_entity_get_position(LF_ENTITY(fish), feet);
	g_assert_cmpfloat(fabsf(feet[2] - start[2]), <, 1e-3f);
	g_assert_cmpfloat(lf_enemy_ai_get_water_level(ai), ==, LF_ENEMY_AI_NO_WATER);

	/* --- the surface at y = 0: it comes, but stays deep --- */
	lf_enemy_ai_set_water_level(ai, 0.0f);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	highest = -G_MAXFLOAT;
	for (i = 0; i < 12 * 60; i++) {
		lf_entity_manager_update(r.manager, STEP);
		lf_entity_get_position(LF_ENTITY(fish), feet);
		highest = MAX(highest, feet[1] + height * 0.5f);
	}
	lf_entity_get_position(LF_ENTITY(fish), feet);
	g_assert_cmpfloat(feet[2], >, start[2] + 4.0f);
	g_assert_cmpfloat(highest, <=, -2.5f + 0.15f);
	g_assert_cmpfloat(feet[1] + height, <, 0.0f);
	rig_clear(&r);

	/* --- a water plane in the collision world is found by itself --- */
	rig_init(&r);
	box(r.geometry, -10.0f, -7.0f, -10.0f, 10.0f, -6.0f, 10.0f);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	/* the surface under the room's floor slab (y -1 .. 0) */
	tri(r.geometry, LF_COLLISION_TAG_WATER, -10.0f, -2.0f, -10.0f, 10.0f, -2.0f, -10.0f, 10.0f, -2.0f, 10.0f);
	tri(r.geometry, LF_COLLISION_TAG_WATER, -10.0f, -2.0f, -10.0f, 10.0f, -2.0f, 10.0f, -10.0f, -2.0f, 10.0f);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, -4.0f, 6.0f);
	fish = spawn(&r, ID_SLAUGHTERFISH, 0.0f, -5.5f, -6.0f);
	ai = lf_enemy_get_ai(fish);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	rig_run(&r, 1.0f);
	g_assert_cmpfloat_with_epsilon(lf_enemy_ai_get_water_level(ai), -2.0f, 1e-3f);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Archers                                                              */

typedef struct {
	guint     attacks;
	guint     hits;
	LfEntity *last_target;
	guint     shots;
	guint     arrow_hits;
} RangedLog;

static void
on_attacked(
	LfEnemyAi *ai,
	LfEntity  *target,
	gint       damage,
	gboolean   hit,
	gpointer   user_data
){
	RangedLog *log;

	(void)ai;
	(void)damage;
	log = (RangedLog *)user_data;
	log->attacks++;
	if (hit)
		log->hits++;
	log->last_target = target;
}

static void
on_ai_sound(
	LfEnemyAi   *ai,
	const gchar *kind,
	gint         clip,
	gfloat       volume,
	gpointer     user_data
){
	RangedLog *log;

	(void)ai;
	(void)clip;
	(void)volume;
	log = (RangedLog *)user_data;
	if (g_strcmp0(kind, "arrow-shoot") == 0)
		log->shots++;
	else if (g_strcmp0(kind, "arrow-hit") == 0)
		log->arrow_hits++;
}

/*
 * An archer 20 m from the player keeps its distance and shoots: the bow
 * animation's hit frame looses an arrow that flies to the player and
 * resolves as a ranged attack against it.
 */
static void
test_ranged_attack(void)
{
	Rig r;
	RangedLog log;
	LfEnemy *archer;
	LfEnemyAi *ai;
	const LfMobileEnemy *definition;
	gboolean saw_arrow;
	guint i;

	rig_init(&r);
	room(r.geometry, -5.0f, -15.0f, 5.0f, 15.0f, 5.0f);
	rig_finish(&r, TRUE);
	place_player(&r, 0.0f, 0.0f, 10.0f);
	archer = spawn(&r, ID_ARCHER, 0.0f, 0.0f, -10.0f);
	definition = lf_enemy_get_definition(archer);
	g_assert_true(definition->has_ranged_combat);
	g_assert_true(definition->has_ranged_attack1);
	ai = lf_enemy_get_ai(archer);
	memset(&log, 0, sizeof(log));
	g_signal_connect(ai, "attacked", G_CALLBACK(on_attacked), &log);
	g_signal_connect(ai, "sound", G_CALLBACK(on_ai_sound), &log);
	/* immortal target: the archer keeps shooting */
	lf_player_set_god_mode(r.player, TRUE);

	saw_arrow = FALSE;
	for (i = 0; i < 30 * 60 && log.attacks < 2; i++) {
		lf_entity_manager_update(r.manager, STEP);
		if (lf_enemy_ai_get_arrow_count(ai) > 0) {
			gfloat at[3];

			saw_arrow = TRUE;
			g_assert_true(lf_enemy_ai_get_arrow_position(ai, 0, at));
			g_assert_cmpfloat(at[2], >=, -10.5f);
			g_assert_cmpfloat(at[2], <=, 10.5f);
		}
		/* the bow keeps it at range: never in melee reach */
		g_assert_cmpfloat(gap(LF_ENTITY(archer), LF_ENTITY(r.player)), >, LF_ENEMY_AI_MIN_RANGED_DISTANCE);
	}
	g_assert_true(saw_arrow);
	g_assert_cmpuint(log.shots, >=, 2);
	g_assert_cmpuint(log.attacks, >=, 2);
	g_assert_cmpuint(log.arrow_hits, >=, 2);
	g_assert_true(log.last_target == LF_ENTITY(r.player));
	/* the player dodged (tallied) every arrow that reached it */
	g_assert_cmpint(lf_player_get_skill_uses(r.player, LF_SKILL_DODGING), >=, 2);
	rig_clear(&r);
}

/* an archer's arrow stops at a wall between it and its target */
static void
test_arrow_hits_wall(void)
{
	Rig r;
	RangedLog log;
	LfEnemy *archer;
	LfEnemyAi *ai;
	gfloat aim[3] = { 0.0f, 0.0f, 10.0f };
	guint i;

	rig_init(&r);
	room(r.geometry, -5.0f, -15.0f, 5.0f, 15.0f, 5.0f);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, 0.0f, 10.0f);
	archer = spawn(&r, ID_ARCHER, 0.0f, 0.0f, -10.0f);
	ai = lf_enemy_get_ai(archer);
	memset(&log, 0, sizeof(log));
	g_signal_connect(ai, "attacked", G_CALLBACK(on_attacked), &log);
	g_signal_connect(ai, "sound", G_CALLBACK(on_ai_sound), &log);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	lf_entity_manager_update(r.manager, STEP);

	/* a forced shot, then a wall dropped in between */
	g_assert_true(lf_mobile_billboard_set_state(lf_enemy_get_billboard(archer),
	                                            LF_MOBILE_STATE_RANGED_ATTACK1, 0));
	for (i = 0; i < 120 && lf_enemy_ai_get_arrow_count(ai) == 0; i++)
		lf_entity_manager_update(r.manager, STEP);
	g_assert_cmpuint(lf_enemy_ai_get_arrow_count(ai), ==, 1);
	g_clear_object(&r.collision);
	box(r.geometry, -5.0f, 0.0f, 0.0f, 5.0f, 5.0f, 0.5f);
	rig_finish(&r, FALSE);
	place_player(&r, aim[0], aim[1], aim[2]);
	for (i = 0; i < 120 && lf_enemy_ai_get_arrow_count(ai) > 0; i++)
		lf_entity_manager_update(r.manager, STEP);
	g_assert_cmpuint(lf_enemy_ai_get_arrow_count(ai), ==, 0);
	g_assert_cmpuint(log.attacks, ==, 0);
	g_assert_cmpuint(log.arrow_hits, >=, 1);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Doors                                                                */

typedef struct {
	guint   opened;
	guint64 last;
} DoorLog;

static void
on_door_opened(
	LfEnemyAi *ai,
	guint64    load_id,
	gpointer   user_data
){
	DoorLog *log;

	(void)ai;
	log = (DoorLog *)user_data;
	log->opened++;
	log->last = load_id;
}

/*
 * add_door:
 * A door 1 m wide, 2.5 m high and 0.2 m thick across the doorway at
 * (0, 0, 0) of a wall along z = 0, hinged at its -X edge, with real
 * collision so it blocks walking; @lock 0 is unlocked.
 */
static LfSceneObject *
add_door(
	Rig  *r,
	gint  lock
){
	static const gfloat min[3] = { 0.0f, 0.0f, -0.1f };
	static const gfloat max[3] = { 1.2f, 2.5f, 0.1f };
	g_autoptr(LfSceneObject) object = NULL;
	g_autoptr(LfCollisionGeometry) slab = NULL;
	LfSceneObjectDoor door;
	LfTransform placement;

	lf_transform_identity(&placement);
	placement.m[12] = -0.6f;
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_DOOR, 9001,
	                             lf_scene_object_make_load_id("LFTEST01.RDB", 0, 777), &placement);
	lf_scene_object_set_local_bounds(object, min, max);
	slab = lf_collision_geometry_new();
	box(slab, min[0], min[1], min[2], max[0], max[1], max[2]);
	lf_scene_object_set_collision(object, slab);
	memset(&door, 0, sizeof(door));
	door.lock_level = lock;
	door.start_lock_level = lock;
	door.open_angle = 90.0f;
	door.open_duration = 1.5f;
	door.hinge[0] = -0.6f;
	lf_scene_object_set_door(object, &door);
	lf_scene_add_object(r->scene, object);
	return object;
}

/* two rooms joined by a doorway (x -0.6 .. 0.6) in the wall at z = 0 */
static void
door_rooms(Rig *r)
{
	room(r->geometry, -6.0f, -8.0f, 6.0f, 8.0f, 4.0f);
	box(r->geometry, -6.0f, 0.0f, -0.25f, -0.6f, 4.0f, 0.25f);
	box(r->geometry, 0.6f, 0.0f, -0.25f, 6.0f, 4.0f, 0.25f);
	box(r->geometry, -0.6f, 2.5f, -0.25f, 0.6f, 4.0f, 0.25f);
}

/*
 * An orc (it opens doors) walks the grid to the closed, unlocked door
 * between it and the player, opens it, and gets through; the grid
 * baked a door link there.
 */
static void
door_opening(gboolean mesh)
{
	Rig r;
	DoorLog log;
	LfEnemy *orc;
	LfEnemyAi *ai;
	LfSceneObject *door;

	rig_init(&r);
	rig_doors(&r);
	door_rooms(&r);
	door = add_door(&r, 0);
	if (mesh) {
		rig_finish_mesh(&r);
		g_assert_cmpuint(lf_nav_mesh_get_door_count(r.mesh), ==, 1);
	} else {
		rig_finish(&r, TRUE);
		g_assert_cmpuint(lf_nav_grid_get_door_link_count(r.grid), >, 0);
	}
	place_player(&r, 3.0f, 0.0f, 5.0f);
	orc = spawn(&r, ID_ORC, -3.0f, 0.0f, -5.0f);
	g_assert_true(lf_enemy_get_definition(orc)->can_open_doors);
	ai = lf_enemy_get_ai(orc);
	memset(&log, 0, sizeof(log));
	g_signal_connect(ai, "door-opened", G_CALLBACK(on_door_opened), &log);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));

	rig_run(&r, 25.0f);
	g_assert_cmpuint(log.opened, >=, 1);
	g_assert_true(log.last == lf_scene_object_get_load_id(door));
	g_assert_true(lf_action_system_is_open(r.actions, door));
	g_assert_cmpfloat(gap(LF_ENTITY(orc), LF_ENTITY(r.player)), <=, LF_ENEMY_AI_MELEE_RANGE + 0.3f);
	rig_clear(&r);
}

static void
test_door_opening(void)
{
	door_opening(FALSE);
}

/* M12: an orc opens the door on its navigation-mesh path */
static void
test_mesh_door_opening(void)
{
	door_opening(TRUE);
}

/*
 * A rat cannot open doors: its path query refuses the door link, it
 * never opens the door and stays in its room.
 */
static void
test_door_closed_to_rats(void)
{
	Rig r;
	DoorLog log;
	LfEnemy *rat;
	LfEnemyAi *ai;
	LfSceneObject *door;
	gfloat feet[3];

	rig_init(&r);
	rig_doors(&r);
	door_rooms(&r);
	door = add_door(&r, 0);
	rig_finish(&r, TRUE);
	place_player(&r, 3.0f, 0.0f, 5.0f);
	rat = spawn(&r, ID_RAT, -3.0f, 0.0f, -5.0f);
	g_assert_false(lf_enemy_get_definition(rat)->can_open_doors);
	ai = lf_enemy_get_ai(rat);
	memset(&log, 0, sizeof(log));
	g_signal_connect(ai, "door-opened", G_CALLBACK(on_door_opened), &log);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	rig_run(&r, 10.0f);
	g_assert_cmpuint(log.opened, ==, 0);
	g_assert_false(lf_action_system_is_open(r.actions, door));
	lf_entity_get_position(LF_ENTITY(rat), feet);
	g_assert_cmpfloat(feet[2], <, 0.0f);
	rig_clear(&r);
}

/*
 * A locked door stays shut for an orc; with enhanced combat AI it bashes
 * at it while it cannot see the player (DFU OpenDoors / HandleBashing).
 */
static void
test_door_locked_bashing(void)
{
	Rig r;
	DoorLog log;
	LfEnemy *orc;
	LfEnemyAi *ai;
	LfSceneObject *door;
	gboolean bashed;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "enhancements-enhanced-combat-ai", TRUE, NULL);
	rig_doors(&r);
	door_rooms(&r);
	door = add_door(&r, 50);
	rig_finish(&r, TRUE);
	place_player(&r, 0.0f, 0.0f, 3.0f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f, -1.2f);
	ai = lf_enemy_get_ai(orc);
	memset(&log, 0, sizeof(log));
	g_signal_connect(ai, "door-opened", G_CALLBACK(on_door_opened), &log);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	bashed = FALSE;
	for (i = 0; i < 15 * 60; i++) {
		lf_action_system_update(r.actions, STEP);
		lf_entity_manager_update(r.manager, STEP);
		if (lf_enemy_ai_is_bashing(ai))
			bashed = TRUE;
	}
	g_assert_cmpuint(log.opened, ==, 0);
	g_assert_true(bashed);
	g_assert_cmpint(lf_action_system_get_door_lock(r.actions, door), >, 0);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Search memory, knock-back, falls, budget                             */

/*
 * A rat sees the player, who then vanishes behind a wall far away: the
 * rat searches at the last known position and, unable to sense the
 * player again, gives up after 200 classic updates (12.5 s).
 */
static void
test_search_and_give_up(void)
{
	Rig r;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat last[3];
	gboolean searched;
	guint i;

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	room(r.geometry, 60.0f, -10.0f, 80.0f, 10.0f, 4.0f);
	rig_finish(&r, TRUE);
	place_player(&r, 0.0f, 0.0f, 6.0f);
	rat = spawn(&r, ID_RAT, 0.0f, 0.0f, -6.0f);
	ai = lf_enemy_get_ai(rat);
	rig_run(&r, 0.5f);
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(r.player));
	g_assert_true(lf_enemy_ai_is_target_in_sight(ai));

	/* gone: out of sight and outside every spawn box */
	place_player(&r, 70.0f, 0.0f, 0.0f);
	searched = FALSE;
	for (i = 0; i < 20 * 60 && lf_enemy_ai_get_target(ai) != NULL; i++) {
		lf_entity_manager_update(r.manager, STEP);
		if (lf_enemy_ai_get_state(ai) == LF_ENEMY_AI_STATE_SEARCHING) {
			searched = TRUE;
			g_assert_true(lf_enemy_ai_get_last_known_position(ai, last));
			g_assert_cmpfloat_with_epsilon(last[2], 6.0f, 0.5f);
		}
	}
	g_assert_true(searched);
	g_assert_null(lf_enemy_ai_get_target(ai));
	g_assert_false(lf_enemy_ai_get_last_known_position(ai, last));
	/* it gave up after about 12.5 s */
	g_assert_cmpuint(i, >, 12 * 60);
	g_assert_cmpuint(i, <, 15 * 60);
	rig_run(&r, 0.5f);
	g_assert_cmpint(lf_enemy_ai_get_state(ai), ==, LF_ENEMY_AI_STATE_IDLE);
	rig_clear(&r);
}

/* DFU knock-back: a heavy hit pushes a monster away and fades */
static void
test_knockback(void)
{
	Rig r;
	LfEnemy *rat;
	LfEnemyAi *ai;
	gfloat before[3];
	gfloat after[3];
	gfloat push[3] = { 0.0f, 0.0f, -1.0f };
	gfloat speed;

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, 0.0f, 8.0f);
	rat = spawn(&r, ID_RAT, 0.0f, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(rat);
	/* 0 damage never pushes */
	g_assert_cmpfloat(lf_enemy_ai_apply_hit_knockback(ai, LF_ENTITY(r.player), 0, push), ==, 0.0f);
	speed = lf_enemy_ai_apply_hit_knockback(ai, LF_ENTITY(r.player), 10, push);
	/* at least 15 classic units per second */
	g_assert_cmpfloat(speed, >=, 15.0f / 3.95f - 1e-4f);
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(ai), ==, speed);
	/* still being pushed: a second hit adds nothing */
	g_assert_cmpfloat(lf_enemy_ai_apply_hit_knockback(ai, LF_ENTITY(r.player), 10, push), ==, 0.0f);
	lf_entity_get_position(LF_ENTITY(rat), before);
	rig_run(&r, 0.5f);
	lf_entity_get_position(LF_ENTITY(rat), after);
	g_assert_cmpfloat(after[2], <, before[2] - 0.3f);
	rig_run(&r, 3.0f);
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(ai), ==, 0.0f);
	rig_clear(&r);
}

/*
 * DFU ApplyFallDamage: a giant standing on an 8 m pillar steps off its
 * edge (moved over the void at the same height) and lands 8 m below:
 * 5 x (8 - 5) = 15 health.
 */
static void
test_fall_damage(void)
{
	Rig r;
	LfEnemy *giant;
	gfloat feet[3];
	gint health;

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 12.0f);
	box(r.geometry, -2.0f, 0.0f, -10.0f, 2.0f, 8.0f, -6.0f);
	rig_finish(&r, FALSE);
	/* the player out of sight below, so the giant stays put */
	place_player(&r, 0.0f, 0.0f, 9.0f);
	giant = spawn(&r, ID_GIANT, 0.0f, 8.1f, -8.0f);
	rig_run(&r, 0.5f);
	lf_entity_get_position(LF_ENTITY(giant), feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 8.0f, 0.05f);
	health = lf_entity_get_health(LF_ENTITY(giant));
	feet[0] = 5.0f;
	lf_entity_set_position(LF_ENTITY(giant), feet);
	rig_run(&r, 2.0f);
	lf_entity_get_position(LF_ENTITY(giant), feet);
	g_assert_cmpfloat_with_epsilon(feet[1], 0.0f, 0.05f);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(giant)), ==, health - 15);
	rig_clear(&r);
}

/* far, idle enemies only think now and then; near ones every update */
static void
test_dormant_budget(void)
{
	Rig r;
	LfEnemy *near;
	LfEnemy *far[40];
	guint i;

	rig_init(&r);
	room(r.geometry, -100.0f, -10.0f, 100.0f, 10.0f, 4.0f);
	rig_finish(&r, FALSE);
	place_player(&r, -95.0f, 0.0f, 0.0f);
	near = spawn(&r, ID_RAT, -85.0f, 0.0f, 0.0f);
	for (i = 0; i < G_N_ELEMENTS(far); i++)
		far[i] = spawn(&r, ID_RAT, 20.0f + (gfloat)(i % 10) * 6.0f, 0.0f, -8.0f + (gfloat)(i / 10) * 4.0f);
	rig_run(&r, 1.0f);
	g_assert_false(lf_enemy_ai_is_dormant(lf_enemy_get_ai(near)));
	for (i = 0; i < G_N_ELEMENTS(far); i++) {
		g_assert_true(lf_enemy_ai_is_dormant(lf_enemy_get_ai(far[i])));
		g_assert_null(lf_enemy_ai_get_target(lf_enemy_get_ai(far[i])));
	}
	/* the player walks up: they wake */
	place_player(&r, 40.0f, 0.0f, 0.0f);
	rig_run(&r, 1.0f);
	for (i = 0; i < G_N_ELEMENTS(far); i++)
		g_assert_false(lf_enemy_ai_is_dormant(lf_enemy_get_ai(far[i])));
	rig_clear(&r);
}

/* DFU GetEnemyEntityLanguageSkill and the classic spawn types */
static void
test_language_and_spawn_types(void)
{
	Rig r;
	LfEnemy *rat;
	LfEnemyAi *ai;

	g_assert_cmpint(lf_enemy_ai_get_language_skill(ID_RAT), ==, LF_SKILL_NONE);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(ID_ORC), ==, LF_SKILL_ORCISH);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(ID_IMP), ==, LF_SKILL_IMPISH);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(13), ==, LF_SKILL_HARPY);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(16), ==, LF_SKILL_GIANTISH);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(31), ==, LF_SKILL_DAEDRIC);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(32), ==, LF_SKILL_ETIQUETTE);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(128), ==, LF_SKILL_ETIQUETTE);
	g_assert_cmpint(lf_enemy_ai_get_language_skill(138), ==, LF_SKILL_STREETWISE);

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r, FALSE);
	place_player(&r, 0.0f, 0.0f, 9.0f);
	rat = spawn(&r, ID_RAT, 0.0f, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(rat);
	g_assert_cmpuint(lf_enemy_ai_get_spawn_distance_type(ai), ==, 0);
	lf_enemy_ai_set_spawn_distance_type(ai, 4);
	g_assert_cmpuint(lf_enemy_ai_get_spawn_distance_type(ai), ==, 4);
	lf_enemy_ai_set_spawn_distance_type(ai, 9);
	g_assert_cmpuint(lf_enemy_ai_get_spawn_distance_type(ai), ==, 0);
	rig_clear(&r);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/enemy-ai/grid/maze", test_grid_maze);
	g_test_add_func("/enemy-ai/grid/regions", test_grid_regions);
	g_test_add_func("/enemy-ai/grid/steps", test_grid_steps);
	g_test_add_func("/enemy-ai/path/around-obstacles", test_path_around_obstacles);
	g_test_add_func("/enemy-ai/path/option", test_pathfinding_option);
	g_test_add_func("/enemy-ai/mesh/around-obstacles", test_mesh_around_obstacles);
	g_test_add_func("/enemy-ai/flyer/altitude", test_flyer_altitude);
	g_test_add_func("/enemy-ai/swimmer/confined", test_fish_confined);
	g_test_add_func("/enemy-ai/ranged/attack", test_ranged_attack);
	g_test_add_func("/enemy-ai/ranged/wall", test_arrow_hits_wall);
	g_test_add_func("/enemy-ai/doors/open", test_door_opening);
	g_test_add_func("/enemy-ai/mesh/door-open", test_mesh_door_opening);
	g_test_add_func("/enemy-ai/doors/rats", test_door_closed_to_rats);
	g_test_add_func("/enemy-ai/doors/locked", test_door_locked_bashing);
	g_test_add_func("/enemy-ai/senses/search-and-give-up", test_search_and_give_up);
	g_test_add_func("/enemy-ai/motor/knockback", test_knockback);
	g_test_add_func("/enemy-ai/motor/fall-damage", test_fall_damage);
	g_test_add_func("/enemy-ai/budget/dormant", test_dormant_budget);
	g_test_add_func("/enemy-ai/language-and-spawn-types", test_language_and_spawn_types);
	return g_test_run();
}
