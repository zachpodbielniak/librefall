/*
 * test-arena2-movement.c - dungeon water and swimming against real
 * Daggerfall data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in like test-arena2-data: reads the user's ARENA2
 * ($LIBREFALL_ARENA2 or autodetected) and skips without it.  Scans every
 * dungeon's RDB start markers for water levels, enters a dungeon with
 * water in a headless session, finds a floor under its water and checks
 * that the player swims (and holds breath) there.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "physics/lf-physics-private.h"

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* the water level of a block by name, cached (decoding RDBs is slow) */
static gint
block_level(
	LfBlocksFile *blocks,
	GHashTable   *cache,
	const gchar  *name
){
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	gpointer cached;
	guint index;
	gint level;

	if (g_hash_table_lookup_extended(cache, name, NULL, &cached))
		return GPOINTER_TO_INT(cached);
	level = LF_WATER_LEVEL_NONE;
	if (lf_blocks_file_find_block(blocks, name, &index)) {
		block = lf_blocks_file_get_rdb(blocks, index, &error);
		g_assert_no_error(error);
		level = lf_water_rdb_block_level(block);
	}
	g_hash_table_insert(cache, g_strdup(name), GINT_TO_POINTER(level));
	return level;
}

/* removes @path and the files directly in it */
static void
remove_dir(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *file = g_build_filename(path, name, NULL);

		g_assert_cmpint(g_remove(file), ==, 0);
	}
	g_assert_cmpint(g_rmdir(path), ==, 0);
}

/* enemies placed as water creatures */
static guint
count_aquatic(LfEntityManager *entities)
{
	guint n;
	guint i;

	n = 0;
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		const LfMobileEnemy *definition;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(entity))
			continue;
		definition = lf_enemy_get_definition(LF_ENEMY(entity));
		if (definition != NULL && definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC)
			n++;
	}
	return n;
}

/*
 * find_submerged_floor:
 * A walkable floor at least 2.2 below a water surface of the current
 * dungeon with room for a crouched body: what a swimmer touches.
 */
static gboolean
find_submerged_floor(
	LfCollisionWorld *collision,
	LfWater          *water,
	gfloat           *feet,
	gfloat           *surface_out
){
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	guint r;

	for (r = 0; r < lf_water_get_region_count(water); r++) {
		gfloat bounds[4];
		gfloat surface;
		gfloat x;
		gfloat z;

		lf_water_get_region(water, r, bounds, &surface, NULL);
		for (x = bounds[0] + 0.5f; x < bounds[2]; x += 0.5f) {
			for (z = bounds[1] + 0.5f; z < bounds[3]; z += 0.5f) {
				LfCollisionHit hit;
				gfloat origin[3];
				gfloat at[3];

				origin[0] = x;
				origin[1] = surface - 0.05f;
				origin[2] = z;
				if (!lf_collision_world_raycast(collision, origin, down, 60.0f, &hit))
					continue;
				if (fabsf(hit.normal[1]) < 0.9f || hit.position[1] > surface - 2.2f)
					continue;
				at[0] = x;
				at[1] = hit.position[1] + 0.02f;
				at[2] = z;
				/* the floor is not inside something else: room up to the surface */
				if (!lf_collision_world_can_stand(collision, at, LF_PLAYER_MOTOR_RADIUS + 0.05f,
				                                  surface - at[1]))
					continue;
				memcpy(feet, at, sizeof(at));
				*surface_out = surface;
				return TRUE;
			}
		}
	}
	return FALSE;
}

