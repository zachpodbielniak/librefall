/*
 * test-enemy-expansion.c - an enemy pack's definitions, sprites and
 * encounter tables (foes.expansion)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked, with the synthetic pack of fixtures/lf-test-packs.h:
 * the option off ignores a broken path and leaves the classic catalog; a
 * set path that is missing fails session start; no pack anywhere warns
 * once and changes nothing; a loose pack at foes.expansion-path adds its
 * monster and class with their careers, changes the classic monster,
 * replaces the encounter table (an entry left out keeps the classic
 * slot) and leaves out, with a message, the enemy without sprites; the
 * same pack as a mounted bundle, or as an installed asset pack not yet
 * mounted, does the same; a spawned new enemy is a monster or a class by
 * DFU's id rule, draws its sprite archive per animation state (move,
 * attack, hurt, idle, spell, the corpse) with the bundle's frame counts
 * and its sidecar's scale; a save with a new id restores the sibling and
 * skips the unknown id; a malformed record still fails the restore.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-packs.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-data.h"

/*
 * g_test_init makes a warning fatal, and g_test_expect_message() fatals
 * the next Librefall line that is not the expected one. Session start
 * logs the missing FALL.EXE first, so count the skip with the warning
 * bit taken out of the fatal mask for that call only.
 */
static guint skip_warnings;

static void
on_skip_warning(
	const gchar    *domain,
	GLogLevelFlags  level,
	const gchar    *message,
	gpointer        user_data
){
	(void)user_data;
	if ((level & G_LOG_LEVEL_WARNING) != 0 && message != NULL &&
	    strstr(message, "new enemy ids will not spawn") != NULL) {
		skip_warnings++;
		return;
	}
	g_log_default_handler(domain, level, message, NULL);
	g_error("unexpected Librefall warning: %s", message != NULL ? message : "");
}

static void
begin_skip_count(
	guint          *handler,
	GLogLevelFlags *previous
){
	GLogLevelFlags saved;

	skip_warnings = 0;
	saved = g_log_set_always_fatal(G_LOG_FATAL_MASK);
	*previous = saved;
	g_log_set_always_fatal(saved & (GLogLevelFlags)~G_LOG_LEVEL_WARNING);
	*handler = g_log_set_handler("Librefall", G_LOG_LEVEL_WARNING | G_LOG_FLAG_FATAL |
	                             G_LOG_FLAG_RECURSION, on_skip_warning, NULL);
}

static void
end_skip_count(
	guint          handler,
	GLogLevelFlags previous,
	guint          expected
){
	g_log_remove_handler("Librefall", handler);
	g_log_set_always_fatal(previous);
	g_assert_cmpuint(skip_warnings, ==, expected);
}

/* the Librefall messages of a stretch of the test, collected */
static GString *captured;

static void
on_message(
	const gchar    *domain,
	GLogLevelFlags  level,
	const gchar    *message,
	gpointer        user_data
){
	(void)domain;
	(void)level;
	(void)user_data;
	g_string_append_printf(captured, "%s\n", message != NULL ? message : "");
}

static guint
capture_begin(void)
{
	captured = g_string_new(NULL);
	return g_log_set_handler("Librefall", G_LOG_LEVEL_MESSAGE, on_message, NULL);
}

/* the messages collected since capture_begin() (transfer full) */
static gchar *
capture_end(guint handler)
{
	g_log_remove_handler("Librefall", handler);
	return g_string_free(g_steal_pointer(&captured), FALSE);
}

static gboolean
catalog_has_mobile(
	LfEntityManager *entities,
	gint             mobile_id
){
	guint i;

	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_mobile_id(LF_ENEMY(entity)) == mobile_id)
			return TRUE;
	}
	return FALSE;
}

static LfSession *
open_or_fail(
	LfTsWorld *world,
	GError   **error
){
	return lf_session_new(world->config, world->hooks, world->vfs, error);
}

static void
assert_same_stats(
	const LfMobileEnemy *a,
	const LfMobileEnemy *b
){
	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_cmpint(a->min_health, ==, b->min_health);
	g_assert_cmpint(a->max_health, ==, b->max_health);
	g_assert_cmpint(a->armor_value, ==, b->armor_value);
	g_assert_cmpint(a->male_texture, ==, b->male_texture);
	g_assert_cmpint(a->team, ==, b->team);
}

