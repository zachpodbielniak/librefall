/*
 * test-arena2-enemy-ai.c - enemy navigation and animation against real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Enemy AI lane.  Opt-in: uses $LIBREFALL_ARENA2 or the autodetected
 * install; every test skips without data.  Checks:
 *
 *   - the walk grid of Privateer's Hold bakes within its time budget,
 *     its enemies stand on it and most of them have a path to the
 *     player's start;
 *   - a few large dungeons bake within the budget too;
 *   - headless, enemies of Privateer's Hold that cannot see the player
 *     walk the grid to it and reach melee range;
 *   - every MONSTER.BSA monster and humanoid class has the TEXTURE
 *     records of each animation state it uses, for both genders, and
 *     every attack animation reaches its hit frame.
 *
 * Bake times are printed (TAP comments) for the record.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

/* seconds one dungeon's walk grid may take to bake (release build;
 * debug and sanitizer builds get four times as long) */
#define BAKE_BUDGET (3.0)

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

/* a session with the quick-start character in Privateer's Hold */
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
	g_object_set(config, "debug-seed", 7, NULL);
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

/* the walk grid of the session's space, baked now */
static LfNavGrid *
bake(
	LfSession   *session,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfNavGrid *grid;
	gint64 started;
	gdouble seconds;

	started = g_get_monotonic_time();
	grid = lf_nav_grid_ensure_for_world(lf_session_get_world(session), &error);
	seconds = (gdouble)(g_get_monotonic_time() - started) / (gdouble)G_USEC_PER_SEC;
	g_assert_no_error(error);
	g_assert_nonnull(grid);
	g_printerr("# %s: %u samples, %u links, %u door links, baked in %.3f s (%.3f s with lookup)\n",
	           name, lf_nav_grid_get_sample_count(grid), lf_nav_grid_get_link_count(grid),
	           lf_nav_grid_get_door_link_count(grid), lf_nav_grid_get_bake_seconds(grid), seconds);
	g_assert_cmpfloat(lf_nav_grid_get_bake_seconds(grid), <, bake_budget());
	/* a second request returns the attached grid */
	g_assert_true(lf_nav_grid_ensure_for_world(lf_session_get_world(session), NULL) == grid);
	return grid;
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
 * Privateer's Hold: the grid bakes in budget and every walking enemy
 * stands on it.  Paths agree with the regions (a path exists exactly
 * when the two ends share a region; doors count as passable here), and
 * every leg of a path is clear of static walls at knee height.  The
 * start lies in the dungeon's upper part, which walkers of the lower
 * levels cannot climb into, so only some enemies share its region.
 */
static gboolean
any_door(
	guint64  load_id,
	gpointer user_data
){
	(void)load_id;
	(void)user_data;
	return TRUE;
}

/* every leg of @path from @start: no static wall at knee height */
static void
assert_clear_path(
	LfCollisionWorld *collision,
	const gfloat     *start,
	const gfloat     *path,
	guint             n_floats
){
	gfloat previous[3];
	guint k;

	memcpy(previous, start, sizeof(previous));
	previous[1] = path[1];
	for (k = 0; k < n_floats; k += 3) {
		LfCollisionHit hit;
		gfloat origin[3];
		gfloat direction[3];
		gfloat length;

		origin[0] = previous[0];
		origin[1] = MAX(previous[1], path[k + 1]) + LF_NAV_GRID_KNEE;
		origin[2] = previous[2];
		direction[0] = path[k] - previous[0];
		direction[1] = 0.0f;
		direction[2] = path[k + 2] - previous[2];
		length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
		if (length > 1e-3f) {
			direction[0] /= length;
			direction[2] /= length;
			/* only scene objects (doors) may stand in the way */
			if (lf_collision_world_raycast(collision, origin, direction, length, &hit))
				g_assert_cmpuint(hit.object_load_id, !=, LF_SCENE_OBJECT_LOAD_ID_NONE);
		}
		memcpy(previous, path + k, sizeof(previous));
	}
}

static void
test_privateers_hold_grid(void)
{
	g_autoptr(LfSession) session = NULL;
	LfEntityManager *manager;
	LfCollisionWorld *collision;
	LfNavGrid *grid;
	gfloat player[3];
	guint walkers;
	guint projected;
	guint connected;
	guint pairs;
	guint i;
	guint k;

	if (require_arena2() == NULL)
		return;
	session = new_game();
	grid = bake(session, "Privateer's Hold");
	collision = lf_world_get_collision(lf_session_get_world(session));
	g_assert_cmpuint(lf_nav_grid_get_sample_count(grid), >, 1000);
	g_assert_cmpuint(lf_nav_grid_get_door_link_count(grid), >, 0);
	lf_session_get_player_position(session, player);
	g_assert_true(lf_nav_grid_project(grid, player, NULL));

	manager = lf_session_get_entities(session);
	walkers = 0;
	projected = 0;
	connected = 0;
	pairs = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gfloat *path = NULL;
		LfEntity *entity;
		gfloat feet[3];
		guint n_floats;

		entity = lf_entity_manager_get_entity(manager, i);
		if (!LF_IS_ENEMY(entity) || !is_walker(LF_ENEMY(entity)))
			continue;
		walkers++;
		lf_entity_get_position(entity, feet);
		if (!lf_nav_grid_project(grid, feet, NULL))
			continue;
		projected++;

		/* --- to the player's start: a path exactly when connected --- */
		path = lf_nav_grid_find_path(grid, feet, player, 0, any_door, NULL, NULL, &n_floats, &error);
		g_assert_true((path != NULL) == lf_nav_grid_is_connected(grid, feet, player));
		if (path != NULL) {
			connected++;
			assert_clear_path(collision, feet, path, n_floats);
		}

		/* --- to every later walker of the same region --- */
		for (k = i + 1; k < lf_entity_manager_get_count(manager); k++) {
			g_autofree gfloat *between = NULL;
			LfEntity *other;
			gfloat other_feet[3];
			guint n_between;

			other = lf_entity_manager_get_entity(manager, k);
			if (!LF_IS_ENEMY(other) || !is_walker(LF_ENEMY(other)))
				continue;
			lf_entity_get_position(other, other_feet);
			if (!lf_nav_grid_is_connected(grid, feet, other_feet))
				continue;
			between = lf_nav_grid_find_path(grid, feet, other_feet, 0, any_door, NULL, NULL, &n_between,
			                                NULL);
			g_assert_nonnull(between);
			assert_clear_path(collision, feet, between, n_between);
			pairs++;
		}
	}
	g_printerr("# Privateer's Hold: %u walking enemies, %u on the grid, %u share the start's region, "
	           "%u connected pairs pathed\n", walkers, projected, connected, pairs);
	g_assert_cmpuint(walkers, >, 0);
	g_assert_cmpuint(projected, ==, walkers);
	g_assert_cmpuint(connected, >=, 1);
	g_assert_cmpuint(pairs, >=, 10);
}

