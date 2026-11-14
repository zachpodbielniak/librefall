/*
 * test-arena2-navmesh.c - the navigation mesh against real dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 U12.1, opt-in (make test-arena2).  With ai.navigation navmesh:
 *
 *   - the session's transition into Privateer's Hold bakes the mesh
 *     (the navigator the world hands out is the mesh, already attached)
 *     within the time budget;
 *   - the player's start stands on it and the dungeon's exit is reached
 *     from the start through its doors; every leg of every path is clear
 *     of static walls at knee height;
 *   - every walking enemy the walk grid joins to the start, the mesh
 *     joins too (the mesh is checked against the grid as reference);
 *   - large dungeons bake within the budget.
 *
 * Bake times are printed (g_printerr) for the record.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

/* seconds one dungeon's mesh may take to bake (release build; debug
 * and sanitizer builds get four times as long) */
#define BAKE_BUDGET (3.0)

/* the walk grid's knee height for the wall test */
#define KNEE (LF_NAV_GRID_KNEE)

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

static gdouble
bake_budget(void)
{
#ifdef LF_DEBUG
	return BAKE_BUDGET * 4.0;
#else
	return g_getenv("ASAN_OPTIONS") != NULL ? BAKE_BUDGET * 4.0 : BAKE_BUDGET;
#endif
}

/* a quick-start session in Privateer's Hold with the mesh as navigator */
static LfSession *
new_game(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, "ai-navigation", LF_NAVIGATOR_KIND_NAVMESH, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
	return session;
}

static gboolean
any_door(
	guint64  load_id,
	gpointer user_data
){
	(void)user_data;
	/* M24: a jump link is the flying agent's alone; a walk never takes it */
	return !lf_nav_mesh_decode_jump(load_id, NULL, NULL);
}

static gboolean
is_walker(LfEnemy *enemy)
{
	LfMobileBehaviour behaviour;

	behaviour = lf_enemy_get_definition(enemy)->behaviour;
	return behaviour != LF_MOBILE_BEHAVIOUR_FLYING && behaviour != LF_MOBILE_BEHAVIOUR_SPECTRAL &&
	       behaviour != LF_MOBILE_BEHAVIOUR_AQUATIC;
}

/*
 * assert_clear_path:
 * Every leg of @path from @start, sampled every 0.25 m: each sample has
 * a floor on the mesh within a step of the previous one (legs follow
 * ramps and humps), and no static wall stands at knee height between
 * two samples.  A drop's leg (the floor falls more than a step) is not
 * sampled.
 */
static void
assert_clear_path(
	LfNavigator      *nav,
	LfCollisionWorld *collision,
	const gfloat     *start,
	const gfloat     *path,
	guint             n_floats
){
	gfloat previous[3];
	guint k;

	memcpy(previous, start, sizeof(previous));
	for (k = 0; k + 2 < n_floats; k += 3) {
		gfloat length;
		gfloat dx;
		gfloat dz;
		gfloat last[3];
		guint steps;
		guint j;

		dx = path[k] - previous[0];
		dz = path[k + 2] - previous[2];
		length = sqrtf(dx * dx + dz * dz);
		if (previous[1] - path[k + 1] > LF_NAV_MESH_MAX_CLIMB || length < 1e-3f) {
			memcpy(previous, path + k, sizeof(previous));
			continue;
		}
		memcpy(last, previous, sizeof(last));
		steps = (guint)ceilf(length / 0.25f);
		for (j = 1; j <= steps; j++) {
			LfCollisionHit hit;
			gfloat probe[3];
			gfloat floor[3];
			gfloat origin[3];
			gfloat direction[3];
			gfloat d;

			probe[0] = previous[0] + dx * (gfloat)j / (gfloat)steps;
			probe[1] = last[1] + 0.2f;
			probe[2] = previous[2] + dz * (gfloat)j / (gfloat)steps;
			g_assert_true(lf_navigator_project(nav, probe, floor));
			g_assert_cmpfloat(fabsf(floor[1] - last[1]), <=, LF_NAV_MESH_MAX_CLIMB + 0.05f);
			origin[0] = last[0];
			origin[1] = MAX(last[1], floor[1]) + KNEE;
			origin[2] = last[2];
			direction[0] = probe[0] - last[0];
			direction[1] = 0.0f;
			direction[2] = probe[2] - last[2];
			d = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
			if (d > 1e-4f) {
				direction[0] /= d;
				direction[2] /= d;
				/* only scene objects (doors) may stand in the way */
				if (lf_collision_world_raycast(collision, origin, direction, d, &hit))
					g_assert_cmpuint(hit.object_load_id, !=, LF_SCENE_OBJECT_LOAD_ID_NONE);
			}
			last[0] = probe[0];
			last[1] = floor[1];
			last[2] = probe[2];
		}
		memcpy(previous, path + k, sizeof(previous));
	}
}