/* option off: a broken path is ignored and the classic rows are unchanged */
static void
test_option_off_ignores_broken_path(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(GError) error = NULL;
	gint nid;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "foes-expansion", FALSE, "foes-expansion-path",
	             "/no/such/lf-expansion-path", NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	g_assert_null(lf_session_get_enemies(session));
	catalog = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_no_error(error);
	fresh = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_true(lf_enemy_expansion_prepare(world.config, world.vfs,
	             lf_session_get_tables(session), &catalog, &error));
	g_assert_no_error(error);
	assert_same_stats(lf_enemy_catalog_lookup(catalog, 0), lf_enemy_catalog_lookup(fresh, 0));
	g_assert_cmpuint(lf_enemy_catalog_get_count(catalog), ==, lf_enemy_catalog_get_count(fresh));
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
	g_assert_cmpint(nid, >, 0);
	g_assert_null(lf_enemy_catalog_lookup(catalog, nid));
	g_assert_false(catalog_has_mobile(lf_session_get_entities(session), nid));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_broken_path_fails_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *file = NULL;

	lf_ts_world_setup(&world);
	missing = g_build_filename(g_get_tmp_dir(), "lf-no-such-expansion-dir", NULL);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", missing, NULL);
	session = open_or_fail(&world, &error);
	g_assert_null(session);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "foes.expansion-path"));
	g_assert_nonnull(strstr(error->message, missing));
	g_clear_error(&error);

	file = g_build_filename(g_get_tmp_dir(), "lf-expansion-not-a-dir", NULL);
	g_assert_true(g_file_set_contents(file, "x", 1, &error));
	g_object_set(world.config, "foes-expansion-path", file, NULL);
	session = open_or_fail(&world, &error);
	g_assert_null(session);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "is not a directory"));
	g_unlink(file);
	lf_ts_world_teardown(&world);
}

/* on with no pack (empty path, then an empty directory): one warning each,
 * the classic catalog unchanged */
