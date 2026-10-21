/*
 * test-courier.c - a press pass, four beats, an issue from a raid
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the option off sells nothing and writes no issue.
 * Buy at the fixture's start city is refused. The sale itself takes 40
 * gold in Daggerfall and puts a Press Pass in the inventory. Main jobs
 * run in order, four of them. Seven side jobs start. An issue names a
 * bandit raid the living world already rolled. Quest sources do not
 * contain the mods' article or book names.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

static const gchar * const SOURCE_FILES[] = {
	"src/society/lf-bards.c",
	"src/quest/lf-little-events.c",
	"src/quest/lf-courier.c",
	"data/tables/bards-quests.yaml",
	"data/tables/little-events.yaml",
	"data/tables/courier.yaml",
	"data/tables/skulduggery.yaml"
};

static const gchar * const BANNED[] = {
	"Black Horse Courier",
	"Bards and Balladeers",
	"Random Little Quests",
	"Skulduggery"
};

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

static LfSession *
open_session(
	LfTsWorld *world,
	gboolean   courier
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config,
	             "quests-courier", courier,
	             "living-farm-raids", TRUE,
	             "debug-fixed-dt", 0.0,
	             NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static gboolean
inventory_has(
	LfEntity    *player,
	const gchar *want
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		g_autofree gchar *name = NULL;

		name = lf_item_get_name(lf_item_collection_get_item(items, i));
		if (g_strcmp0(name, want) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_sources_clean(void)
{
	guint f;
	guint b;

	for (f = 0; f < G_N_ELEMENTS(SOURCE_FILES); f++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		g_autoptr(GError) error = NULL;

		path = g_build_filename(LF_DEV_PROJECT_DIR, SOURCE_FILES[f], NULL);
		g_assert_true(g_file_get_contents(path, &text, NULL, &error));
		g_assert_no_error(error);
		for (b = 0; b < G_N_ELEMENTS(BANNED); b++)
			g_assert_null(strstr(text, BANNED[b]));
	}
}

static void
test_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *issue = NULL;
	LfCourier *courier;
	LfEntity *player;
	gint gold;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	start_game(session, world.config);
	courier = lf_courier_get_for_session(session);
	player = LF_ENTITY(lf_session_get_player(session));
	g_assert_nonnull(courier);
	g_assert_nonnull(player);
	lf_entity_set_gold(player, 200);
	gold = lf_entity_get_gold(player);
	g_assert_false(lf_courier_buy(courier, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_courier_sell_pass(courier, "Daggerfall", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold);
	g_assert_cmpuint(lf_courier_start_main(courier, 0, &error), ==, 0);
	g_assert_nonnull(error);
	g_clear_error(&error);
	issue = lf_courier_compose_issue(courier);
	g_assert_null(issue);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_pass_and_jobs(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *issue = NULL;
	LfCourier *courier;
	LfFarmRaids *raids;
	LfEntity *player;
	LfQuestMachine *machine;
	gint gold;
	gint beat;
	gint side;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	courier = lf_courier_get_for_session(session);
	player = LF_ENTITY(lf_session_get_player(session));
	machine = lf_session_get_quest_machine(session);
	g_assert_nonnull(courier);
	g_assert_nonnull(player);
	lf_entity_set_gold(player, 200);
	gold = lf_entity_get_gold(player);
	g_assert_false(lf_courier_buy(courier, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold);
	g_assert_false(inventory_has(player, "Press Pass"));
	g_assert_false(lf_courier_sell_pass(courier, "sentinel docks", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold);
	g_assert_true(lf_courier_sell_pass(courier, "Daggerfall", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold - LF_COURIER_PASS_PRICE);
	g_assert_true(inventory_has(player, "Press Pass"));

	g_assert_cmpint(lf_courier_side_count(), ==, 7);
	g_assert_cmpuint(lf_courier_start_main(courier, 1, &error), ==, 0);
	g_assert_nonnull(error);
	g_clear_error(&error);
	for (beat = 0; beat < LF_COURIER_MAIN_COUNT; beat++) {
		guint64 uid;

		uid = lf_courier_start_main(courier, beat, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(uid, !=, 0);
	}
	g_assert_cmpuint(lf_courier_start_main(courier, 0, &error), ==, 0);
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "firstsheet"), !=, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "lastedition"), !=, 0);
	for (side = 0; side < lf_courier_side_count(); side++) {
		g_assert_cmpuint(lf_courier_start_side(courier, side, &error), !=, 0);
		g_assert_no_error(error);
	}
	g_assert_cmpuint(lf_courier_start_side(courier, 7, &error), ==, 0);
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpuint(lf_courier_start_side(courier, -1, &error), ==, 0);
	g_assert_nonnull(error);
	g_clear_error(&error);

	raids = lf_farm_raids_get_for_session(session);
	g_assert_nonnull(raids);
	g_assert_true(lf_farm_raids_begin(raids, "Daggerfall", 0, 2, 1, FALSE, 0, FALSE));
	g_assert_cmpint(lf_farm_raids_get_last_kind(raids), ==, LF_FARM_VISIT_BANDITS);
	issue = lf_courier_compose_issue(courier);
	g_assert_nonnull(issue);
	g_assert_nonnull(strstr(issue, "bandits"));
	g_assert_nonnull(strstr(issue, "The City Sheet"));
	g_assert_null(strstr(issue, "Black Horse Courier"));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/courier/sources", test_sources_clean);
	g_test_add_func("/courier/off", test_off);
	g_test_add_func("/courier/pass", test_pass_and_jobs);
	return g_test_run();
}
