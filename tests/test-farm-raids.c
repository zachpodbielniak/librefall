/*
 * test-farm-raids.c - farm visits, a lost raid's shut doors, the farms save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the option off leaves farms, town raids and the living
 * save alone; a criminal is recruited and a non-criminal defends bandits,
 * orcs or a giant; losing shuts that farm across a save and a second
 * session; winning, leaving a recruiting visit, or dying outside does not;
 * a bad farms record is refused and an old save with the section absent
 * stays classic.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "save/lf-save-migrations-private.h"

#define FARM_REGION "Daggerfall"

static void
emit_farm(
	LfSession   *session,
	const gchar *region,
	gint         x,
	gint         y,
	gint         region_index
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	lf_hook_event_set_string(event, "location-type", "home-farms");
	lf_hook_event_set_string(event, "region-name", region);
	lf_hook_event_set_int(event, "map-x", x);
	lf_hook_event_set_int(event, "map-y", y);
	lf_hook_event_set_int(event, "region-index", region_index);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

static void
emit_point(
	LfSession   *session,
	LfHookPoint  point
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

static LfHookDecision
door_decision(LfSession *session)
{
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_BUILDING_LOCKED);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
	return lf_hook_event_get_decision(event);
}

static LfSession *
open_session(
	LfTsWorld *world,
	gboolean   raids_on
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "living-farm-raids", raids_on, NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
start_game(
	LfSession *session,
	LfConfig  *config
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
}

static void
assert_party(
	LfFarmRaids     *raids,
	LfEntityManager *entities,
	LfFarmVisitKind  kind,
	guint            count,
	gint             mobile,
	gboolean         hostile
){
	guint i;

	g_assert_cmpint((gint)lf_farm_raids_get_last_kind(raids), ==, (gint)kind);
	g_assert_cmpuint(lf_farm_raids_get_member_count(raids), ==, count);
	for (i = 0; i < count; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, lf_farm_raids_get_member(raids, i));
		g_assert_true(LF_IS_ENEMY(entity));
		g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(entity)), ==, mobile);
		if (hostile)
			g_assert_true(lf_enemy_is_hostile(LF_ENEMY(entity)));
		else
			g_assert_false(lf_enemy_is_hostile(LF_ENEMY(entity)));
	}
}

static void
kill_members(
	LfFarmRaids     *raids,
	LfEntityManager *entities
){
	guint n;
	guint i;

	n = lf_farm_raids_get_member_count(raids);
	for (i = 0; i < n; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, lf_farm_raids_get_member(raids, i));
		if (entity != NULL && !lf_entity_is_dead(entity))
			lf_entity_die(entity, NULL);
	}
}

/* drop one 'key': <...> from a save's text, including a trailing comma */
static gboolean
cut_variant_key(
	gchar       *text,
	const gchar *key
){
	gchar *start;
	gchar *p;
	gint depth;

	start = strstr(text, key);
	if (start == NULL)
		return FALSE;
	p = strchr(start, '<');
	if (p == NULL)
		return FALSE;
	depth = 0;
	do {
		if (*p == '<')
			depth++;
		else if (*p == '>')
			depth--;
		p++;
	} while (*p != '\0' && depth > 0);
	if (*p == ',')
		p++;
	memmove(start, p, strlen(p) + 1);
	return TRUE;
}

static void
test_option_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	LfFarmRaids *raids;
	LfEntityManager *entities;
	guint count;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	raids = lf_farm_raids_get_for_session(session);
	g_assert_nonnull(raids);
	g_assert_false(lf_farm_raids_begin(raids, FARM_REGION, 0, 4, 5, FALSE, 0, FALSE));
	entities = lf_session_get_entities(session);
	count = lf_entity_manager_get_count(entities);
	before = lf_living_save_state(lf_living_get_for_session(session));
	emit_farm(session, FARM_REGION, 4, 5, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, count);
	g_assert_cmpuint(lf_farm_raids_get_member_count(raids), ==, 0);
	g_assert_cmpint(door_decision(session), !=, LF_HOOK_DECISION_DENY);
	g_assert_false(lf_living_is_town_plundered(lf_living_get_for_session(session), LF_TS_TOWN_NAME));
	after = lf_living_save_state(lf_living_get_for_session(session));
	g_assert_true(g_variant_equal(before, after));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* the hook path: a criminal meets three thieves who do not fight */
