/*
 * test-airship.c - a bought airship, a chartered passage, the deck, traffic
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: travel.airships off spends nothing and does not deny
 * fast travel; a shipwright in a major city sells one ship and a second
 * sale does not; a poor purse and Sentinel Docks do not; boarding and a
 * travel-request fly the deck in real time and arrive; a charter is not
 * ownership and ends on arrival; other airships are not boarded; the
 * airship section round-trips the ship and its hold; an old save with
 * the section absent stays classic.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "save/lf-save-migrations-private.h"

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
	gboolean   airships,
	gboolean   traffic
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config,
	             "travel-airships", airships,
	             "travel-air-traffic", traffic,
	             "debug-fixed-dt", 0.0,
	             NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
set_gold(
	LfSession *session,
	gint       gold
){
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), gold);
}

static gint
get_gold(LfSession *session)
{
	return lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session)));
}

/* FALSE from the bus means a decision hook denied the trip */
static gboolean
emit_travel(
	LfSession *session,
	gint       from_x,
	gint       from_y,
	gint       to_x,
	gint       to_y
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_TRAVEL_REQUEST);
	lf_hook_event_set_int(event, "from-x", from_x);
	lf_hook_event_set_int(event, "from-y", from_y);
	lf_hook_event_set_int(event, "map-x", to_x);
	lf_hook_event_set_int(event, "map-y", to_y);
	lf_hook_event_set_string(event, "mode", "fast");
	return lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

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
	g_autoptr(GError) error = NULL;
	LfAirship *airship;
	gint gold;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE, FALSE);
	start_game(session, world.config);
	set_gold(session, 80000);
	gold = get_gold(session);
	airship = lf_airship_get_for_session(session);
	g_assert_nonnull(airship);
	g_assert_false(lf_airship_buy(airship, "Daggerfall", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(get_gold(session), ==, gold);
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_true(emit_travel(session, 100, 200, 108, 200));
	g_assert_false(lf_airship_get_in_transit(airship));
	g_assert_cmpuint(lf_airship_get_traffic_count(airship), ==, 0);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_sale_and_flight(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) cargo = NULL;
	LfAirship *airship;
	gint map_x;
	gint map_y;
	gdouble progress;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE, FALSE);
	start_game(session, world.config);
	airship = lf_airship_get_for_session(session);
	g_assert_nonnull(airship);
	g_assert_cmpuint(LF_SAVE_VERSION_AIRSHIP, ==, 1);

	set_gold(session, LF_AIRSHIP_PRICE - 1);
	g_assert_false(lf_airship_buy(airship, "Daggerfall", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(get_gold(session), ==, LF_AIRSHIP_PRICE - 1);
	g_assert_false(lf_airship_get_owned(airship));

	set_gold(session, 80000);
	g_assert_false(lf_airship_buy(airship, "Sentinel Docks", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(get_gold(session), ==, 80000);

	g_assert_true(lf_airship_buy(airship, "Daggerfall", &error));
	g_assert_no_error(error);
	g_assert_cmpint(get_gold(session), ==, 80000 - LF_AIRSHIP_PRICE);
	g_assert_true(lf_airship_get_owned(airship));
	g_assert_false(lf_airship_get_aboard(airship));
	g_assert_cmpstr(lf_airship_get_city(airship), ==, "Daggerfall");
	g_assert_false(lf_airship_buy(airship, "Wayrest", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(get_gold(session), ==, 80000 - LF_AIRSHIP_PRICE);

	/* not aboard: the travel map still fast-travels */
	g_assert_true(emit_travel(session, 100, 200, 108, 200));
	g_assert_false(lf_airship_get_in_transit(airship));

	g_assert_true(lf_airship_board(airship));
	g_assert_true(lf_airship_get_aboard(airship));
	g_assert_false(emit_travel(session, 100, 200, 108, 200));
	g_assert_true(lf_airship_get_in_transit(airship));
	g_assert_true(lf_airship_deck_contains(airship, 0.0f, 0.2f, 0.0f));
	g_assert_false(lf_airship_deck_contains(airship, 20.0f, 0.2f, 0.0f));
	{
		gfloat feet[3];

		lf_session_get_player_position(session, feet);
		g_assert_true(lf_airship_deck_contains(airship, feet[0], feet[1], feet[2]));
	}

	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	progress = lf_airship_get_progress(airship);
	g_assert_cmpfloat_with_epsilon(progress, LF_AIRSHIP_SPEED * 0.25 / 8.0, 0.02);
	g_assert_true(lf_airship_deck_contains(airship, 0.0f, 0.2f, 0.0f));
	{
		gfloat feet[3];

		lf_session_get_player_position(session, feet);
		g_assert_true(lf_airship_deck_contains(airship, feet[0], feet[1], feet[2]));
	}

	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_false(lf_airship_get_in_transit(airship));
	g_assert_false(lf_airship_deck_contains(airship, 0.0f, 0.2f, 0.0f));
	g_assert_true(lf_airship_get_aboard(airship));
	lf_airship_get_map(airship, &map_x, &map_y);
	g_assert_cmpint(map_x, ==, 108);
	g_assert_cmpint(map_y, ==, 200);

	cargo = lf_airship_make_hold_item(airship, &error);
	g_assert_no_error(error);
	{
		g_autofree gchar *name = NULL;

		/* lf_item_get_name returns a new string */
		name = lf_item_get_name(cargo);
		g_assert_cmpstr(name, ==, LF_AIRSHIP_HOLD_ITEM);
	}
	lf_item_collection_add(lf_container_get_items(lf_airship_get_hold(airship)), cargo);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_charter_and_traffic(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfAirship *airship;
	guint i;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE, TRUE);
	start_game(session, world.config);
	set_gold(session, LF_AIRSHIP_CHARTER);
	airship = lf_airship_get_for_session(session);
	g_assert_true(lf_airship_charter(airship, "Wayrest", &error));
	g_assert_no_error(error);
	g_assert_cmpint(get_gold(session), ==, 0);
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_true(lf_airship_get_aboard(airship));
	g_assert_false(lf_airship_charter(airship, "Wayrest", &error));
	g_clear_error(&error);

	g_assert_false(emit_travel(session, 100, 200, 108, 200));
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_false(lf_airship_get_in_transit(airship));
	g_assert_false(lf_airship_get_aboard(airship));
	g_assert_false(lf_airship_get_owned(airship));

	g_assert_cmpuint(lf_airship_get_traffic_count(airship), ==, LF_AIRSHIP_TRAFFIC_COUNT);
	for (i = 0; i < LF_AIRSHIP_TRAFFIC_COUNT; i++) {
		gint x;
		gint y;

		g_assert_false(lf_airship_traffic_boardable(airship, i));
		g_assert_true(lf_airship_get_traffic_position(airship, i, &x, &y));
	}
	g_assert_false(lf_airship_traffic_boardable(airship, LF_AIRSHIP_TRAFFIC_COUNT));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_save(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) cargo = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	LfAirship *airship;
	LfItemCollection *hold;
	LfSaveGame *save;
	gint map_x;
	gint map_y;
	gboolean found;

	saves = g_build_filename(g_get_user_data_dir(), "airship", NULL);
	g_assert_cmpint(g_mkdir_with_parents(saves, 0700), ==, 0);
	lf_ts_world_setup(&world);
	g_object_set(world.config, "saves-dir", saves, NULL);
	session = open_session(&world, TRUE, FALSE);
	start_game(session, world.config);
	set_gold(session, 80000);
	airship = lf_airship_get_for_session(session);
	g_assert_true(lf_airship_buy(airship, "Sentinel", &error));
	g_assert_no_error(error);
	g_assert_true(lf_airship_board(airship));
	g_assert_false(emit_travel(session, 40, 50, 40, 58));
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	cargo = lf_airship_make_hold_item(airship, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_container_get_items(lf_airship_get_hold(airship)), cargo);
	g_clear_object(&cargo);

	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "airship", LF_SAVE_KIND_MANUAL, "Airship", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
	}
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(lf_airship_get_hold(airship))), ==, 0);
	g_assert_true(lf_save_game_load(save, "airship", &error));
	g_assert_no_error(error);
	g_assert_true(lf_airship_get_owned(airship));
	g_assert_false(lf_airship_get_aboard(airship));
	g_assert_false(lf_airship_get_in_transit(airship));
	g_assert_cmpstr(lf_airship_get_city(airship), ==, "Sentinel");
	lf_airship_get_map(airship, &map_x, &map_y);
	g_assert_cmpint(map_x, ==, 40);
	g_assert_cmpint(map_y, ==, 58);
	hold = lf_container_get_items(lf_airship_get_hold(airship));
	found = FALSE;
	{
		guint i;

		for (i = 0; i < lf_item_collection_get_count(hold); i++) {
			LfItem *item;
			g_autofree gchar *name = NULL;

			item = lf_item_collection_get_item(hold, i);
			if (item != NULL)
				name = lf_item_get_name(item);
			if (name != NULL && g_strcmp0(name, LF_AIRSHIP_HOLD_ITEM) == 0)
				found = TRUE;
		}
	}
	g_assert_true(found);

	/* a charter is not written as ownership */
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
	}
	set_gold(session, LF_AIRSHIP_CHARTER);
	g_assert_true(lf_airship_charter(airship, "Daggerfall", &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_save(save, "charter", LF_SAVE_KIND_MANUAL, "Charter", &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(save, "charter", &error));
	g_assert_no_error(error);
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_false(lf_airship_get_aboard(airship));

	g_assert_true(lf_save_game_save(save, "oldair", LF_SAVE_KIND_MANUAL, "Old", &error));
	g_assert_no_error(error);
	path = g_build_filename(lf_save_game_get_directory(save), "oldair.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_true(cut_variant_key(text, "''airship'':"));
	g_assert_null(strstr(text, "''airship'': <"));
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	set_gold(session, LF_AIRSHIP_PRICE);
	g_assert_true(lf_airship_buy(airship, "Daggerfall", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
	}
	g_assert_true(lf_save_game_load(save, "oldair", &error));
	g_assert_no_error(error);
	g_assert_false(lf_airship_get_owned(airship));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/airship/option-off", test_option_off);
	g_test_add_func("/airship/sale-and-flight", test_sale_and_flight);
	g_test_add_func("/airship/charter-and-traffic", test_charter_and_traffic);
	g_test_add_func("/airship/save", test_save);

	return g_test_run();
}