/* large dungeons bake within the budget */
static void
test_large_dungeons(void)
{
	static const gchar *names[] = {
		"Daggerfall", "Wayrest", "Sentinel", "Lysandus' Tomb",
		"Scourg Barrow", "Direnni Tower", "Orsinium", "Mantellan Crux"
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
		LfNavGrid *grid;
		guint region;
		guint index;

		if (!lf_maps_file_find_location(lf_world_get_maps(world), NULL, names[i], &region, &index,
		                                &error)) {
			g_printerr("# %s: not in MAPS.BSA, skipped\n", names[i]);
			continue;
		}
		location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, &error);
		g_assert_no_error(error);
		if (!lf_location_has_dungeon(location)) {
			g_printerr("# %s: no dungeon, skipped\n", names[i]);
			continue;
		}
		g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
		g_assert_no_error(error);
		grid = bake(session, names[i]);
		total += lf_nav_grid_get_bake_seconds(grid);
		baked++;
	}
	g_printerr("# %u large dungeons baked in %.3f s\n", baked, total);
	g_assert_cmpuint(baked, >=, 3);
}

/* walking length of a path from @feet */
static gfloat
path_length(
	const gfloat *feet,
	const gfloat *path,
	guint         n_floats
){
	gfloat previous[3];
	gfloat length;
	guint k;

	length = 0.0f;
	memcpy(previous, feet, sizeof(previous));
	for (k = 0; k < n_floats; k += 3) {
		length += sqrtf((path[k] - previous[0]) * (path[k] - previous[0]) +
		                (path[k + 2] - previous[2]) * (path[k + 2] - previous[2]));
		memcpy(previous, path + k, sizeof(previous));
	}
	return length;
}