static void
test_recruit(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfFarmRaids *raids;
	LfCrimeSystem *crime;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	crime = lf_session_get_crime(session);
	g_assert_nonnull(crime);
	g_assert_cmpint(lf_crime_system_change_legal_reputation(crime, 0, -10, "crime"), <, 0);
	emit_farm(session, FARM_REGION, 8, 9, 0);
	raids = lf_farm_raids_get_for_session(session);
	assert_party(raids, lf_session_get_entities(session), LF_FARM_VISIT_RECRUIT, 3,
	             LF_FARM_RAID_THIEF, FALSE);
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 8, 9));
	g_assert_cmpint(door_decision(session), !=, LF_HOOK_DECISION_DENY);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* the hook path rolls a hostile party; the direct entry forces each roll */
static void
test_defend_rolls(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfFarmRaids *raids;
	LfEntityManager *entities;
	LfFarmVisitKind kind;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	emit_farm(session, FARM_REGION, 1, 1, 0);
	raids = lf_farm_raids_get_for_session(session);
	entities = lf_session_get_entities(session);
	kind = lf_farm_raids_get_last_kind(raids);
	g_assert_true(kind == LF_FARM_VISIT_BANDITS || kind == LF_FARM_VISIT_ORCS ||
	              kind == LF_FARM_VISIT_GIANT);
	g_assert_cmpuint(lf_farm_raids_get_member_count(raids), >, 0);
	g_assert_true(lf_enemy_is_hostile(LF_ENEMY(lf_entity_manager_find(entities,
	             lf_farm_raids_get_member(raids, 0)))));

	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 2, 1, FALSE, 0, FALSE));
	assert_party(raids, entities, LF_FARM_VISIT_BANDITS, 3, LF_FARM_RAID_THIEF, TRUE);
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 3, 1, FALSE, 1, FALSE));
	assert_party(raids, entities, LF_FARM_VISIT_ORCS, 2, LF_FARM_RAID_ORC, TRUE);
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 4, 1, FALSE, 2, FALSE));
	assert_party(raids, entities, LF_FARM_VISIT_GIANT, 1, LF_FARM_RAID_GIANT, TRUE);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_lost_and_won(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	LfFarmRaids *raids;
	LfEntityManager *entities;
	guint members;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	raids = lf_farm_raids_get_for_session(session);
	entities = lf_session_get_entities(session);
	before = lf_living_save_state(lf_living_get_for_session(session));

	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 10, 20, FALSE, 0, FALSE));
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	g_assert_true(lf_farm_raids_is_destroyed(raids, FARM_REGION, 10, 20));
	g_assert_false(lf_living_is_town_plundered(lf_living_get_for_session(session), LF_TS_TOWN_NAME));
	after = lf_living_save_state(lf_living_get_for_session(session));
	g_assert_true(g_variant_equal(before, after));

	members = lf_entity_manager_get_count(entities);
	g_assert_false(lf_farm_raids_begin(raids, FARM_REGION, 0, 10, 20, FALSE, 0, FALSE));
	g_assert_cmpuint(lf_farm_raids_get_member_count(raids), ==, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, members);
	g_assert_cmpint(door_decision(session), ==, LF_HOOK_DECISION_DENY);

	/* another farm is not shut, and turning the option off opens the doors */
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 11, 20, FALSE, 1, FALSE));
	g_assert_cmpint(door_decision(session), !=, LF_HOOK_DECISION_DENY);
	g_object_set(lf_session_get_config(session), "living-farm-raids", FALSE, NULL);
	g_assert_false(lf_farm_raids_begin(raids, FARM_REGION, 0, 10, 20, FALSE, 0, FALSE));
	g_assert_cmpint(door_decision(session), !=, LF_HOOK_DECISION_DENY);
	g_object_set(lf_session_get_config(session), "living-farm-raids", TRUE, NULL);

	/* a won fight leaves the farm standing */
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 12, 20, FALSE, 2, FALSE));
	kill_members(raids, entities);
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 20));

	/* dying outside, after a recruiting visit, does not shut it */
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 13, 20, TRUE, 0, FALSE));
	assert_party(raids, entities, LF_FARM_VISIT_RECRUIT, 3, LF_FARM_RAID_THIEF, FALSE);
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	emit_point(session, LF_HOOK_PLAYER_DIED);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 13, 20));

	/* dying inside a hostile visit does */
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 14, 20, FALSE, 0, FALSE));
	emit_point(session, LF_HOOK_PLAYER_DIED);
	g_assert_true(lf_farm_raids_is_destroyed(raids, FARM_REGION, 14, 20));
	g_assert_cmpint(door_decision(session), ==, LF_HOOK_DECISION_DENY);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* a flag set with no newcomer in the catalog stays a classic party */
