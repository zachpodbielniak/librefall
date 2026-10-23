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
 * The columns past the classic ones: each in its definition and the
 * report (unknown names logged); SpellRecords.json merged over the
 * standard spells; OnHit's disease at its chance, the spiders'
 * paralysis and a custom spell readied by the blow; a spellbook enemy
 * casting the pack's spell; a NoBlood enemy leaving no blood decal;
 * EquipmentTable arming a class as the class named; Language talking
 * enemies down; a corpse prefab's corpse getting back up, a spell's kill
 * burning it (saved); the pack's setting keeping corpses down; broken
 * settings, prefab and spell files logged and skipped.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-packs.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "items/lf-items-private.h"
#include "combat/lf-casting-private.h"
#include "fixtures/lf-test-quest.h"

#include <math.h>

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
	g_assert_nonnull(strstr(messages, "7 new enemies, 1 classic enemies changed, 6 encounter tables "
	                                  "replaced, 1 left out without sprites"));
	/* the cells that name nothing librefall knows are each named */
	g_assert_nonnull(strstr(messages, "Group \"Elementals\""));
	g_assert_nonnull(strstr(messages, "Language \"Klingon\""));
	g_assert_nonnull(strstr(messages, "Spellbook \"Bogus\""));
	g_assert_nonnull(strstr(messages, "OnHit \"77\""));
	g_assert_nonnull(strstr(messages, "columns applied: Group 3/4, Language 5/6, Spellbook 1/2, "
	                                  "OnHit 3/4, NoBlood 1/1, EquipmentTable 0/3, corpse-prefab 1/1"));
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

/* ------------------------------------------------------------------ */
/* The columns past the classic ones                                    */

/* a loose pack in a new temporary directory (transfer full) */
static gchar *
loose_pack(void)
{
	g_autoptr(GError) error = NULL;
	gchar *dir;

	dir = g_dir_make_tmp("lf-expansion-columns-XXXXXX", &error);
	g_assert_no_error(error);
	lf_test_packs_enemy_write_loose(dir);
	return dir;
}

/* a session over the loose pack at @dir, a new game started */
static LfSession *
pack_session(
	LfTsWorld   *world,
	const gchar *dir
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "foes-expansion", TRUE, "foes-expansion-path", dir, "debug-seed", 1,
	             NULL);
	session = open_or_fail(world, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	options = lf_new_game_options_new_from_config(world->config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	return session;
}

static LfEnemy *
spawn_at(
	LfSession *session,
	gint       mobile_id,
	gfloat     x,
	gfloat     z
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_entity_get_position(LF_ENTITY(lf_session_get_player(session)), feet);
	feet[0] += x;
	feet[2] += z;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

static void
assert_report(
	LfEnemyCatalog *catalog,
	const gchar    *column,
	guint           set,
	guint           applied
){
	guint s;
	guint a;

	g_assert_true(lf_enemy_expansion_get_column_report(catalog, column, &s, &a));
	g_assert_cmpuint(s, ==, set);
	g_assert_cmpuint(a, ==, applied);
}

/* every column's meaning lands in the definitions */
static void
test_columns(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *dir = NULL;
	LfEnemyCatalog *catalog;
	const LfMobileEnemy *goblin;
	const LfMobileEnemy *shade;
	const LfMobileEnemy *hexer;
	const LfMobileEnemy *regrower;
	const LfMobileEnemy *druid;
	const LfMobileEnemy *rider;
	const LfMobileEnemy *sentry;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	catalog = lf_session_get_enemies(session);
	goblin = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_MONSTER);
	shade = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_SHADE);
	hexer = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_HEXER);
	regrower = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_REGROWER);
	druid = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_CLASS);
	rider = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_RIDER);
	sentry = lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_SENTRY);
	g_assert_nonnull(goblin);
	g_assert_nonnull(shade);
	g_assert_nonnull(hexer);
	g_assert_nonnull(regrower);
	g_assert_nonnull(sentry);

	/* --- Group: the pack's own, an unknown one is none --- */
	g_assert_cmpint(lf_formulas_enemy_group(goblin), ==, LF_ENEMY_GROUP_HUMANOID);
	g_assert_cmpint(lf_formulas_enemy_group(shade), ==, LF_ENEMY_GROUP_UNDEAD);
	g_assert_true(hexer->has_enemy_group);
	g_assert_cmpint(lf_formulas_enemy_group(hexer), ==, LF_ENEMY_GROUP_NONE);
	/* a class file without the column keeps the classic rule */
	g_assert_false(druid->has_enemy_group);
	g_assert_cmpint(lf_formulas_enemy_group(druid), ==, LF_ENEMY_GROUP_NONE);

	/* --- Language: an empty cell is none (never talked down) --- */
	g_assert_cmpint(lf_enemy_ai_get_definition_language(goblin), ==, LF_SKILL_ORCISH);
	g_assert_cmpint(lf_enemy_ai_get_definition_language(shade), ==, LF_SKILL_NONE);
	g_assert_cmpint(lf_enemy_ai_get_definition_language(hexer), ==, LF_SKILL_NONE);
	/* the rider's Streetwise where the classic id rule says Etiquette */
	g_assert_cmpint(lf_enemy_ai_get_language_skill(LF_TEST_PACKS_RIDER), ==, LF_SKILL_ETIQUETTE);
	g_assert_cmpint(lf_enemy_ai_get_definition_language(rider), ==, LF_SKILL_STREETWISE);
	g_assert_cmpint(lf_enemy_ai_get_definition_language(sentry), ==, LF_SKILL_ETIQUETTE);

	/* --- Spellbook: ids, a classic monster's list, the class sets --- */
	g_assert_true(hexer->has_spellbook);
	g_assert_false(hexer->spellbook_class);
	g_assert_cmpuint(hexer->n_spellbook, ==, 3);
	g_assert_cmpint(hexer->spellbook[0], ==, 500);
	g_assert_cmpint(hexer->spellbook[1], ==, 14);    /* the fire daedra's list */
	g_assert_cmpint(hexer->spellbook[2], ==, 25);
	g_assert_true(druid->has_spellbook);
	g_assert_true(druid->spellbook_class);
	g_assert_false(goblin->has_spellbook);

	/* --- OnHit: known codes kept, an unknown one is nothing --- */
	g_assert_cmpint(goblin->on_hit, ==, 1);
	g_assert_cmpint(shade->on_hit, ==, 3);
	g_assert_cmpint(hexer->on_hit, ==, 10);
	g_assert_cmpint(regrower->on_hit, ==, 0);

	/* --- NoBlood: the classic bloodless splash --- */
	g_assert_true(shade->no_blood);
	g_assert_cmpint(shade->blood_index, ==, 2);
	g_assert_cmpint(lf_combat_feel_impact_for_blood(shade->blood_index), ==, LF_IMPACT_KIND_SPARKS);
	g_assert_false(goblin->no_blood);
	g_assert_cmpint(goblin->blood_index, ==, 0);

	/* --- Affinity Skeletal: undead with the skeletal warrior's rule --- */
	g_assert_true(shade->skeletal);
	g_assert_cmpint(shade->affinity, ==, LF_MOBILE_AFFINITY_UNDEAD);

	/* --- EquipmentTable: only with Roleplay & Realism's realistic
	 * equipment (not ported); every enemy armed as itself --- */
	g_assert_cmpint(lf_mobile_enemy_get_equipment_id(druid), ==, LF_TEST_PACKS_CLASS);
	g_assert_cmpint(lf_mobile_enemy_get_equipment_id(rider), ==, LF_TEST_PACKS_RIDER);
	g_assert_cmpint(lf_mobile_enemy_get_equipment_id(sentry), ==, LF_TEST_PACKS_SENTRY);
	g_assert_cmpint(lf_mobile_enemy_get_equipment_id(goblin), ==, LF_TEST_PACKS_MONSTER);

	/* --- the attack chances: given (40), else the pack's 50 and 25 --- */
	g_assert_cmpint(goblin->attack_chances[1], ==, 40);
	g_assert_cmpuint(regrower->n_attack_frames[1], ==, 3);
	g_assert_cmpint(regrower->attack_chances[1], ==, 50);
	g_assert_cmpuint(regrower->n_attack_frames[2], ==, 3);
	g_assert_cmpint(regrower->attack_chances[2], ==, 25);
	g_assert_cmpint(shade->attack_chances[1], ==, 0);

	/* --- NoShadow --- */
	g_assert_true(shade->no_shadow);
	g_assert_false(goblin->no_shadow);

	/* --- the corpse prefab --- */
	g_assert_cmpfloat_with_epsilon(regrower->respawn_seconds, 2.0f, 1e-6);
	g_assert_cmpint(regrower->ash_texture_archive, ==, LF_TEST_PACKS_MONSTER_TEX);
	g_assert_cmpint(regrower->ash_texture_record, ==, 18);
	g_assert_cmpfloat(goblin->respawn_seconds, ==, 0.0f);

	/* --- the report: rows that set each column, applied --- */
	assert_report(catalog, "Group", 4, 3);
	assert_report(catalog, "Language", 6, 5);
	assert_report(catalog, "Spellbook", 2, 1);
	assert_report(catalog, "OnHit", 4, 3);
	assert_report(catalog, "NoBlood", 1, 1);
	assert_report(catalog, "EquipmentTable", 3, 0);
	assert_report(catalog, "corpse-prefab", 1, 1);
	assert_report(catalog, "setting:DisableTrollRespawn", 1, 1);
	g_assert_false(lf_enemy_expansion_get_column_report(catalog, "NoSuchColumn", NULL, NULL));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* SpellRecords.json merged over the standard spells */