/*
 * hunters_for:
 * The walking enemies (not @spot_enemy) that would hunt a player at
 * @spot: a path of 8 .. 60 m and no sight of the spot from where they
 * stand.  Transfer container, borrowed entities.
 */
static GPtrArray *
hunters_for(
	LfEntityManager *manager,
	LfNavGrid       *grid,
	LfCollisionWorld *collision,
	const gfloat    *spot,
	LfEntity        *spot_enemy
){
	GPtrArray *hunters;
	guint i;

	hunters = g_ptr_array_new();
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		g_autofree gfloat *path = NULL;
		LfCollisionHit hit;
		LfEntity *entity;
		gfloat feet[3];
		gfloat eye[3];
		gfloat to[3];
		gfloat length;
		guint n_floats;

		entity = lf_entity_manager_get_entity(manager, i);
		if (entity == spot_enemy || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !is_walker(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, feet);
		path = lf_nav_grid_find_path(grid, feet, spot, 0, any_door, NULL, NULL, &n_floats, NULL);
		if (path == NULL)
			continue;
		length = path_length(feet, path, n_floats);
		if (length < 8.0f || length > 60.0f)
			continue;
		/* out of sight of the spot (eye to eye) */
		memcpy(eye, feet, sizeof(eye));
		eye[1] += 1.2f;
		to[0] = spot[0] - eye[0];
		to[1] = spot[1] + 1.5f - eye[1];
		to[2] = spot[2] - eye[2];
		length = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
		to[0] /= length;
		to[1] /= length;
		to[2] /= length;
		if (!lf_collision_world_raycast(collision, eye, to, length, &hit))
			continue;
		g_ptr_array_add(hunters, entity);
	}
	return hunters;
}

/*
 * Headless pursuit in Privateer's Hold: the player is put where an
 * enemy stood (the enemy is removed), at the spot with the most
 * walking enemies out of sight but with a path to it.  They are told
 * where the player is, walk the grid there (through doors where they
 * may) and reach melee range while the session runs.
 */