static void
test_no_pack_warns_once(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	GLogLevelFlags previous;
	guint handler;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", "", NULL);
	fresh = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	begin_skip_count(&handler, &previous);
	session = open_or_fail(&world, &error);
	end_skip_count(handler, previous, 1);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_catalog_get_count(lf_session_get_enemies(session)), ==,
	                 lf_enemy_catalog_get_count(fresh));
	assert_same_stats(lf_enemy_catalog_lookup(fresh, 0),
	                  lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
	g_clear_object(&session);

	dir = g_dir_make_tmp("lf-expansion-empty-XXXXXX", &error);
	g_assert_no_error(error);
	g_object_set(world.config, "foes-expansion-path", dir, NULL);
	begin_skip_count(&handler, &previous);
	session = open_or_fail(&world, &error);
	end_skip_count(handler, previous, 1);
	g_assert_no_error(error);
	g_assert_null(lf_enemy_catalog_lookup(lf_session_get_enemies(session), LF_TEST_PACKS_MONSTER));
	g_clear_object(&session);
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

/* what the synthetic pack does to a catalog */
static void
assert_pack_applied(LfEnemyCatalog *catalog)
{
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(GError) error = NULL;
	const LfMobileEnemy *goblin;
	const LfMobileEnemy *druid;
	const LfMobileEnemy *rat;
	const gint *table;
	const gint *classic;
	LfCareer *career;
	guint n;
	guint i;

	fresh = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);

	/* --- the new monster: its row, its career under its own name --- */
	goblin = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_MONSTER);
	g_assert_nonnull(goblin);
	g_assert_false(lf_mobile_enemy_id_is_class(LF_TEST_PACKS_MONSTER));
	g_assert_cmpint(goblin->male_texture, ==, LF_TEST_PACKS_MONSTER_TEX);
	g_assert_cmpint(goblin->level, ==, 2);
	g_assert_cmpint(goblin->min_damage, ==, 3);
	g_assert_cmpint(goblin->max_damage, ==, 7);
	g_assert_cmpint(goblin->min_health, ==, 11);
	g_assert_cmpint(goblin->max_health, ==, 20);
	g_assert_cmpint(goblin->team, ==, LF_MOBILE_TEAM_ORCS);
	g_assert_cmpint(goblin->affinity, ==, LF_MOBILE_AFFINITY_DARKNESS);
	g_assert_cmpint(goblin->min_metal_to_hit, ==, 2);
	g_assert_cmpint(goblin->corpse_texture_archive, ==, LF_TEST_PACKS_MONSTER_TEX);
	g_assert_cmpint(goblin->corpse_texture_record, ==, 20);
	g_assert_true(goblin->has_idle);
	g_assert_cmpuint(goblin->n_attack_frames[0], ==, 4);
	g_assert_cmpint(goblin->attack_frames[2], ==, LF_MOBILE_ENEMY_HIT_FRAME);
	g_assert_cmpuint(goblin->n_attack_frames[1], ==, 4);
	g_assert_cmpint(goblin->attack_chances[1], ==, 40);
	g_assert_cmpstr(lf_enemy_catalog_get_name(catalog, LF_TEST_PACKS_MONSTER), ==, "Test Goblin");
	career = lf_enemy_catalog_get_career(catalog, LF_TEST_PACKS_MONSTER);
	g_assert_nonnull(career);
	g_assert_cmpint(career->attributes[LF_ATTRIBUTE_STRENGTH], ==, 77);
	g_assert_cmpint(career->tolerances[LF_RESISTANCE_FIRE], ==, LF_TOLERANCE_IMMUNE);

	/* --- the new class: bit 7 set, its spell records, its gender --- */
	druid = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_CLASS);
	g_assert_nonnull(druid);
	g_assert_true(lf_mobile_enemy_id_is_class(LF_TEST_PACKS_CLASS));
	g_assert_cmpint(druid->affinity, ==, LF_MOBILE_AFFINITY_HUMAN);
	g_assert_cmpint(druid->team, ==, LF_MOBILE_TEAM_BEARS);
	g_assert_cmpint(druid->gender, ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_true(druid->casts_spells);
	g_assert_true(druid->has_spell_animation);
	g_assert_cmpuint(druid->n_spell_frames, ==, 5);
	g_assert_cmpstr(lf_enemy_catalog_get_name(catalog, LF_TEST_PACKS_CLASS), ==, "Test Druid");
	g_assert_cmpint(lf_enemy_catalog_get_career(catalog, LF_TEST_PACKS_CLASS)->hit_points_per_level, ==, 6);

	/* --- the farm raids' newcomer --- */
	g_assert_cmpint(lf_enemy_expansion_newcomer_id(lf_tables_get_default()), ==, LF_TEST_PACKS_RIDER);
	g_assert_cmpint(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_RIDER)->team, ==,
	                LF_MOBILE_TEAM_CRIMINALS);

	/* --- left out: no sprites anywhere --- */
	g_assert_null(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_MISSING));

	/* --- the classic rat's changed cells; the rest kept --- */
	rat = lf_enemy_catalog_lookup(catalog, 0);
	g_assert_cmpint(rat->max_health, ==, 99);
	g_assert_cmpint(rat->team, ==, LF_MOBILE_TEAM_NYMPHS);
	g_assert_cmpint(rat->min_health, ==, lf_enemy_catalog_lookup(fresh, 0)->min_health);
	g_assert_cmpint(rat->male_texture, ==, lf_enemy_catalog_lookup(fresh, 0)->male_texture);

	/* --- the crypt's table: the pack's ids, slot 3 classic --- */
	table = lf_enemy_catalog_get_encounters(catalog, 0, &n);
	classic = lf_enemy_catalog_get_encounters(fresh, 0, NULL);
	g_assert_cmpuint(n, ==, 20);
	for (i = 0; i < n; i++) {
		if (i == 2)
			g_assert_cmpint(table[i], ==, classic[2]);
		else if (i == 3)
			g_assert_cmpint(table[i], ==, LF_TEST_PACKS_CLASS);
		else
			g_assert_cmpint(table[i], ==, LF_TEST_PACKS_MONSTER);
	}
	table = lf_enemy_catalog_get_encounters(catalog, 1, &n);
	classic = lf_enemy_catalog_get_encounters(fresh, 1, NULL);
	g_assert_cmpint(table[0], ==, classic[0]);
}