static void
test_spell_records(void)
{
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfEffectBundleSettings) leech = NULL;
	g_autoptr(LfEffectBundleSettings) odd = NULL;
	g_autoptr(LfEffectBundleSettings) renamed = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	guint loaded;
	guint skipped;

	registry = lf_effect_registry_new_builtin();
	dir = loose_pack();
	path = g_build_filename(dir, "SpellRecords.json", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));

	/* --- three castable, three skipped (502 has nothing implemented) --- */
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*spell 501 (!Test Odd): effect 99/3 is "
	                      "not implemented*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*spell 502 (!Test Nothing): effect 98/0*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*spell 502 (!Test Nothing) cannot be cast*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*entry 4 is not an object*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*entry 5 has no spell index*");
	g_assert_true(lf_effect_registry_merge_spell_records(registry, text, -1, "test", &loaded,
	                                                     &skipped, &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(loaded, ==, 3);
	g_assert_cmpuint(skipped, ==, 3);
	g_assert_cmpuint(lf_effect_registry_get_mod_spell_count(registry), ==, 4);

	/* --- a custom spell as a castable bundle; the unknown slot left out --- */
	leech = lf_effect_registry_classic_spell_settings(registry, 500, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(leech->name, ==, "!Test Leech");
	g_assert_cmpuint(leech->effects->len, ==, 1);
	g_assert_cmpint(leech->target, ==, LF_EFFECT_TARGET_TOUCH);
	odd = lf_effect_registry_classic_spell_settings(registry, 501, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(odd->effects->len, ==, 1);
	g_assert_null(lf_effect_registry_classic_spell_settings(registry, 502, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a later merge keeps what it does not give; another SPELLS.STD
	 * keeps the mods' records --- */
	g_assert_true(lf_effect_registry_merge_spell_records(registry,
		"[ { \"index\": 500, \"spellName\": \"!Renamed\" } ]", -1, NULL, &loaded, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(loaded, ==, 1);
	lf_effect_registry_set_standard_spells(registry, NULL);
	renamed = lf_effect_registry_classic_spell_settings(registry, 500, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(renamed->name, ==, "!Renamed");
	g_assert_cmpuint(renamed->effects->len, ==, 1);

	/* --- broken files: nothing merged --- */
	g_assert_false(lf_effect_registry_merge_spell_records(registry, "[ { \"index\": ", -1, NULL, NULL,
	                                                      NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_effect_registry_merge_spell_records(registry, "{ \"index\": 9 }", -1, NULL, NULL,
	                                                      NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_effect_registry_get_mod_spell_count(registry), ==, 4);
	lf_td_rm_rf(dir);
}

/* the ready spell's name of @enemy, NULL for none */
static const gchar *
ready_spell(LfEnemy *enemy)
{
	LfEffectBundle *bundle;

	bundle = lf_effect_manager_get_ready_spell(lf_entity_get_effects(LF_ENTITY(enemy)));
	return bundle != NULL ? lf_effect_bundle_get_settings(bundle)->name : NULL;
}

/* OnHit: a disease at its chance, the spiders' paralysis, a custom spell */
static void
test_on_hit(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *dir = NULL;
	LfEntity *player;
	LfEnemy *goblin;
	LfEnemy *shade;
	LfEnemy *hexer;
	LfEnemy *regrower;
	guint infections;
	guint i;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	player = LF_ENTITY(lf_session_get_player(session));
	goblin = spawn_at(session, LF_TEST_PACKS_MONSTER, 1.0f, 0.0f);
	shade = spawn_at(session, LF_TEST_PACKS_SHADE, -1.0f, 0.0f);
	hexer = spawn_at(session, LF_TEST_PACKS_HEXER, 0.0f, 1.0f);
	regrower = spawn_at(session, LF_TEST_PACKS_REGROWER, 0.0f, -1.0f);
	/* run-time spawns: their load ids are in the dynamic range, negative
	 * as the damage hook's gint64, and the on-hit rules still apply */
	g_assert_cmpint((gint64)lf_entity_get_load_id(LF_ENTITY(goblin)), <, 0);

	/* --- code 1: the rat's disease, 5 % of the blows that land (less
	 * the player's saving throw; a level 1 player is never infected) --- */
	lf_entity_set_level(player, 5);
	infections = 0;
	for (i = 0; i < 2000; i++) {
		guint before;

		lf_entity_set_health(player, lf_entity_get_max_health(player));
		before = lf_effect_manager_get_bundle_count(lf_entity_get_effects(player));
		lf_entity_damage(player, 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(goblin));
		if (lf_effect_manager_get_bundle_count(lf_entity_get_effects(player)) > before) {
			infections++;
			lf_effect_manager_clear(lf_entity_get_effects(player));
		lf_entity_set_magicka(LF_ENTITY(hexer), lf_entity_get_max_magicka(LF_ENTITY(hexer)));
		}
	}
	g_test_message("code 1: %u infections in 2000 blows", infections);
	g_assert_cmpuint(infections, >=, 25);
	g_assert_cmpuint(infections, <=, 170);

	/* --- code 3: the spiders' paralysis readied (spell 66) --- */
	g_assert_null(ready_spell(shade));
	lf_entity_set_health(player, lf_entity_get_max_health(player));
	lf_entity_damage(player, 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(shade));
	g_assert_cmpstr(ready_spell(shade), ==, "Test Spider Touch");

	/* --- code 10: the pack's own spell 500 --- */
	lf_entity_damage(player, 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(hexer));
	g_assert_cmpstr(ready_spell(hexer), ==, "!Test Leech");

	/* --- an unknown code: the blow does nothing more; a spell's blow
	 * is no hit --- */
	lf_entity_damage(player, 1, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(regrower));
	g_assert_null(ready_spell(regrower));
	lf_entity_damage(player, 1, LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(goblin));
	g_assert_null(ready_spell(goblin));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* counts the session's "Save versus spell made." lines */
static void
on_save_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	if (g_strcmp0(text, "Save versus spell made.") == 0)
		(*(guint *)user_data)++;
}

/* Spellbook: the enemy learns the pack's spell and casts it */
static void
test_spellbook_casts(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellbook *book;
	LfEntity *player;
	LfEnemy *hexer;
	gfloat at[3];
	gint health;
	guint saves;
	guint casts;
	guint i;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	player = LF_ENTITY(lf_session_get_player(session));
	g_assert_cmpuint(lf_effect_registry_get_mod_spell_count(
		lf_magic_get_registry(lf_session_get_magic(session))), ==, 4);
	hexer = spawn_at(session, LF_TEST_PACKS_HEXER, 1.0f, 0.0f);

	/* the custom spell learnt (the session hands spells out with the
	 * starting equipment, which the synthetic world without FALL.EXE has
	 * not: assigned here as the spawn would); the fire daedra's ids need
	 * SPELLS.STD */
	if (lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(hexer))) == 0)
		g_assert_true(lf_enemy_spells_assign(hexer, lf_session_get_magic(session), &error));
	g_assert_no_error(error);
	book = lf_entity_get_spellbook(LF_ENTITY(hexer));
	g_assert_cmpuint(lf_spellbook_get_count(book), ==, 1);
	g_assert_cmpstr(lf_spellbook_get_spell(book, 0)->name, ==, "!Test Leech");
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(hexer)), >, 0);

	/* within touch range, aimed at its target, it casts it: the leech
	 * takes health */
	lf_enemy_ai_set_target(lf_enemy_get_ai(hexer), player);
	/* a weak will saves seldom against spells */
	lf_entity_set_permanent_attribute(player, LF_ATTRIBUTE_WILLPOWER, 1);
	lf_entity_set_permanent_attribute(player, LF_ATTRIBUTE_LUCK, 1);
	health = lf_entity_get_health(player);
	casts = 0;
	/* the spell reaches the player: the leech takes health, or the
	 * player saves against it; a cast is tried again until it took */
	saves = 0;
	g_signal_connect(session, "message", G_CALLBACK(on_save_message), &saves);
	for (i = 0; i < 40 && lf_entity_get_health(player) >= health; i++) {
		guint k;

		lf_effect_manager_clear(lf_entity_get_effects(player));
		/* back within touch reach (its brain moves it between tries) */
		lf_entity_get_position(player, at);
		at[0] += 1.0f;
		lf_entity_set_position(LF_ENTITY(hexer), at);
		if (lf_enemy_spells_try_cast(hexer, session, player, &error))
			casts++;
		g_assert_no_error(error);
		for (k = 0; k < 10; k++)
			lf_session_step(session, 1.0 / 30.0);
	}
	g_test_message("the leech: %u casts, %u saved against, health %d -> %d", casts, saves, health,
	               lf_entity_get_health(player));
	g_signal_handlers_disconnect_by_func(session, (gpointer)on_save_message, &saves);
	g_assert_cmpuint(casts, >, 0);
	g_assert_true(lf_entity_get_health(player) < health || saves > 0);

	/* a pack class with "Class" learns no ids of its own here */
	g_assert_true(lf_enemy_catalog_lookup(lf_session_get_enemies(session),
	                                      LF_TEST_PACKS_CLASS)->spellbook_class);
	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* NoBlood, EquipmentTable, Language and the corpses that get back up   */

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

/* an axis-aligned box of twelve triangles */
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

#define ROOM_X (8000.0f)
#define ROOM_Y (80.0f)
#define ROOM_Z (8000.0f)

static void
place(
	LfEntity *entity,
	gfloat    x,
	gfloat    y,
	gfloat    z
){
	gfloat feet[3];

	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(entity, feet);
}

/* the decals one blow at @enemy (in the room) leaves; their kinds counted */
static void
blow_marks(
	LfSession *session,
	LfEnemy   *enemy,
	guint     *out_blood,
	guint     *out_other
){
	g_autoptr(LfDecals) decals = NULL;
	guint i;

	decals = lf_decals_new(lf_session_get_config(session));
	lf_decals_attach(decals, session);
	place(LF_ENTITY(enemy), ROOM_X, ROOM_Y, ROOM_Z);
	lf_entity_set_max_health(LF_ENTITY(enemy), 500);
	lf_entity_set_health(LF_ENTITY(enemy), 500);
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(enemy), 30, LF_DAMAGE_SOURCE_MELEE,
	                                 LF_ENTITY(lf_session_get_player(session))), ==, 30);
	*out_blood = 0;
	*out_other = 0;
	for (i = 0; i < lf_decals_get_count(decals); i++) {
		LfDecal decal;

		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		if (decal.kind == (gint)LF_IMPACT_KIND_BLOOD)
			(*out_blood)++;
		else
			(*out_other)++;
	}
	lf_decals_attach(decals, NULL);
}

/* NoBlood: the bloodless splash's marks, no blood and no blood fall */
static void
test_no_blood(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	LfEnemy *goblin;
	LfEnemy *shade;
	gfloat origin[3];
	guint blood;
	guint other;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	geometry = lf_collision_geometry_new();
	room(geometry, -8.0f, -8.0f, 8.0f, 8.0f, 4.0f);
	origin[0] = ROOM_X;
	origin[1] = ROOM_Y;
	origin[2] = ROOM_Z;
	g_assert_cmpuint(lf_collision_world_add_static(lf_world_get_collision(lf_session_get_world(session)),
	                                               geometry, origin, &error), >, 0);
	g_assert_no_error(error);
	g_object_set(lf_session_get_config(session), "video-blood-decals", TRUE, "video-blood-fall", TRUE,
	             "combat-impact-sprays", FALSE, NULL);

	goblin = spawn_at(session, LF_TEST_PACKS_MONSTER, 1.0f, 0.0f);
	shade = spawn_at(session, LF_TEST_PACKS_SHADE, -1.0f, 0.0f);
	blow_marks(session, goblin, &blood, &other);
	g_assert_cmpuint(blood, >, 0);
	blow_marks(session, shade, &blood, &other);
	g_assert_cmpuint(blood, ==, 0);
	g_assert_cmpuint(other, >, 0);

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* the weapons' highest material in @items, -1 for none */
static gint
best_weapon(LfItemCollection *items)
{
	gint best;
	guint i;

	best = -1;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_is_weapon(item))
			best = MAX(best, lf_item_get_material(item));
	}
	return best;
}

/*
 * EquipmentTable is the pack's only with Roleplay & Realism's realistic
 * equipment, not ported: the sentry ("Guard") is armed by the stock
 * rules of its own id, not as the city watch (whose metal is rolled
 * for level 1).
 */
static void
test_equipment_table(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMobileEnemy) sentry = NULL;
	g_autoptr(LfMobileEnemy) watch = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	gint watch_total;
	gint sentry_total;
	guint seed;

	templates = lf_ti_template_table();
	generator = lf_ti_loot_generator(templates);
	dir = loose_pack();
	root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	vfs = lf_vfs_new(root);
	lf_vfs_add_overlay(vfs, dir, "test");
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_expansion_load(catalog, vfs, lf_tables_get_default()), ==, 7);

	/* the sentry, and the same row as the city watch */
	sentry = lf_mobile_enemy_copy(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_SENTRY));
	g_assert_cmpint(lf_mobile_enemy_get_equipment_id(sentry), ==, LF_TEST_PACKS_SENTRY);
	g_free(sentry->loot_table_key);
	sentry->loot_table_key = g_strdup("");
	sentry->map_chance = 0;
	watch = lf_mobile_enemy_copy(sentry);
	watch->id = 146;

	watch_total = 0;
	sentry_total = 0;
	for (seed = 1; seed <= 40; seed++) {
		g_autoptr(LfItemCollection) a = NULL;
		g_autoptr(LfItemCollection) b = NULL;
		g_autoptr(LfRandom) ra = NULL;
		g_autoptr(LfRandom) rb = NULL;

		a = lf_item_collection_new();
		b = lf_item_collection_new();
		ra = lf_random_new(seed);
		rb = lf_random_new(seed);
		lf_loot_generator_generate_for_definition(generator, sentry, LF_ENTITY_KIND_CLASS, 30, ra, TRUE,
		                                          a);
		lf_loot_generator_generate_for_definition(generator, watch, LF_ENTITY_KIND_CLASS, 30, rb, TRUE, b);
		g_assert_cmpuint(lf_item_collection_get_count(a), >, 0);
		sentry_total += MAX(best_weapon(a), 0);
		watch_total += MAX(best_weapon(b), 0);
	}
	/* as itself, a level 30 class finds better metal than the watch */
	g_test_message("weapon materials over 40 rolls: the sentry %d, as the city watch %d", sentry_total,
	               watch_total);
	g_assert_cmpint(watch_total, <, sentry_total);
	lf_td_rm_rf(dir);
	g_rmdir(root);
}

/*
 * talked_down:
 * Twelve enemies of @mobile_id in a ring round an unarmed speaker of
 * Orcish (skill 100, Personality 100) in a closed room; how many are
 * no longer hostile after their first sight of the speaker.
 */
static guint
talked_down(gint mobile_id)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) enemies = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	guint calm;
	guint i;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	random = lf_random_new(77);
	dir = loose_pack();
	root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	vfs = lf_vfs_new(root);
	lf_vfs_add_overlay(vfs, dir, "test");
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_expansion_load(catalog, vfs, lf_tables_get_default()), ==, 7);
	manager = lf_entity_manager_new(config, hooks, NULL, catalog, random);

	/* --- an unarmed speaker of Orcish --- */
	player = lf_player_new("Speaker", NULL);
	lf_entity_set_hook_bus(LF_ENTITY(player), hooks);
	lf_player_set_weapon_ready(player, FALSE);
	lf_entity_set_skill(LF_ENTITY(player), LF_SKILL_ORCISH, 100);
	lf_entity_set_permanent_attribute(LF_ENTITY(player), LF_ATTRIBUTE_PERSONALITY, 100);
	lf_entity_manager_set_player(manager, player);
	place(LF_ENTITY(player), 0.0f, 0.0f, 0.0f);
	geometry = lf_collision_geometry_new();
	room(geometry, -12.0f, -12.0f, 12.0f, 12.0f, 4.0f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, geometry, &error));
	g_assert_no_error(error);
	lf_entity_manager_set_collision_world(manager, collision);

	/* --- the ring, facing in, then a few seconds --- */
	enemies = g_ptr_array_new();
	for (i = 0; i < 12; i++) {
		gfloat feet[3];
		gfloat angle;
		LfEnemy *enemy;

		angle = (gfloat)i * 2.0f * (gfloat)G_PI / 12.0f;
		feet[0] = 4.0f * cosf(angle);
		feet[1] = 0.0f;
		feet[2] = 4.0f * sinf(angle);
		enemy = lf_entity_manager_spawn_enemy(manager, mobile_id, feet, &error);
		g_assert_no_error(error);
		g_ptr_array_add(enemies, enemy);
	}
	for (i = 0; i < 300; i++)
		lf_entity_manager_update(manager, 1.0f / 30.0f);

	calm = 0;
	for (i = 0; i < enemies->len; i++)
		if (!lf_enemy_is_hostile(LF_ENEMY(g_ptr_array_index(enemies, i))))
			calm++;
	g_clear_object(&manager);
	lf_td_rm_rf(dir);
	g_rmdir(root);
	return calm;
}