static void
test_privateers_hold_pursuit(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) hunters = NULL;
	LfEntityManager *manager;
	LfCollisionWorld *collision;
	LfEntity *spot_enemy;
	LfNavGrid *grid;
	LfPlayer *player;
	g_autofree gboolean *engaged = NULL;
	gfloat spot[3];
	guint reached;
	guint best;
	guint steps;
	guint i;
	guint s;

	if (require_arena2() == NULL)
		return;
	session = new_game();
	/* the hunters chase the player, not each other */
	g_object_set(lf_session_get_config(session), "enhancements-enemy-infighting", FALSE, NULL);
	grid = bake(session, "Privateer's Hold");
	manager = lf_session_get_entities(session);
	collision = lf_world_get_collision(lf_session_get_world(session));
	player = lf_session_get_player(session);
	lf_player_set_god_mode(player, TRUE);
	lf_player_set_weapon_ready(player, TRUE);

	/* --- the spot with the most hunters --- */
	spot_enemy = NULL;
	best = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		g_autoptr(GPtrArray) candidates = NULL;
		LfEntity *entity;
		gfloat feet[3];

		entity = lf_entity_manager_get_entity(manager, i);
		if (!LF_IS_ENEMY(entity) || !is_walker(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, feet);
		candidates = hunters_for(manager, grid, collision, feet, entity);
		if (candidates->len > best) {
			best = candidates->len;
			spot_enemy = entity;
			memcpy(spot, feet, sizeof(spot));
		}
	}
	if (spot_enemy == NULL) {
		g_test_skip("no walking enemy has a hidden path to another's spot");
		return;
	}
	lf_entity_manager_remove(manager, spot_enemy);
	lf_session_teleport_player(session, spot);
	/* one tick: the player entity follows the motor */
	lf_session_step(session, 1.0 / 60.0);
	hunters = hunters_for(manager, grid, collision, spot, NULL);
	g_assert_cmpuint(hunters->len, >=, 1);
	g_ptr_array_set_size(hunters, MIN(hunters->len, 4u));
	for (i = 0; i < hunters->len; i++) {
		LfEntity *hunter;

		hunter = (LfEntity *)g_ptr_array_index(hunters, i);
		g_object_ref(hunter);
		g_printerr("# hunter %s\n", lf_entity_get_name(hunter));
		lf_enemy_ai_set_target(lf_enemy_get_ai(LF_ENEMY(hunter)), LF_ENTITY(player));
	}
	g_ptr_array_set_free_func(hunters, g_object_unref);

	/*
	 * --- run the session: the player stands still.  A hunter is
	 * engaged once it stands in melee range or sees the player (archers
	 * and casters attack from range, DFU DoRangedAttack) ---
	 */
	engaged = g_new0(gboolean, hunters->len);
	reached = 0;
	steps = 90 * 60;
	for (s = 0; s < steps && reached < hunters->len; s++) {
		lf_session_step(session, 1.0 / 60.0);
		reached = 0;
		for (i = 0; i < hunters->len; i++) {
			LfEntity *hunter;
			LfEnemyAi *ai;
			gfloat feet[3];
			gfloat at[3];

			hunter = (LfEntity *)g_ptr_array_index(hunters, i);
			ai = lf_enemy_get_ai(LF_ENEMY(hunter));
			lf_entity_get_position(hunter, feet);
			lf_entity_get_position(LF_ENTITY(player), at);
			if (lf_entity_is_dead(hunter) ||
			    sqrtf((feet[0] - at[0]) * (feet[0] - at[0]) + (feet[2] - at[2]) * (feet[2] - at[2])) <=
			    LF_ENEMY_AI_MELEE_RANGE + 0.5f ||
			    (lf_enemy_ai_get_target(ai) == LF_ENTITY(player) && lf_enemy_ai_is_target_in_sight(ai)))
				engaged[i] = TRUE;
			if (engaged[i])
				reached++;
		}
	}
	g_printerr("# %u of %u hunters engaged the player within %.1f s\n", reached, hunters->len,
	           (gdouble)s / 60.0);
	g_assert_cmpuint(reached, >=, 1);
	g_assert_cmpuint(reached * 2, >=, hunters->len);
}

/*
 * Every enemy of the catalog: the TEXTURE records of the states it uses
 * exist (both genders of humanoids), the eight views of each state
 * stay inside the archive, and attacks reach their hit frames.
 */
static void
count_hits(
	LfMobileBillboard *billboard,
	LfMobileState      state,
	gpointer           user_data
){
	(void)billboard;
	(void)state;
	(*(guint *)user_data)++;
}