static void
test_dungeon_water(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	LfMovement *movement;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GHashTable) cache = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) wet = NULL;    /* LfLocation, dungeons with water */
	g_autofree gchar *saves = NULL;
	LfWorld *world;
	LfMapsFile *maps;
	LfBlocksFile *blocks;
	LfPlayerMotor *motor;
	guint dungeons;
	guint wet_blocks;
	guint water_blocks_seen;
	guint region;
	guint checked;
	guint swum;
	guint aquatic;
	guint i;

	if (require_arena2() == NULL)
		return;

	/* saves stay out of the user's directory: none on transitions, and a
	 * temporary directory for anything else */
	saves = g_dir_make_tmp("lf-arena2-movement-XXXXXX", &error);
	g_assert_no_error(error);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, "saves-dir", saves,
	             "saves-autosave", FALSE, "saves-autosave-on-transition", FALSE, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	/* the session owns the movement since the M7 contract */
	movement = lf_session_get_movement(session);
	world = lf_session_get_world(session);
	maps = lf_world_get_maps(world);
	blocks = lf_world_get_blocks(world);
	motor = lf_session_get_player_motor(session);
	g_assert_true(lf_player_motor_get_water(motor) == lf_movement_get_water(movement));

	/* --- every dungeon's blocks: which carry water --- */
	cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	wet = g_ptr_array_new_with_free_func((GDestroyNotify)lf_location_unref);
	dungeons = 0;
	wet_blocks = 0;
	for (region = 0; region < lf_maps_file_get_region_count(maps); region++) {
		g_autoptr(LfRegion) reg = NULL;
		guint l;

		reg = lf_maps_file_get_region(maps, region, NULL);
		if (reg == NULL)
			continue;
		for (l = 0; l < lf_region_get_location_count(reg); l++) {
			g_autoptr(LfLocation) location = NULL;
			const LfDungeonBlock *list;
			guint n;
			guint b;
			guint with_water;

			location = lf_maps_file_get_location(maps, region, l, NULL);
			if (location == NULL || !lf_location_has_dungeon(location))
				continue;
			dungeons++;
			list = lf_location_get_dungeon_blocks(location, &n);
			with_water = 0;
			for (b = 0; b < n; b++) {
				if (list[b].block_name != NULL &&
				    block_level(blocks, cache, list[b].block_name) != LF_WATER_LEVEL_NONE)
					with_water++;
			}
			wet_blocks += with_water;
			if (with_water > 0)
				g_ptr_array_add(wet, lf_location_ref(location));
		}
	}
	water_blocks_seen = 0;
	{
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, cache);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			if (GPOINTER_TO_INT(value) != LF_WATER_LEVEL_NONE)
				water_blocks_seen++;
	}
	g_test_message("%u dungeons, %u with water; %u of %u distinct RDB blocks hold water "
	               "(%u dungeon block entries)", dungeons, wet->len, water_blocks_seen,
	               g_hash_table_size(cache), wet_blocks);
	g_assert_cmpuint(dungeons, >, 100);
	g_assert_cmpuint(wet->len, >, 0);
	g_assert_cmpuint(water_blocks_seen, >, 0);

	/*
	 * --- enter dungeons with water until one has a submerged floor the
	 * player can stand on; the swim state must engage there ---
	 */
	checked = 0;
	swum = 0;
	aquatic = 0;
	for (i = 0; i < wet->len && (swum == 0 || aquatic == 0) && checked < 12; i++) {
		LfLocation *location;
		LfWater *water;
		LfMotorInput still;
		gfloat feet[3];
		gfloat surface;
		guint t;

		location = (LfLocation *)g_ptr_array_index(wet, i);
		g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
		g_assert_no_error(error);
		checked++;
		water = lf_movement_get_water(movement);
		/* the movement rebuilt the water on the space change, one plane
		 * per wet block as MAPS + BLOCKS say */
		{
			g_autoptr(LfWater) direct = lf_water_new_for_dungeon(blocks, location, &error);

			g_assert_no_error(error);
			g_assert_cmpuint(lf_water_get_region_count(water), >, 0);
			g_assert_cmpuint(lf_water_get_region_count(water), ==, lf_water_get_region_count(direct));
		}
		aquatic += count_aquatic(lf_session_get_entities(session));
		if (swum > 0 || !find_submerged_floor(lf_world_get_collision(world), water, feet, &surface))
			continue;

		g_test_message("%s (%s): floor at %.2f %.2f %.2f under water at %.2f",
		               lf_location_get_name(location), lf_location_get_region_name(location),
		               feet[0], feet[1], feet[2], surface);
		lf_session_teleport_player(session, feet);
		memset(&still, 0, sizeof(still));
		lf_session_set_player_input(session, &still);
		for (t = 0; t < 40; t++)
			lf_session_step(session, 0.0166);

		g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
		g_assert_cmpint(lf_player_motor_get_water_depth(motor), >=, LF_WATER_DEPTH_SWIMMING);
		if (lf_player_motor_get_water_depth(motor) == LF_WATER_DEPTH_SUBMERGED)
			g_assert_cmpint(lf_movement_get_breath(movement), >, 0);

		/* rising with jump stops with the head at the surface */
		still.up = 1.0f;
		lf_session_set_player_input(session, &still);
		for (t = 0; t < 600; t++)
			lf_session_step(session, 0.0166);
		lf_player_motor_get_position(motor, feet);
		g_assert_cmpfloat(feet[1] + 0.5f * lf_player_motor_get_height(motor) + LF_WATER_SURFACE_OFFSET,
		                  <=, surface + 0.05f);
		g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_SWIM);
		swum++;
	}
	g_assert_cmpuint(swum, ==, 1);
	/* water creatures spawn below the water (RDBLayout.AddEnemy) */
	g_test_message("%u aquatic enemies in %u dungeons with water", aquatic, checked);
	g_assert_cmpuint(aquatic, >, 0);

	g_clear_object(&session);
	remove_dir(saves);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones: saves, addons and caches never reach the
	 * user's (M7 contract) */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/movement/dungeon-water", test_dungeon_water);
	return g_test_run();
}