/* Language: a speaker of the pack's language talks its enemies down */
static void
test_language_pacifies(void)
{
	guint goblins;
	guint shades;

	goblins = talked_down(LF_TEST_PACKS_MONSTER);
	shades = talked_down(LF_TEST_PACKS_SHADE);
	g_test_message("pacified: %u of 12 goblins (Orcish), %u of 12 shades (no language)", goblins,
	               shades);
	g_assert_cmpuint(goblins, >, 0);
	g_assert_cmpuint(shades, ==, 0);
}

static void
on_session_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_string_append_printf((GString *)user_data, "%s\n", text);
}

/* steps @session for @seconds */
static void
run_for(
	LfSession *session,
	gdouble    seconds
){
	gdouble t;

	for (t = 0.0; t < seconds; t += 0.1)
		lf_session_step(session, 0.1);
}

/* a living enemy of @mobile_id in @entities, NULL without one */
static LfEnemy *
find_living(
	LfEntityManager *entities,
	gint             mobile_id
){
	guint i;

	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
		    lf_enemy_get_mobile_id(LF_ENEMY(entity)) == mobile_id)
			return LF_ENEMY(entity);
	}
	return NULL;
}

/* a spell of one Damage Health effect of @magnitude, cast by @caster */
static LfEffectBundle *
harm_spell(
	LfEntity *caster,
	gint      magnitude
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	LfEffectSettings settings;

	lf_effect_settings_init_default(&settings);
	lf_effect_settings_set_magnitude(&settings, magnitude, magnitude, 0, 0, 1);
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_AREA_AT_RANGE,
	                                      LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(spell, "Test Harm");
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_DAMAGE_HEALTH, &settings);
	return lf_effect_bundle_new(spell, caster);
}