static void
test_expansion_flag_without_sprite(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfFarmRaids *raids;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	raids = lf_farm_raids_get_for_session(session);
	g_assert_null(lf_enemy_catalog_lookup(lf_session_get_enemies(session),
	             lf_enemy_expansion_newcomer_id(lf_session_get_tables(session))));
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 6, 6, FALSE, 0, TRUE));
	assert_party(raids, lf_session_get_entities(session), LF_FARM_VISIT_BANDITS, 3,
	             LF_FARM_RAID_THIEF, TRUE);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* both options on and the sprite present: the last raider is the new id */
static void
test_expansion_member(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *sprite = NULL;
	g_autofree gchar *file = NULL;
	LfFarmRaids *raids;
	LfEntity *last;
	gint nid;
	guint count;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-farm-sprite-XXXXXX", &error);
	g_assert_no_error(error);
	sprite = lf_enemy_expansion_newcomer_sprite(lf_tables_get_default());
	g_assert_nonnull(sprite);
	file = g_build_filename(dir, sprite, NULL);
	g_assert_true(g_file_set_contents(file, "sprite", 6, &error));
	g_object_set(world.config, "living-farm-raids", TRUE, "foes-expansion", TRUE,
	             "foes-expansion-path", dir, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	nid = lf_enemy_expansion_newcomer_id(lf_session_get_tables(session));
	g_assert_nonnull(lf_enemy_catalog_lookup(lf_session_get_enemies(session), nid));
	raids = lf_farm_raids_get_for_session(session);
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 7, 7, FALSE, 0, TRUE));
	count = lf_farm_raids_get_member_count(raids);
	g_assert_cmpuint(count, ==, 3);
	last = lf_entity_manager_find(lf_session_get_entities(session),
	                              lf_farm_raids_get_member(raids, count - 1));
	g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(last)), ==, nid);
	g_assert_true(lf_enemy_is_hostile(LF_ENEMY(last)));
	g_clear_object(&session);
	g_unlink(file);
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