/* a loose pack at foes.expansion-path */
static void
test_loose_pack(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *pattern = NULL;
	g_autofree gchar *messages = NULL;
	const gchar *owner;
	g_autofree gchar *frame = NULL;
	guint handler;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-loose-XXXXXX", &error);
	g_assert_no_error(error);
	lf_test_packs_enemy_write_loose(dir);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", dir, NULL);
	handler = capture_begin();
	session = open_or_fail(&world, &error);
	messages = capture_end(handler);
	g_assert_no_error(error);

	/* the enemy without sprites is named; the summary counts it */
	pattern = g_strdup_printf("Test Wisp (id %d) has no sprites", LF_TEST_PACKS_MISSING);
	g_assert_nonnull(strstr(messages, pattern));
	g_assert_nonnull(strstr(messages, "3 new enemies, 1 classic enemies changed, 1 encounter tables "
	                                  "replaced, 1 left out without sprites"));
	assert_pack_applied(lf_session_get_enemies(session));

	/* the overlay is on the game's VFS: the sprites draw from it */
	owner = NULL;
	frame = lf_dfu_find_texture(lf_session_get_vfs(session), LF_TEST_PACKS_MONSTER_TEX, 5, 2,
	                            LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_nonnull(frame);
	g_assert_cmpstr(owner, ==, "enemy-expansion");
	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* writes the pack's bundle to @dir/@name */
static gchar *
write_bundle(
	const gchar *dir,
	const gchar *name
){
	g_autoptr(GBytes) bundle = NULL;
	gchar *path;

	bundle = lf_test_packs_enemy_bundle();
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bundle, NULL),
	                                  (gssize)g_bytes_get_size(bundle), NULL));
	return path;
}

/* the frame and record the front view shows in @state */
static gint
front_record(
	LfMobileBillboard *billboard,
	gint              *out_frame
){
	gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	gfloat eye[3];
	gint record;
	gint frame;
	gboolean flip;

	/* the viewer straight ahead of the enemy (yaw 0 faces +Z) */
	eye[0] = 0.0f;
	eye[1] = 1.7f;
	eye[2] = 4.0f;
	lf_mobile_billboard_get_frame(billboard, feet, 0.0f, eye, &record, &frame, &flip);
	if (out_frame != NULL)
		*out_frame = frame;
	return record;
}