/* whether @list holds @entity */
static gboolean
holds(
	GPtrArray *list,
	gpointer   entity
){
	return g_ptr_array_find(list, entity, NULL);
}

/*
 * The corpse prefab (Daggerfall Enemy Expansion's troll): the body is
 * no loot, one point that only spells strike; after its time a new
 * enemy rises in its place; struck while it waits it burns to ash and
 * stays down.  The time left is saved.
 */
static void
test_corpse_gets_up(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GString) messages = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) burnt_state = NULL;
	g_autoptr(LfEnemy) copy = NULL;
	g_autoptr(LfEnemy) burnt_copy = NULL;
	g_autoptr(LfEnemy) first = NULL;
	g_autoptr(LfEffectBundle) blade_proof = NULL;
	g_autoptr(GPtrArray) targets = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	LfEntityManager *entities;
	LfEnemy *regrower;
	LfEnemy *risen;
	LfEntity *player;
	gfloat at[3];
	guint64 load_id;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	player = LF_ENTITY(lf_session_get_player(session));
	entities = lf_session_get_entities(session);
	messages = g_string_new(NULL);
	g_signal_connect(session, "message", G_CALLBACK(on_session_message), messages);
	g_object_set(lf_session_get_config(session), "debug-god-mode", TRUE, NULL);
	regrower = spawn_at(session, LF_TEST_PACKS_REGROWER, 2.0f, 0.0f);
	first = (LfEnemy *)g_object_ref(regrower);
	load_id = lf_entity_get_load_id(LF_ENTITY(regrower));

	/* --- a blade's kill: the corpse at once, no loot, its wait --- */
	lf_entity_damage(LF_ENTITY(regrower), 10000, LF_DAMAGE_SOURCE_MELEE, player);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(regrower)));
	g_assert_null(lf_enemy_get_corpse(regrower));
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(regrower)), ==, 1);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_respawn_left(regrower), 2.0, 1e-6);
	g_assert_true(lf_mobile_billboard_is_corpse(lf_enemy_get_billboard(regrower)));

	/* --- weapons pass it by; spells find it --- */
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(regrower), 50, LF_DAMAGE_SOURCE_MELEE, player), ==, 0);
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(regrower)), ==, 1);
	lf_entity_get_position(LF_ENTITY(regrower), at);
	targets = lf_casting_area_targets(session, at, 3.0f, player);
	g_assert_true(holds(targets, regrower));

	/* --- half its wait; the time left rides its record --- */
	run_for(session, 1.0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(regrower)));
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_respawn_left(regrower), 1.0, 0.15);
	state = lf_entity_save_state(LF_ENTITY(regrower));
	copy = lf_enemy_new(lf_session_get_enemies(session), LF_TEST_PACKS_REGROWER,
	                    LF_MOBILE_GENDER_MALE, 1, lf_session_get_random(session), &error);
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_enemy_get_respawn_left(copy), <, 0.0);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(copy), state, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_respawn_left(copy), lf_enemy_get_respawn_left(regrower),
	                               1e-9);

	/* --- the wait over: a new one stands there, the corpse is gone --- */
	run_for(session, 1.5);
	g_assert_null(lf_entity_manager_find(entities, load_id));
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(first)), ==, 0);
	risen = find_living(entities, LF_TEST_PACKS_REGROWER);
	g_assert_nonnull(risen);
	g_assert_true(risen != first);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(risen)), ==, lf_entity_get_max_health(LF_ENTITY(risen)));
	g_assert_nonnull(strstr(messages->str, "The Test Regrower has recovered from its injuries."));

	/* --- struck by a spell while it waits: ash, and down for good --- */
	lf_entity_damage(LF_ENTITY(risen), 10000, LF_DAMAGE_SOURCE_MELEE, player);
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(risen)), ==, 1);
	blade_proof = harm_spell(player, 5);
	(void)lf_effect_manager_assign_bundle(lf_entity_get_effects(LF_ENTITY(risen)), blade_proof,
	                                      LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(risen)), ==, 0);
	run_for(session, 0.3);
	g_assert_true(lf_enemy_is_burnt(risen));
	g_assert_cmpfloat(lf_enemy_get_respawn_left(risen), <, 0.0);
	g_assert_cmpint(front_record(lf_enemy_get_billboard(risen), NULL), ==, 18);
	g_assert_nonnull(strstr(messages->str, "Test Regrower just died."));
	run_for(session, 4.0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(risen)));
	g_assert_null(find_living(entities, LF_TEST_PACKS_REGROWER));

	/* --- the burnt flag rides the enemy's record --- */
	burnt_state = lf_entity_save_state(LF_ENTITY(risen));
	burnt_copy = lf_enemy_new(lf_session_get_enemies(session), LF_TEST_PACKS_REGROWER,
	                          LF_MOBILE_GENDER_MALE, 1, lf_session_get_random(session), &error);
	g_assert_no_error(error);
	g_assert_false(lf_enemy_is_burnt(burnt_copy));
	g_assert_true(lf_entity_restore_state(LF_ENTITY(burnt_copy), burnt_state, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_enemy_is_burnt(burnt_copy));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/*
 * A corpse restored with the time it had left (a save) waits only that
 * long; a record without the key (an older save) waits the whole time.
 */
static void
test_corpse_restored_wait(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	LfEntityManager *entities;
	LfEnemy *regrower;
	LfEntity *player;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	player = LF_ENTITY(lf_session_get_player(session));
	entities = lf_session_get_entities(session);
	g_object_set(lf_session_get_config(session), "debug-god-mode", TRUE, NULL);
	regrower = spawn_at(session, LF_TEST_PACKS_REGROWER, 2.0f, 0.0f);
	lf_entity_damage(LF_ENTITY(regrower), 10000, LF_DAMAGE_SOURCE_MELEE, player);
	run_for(session, 1.5);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_respawn_left(regrower), 0.5, 0.15);

	/* --- the whole space saved and restored: the half second left --- */
	state = lf_entity_manager_save_state(entities);
	g_assert_true(lf_entity_manager_restore_state(entities, state, NULL, &error));
	g_assert_no_error(error);
	regrower = NULL;
	run_for(session, 0.3);
	g_assert_null(find_living(entities, LF_TEST_PACKS_REGROWER));
	run_for(session, 0.6);
	g_assert_nonnull(find_living(entities, LF_TEST_PACKS_REGROWER));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* the pack's DisableTrollRespawn = true keeps the corpses down */
static void
test_respawn_setting(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;

	dir = loose_pack();
	lf_test_packs_enemy_write_settings(dir, TRUE);
	root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	vfs = lf_vfs_new(root);
	lf_vfs_add_overlay(vfs, dir, "test");
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	lf_enemy_expansion_load(catalog, vfs, lf_tables_get_default());
	/* dfmod-settings: the catalog keeps the pack's time; the setting is
	 * asked when a corpse would rise (test_respawn_setting_live) */
	g_assert_cmpfloat_with_epsilon(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_REGROWER)->respawn_seconds,
	                               2.0f, 1e-6);
	assert_report(catalog, "setting:DisableTrollRespawn", 1, 1);
	lf_td_rm_rf(dir);
	g_rmdir(root);
}