/*
 * walk_path:
 * An enemy-sized capsule (radius %LF_ENEMY_AI_RADIUS, the mesh's agent
 * height, its step and slope) walks @path from @start through the
 * collision world, 10 cm a step with gravity; TRUE when it reaches every
 * waypoint.  The collision world must not hold closed doors.
 */
static gboolean
walk_path(
	LfCollisionWorld *collision,
	const gfloat     *start,
	const gfloat     *path,
	guint             n_floats
){
	gfloat feet[3];
	guint k;

	memcpy(feet, start, sizeof(feet));
	for (k = 0; k + 2 < n_floats; k += 3) {
		const gfloat *w = path + k;
		gfloat best;
		guint stall;

		best = G_MAXFLOAT;
		stall = 0;
		for (;;) {
			LfCollisionMove move;
			gfloat motion[3];
			gfloat dx = w[0] - feet[0];
			gfloat dz = w[2] - feet[2];
			gfloat d = sqrtf(dx * dx + dz * dz);

			if (d < 0.3f)
				break;
			if (d < best - 0.02f) {
				best = d;
				stall = 0;
			} else if (++stall > 40) {
				g_printerr("# capsule stuck at %.2f %.2f %.2f before waypoint %u (%.2f %.2f %.2f)\n",
				           (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], k / 3,
				           (gdouble)w[0], (gdouble)w[1], (gdouble)w[2]);
				return FALSE;
			}
			motion[0] = dx / d * MIN(0.1f, d);
			motion[1] = -0.15f;
			motion[2] = dz / d * MIN(0.1f, d);
			lf_collision_world_move_capsule(collision, feet, LF_ENEMY_AI_RADIUS - 0.02f,
			                                LF_NAV_MESH_AGENT_HEIGHT, motion, LF_NAV_MESH_MAX_CLIMB,
			                                LF_NAV_MESH_MAX_SLOPE, &move);
			memcpy(feet, move.position, sizeof(feet));
		}
	}
	return TRUE;
}