/* the same pack as a mounted bundle; a spawned goblin and druid draw it */
static void
test_bundle_pack_draws(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LfMobileBillboard *billboard;
	LfAssets *assets;
	LfEnemy *goblin;
	LfEnemy *druid;
	gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	gfloat width;
	gfloat height;
	gint frame;
	guint step;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-bundle-XXXXXX", &error);
	g_assert_no_error(error);
	path = write_bundle(dir, "testenemies.dfmod");
	mod = lf_dfmod_new_from_file(path, &error);
	g_assert_no_error(error);
	lf_vfs_add_source(world.vfs, LF_VFS_SOURCE(mod), "dfmod:testenemies");
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", "", NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	assert_pack_applied(lf_session_get_enemies(session));
	g_assert_cmpuint(lf_vfs_get_overlay_count(world.vfs), ==, 1);

	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	assets = lf_session_get_assets(session);

	/* --- a monster by DFU's id rule, levelled by its row --- */
	goblin = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), LF_TEST_PACKS_MONSTER,
	                                       feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(goblin);
	g_assert_cmpint(lf_entity_get_kind(LF_ENTITY(goblin)), ==, LF_ENTITY_KIND_MONSTER);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(goblin)), ==, 2);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(goblin)), ==, "Test Goblin");
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(goblin)), >=, 11);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(goblin)), <=, 20);

	/* --- its archive: 21 records from the bundle, frames per record --- */
	billboard = lf_enemy_get_billboard(goblin);
	g_assert_true(lf_mobile_billboard_load_records(billboard, assets, &error));
	g_assert_no_error(error);
	g_assert_true(lf_assets_is_custom_archive(assets, LF_TEST_PACKS_MONSTER_TEX));
	g_assert_cmpuint(lf_assets_get_custom_record_count(assets, LF_TEST_PACKS_MONSTER_TEX), ==, 21);
	g_assert_cmpuint(lf_mobile_billboard_get_record_count(billboard), ==, 21);
	g_assert_cmpuint(lf_assets_get_flat_frame_count(assets, LF_TEST_PACKS_MONSTER_TEX, 0), ==, 4);
	g_assert_cmpuint(lf_assets_get_flat_frame_count(assets, LF_TEST_PACKS_MONSTER_TEX, 5), ==, 3);

	/* idle: records 15 .., sized by the image (record 0 halved by the
	 * sidecar kept in its own folder of the bundle) */
	g_assert_cmpint(lf_mobile_billboard_get_state(billboard), ==, LF_MOBILE_STATE_IDLE);
	g_assert_cmpint(front_record(billboard, NULL), ==, 15);
	lf_mobile_billboard_get_size(billboard, &width, &height);
	g_assert_cmpfloat_with_epsilon(width, 8.0f * 0.5f * LF_WORLD_SCALE, 1e-5);
	g_assert_cmpfloat_with_epsilon(height, 16.0f * 0.5f * LF_WORLD_SCALE, 1e-5);

	/* move: records 0 .. 4, four frames looping */
	g_assert_true(lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_MOVE, 0));
	g_assert_cmpint(front_record(billboard, NULL), ==, 0);
	for (step = 0; step < 4; step++)
		lf_mobile_billboard_update(billboard, 1.0f / 6.0f + 0.001f, TRUE);
	front_record(billboard, &frame);
	g_assert_cmpint(frame, ==, 0);

	/* attack: records 5 .., the row's sequence over the 3 frames */
	g_assert_true(lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_PRIMARY_ATTACK, 0));
	g_assert_cmpint(front_record(billboard, &frame), ==, 5);
	g_assert_cmpint(frame, ==, 0);

	/* hurt: records 10 .. */
	g_assert_true(lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_HURT, 0));
	g_assert_cmpint(front_record(billboard, NULL), ==, 10);

	/* death: the corpse record of the row */
	lf_mobile_billboard_set_corpse(billboard);
	g_assert_cmpint(front_record(billboard, NULL), ==, 20);
	lf_mobile_billboard_get_size(billboard, &width, &height);
	g_assert_cmpfloat(width, >, 0.0f);

	/* --- the class: levelled to the player, its spell records --- */
	druid = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), LF_TEST_PACKS_CLASS,
	                                      feet, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_kind(LF_ENTITY(druid)), ==, LF_ENTITY_KIND_CLASS);
	billboard = lf_enemy_get_billboard(druid);
	g_assert_true(lf_mobile_billboard_load_records(billboard, assets, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mobile_billboard_get_record_count(billboard), ==, 26);
	g_assert_true(lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_SPELL, 0));
	g_assert_cmpint(front_record(billboard, NULL), ==, 20);

	g_clear_object(&session);
	lf_vfs_remove_overlays(world.vfs, "dfmod:testenemies");
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* the installed asset pack, its bundle not mounted yet: prepare mounts it */
static void
test_installed_pack(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *assets = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *path = NULL;

	lf_ts_world_setup(&world);
	assets = g_dir_make_tmp("lf-expansion-assets-XXXXXX", &error);
	g_assert_no_error(error);
	lf_test_packs_install_manifest(assets, LF_ENEMY_EXPANSION_ASSET_PACK);
	mods = g_build_filename(assets, LF_ENEMY_EXPANSION_ASSET_PACK, "Mods", NULL);
	g_assert_cmpint(g_mkdir_with_parents(mods, 0700), ==, 0);
	path = write_bundle(mods, "testenemies.dfmod");
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", "", "assets-dir", assets,
	             NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	assert_pack_applied(lf_session_get_enemies(session));
	g_assert_cmpuint(lf_vfs_get_overlay_count(world.vfs), ==, 1);
	g_clear_object(&session);
	lf_td_rm_rf(assets);
	lf_ts_world_teardown(&world);
}