/*
 * dfmod-settings: the bundle's DisableTrollRespawn as the player sets it
 * in the settings store applies at once: on, a corpse stays down past its
 * time; off again, it joins the wait and gets back up.
 */
static void
test_respawn_setting_live(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LfEnemy *regrower;
	LfEntity *player;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-expansion-live-XXXXXX", &error);
	g_assert_no_error(error);
	path = write_bundle(dir, "testenemies.dfmod");
	mod = lf_dfmod_new_from_file(path, &error);
	g_assert_no_error(error);
	store = lf_mod_settings_new();
	lf_dfmod_set_settings_store(mod, store);
	g_assert_true(lf_mod_settings_has_mod(store, "dfmod:testenemies"));
	lf_vfs_add_source(world.vfs, LF_VFS_SOURCE(mod), "dfmod:testenemies");
	g_object_set(world.config, "foes-expansion", TRUE, "foes-expansion-path", "", "debug-seed", 1, NULL);
	session = open_or_fail(&world, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_object_set(lf_session_get_config(session), "debug-god-mode", TRUE, NULL);
	player = LF_ENTITY(lf_session_get_player(session));
	regrower = spawn_at(session, LF_TEST_PACKS_REGROWER, 2.0f, 0.0f);

	/* --- switched on: down past its two seconds --- */
	g_assert_true(lf_dfmod_set_setting(mod, "Cheat", "DisableTrollRespawn", g_variant_new_boolean(TRUE), &error));
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(regrower), 10000, LF_DAMAGE_SOURCE_MELEE, player);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(regrower)));
	run_for(session, 4.0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(regrower)));
	g_assert_null(find_living(lf_session_get_entities(session), LF_TEST_PACKS_REGROWER));
	/* the wait stands still; the corpse is still a corpse spells strike */
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_respawn_left(regrower), 2.0, 1e-6);
	g_assert_cmpint(lf_entity_get_corpse_health(LF_ENTITY(regrower)), ==, 1);

	/* --- switched off again: it waits its time and a new one rises --- */
	g_assert_true(lf_dfmod_set_setting(mod, "Cheat", "DisableTrollRespawn", g_variant_new_boolean(FALSE), &error));
	g_assert_no_error(error);
	run_for(session, 3.0);
	g_assert_nonnull(find_living(lf_session_get_entities(session), LF_TEST_PACKS_REGROWER));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* Encounter tables: several per index                                  */

