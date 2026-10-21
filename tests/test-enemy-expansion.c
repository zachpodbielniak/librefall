/*
 * test-enemy-expansion.c - the expansion table, a broken path, an unknown id
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the option off ignores a broken path and leaves the
 * classic catalog; a set path that is missing fails session start; an
 * empty path or a directory without the sprite applies the table changes
 * and warns once; a sprite file or a mounted bundle adds the new id; a
 * save with that id restores the sibling and skips the unknown id; a
 * malformed record still fails the restore. No art file is named in the
 * new sources.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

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

static void
snap_stats(
	const LfMobileEnemy *enemy,
	gint                *min_health,
	gint                *max_health,
	gint                *armor
){
	*min_health = enemy->min_health;
	*max_health = enemy->max_health;
	*armor = enemy->armor_value;
}

static void
assert_shifted(
	const LfMobileEnemy *before,
	const LfMobileEnemy *after
){
	g_assert_nonnull(before);
	g_assert_nonnull(after);
	g_assert_true(after->min_health != before->min_health ||
	              after->max_health != before->max_health ||
	              after->armor_value != before->armor_value);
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

/* option off: a broken path is ignored and the classic rows are unchanged */
static void
test_option_off_ignores_broken_path(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(GError) error = NULL;
	gint min_health;
	gint max_health;
	gint armor;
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
	snap_stats(lf_enemy_catalog_lookup(catalog, 0), &min_health, &max_health, &armor);
	g_assert_true(lf_enemy_expansion_prepare(world.config, world.vfs,
	             lf_session_get_tables(session), &catalog, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_enemy_catalog_lookup(catalog, 0)->min_health, ==, min_health);
	g_assert_cmpint(lf_enemy_catalog_lookup(catalog, 0)->max_health, ==, max_health);
	g_assert_cmpint(lf_enemy_catalog_lookup(catalog, 0)->armor_value, ==, armor);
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

/* empty path, no bundle: table changes, no new id, one warning */
static void
test_empty_path_warns_once(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(LfEnemyCatalog) once = NULL;
	g_autoptr(GError) error = NULL;
	GLogLevelFlags previous;
	guint handler;
	gint nid;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", "", NULL);
	fresh = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	begin_skip_count(&handler, &previous);
	session = open_or_fail(&world, &error);
	end_skip_count(handler, previous, 1);
	g_assert_no_error(error);
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
	g_assert_null(lf_enemy_catalog_lookup(lf_session_get_enemies(session), nid));
	assert_shifted(lf_enemy_catalog_lookup(fresh, 0),
	               lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
	assert_shifted(lf_enemy_catalog_lookup(fresh, LF_FARM_RAID_ORC),
	               lf_enemy_catalog_lookup(lf_session_get_enemies(session), LF_FARM_RAID_ORC));
	assert_shifted(lf_enemy_catalog_lookup(fresh, LF_FARM_RAID_GIANT),
	               lf_enemy_catalog_lookup(lf_session_get_enemies(session), LF_FARM_RAID_GIANT));
	once = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_no_error(error);
	begin_skip_count(&handler, &previous);
	g_assert_true(lf_enemy_expansion_prepare(world.config, world.vfs,
	             lf_session_get_tables(session), &once, &error));
	end_skip_count(handler, previous, 1);
	g_assert_no_error(error);
	assert_same_stats(lf_enemy_catalog_lookup(once, 0),
	                  lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
	assert_same_stats(lf_enemy_catalog_lookup(once, LF_FARM_RAID_ORC),
	                  lf_enemy_catalog_lookup(lf_session_get_enemies(session), LF_FARM_RAID_ORC));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_directory_without_sprite(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	GLogLevelFlags previous;
	guint handler;
	gint nid;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-empty-XXXXXX", &error);
	g_assert_no_error(error);
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", dir, NULL);
	fresh = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	begin_skip_count(&handler, &previous);
	session = open_or_fail(&world, &error);
	end_skip_count(handler, previous, 1);
	g_assert_no_error(error);
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
	g_assert_null(lf_enemy_catalog_lookup(lf_session_get_enemies(session), nid));
	assert_shifted(lf_enemy_catalog_lookup(fresh, 0),
	               lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
	g_clear_object(&session);
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

static void
add_sprite_session(
	LfTsWorld  *world,
	const gchar *directory,
	gboolean    overlay
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *sprite = NULL;
	g_autofree gchar *file = NULL;

	sprite = lf_enemy_expansion_newcomer_sprite(lf_tables_get_default());
	g_assert_nonnull(sprite);
	g_assert_null(strstr(sprite, ".png"));
	file = g_build_filename(directory, sprite, NULL);
	g_assert_true(g_file_set_contents(file, "sprite", 6, &error));
	g_assert_no_error(error);
	if (overlay) {
		lf_vfs_add_overlay(world->vfs, directory, "mounted-bundle");
		g_object_set(world->config, "foes-expansion", TRUE, "foes-expansion-path", "", NULL);
	} else {
		g_object_set(world->config, "foes-expansion", TRUE, "foes-expansion-path", directory, NULL);
	}
}

static void
assert_newcomer_added(LfSession *session)
{
	g_autoptr(LfEnemyCatalog) fresh = NULL;
	g_autoptr(LfEnemyCatalog) once = NULL;
	g_autoptr(GError) error = NULL;
	const LfMobileEnemy *classic;
	const LfMobileEnemy *added;
	gint nid;
	gint copy_of;

	fresh = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_no_error(error);
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
	g_assert_null(lf_enemy_catalog_lookup(fresh, nid));
	added = lf_enemy_catalog_lookup(lf_session_get_enemies(session), nid);
	g_assert_nonnull(added);
	copy_of = LF_FARM_RAID_THIEF;
	classic = lf_enemy_catalog_lookup(fresh, copy_of);
	g_assert_cmpint(added->male_texture, ==, classic->male_texture);
	g_assert_cmpint(added->min_health, !=, classic->min_health);
	assert_shifted(lf_enemy_catalog_lookup(fresh, 0),
	               lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
	once = lf_enemy_catalog_new(lf_session_get_tables(session), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_enemy_expansion_prepare(lf_session_get_config(session),
	             lf_session_get_vfs(session), lf_session_get_tables(session), &once, &error));
	g_assert_no_error(error);
	assert_same_stats(lf_enemy_catalog_lookup(once, nid), added);
	assert_same_stats(lf_enemy_catalog_lookup(once, 0),
	                  lf_enemy_catalog_lookup(lf_session_get_enemies(session), 0));
}

static void
test_sprite_file_adds_id(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *sprite = NULL;
	g_autofree gchar *file = NULL;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-sprite-XXXXXX", &error);
	g_assert_no_error(error);
	add_sprite_session(&world, dir, FALSE);
	sprite = lf_enemy_expansion_newcomer_sprite(lf_tables_get_default());
	file = g_build_filename(dir, sprite, NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	assert_newcomer_added(session);
	g_clear_object(&session);
	g_unlink(file);
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

static void
test_overlay_adds_id(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *sprite = NULL;
	g_autofree gchar *file = NULL;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-overlay-XXXXXX", &error);
	g_assert_no_error(error);
	add_sprite_session(&world, dir, TRUE);
	sprite = lf_enemy_expansion_newcomer_sprite(lf_tables_get_default());
	file = g_build_filename(dir, sprite, NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	assert_newcomer_added(session);
	g_clear_object(&session);
	g_unlink(file);
	g_rmdir(dir);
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
	g_autofree gchar *sprite = NULL;
	g_autofree gchar *file = NULL;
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
	add_sprite_session(&world, dir, FALSE);
	sprite = lf_enemy_expansion_newcomer_sprite(lf_tables_get_default());
	file = g_build_filename(dir, sprite, NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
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
	g_unlink(file);
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

static void
test_no_vendored_art(void)
{
	static const gchar *const names[] = {
		"src/living/lf-farm-raids.c",
		"src/living/lf-farm-raids.h",
		"src/foes/lf-enemy-expansion.c",
		"src/foes/lf-enemy-expansion.h",
		"src/look/lf-animal-frames.c",
		"src/look/lf-animal-frames.h"
	};
	static const gchar *const banned[] = { ".png", ".jpg", ".dds", ".dfmod" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		guint b;

		path = g_build_filename(LF_DEV_PROJECT_DIR, names[i], NULL);
		g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
		for (b = 0; b < G_N_ELEMENTS(banned); b++)
			g_assert_null(strstr(text, banned[b]));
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
	g_test_add_func("/enemy-expansion/empty-path", test_empty_path_warns_once);
	g_test_add_func("/enemy-expansion/directory-without-sprite", test_directory_without_sprite);
	g_test_add_func("/enemy-expansion/sprite-file", test_sprite_file_adds_id);
	g_test_add_func("/enemy-expansion/overlay", test_overlay_adds_id);
	g_test_add_func("/enemy-expansion/unknown-id", test_unknown_id_skipped);
	g_test_add_func("/enemy-expansion/no-vendored-art", test_no_vendored_art);

	return g_test_run();
}