static void
test_privateers_hold(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *exits = NULL;
	LfNavigator *nav;
	LfEntityManager *manager;
	LfCollisionWorld *collision;
	LfWorld *world;
	LfScene *scene;
	gfloat player[3];
	guint n_exits;
	guint walkers;
	guint grid_joined;
	guint mesh_joined;
	guint both;
	guint reached;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = new_game();
	world = lf_session_get_world(session);
	scene = lf_world_get_scene(world);
	collision = lf_world_get_collision(world);

	/* --- the transition baked the mesh: it is attached already --- */
	g_assert_nonnull(lf_nav_mesh_lookup(collision, scene));
	nav = lf_navigator_ensure_for_world(world, &error);
	g_assert_no_error(error);
	g_assert_nonnull(nav);
	g_assert_true(LF_IS_NAV_MESH(nav));
	g_assert_true(LF_NAVIGATOR(lf_nav_mesh_lookup(collision, scene)) == nav);
	g_assert_cmpint(lf_navigator_get_kind(nav), ==, LF_NAVIGATOR_KIND_NAVMESH);
	g_printerr("# Privateer's Hold: %u polygons, %u portals, %u links (%u drops), %u doors, %u regions, "
	           "baked in %.3f s\n",
	           lf_navigator_get_node_count(nav),
	           lrg_nav_poly_mesh_get_portal_count(lf_nav_mesh_get_poly_mesh(LF_NAV_MESH(nav))),
	           lrg_nav_poly_mesh_get_link_count(lf_nav_mesh_get_poly_mesh(LF_NAV_MESH(nav))),
	           lrg_nav_poly_mesh_get_drop_link_count(lf_nav_mesh_get_poly_mesh(LF_NAV_MESH(nav))),
	           lf_nav_mesh_get_door_count(LF_NAV_MESH(nav)),
	           lrg_nav_poly_mesh_get_region_count(lf_nav_mesh_get_poly_mesh(LF_NAV_MESH(nav))),
	           lf_navigator_get_bake_seconds(nav));
	g_assert_cmpuint(lf_navigator_get_node_count(nav), >, 500);
	g_assert_cmpuint(lf_nav_mesh_get_door_count(LF_NAV_MESH(nav)), >, 0);
	g_assert_cmpfloat(lf_navigator_get_bake_seconds(nav), <, bake_budget());

	/* --- the start, and the way out through the doors --- */
	lf_session_get_player_position(session, player);
	g_assert_true(lf_navigator_project(nav, player, NULL));
	exits = lf_way_out_collect_exits(session, &n_exits);
	g_assert_nonnull(exits);
	reached = 0;
	for (i = 0; i + 2 < n_exits; i += 3) {
		g_autofree gfloat *path = NULL;
		guint n;

		path = lf_navigator_find_path(nav, player, &exits[i], 0, any_door, NULL, NULL, &n, NULL);
		if (path == NULL) {
			gfloat near[3];

			if (lf_navigator_project_near(nav, &exits[i], player, 2.0f, near))
				path = lf_navigator_find_path(nav, player, near, 0, any_door, NULL, NULL, &n, NULL);
		}
		if (path != NULL) {
			assert_clear_path(nav, collision, player, path, n);
			reached++;
		}
	}
	g_printerr("# Privateer's Hold: %u of %u exits reached from the start\n", reached, n_exits / 3);
	g_assert_cmpuint(reached, >=, 1);

	/* --- the grid as reference: what it joins to the start, the mesh joins --- */
	grid = lf_nav_grid_new();
	g_assert_true(lf_nav_grid_bake(grid, lf_scene_get_collision_geometry(scene), collision, scene, &error));
	g_assert_no_error(error);
	manager = lf_session_get_entities(session);
	walkers = 0;
	grid_joined = 0;
	mesh_joined = 0;
	both = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		g_autofree gfloat *grid_path = NULL;
		g_autofree gfloat *mesh_path = NULL;
		LfEntity *entity;
		gfloat feet[3];
		guint n_grid;
		guint n_mesh;

		entity = lf_entity_manager_get_entity(manager, i);
		if (!LF_IS_ENEMY(entity) || !is_walker(LF_ENEMY(entity)))
			continue;
		walkers++;
		lf_entity_get_position(entity, feet);
		grid_path = lf_navigator_find_path(LF_NAVIGATOR(grid), feet, player, 0, any_door, NULL, NULL,
		                                   &n_grid, NULL);
		mesh_path = lf_navigator_find_path(nav, feet, player, 0, any_door, NULL, NULL, &n_mesh, NULL);
		if (grid_path != NULL)
			grid_joined++;
		if (mesh_path != NULL) {
			gfloat on_mesh[3];

			mesh_joined++;
			/* from the floor the feet project onto (an enemy in a nook steps onto it first) */
			g_assert_true(lf_navigator_project(nav, feet, on_mesh));
			assert_clear_path(nav, collision, on_mesh, mesh_path, n_mesh);
		}
		if (grid_path != NULL && mesh_path != NULL)
			both++;
		if (grid_path != NULL && mesh_path == NULL)
			g_printerr("# grid only: enemy at %.1f %.1f %.1f\n", (gdouble)feet[0], (gdouble)feet[1],
			           (gdouble)feet[2]);
	}
	g_printerr("# Privateer's Hold: %u walking enemies; to the start the grid joins %u, the mesh %u, "
	           "both %u\n", walkers, grid_joined, mesh_joined, both);

	/* --- the mesh's paths walked by a capsule, with the doors open --- */
	{
		guint walked;
		guint tried;

		for (i = 0; i < lf_scene_get_object_count(scene); i++) {
			LfSceneObject *object = lf_scene_get_object(scene, i);

			if (lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR)
				lf_collision_world_remove_object(collision, object);
		}
		walked = 0;
		tried = 0;
		for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
			g_autofree gfloat *path = NULL;
			LfEntity *entity;
			gfloat feet[3];
			guint n;

			entity = lf_entity_manager_get_entity(manager, i);
			if (!LF_IS_ENEMY(entity) || !is_walker(LF_ENEMY(entity)))
				continue;
			lf_entity_get_position(entity, feet);
			path = lf_navigator_find_path(nav, feet, player, 0, any_door, NULL, NULL, &n, NULL);
			if (path == NULL)
				continue;
			tried++;
			if (walk_path(collision, feet, path, n))
				walked++;
		}
		g_printerr("# Privateer's Hold: a capsule walked %u of %u mesh paths to the start\n", walked, tried);
		g_assert_cmpuint(walked, ==, tried);
	}
	g_assert_cmpuint(walkers, >, 0);
	g_assert_cmpuint(grid_joined, >=, 1);
	g_assert_cmpuint(both, ==, grid_joined);
}