/* a catalog extended by the loose pack at @dir (through a private VFS) */
static LfEnemyCatalog *
pack_catalog(
	const gchar *dir,
	LfVfs      **out_vfs,
	gchar      **out_root
){
	g_autoptr(GError) error = NULL;
	LfEnemyCatalog *catalog;

	*out_root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	*out_vfs = lf_vfs_new(*out_root);
	lf_vfs_add_overlay(*out_vfs, dir, "test");
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_expansion_load(catalog, *out_vfs, lf_tables_get_default()), ==, 7);
	return catalog;
}

/* candidate @candidate of @table is @id in every slot */
static void
assert_candidate_all(
	LfEnemyCatalog *catalog,
	guint           table,
	guint           candidate,
	gint            id
){
	const gint *ids;
	guint n;
	guint i;

	ids = lf_enemy_catalog_get_encounter_candidate(catalog, table, candidate, &n);
	g_assert_nonnull(ids);
	g_assert_cmpuint(n, ==, 20);
	for (i = 0; i < n; i++)
		g_assert_cmpint(ids[i], ==, id);
}

/* candidate @candidate of @table is the classic list */
static void
assert_candidate_classic(
	LfEnemyCatalog *catalog,
	guint           table,
	guint           candidate
){
	const gint *ids;
	const gint *classic;
	guint n;
	guint m;

	ids = lf_enemy_catalog_get_encounter_candidate(catalog, table, candidate, &n);
	classic = lf_enemy_catalog_get_classic_encounters(catalog, table, &m);
	g_assert_nonnull(ids);
	g_assert_nonnull(classic);
	g_assert_cmpuint(n, ==, m);
	g_assert_cmpmem(ids, n * sizeof(gint), classic, m * sizeof(gint));
}

/* the pick the pack makes for a dungeon, computed apart */
static guint
expected_pick(
	guint32 unknown2,
	gint    region,
	guint   count
){
	g_autoptr(LfRandom) classic = NULL;

	classic = lf_random_new(1);
	lf_random_classic_seed(classic, (guint32)(guint16)unknown2 ^ ((guint32)(guint8)region << 8));
	return lf_random_classic_rand(classic) % count;
}

/*
 * DefaultTableReplacement rows sharing an index are all kept, in the
 * order the rows came, the classic list after them unless a row has its
 * "Default" name; a dungeon picks one seeded by its record and region.
 */
static void
test_encounter_candidates(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	gboolean seen[3];
	guint32 u;
	guint i;

	dir = loose_pack();
	catalog = pack_catalog(dir, &vfs, &root);

	/* --- the crypt: one table, the pack's DefaultCrypt in place of the classic --- */
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 0), ==, 1);
	g_assert_cmpint(lf_enemy_catalog_get_selected_encounters(catalog, 0), ==, 0);

	/* --- the natural cave: TestCave, TestTwin, then the classic list --- */
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 6), ==, 3);
	assert_candidate_all(catalog, 6, 0, LF_TEST_PACKS_SHADE);
	assert_candidate_all(catalog, 6, 1, LF_TEST_PACKS_HEXER);
	assert_candidate_classic(catalog, 6, 2);
	g_assert_cmpint(lf_enemy_catalog_get_selected_encounters(catalog, 6), ==, 0);
	g_assert_cmpint(lf_enemy_catalog_get_encounters(catalog, 6, NULL)[0], ==, LF_TEST_PACKS_SHADE);

	/* --- under water, the desert: the pack's then the classic --- */
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 19), ==, 2);
	assert_candidate_all(catalog, 19, 0, LF_TEST_PACKS_HEXER);
	assert_candidate_classic(catalog, 19, 1);
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 20), ==, 2);
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 21), ==, 2);
	assert_candidate_all(catalog, 21, 0, LF_TEST_PACKS_REGROWER);
	assert_candidate_classic(catalog, 21, 1);

	/* --- a table moved by a later row: off 7, onto 8; a short row skipped --- */
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 7), ==, 0);
	g_assert_cmpint(lf_enemy_catalog_get_selected_encounters(catalog, 7), ==, -1);
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 8), ==, 2);
	assert_candidate_all(catalog, 8, 0, LF_TEST_PACKS_CLASS);
	assert_candidate_classic(catalog, 8, 1);

	/* --- the dungeon's pick: the classic stream on its record and region,
	 * the same at every visit, every candidate reachable --- */
	memset(seen, 0, sizeof(seen));
	for (u = 0; u < 64; u++) {
		gint region;
		guint expect;

		region = (gint)(u * 7 % 62);
		expect = expected_pick(u * 977u + 13u, region, 3);
		g_assert_cmpint(lf_enemy_catalog_select_dungeon_encounters(catalog, 6, u * 977u + 13u, region), ==,
		                (gint)expect);
		g_assert_cmpint(lf_enemy_catalog_select_dungeon_encounters(catalog, 6, u * 977u + 13u, region), ==,
		                (gint)expect);
		g_assert_cmpint(lf_enemy_catalog_get_selected_encounters(catalog, 6), ==, (gint)expect);
		seen[expect] = TRUE;
	}
	for (i = 0; i < 3; i++)
		g_assert_true(seen[i]);
	/* Unknown2 counts as an unsigned short: the high bits do not matter */
	g_assert_cmpint(lf_enemy_catalog_select_dungeon_encounters(catalog, 6, 0x12345u, 3), ==,
	                lf_enemy_catalog_select_dungeon_encounters(catalog, 6, 0x2345u, 3));
	g_assert_cmpint(lf_enemy_catalog_select_dungeon_encounters(catalog, 7, 1, 1), ==, -1);

	/* --- the exterior tables: at random among theirs --- */
	random = lf_random_new(5);
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < 40; i++) {
		gint pick;

		pick = lf_enemy_catalog_select_random_encounters(catalog, 21, random);
		g_assert_cmpint(pick, >=, 0);
		g_assert_cmpint(pick, <, 2);
		seen[pick] = TRUE;
	}
	g_assert_true(seen[0] && seen[1]);
	g_assert_cmpint(lf_enemy_catalog_select_random_encounters(catalog, 7, random), ==, -1);
	g_assert_false(lf_enemy_catalog_select_encounters(catalog, 21, 2));
	g_assert_false(lf_enemy_catalog_add_encounter_candidate(catalog, 21, (const gint[]){ 9999 }, 1));
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 21), ==, 2);

	lf_td_rm_rf(dir);
	g_rmdir(root);
}