static void
test_animation_states(void)
{
	g_autoptr(LfSession) session = NULL;
	LfEnemyCatalog *catalog;
	LfAssets *assets;
	const gint *ids;
	guint n_ids;
	guint checked;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = new_game();
	catalog = lf_session_get_enemies(session);
	assets = lf_session_get_assets(session);
	g_assert_nonnull(catalog);
	ids = lf_enemy_catalog_get_ids(catalog, &n_ids);
	g_assert_cmpuint(n_ids, ==, 61);
	checked = 0;
	for (i = 0; i < n_ids; i++) {
		const LfMobileEnemy *definition;
		guint g;

		definition = lf_enemy_catalog_lookup(catalog, ids[i]);
		/* DFU: Horse_Invalid (39) has no TEXTURE.294 */
		if (ids[i] == 39)
			continue;
		for (g = 0; g < 2; g++) {
			static const LfMobileState states[] = {
				LF_MOBILE_STATE_MOVE, LF_MOBILE_STATE_IDLE, LF_MOBILE_STATE_HURT,
				LF_MOBILE_STATE_PRIMARY_ATTACK, LF_MOBILE_STATE_RANGED_ATTACK1,
				LF_MOBILE_STATE_RANGED_ATTACK2, LF_MOBILE_STATE_SPELL
			};
			g_autoptr(LfMobileBillboard) billboard = NULL;
			g_autoptr(GError) error = NULL;
			LfMobileGender gender;
			guint k;

			gender = g == 0 ? LF_MOBILE_GENDER_MALE : LF_MOBILE_GENDER_FEMALE;
			if (g == 1 && (ids[i] < LF_MOBILE_ENEMY_FIRST_CLASS_ID ||
			               definition->female_texture == definition->male_texture))
				continue;
			billboard = lf_mobile_billboard_new(definition, gender);
			if (!lf_mobile_billboard_load_records(billboard, assets, &error))
				g_error("mobile %d (%s): TEXTURE.%03d: %s", ids[i],
				        g == 0 ? "male" : "female", lf_mobile_billboard_get_archive(billboard),
				        error->message);
			for (k = 0; k < G_N_ELEMENTS(states); k++) {
				gfloat at[3] = { 0.0f, 0.0f, 0.0f };
				guint hits;
				guint view;
				guint frames;
				gulong handler;

				if (!lf_mobile_billboard_set_state(billboard, states[k], 0))
					continue;
				/* the eight views around the enemy */
				for (view = 0; view < 8; view++) {
					gfloat eye[3];
					gint record;
					gint frame;
					gboolean flip;

					eye[0] = sinf((gfloat)view * (gfloat)G_PI / 4.0f) * 5.0f;
					eye[1] = 1.0f;
					eye[2] = cosf((gfloat)view * (gfloat)G_PI / 4.0f) * 5.0f;
					lf_mobile_billboard_get_frame(billboard, at, 0.0f, eye, &record, &frame, &flip);
					if (record < 0 || (guint)record >= lf_mobile_billboard_get_record_count(billboard))
						g_error("mobile %d state %d: record %d of %u", ids[i], (gint)states[k], record,
						        lf_mobile_billboard_get_record_count(billboard));
					g_assert_cmpint(frame, >=, 0);
				}
				/* attacks play to their hit frame */
				hits = 0;
				handler = g_signal_connect(billboard, "attack-frame", G_CALLBACK(count_hits), &hits);
				for (frames = 0; frames < 600 && lf_mobile_billboard_is_playing_one_shot(billboard);
				     frames++)
					lf_mobile_billboard_update(billboard, 1.0f / 60.0f, FALSE);
				g_signal_handler_disconnect(billboard, handler);
				g_assert_false(lf_mobile_billboard_is_playing_one_shot(billboard));
				if (states[k] == LF_MOBILE_STATE_PRIMARY_ATTACK ||
				    (states[k] == LF_MOBILE_STATE_RANGED_ATTACK1 && definition->n_ranged_attack_frames > 0))
					g_assert_cmpuint(hits, >=, 1);
			}
			/* and the corpse */
			lf_mobile_billboard_set_corpse(billboard);
			g_assert_true(lf_mobile_billboard_is_corpse(billboard));
			checked++;
		}
	}
	g_printerr("# %u enemy sprite sets checked\n", checked);
	g_assert_cmpuint(checked, >=, 60);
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

	g_test_add_func("/arena2/enemy-ai/grid/privateers-hold", test_privateers_hold_grid);
	g_test_add_func("/arena2/enemy-ai/grid/large-dungeons", test_large_dungeons);
	g_test_add_func("/arena2/enemy-ai/pursuit/privateers-hold", test_privateers_hold_pursuit);
	g_test_add_func("/arena2/enemy-ai/animation/states", test_animation_states);

	return g_test_run();
}