static void
test_save_round_trip(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) kept = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) empty = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	LfFarmRaids *raids;
	LfSaveGame *save;
	GVariantBuilder root;
	const gchar *const kept_names[] = { "kept:1:2", NULL };

	saves = g_build_filename(g_get_user_data_dir(), "farm-raids", NULL);
	g_assert_cmpint(g_mkdir_with_parents(saves, 0700), ==, 0);
	lf_ts_world_setup(&world);
	g_object_set(world.config, "saves-dir", saves, "debug-seed", 7, NULL);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	raids = lf_farm_raids_get_for_session(session);
	g_assert_cmpuint(LF_SAVE_VERSION_FARMS, ==, 1);
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 12, 34, FALSE, 0, FALSE));
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	g_assert_true(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 34));

	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "farmraid", LF_SAVE_KIND_MANUAL, "Farm raid", &error));
	g_assert_no_error(error);
	emit_point(session, LF_HOOK_NEW_GAME);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 34));
	g_assert_true(lf_save_game_load(save, "farmraid", &error));
	g_assert_no_error(error);
	g_assert_true(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 34));

	/* a second session reads the same slot after its own new game cleared it */
	{
		g_autoptr(LfSession) second = NULL;
		g_autoptr(LfNewGameOptions) options = NULL;
		LfFarmRaids *again;

		g_clear_object(&session);
		second = open_session(&world, TRUE);
		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(second, options, &error));
		g_assert_no_error(error);
		again = lf_farm_raids_get_for_session(second);
		g_assert_false(lf_farm_raids_is_destroyed(again, FARM_REGION, 12, 34));
		g_assert_true(lf_save_game_load(lf_session_get_save_game(second), "farmraid", &error));
		g_assert_no_error(error);
		g_assert_true(lf_farm_raids_is_destroyed(again, FARM_REGION, 12, 34));
		g_assert_false(lf_farm_raids_begin(again, FARM_REGION, 0, 12, 34, FALSE, 0, FALSE));
		g_assert_cmpint(door_decision(second), ==, LF_HOOK_DECISION_DENY);
		g_clear_object(&second);
	}

	/* the first session is gone; open once more for the record checks */
	session = open_session(&world, TRUE);
	raids = lf_farm_raids_get_for_session(session);
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "destroyed", g_variant_new_strv(kept_names, 1));
	kept = g_variant_ref_sink(g_variant_builder_end(&root));
	g_assert_true(lf_farm_raids_restore_state(raids, kept, &error));
	g_assert_no_error(error);
	g_assert_true(lf_farm_raids_is_destroyed(raids, "kept", 1, 2));
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "destroyed", g_variant_new_uint32(1));
	bad = g_variant_ref_sink(g_variant_builder_end(&root));
	g_assert_false(lf_farm_raids_restore_state(raids, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_farm_raids_is_destroyed(raids, "kept", 1, 2));
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	empty = g_variant_ref_sink(g_variant_builder_end(&root));
	g_assert_true(lf_farm_raids_restore_state(raids, empty, &error));
	g_assert_no_error(error);
	g_assert_false(lf_farm_raids_is_destroyed(raids, "kept", 1, 2));

	/* an old save: the farms key is not in the file, so the load stays classic */
	start_game(session, world.config);
	g_assert_true(lf_farm_raids_begin(raids, FARM_REGION, 0, 12, 34, FALSE, 0, FALSE));
	emit_point(session, LF_HOOK_LOCATION_EXIT);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(session), "oldfarm",
	                                LF_SAVE_KIND_MANUAL, "Old", &error));
	g_assert_no_error(error);
	path = g_build_filename(lf_save_game_get_directory(lf_session_get_save_game(session)),
	                        "oldfarm.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	/*
	 * The section state is a YAML single-quoted scalar, so the variant
	 * text stores ''farms'': rather than 'farms':. The version map keeps
	 * its own ''farms'': entry; an absent section body is the old save.
	 */
	g_assert_true(cut_variant_key(text, "''farms'':"));
	g_assert_null(strstr(text, "''farms'': <"));
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	emit_point(session, LF_HOOK_NEW_GAME);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 34));
	g_assert_true(lf_save_game_load(lf_session_get_save_game(session), "oldfarm", &error));
	g_assert_no_error(error);
	g_assert_false(lf_farm_raids_is_destroyed(raids, FARM_REGION, 12, 34));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/farm-raids/option-off", test_option_off);
	g_test_add_func("/farm-raids/recruit", test_recruit);
	g_test_add_func("/farm-raids/defend", test_defend_rolls);
	g_test_add_func("/farm-raids/lost-and-won", test_lost_and_won);
	g_test_add_func("/farm-raids/expansion-absent", test_expansion_flag_without_sprite);
	g_test_add_func("/farm-raids/expansion-member", test_expansion_member);
	g_test_add_func("/farm-raids/save", test_save_round_trip);

	return g_test_run();
}