/* emits @point with the int fields @a / @b (NULL names skipped) */
static void
emit_hook(
	LfSession   *session,
	LfHookPoint  point,
	const gchar *a,
	gint64       a_value,
	const gchar *b,
	gint64       b_value
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	if (a != NULL)
		lf_hook_event_set_int(event, a, a_value);
	if (b != NULL)
		lf_hook_event_set_int(event, b, b_value);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

/*
 * Outside, the exterior tables are picked again at random: the
 * climate's day and night ones when the climate changes (and on leaving
 * a location's area), its city-night one on entering an area.
 */
static void
test_climate_repick(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *dir = NULL;
	LfEnemyCatalog *catalog;
	gboolean day[2];
	gboolean city[2];
	guint i;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	catalog = lf_session_get_enemies(session);
	memset(day, 0, sizeof(day));
	memset(city, 0, sizeof(city));
	for (i = 0; i < 40; i++) {
		gint pick;

		/* the desert, then the mountains, so every crossing changes it */
		emit_hook(session, LF_HOOK_MAP_PIXEL_CHANGED, "climate", LF_CLIMATE_DESERT, NULL, 0);
		pick = lf_enemy_catalog_get_selected_encounters(catalog, 21);
		g_assert_cmpint(pick, >=, 0);
		day[pick] = TRUE;
		emit_hook(session, LF_HOOK_LOCATION_ENTER, "map-x", 10, "map-y", 10);
		pick = lf_enemy_catalog_get_selected_encounters(catalog, 20);
		g_assert_cmpint(pick, >=, 0);
		city[pick] = TRUE;
		emit_hook(session, LF_HOOK_MAP_PIXEL_CHANGED, "climate", LF_CLIMATE_MOUNTAIN, NULL, 0);
	}
	g_assert_true(day[0] && day[1]);
	g_assert_true(city[0] && city[1]);

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* Quest foes                                                           */

/*
 * The new enemies join the Daggerfall Unity foes table as
 * "<id>, <Name_with_underscores>", a name the table has keeping its
 * row, so quest texts can name them.
 */
static void
test_quest_foes(void)
{
	static const gchar *const ours[] = { "999, Test_Goblin", NULL };
	static const gchar *const bad[] = { "1, Two, Three", NULL };
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfQuestDfuTables) tables = NULL;
	g_autoptr(LfQuestDfuTables) empty = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	const LfQuestResource *foe;
	guint before;
	gint id;

	tables = lf_tqm_tables();
	g_assert_cmpuint(lf_quest_dfu_tables_add_rows(tables, LF_QUEST_DFU_TABLE_FOES, ours, &error), ==, 1);
	g_assert_no_error(error);
	before = lf_quest_dfu_tables_get_row_count(tables, LF_QUEST_DFU_TABLE_FOES);
	dir = loose_pack();
	catalog = pack_catalog(dir, &vfs, &root);

	/* --- the six added (the wisp was left out), Test_Goblin kept --- */
	g_assert_cmpuint(lf_enemy_expansion_register_quest_foes(catalog, tables), ==, 6);
	g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(tables, LF_QUEST_DFU_TABLE_FOES), ==, before + 6);
	g_assert_true(lf_quest_dfu_tables_lookup(tables, LF_QUEST_DFU_TABLE_FOES, "Test_Hexer", "id", &id));
	g_assert_cmpint(id, ==, LF_TEST_PACKS_HEXER);
	g_assert_true(lf_quest_dfu_tables_lookup(tables, LF_QUEST_DFU_TABLE_FOES, "Test_Sentry", "id", &id));
	g_assert_cmpint(id, ==, LF_TEST_PACKS_SENTRY);
	g_assert_true(lf_quest_dfu_tables_lookup(tables, LF_QUEST_DFU_TABLE_FOES, "Test_Goblin", "id", &id));
	g_assert_cmpint(id, ==, 999);
	g_assert_false(lf_quest_dfu_tables_has(tables, LF_QUEST_DFU_TABLE_FOES, "Test_Wisp"));
	g_assert_cmpuint(lf_enemy_expansion_register_quest_foes(catalog, tables), ==, 0);

	/* --- a quest names a new foe and a classic one --- */
	quest = lf_quest_new_from_dfu_text("Quest: TFOE\nQRC:\nMessage:  1011\nx\n\nQBN:\n"
	                                   "Foe _f_ is Test_Hexer\nFoe _g_ is 2 Rat\n\n\tsay 1011\n",
	                                   tables, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	foe = lf_quest_get_resource(quest, (guint)lf_quest_find_resource(quest, "f"));
	g_assert_nonnull(foe);
	g_assert_cmpint(foe->foe_type, ==, LF_TEST_PACKS_HEXER);

	/* --- rows that do not match the schema add nothing; nor does an
	 * unloaded table --- */
	g_assert_cmpuint(lf_quest_dfu_tables_add_rows(tables, LF_QUEST_DFU_TABLE_FOES, bad, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	empty = lf_quest_dfu_tables_new();
	g_assert_cmpuint(lf_quest_dfu_tables_add_rows(empty, LF_QUEST_DFU_TABLE_FOES, ours, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);

	lf_td_rm_rf(dir);
	g_rmdir(root);
}

/* ------------------------------------------------------------------ */
/* Sprites: emission maps and NoShadow                                  */

/* pixel @x, @y of @image (RGBA8) */
static const guint8 *
pixel_at(
	GrlImage *image,
	gint      x,
	gint      y
){
	const guint8 *pixels;

	pixels = grl_image_get_pixels(image, NULL);
	return pixels + ((gsize)y * (gsize)grl_image_get_width(image) + (gsize)x) * 4;
}

/*
 * A pack's _Emission map: the glow layer is the map's colour at full
 * strength with its brightness as alpha, nothing where the map is black
 * or transparent; a frame without a map has none.
 */
static void
test_sprite_glow(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GrlImage) glow = NULL;
	g_autoptr(GrlImage) none = NULL;
	g_autoptr(GrlImage) broken = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	const guint8 *p;

	dir = loose_pack();
	lf_test_packs_enemy_write_emission(dir);
	root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	vfs = lf_vfs_new(root);
	lf_vfs_add_overlay(vfs, dir, "test");
	assets = lf_assets_new(vfs, NULL);

	glow = lf_assets_load_sprite_glow(assets, LF_TEST_PACKS_MONSTER_TEX, 0, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(glow);
	g_assert_cmpint(grl_image_get_width(glow), ==, 8);
	g_assert_cmpint(grl_image_get_height(glow), ==, 16);
	/* transparent in the map (whatever its colour): nothing */
	p = pixel_at(glow, 3, 1);
	g_assert_cmpuint(p[3], ==, 0);
	/* opaque black: nothing either, the lit sprite shows */
	p = pixel_at(glow, 3, 5);
	g_assert_cmpuint(p[3], ==, 0);
	/* (200, 100, 50): alpha 200, the colour at full strength */
	p = pixel_at(glow, 3, 12);
	g_assert_cmpuint(p[3], ==, 200);
	g_assert_cmpuint(p[0], ==, 255);
	g_assert_cmpuint(p[1], ==, 128);
	g_assert_cmpuint(p[2], ==, 64);

	/* --- a frame without a map; a broken map --- */
	none = lf_assets_load_sprite_glow(assets, LF_TEST_PACKS_MONSTER_TEX, 1, 0, &error);
	g_assert_no_error(error);
	g_assert_null(none);
	lf_test_packs_enemy_write_text(dir, "Textures/1600_2-0_Emission.png", "not a png");
	broken = lf_assets_load_sprite_glow(assets, LF_TEST_PACKS_MONSTER_TEX, 2, 0, &error);
	g_assert_null(broken);
	g_assert_nonnull(error);

	lf_td_rm_rf(dir);
	g_rmdir(root);
}

/* NoShadow: the shade's sprite casts no shadow, the goblin's does */
static void
test_no_shadow(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *dir = NULL;
	LfEnemy *shade;
	LfEnemy *goblin;

	lf_ts_world_setup(&world);
	dir = loose_pack();
	session = pack_session(&world, dir);
	shade = spawn_at(session, LF_TEST_PACKS_SHADE, 2.0f, 0.0f);
	goblin = spawn_at(session, LF_TEST_PACKS_MONSTER, -2.0f, 0.0f);
	g_assert_false(lf_mobile_billboard_casts_shadow(lf_enemy_get_billboard(shade)));
	g_assert_true(lf_mobile_billboard_casts_shadow(lf_enemy_get_billboard(goblin)));

	g_clear_object(&session);
	lf_td_rm_rf(dir);
	lf_ts_world_teardown(&world);
}

/* broken settings, prefab and spell files: logged and skipped, never fatal */
static void
test_malformed_files(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfMagic) magic = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *text = NULL;
	GLogLevelFlags previous;
	guint handler;

	dir = loose_pack();
	lf_test_packs_enemy_write_text(dir, "modsettings.json", "{ \"Sections\": [ ");
	lf_test_packs_enemy_write_text(dir, "1600_19.imported.json", "not json at all");
	lf_test_packs_enemy_write_text(dir, "SpellRecords.json", "[ { \"index\": 500, ");
	root = g_dir_make_tmp("lf-expansion-root-XXXXXX", &error);
	g_assert_no_error(error);
	vfs = lf_vfs_new(root);
	lf_vfs_add_overlay(vfs, dir, "test");
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);

	/* --- the warnings, collected (not fatal) --- */
	previous = g_log_set_always_fatal(G_LOG_FATAL_MASK);
	g_log_set_always_fatal(previous & (GLogLevelFlags)~G_LOG_LEVEL_WARNING);
	captured = g_string_new(NULL);
	handler = g_log_set_handler("Librefall", G_LOG_LEVEL_WARNING | G_LOG_LEVEL_MESSAGE, on_message, NULL);
	g_assert_cmpuint(lf_enemy_expansion_load(catalog, vfs, lf_tables_get_default()), ==, 7);
	config = lf_config_new();
	magic = lf_magic_new(config, NULL, vfs);
	g_log_remove_handler("Librefall", handler);
	g_log_set_always_fatal(previous);
	text = g_string_free(g_steal_pointer(&captured), FALSE);
	g_assert_nonnull(strstr(text, "modsettings.json"));
	g_assert_nonnull(strstr(text, "1600_19.imported.json"));
	g_assert_nonnull(strstr(text, "its spells are skipped"));

	/* --- nothing of them applied; the rest of the pack is --- */
	g_assert_cmpfloat(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_REGROWER)->respawn_seconds, ==, 0.0f);
	g_assert_false(lf_enemy_expansion_get_column_report(catalog, "setting:DisableTrollRespawn", NULL,
	                                                    NULL));
	g_assert_cmpuint(lf_effect_registry_get_mod_spell_count(lf_magic_get_registry(magic)), ==, 0);
	lf_td_rm_rf(dir);
	g_rmdir(root);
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
	g_test_add_func("/enemy-expansion/columns", test_columns);
	g_test_add_func("/enemy-expansion/spell-records", test_spell_records);
	g_test_add_func("/enemy-expansion/on-hit", test_on_hit);
	g_test_add_func("/enemy-expansion/spellbook-casts", test_spellbook_casts);
	g_test_add_func("/enemy-expansion/no-blood", test_no_blood);
	g_test_add_func("/enemy-expansion/equipment-table", test_equipment_table);
	g_test_add_func("/enemy-expansion/language-pacifies", test_language_pacifies);
	g_test_add_func("/enemy-expansion/corpse-gets-up", test_corpse_gets_up);
	g_test_add_func("/enemy-expansion/corpse-restored-wait", test_corpse_restored_wait);
	g_test_add_func("/enemy-expansion/respawn-setting", test_respawn_setting);
	g_test_add_func("/enemy-expansion/respawn-setting-live", test_respawn_setting_live);
	g_test_add_func("/enemy-expansion/encounter-candidates", test_encounter_candidates);
	g_test_add_func("/enemy-expansion/climate-repick", test_climate_repick);
	g_test_add_func("/enemy-expansion/quest-foes", test_quest_foes);
	g_test_add_func("/enemy-expansion/sprite-glow", test_sprite_glow);
	g_test_add_func("/enemy-expansion/no-shadow", test_no_shadow);
	g_test_add_func("/enemy-expansion/malformed-files", test_malformed_files);
	g_test_add_func("/enemy-expansion/no-vendored-art", test_no_vendored_art);

	return g_test_run();
}