/* large dungeons bake within the budget */
static void
test_large_dungeons(void)
{
	static const gchar *names[] = {
		"Daggerfall", "Wayrest", "Sentinel", "Scourg Barrow", "Direnni Tower", "Orsinium",
		"Mantellan Crux"
	};
	g_autoptr(LfSession) session = NULL;
	LfWorld *world;
	gdouble total;
	guint baked;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = new_game();
	world = lf_session_get_world(session);
	total = 0.0;
	baked = 0;
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfLocation) location = NULL;
		LfNavigator *nav;
		guint region;
		guint index;

		if (!lf_maps_file_find_location(lf_world_get_maps(world), NULL, names[i], &region, &index, &error)) {
			g_printerr("# %s: not in MAPS.BSA, skipped\n", names[i]);
			continue;
		}
		location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, &error);
		g_assert_no_error(error);
		if (!lf_location_has_dungeon(location))
			continue;
		g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
		g_assert_no_error(error);
		nav = lf_navigator_ensure_for_world(world, &error);
		g_assert_no_error(error);
		g_assert_nonnull(nav);
		g_assert_cmpint(lf_navigator_get_kind(nav), ==, LF_NAVIGATOR_KIND_NAVMESH);
		g_printerr("# %s: %u polygons, baked in %.3f s\n", names[i], lf_navigator_get_node_count(nav),
		           lf_navigator_get_bake_seconds(nav));
		g_assert_cmpfloat(lf_navigator_get_bake_seconds(nav), <, bake_budget());
		total += lf_navigator_get_bake_seconds(nav);
		baked++;
	}
	g_printerr("# %u large dungeons baked in %.3f s\n", baked, total);
	g_assert_cmpuint(baked, >=, 3);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/navmesh/privateers-hold", test_privateers_hold);
	g_test_add_func("/arena2/navmesh/large-dungeons", test_large_dungeons);
	return g_test_run();
}