/* a saved new id is skipped; the rat beside it comes back; a bad record fails */
static void
test_unknown_id_skipped(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfEnemyCatalog) plain = NULL;
	g_autoptr(LfEntityManager) other = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *pattern = NULL;
	LfEnemy *rat;
	LfEnemy *newbie;
	GVariantBuilder root;
	GVariantBuilder spaces;
	GVariantBuilder records;
	GVariantBuilder record;
	gfloat feet[3];
	gint nid;
	guint64 rat_load;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-save-XXXXXX", &error);
	g_assert_no_error(error);
	lf_test_packs_enemy_write_loose(dir);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", dir, NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	nid = LF_TEST_PACKS_MONSTER;
	feet[0] = 0.0f;
	feet[1] = 0.0f;
	feet[2] = 0.0f;
	rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), 0, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rat);
	newbie = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), nid, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(newbie);
	rat_load = lf_entity_get_load_id(LF_ENTITY(rat));
	state = lf_entity_manager_save_state(lf_session_get_entities(session));
	g_assert_nonnull(state);

	plain = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_null(lf_enemy_catalog_lookup(plain, nid));
	random = lf_random_new(1);
	other = lf_entity_manager_new(world.config, world.hooks, lf_session_get_world(session),
	                              plain, random);
	pattern = g_strdup_printf("*unknown enemy id %d*", nid);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, pattern);
	g_assert_true(lf_entity_manager_restore_state(other, state, NULL, &error));
	g_assert_no_error(error);
	g_test_assert_expected_messages();
	g_assert_nonnull(lf_entity_manager_find(other, rat_load));
	g_assert_false(catalog_has_mobile(other, nid));

	/*
	 * A key that is not a load id is a bad shape. Build it: the text
	 * parser cannot infer the uint64 literal this GLib accepts.
	 */
	g_variant_builder_init(&record, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&record, "{sv}", "load-id", g_variant_new_uint64(1));
	g_variant_builder_add(&record, "{sv}", "mobile-id", g_variant_new_int32(0));
	g_variant_builder_init(&records, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&records, "{sv}", "bad", g_variant_builder_end(&record));
	g_variant_builder_init(&spaces, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&spaces, "{sv}", "hold", g_variant_builder_end(&records));
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "next-dynamic-id",
	                      g_variant_new_uint64(G_GUINT64_CONSTANT(18446744069414584321)));
	g_variant_builder_add(&root, "{sv}", "spaces", g_variant_builder_end(&spaces));
	bad = g_variant_ref_sink(g_variant_builder_end(&root));
	g_assert_false(lf_entity_manager_restore_state(other, bad, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "malformed"));
	g_assert_nonnull(lf_entity_manager_find(other, rat_load));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* the new sources embed no art: no image or bundle bytes */
static void
test_no_vendored_art(void)
{
	static const gchar *const names[] = {
		"src/living/lf-farm-raids.c",
		"src/living/lf-farm-raids.h",
		"src/foes/lf-enemy-expansion.c",
		"src/foes/lf-enemy-expansion.h",
		"src/look/lf-animal-frames.c",
		"src/look/lf-animal-frames.h",
		"data/tables/enemy-expansion.yaml"
	};
	static const gchar *const banned[] = { "\\x89PNG", "UnityFS" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		guint b;

		path = g_build_filename(LF_DEV_PROJECT_DIR, names[i], NULL);
		g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
		for (b = 0; b < G_N_ELEMENTS(banned); b++)
			g_assert_null(strstr(text, banned[b]));
		/* no enemy of a pack is written into the table */
		g_assert_null(strstr(text, "Lizard"));
	}
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/enemy-expansion/option-off", test_option_off_ignores_broken_path);
	g_test_add_func("/enemy-expansion/broken-path", test_broken_path_fails_session);
	g_test_add_func("/enemy-expansion/no-pack", test_no_pack_warns_once);
	g_test_add_func("/enemy-expansion/loose-pack", test_loose_pack);
	g_test_add_func("/enemy-expansion/bundle-pack-draws", test_bundle_pack_draws);
	g_test_add_func("/enemy-expansion/installed-pack", test_installed_pack);
	g_test_add_func("/enemy-expansion/unknown-id", test_unknown_id_skipped);
	g_test_add_func("/enemy-expansion/no-vendored-art", test_no_vendored_art);

	return g_test_run();
}
