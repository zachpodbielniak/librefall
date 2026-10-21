/*
 * test-m23-entries.c - the shipwright, the printer and the tavern
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The sale, the sheet and the song are reached the way a player reaches
 * them: a shipwright's trade window, a bookseller's services, a tavern
 * and another guild's Get Quest. The naked feature calls stay in
 * test-airship, test-courier and test-bards.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"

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
enter_city(
	LfSession   *session,
	const gchar *name
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	lf_hook_event_set_string(event, "location-name", name);
	/* broadcast: TRUE means the handlers ran, not that one consumed it */
	g_assert_true(lf_hook_bus_emit(lf_session_get_hooks(session), event));
}

static LfUiManager *
install_ui(
	LfTsWorld *world,
	LfSession *session
){
	g_autoptr(GError) error = NULL;
	LfUiManager *ui;

	ui = lf_ui_manager_new(world->config, world->hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	return ui;
}

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

static gboolean
click_named_remote(
	LfUiManager *ui,
	const gchar *item
){
	guint i;

	for (i = 0; i < 16; i++) {
		gchar name[64];
		LfUiFrame *frame;
		const gchar *text;

		g_snprintf(name, sizeof(name), "TradeWindowRemote%u", i);
		frame = lf_ui_manager_get_frame(ui, name);
		if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
			continue;
		text = lf_ui_button_get_text(LF_UI_BUTTON(frame));
		if (g_strcmp0(text, item) != 0)
			continue;
		g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
		return TRUE;
	}
	return FALSE;
}

/* the shipped flight stands on the slab above the ground, not a timer beside it */
static void
assert_on_deck(
	LfSession *session,
	LfAirship *airship
){
	gfloat feet[3];
	gfloat ground;
	LfCollisionWorld *collision;

	lf_session_get_player_position(session, feet);
	g_assert_true(lf_airship_deck_contains(airship, feet[0], feet[1], feet[2]));
	collision = lf_world_get_collision(lf_session_get_world(session));
	g_assert_nonnull(collision);
	g_assert_true(lf_collision_world_probe_ground(collision, feet, 1.0f, &ground));
	/* the ground under the feet is the slab itself, inside the deck volume */
	g_assert_true(lf_airship_deck_contains(airship, 0.0f, ground, 0.0f));
}

static void
confirm_named(
	LfUiManager *ui,
	const gchar *item
){
	g_assert_true(click_named_remote(ui, item));
	click(ui, "TradeWindowAction");
	click(ui, "TradeWindowPopupYes");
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

static gint
player_gold(LfSession *session)
{
	return lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session)));
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup(text));
}

/* ------------------------------------------------------------------ */
/* airship                                                             */
/* ------------------------------------------------------------------ */

static LfSession *
air_session(
	LfTsWorld *world,
	gboolean   airships,
	gboolean   traffic
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config,
	             "travel-airships", airships,
	             "travel-air-traffic", traffic,
	             "start-in-dungeon", FALSE,
	             "start-tutorial", FALSE,
	             "debug-fixed-dt", 0.0,
	             NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
test_airship_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	gint key;

	lf_ts_world_setup(&world);
	session = air_session(&world, FALSE, FALSE);
	start_game(session, world.config);
	enter_city(session, "Daggerfall");
	ui = install_ui(&world, session);
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_SHIP, 3, 3, 0, 10, 0, "Invented Yard");
	g_assert_null(lf_economy_get_shop(lf_session_get_economy(session), key));
	g_assert_false(lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, key, &error));
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "does not trade"));
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_airship_wrong_city(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) wright = NULL;
	g_autoptr(GError) error = NULL;
	LfAirship *airship;
	gint key;
	gint gold;

	lf_ts_world_setup(&world);
	session = air_session(&world, TRUE, FALSE);
	start_game(session, world.config);
	/* remembered name wins over the live Castle Test */
	enter_city(session, "Sentinel Docks");
	ui = install_ui(&world, session);
	airship = lf_airship_get_for_session(session);
	g_assert_false(lf_airship_shipwright_here(airship));
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_SHIP, 3, 3, 1, 10, 0, "Invented Yard");
	wright = lf_npc_new(LF_NPC_KIND_STATIC, 7101);
	lf_npc_set_service(wright, LF_NPC_SERVICE_TALK);
	lf_npc_set_building_key(wright, key);
	lf_npc_manager_add(lf_session_get_npcs(session), wright);
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(session), session, wright,
	                                   LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE));
	g_assert_true(lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, key, &error));
	g_assert_no_error(error);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), LF_AIRSHIP_PRICE);
	gold = player_gold(session);
	confirm_named(ui, LF_AIRSHIP_TRADE_BUY);
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_cmpint(player_gold(session), ==, gold);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_airship_sale_and_flight(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) wright = NULL;
	g_autoptr(LfTravelMap) map = NULL;
	g_autoptr(GError) error = NULL;
	LfAirship *airship;
	LfTravel *travel;
	LfTravelPlan plan;
	gint key;
	gint gold;
	gint x;
	gint y;
	guint i;

	lf_ts_world_setup(&world);
	session = air_session(&world, TRUE, TRUE);
	start_game(session, world.config);
	airship = lf_airship_get_for_session(session);
	g_assert_nonnull(airship);
	g_assert_false(lf_airship_get_drawn_traffic(airship, 0, NULL, NULL));
	lf_session_step(session, 0.25);
	for (i = 0; i < LF_AIRSHIP_TRAFFIC_COUNT; i++) {
		gint drawn_x;
		gint drawn_y;
		gint formula_x;
		gint formula_y;

		g_assert_true(lf_airship_get_drawn_traffic(airship, i, &drawn_x, &drawn_y));
		g_assert_true(lf_airship_get_traffic_position(airship, i, &formula_x, &formula_y));
		g_assert_cmpint(drawn_x, ==, formula_x);
		g_assert_cmpint(drawn_y, ==, formula_y);
	}

	ui = install_ui(&world, session);
	if (!lf_ui_travel_map_window_open(ui, &error)) {
		g_clear_error(&error);
	} else {
		LfUiFrame *mark;
		gint region;
		gint tx;
		gint ty;
		gboolean covers;

		(void)lf_ui_travel_map_window_open_region(ui, 0);
		region = lf_ui_travel_map_window_get_region(ui);
		map = lf_travel_map_new(lf_world_get_maps(lf_session_get_world(session)),
		                        lf_session_get_tables(session));
		tx = 0;
		ty = 0;
		covers = map != NULL && region >= 0 &&
		         lf_airship_get_drawn_traffic(airship, 0, &tx, &ty) &&
		         lf_travel_map_get_region_of_pixel(map, tx, ty) == region;
		mark = lf_ui_manager_get_frame(ui, "TravelMapWindowAirship0");
		if (covers)
			g_assert_true(mark != NULL && lf_ui_frame_is_shown(mark));
		else if (mark != NULL)
			g_assert_false(lf_ui_frame_is_shown(mark));
		lf_ui_travel_map_window_close(ui);
	}

	enter_city(session, "Daggerfall");
	g_assert_true(lf_airship_shipwright_here(airship));
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_SHIP, 3, 3, 2, 10, 0, "Invented Yard");
	wright = lf_npc_new(LF_NPC_KIND_STATIC, 7102);
	lf_npc_set_service(wright, LF_NPC_SERVICE_TALK);
	lf_npc_set_building_key(wright, key);
	lf_npc_manager_add(lf_session_get_npcs(session), wright);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), LF_AIRSHIP_PRICE);
	gold = player_gold(session);
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(session), session, wright,
	                                   LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TALK));
	confirm_named(ui, LF_AIRSHIP_TRADE_BUY);
	g_assert_true(lf_airship_get_owned(airship));
	g_assert_false(lf_airship_get_aboard(airship));
	g_assert_cmpint(player_gold(session), ==, gold - LF_AIRSHIP_PRICE);
	confirm_named(ui, LF_AIRSHIP_TRADE_BOARD);
	g_assert_true(lf_airship_get_aboard(airship));
	g_assert_cmpint(player_gold(session), ==, gold - LF_AIRSHIP_PRICE);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRADE);

	travel = lf_travel_get_for_session(session);
	g_assert_true(lf_travel_get_player_pixel(session, &x, &y));
	g_assert_true(lf_travel_plan(travel, session, x + 40, y, NULL, &plan, &error));
	g_assert_no_error(error);
	g_assert_false(lf_travel_execute(travel, session, &plan, NULL, &error));
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "handler refused"));
	g_assert_true(lf_airship_get_in_transit(airship));
	assert_on_deck(session, airship);
	g_clear_error(&error);
	lf_session_step(session, 0.25);
	g_assert_true(lf_airship_get_in_transit(airship));
	g_assert_cmpfloat(lf_airship_get_progress(airship), >, 0.0);
	assert_on_deck(session, airship);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_airship_charter(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfAirship *airship;
	gint key;
	gint gold;

	lf_ts_world_setup(&world);
	session = air_session(&world, TRUE, FALSE);
	start_game(session, world.config);
	enter_city(session, "Wayrest");
	ui = install_ui(&world, session);
	airship = lf_airship_get_for_session(session);
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_SHIP, 3, 3, 3, 10, 0, "Invented Yard");
	g_assert_true(lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, key, &error));
	g_assert_no_error(error);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), LF_AIRSHIP_CHARTER);
	gold = player_gold(session);
	confirm_named(ui, LF_AIRSHIP_TRADE_CHARTER);
	g_assert_true(lf_airship_get_aboard(airship));
	g_assert_false(lf_airship_get_owned(airship));
	g_assert_cmpint(player_gold(session), ==, gold - LF_AIRSHIP_CHARTER);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* courier                                                             */
/* ------------------------------------------------------------------ */

static void
test_courier_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) seller = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *names[] = {
		"MerchantServicesWindowPressPass",
		"MerchantServicesWindowNextSheet",
		"MerchantServicesWindowSideNote",
		"MerchantServicesWindowIssue"
	};
	gint key;
	guint i;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "quests-courier", FALSE, "start-tutorial", FALSE, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	enter_city(session, "Daggerfall");
	ui = install_ui(&world, session);
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_BOOKSELLER, 4, 4, 0, 10, 0, "Invented Press");
	seller = lf_npc_new(LF_NPC_KIND_STATIC, 7201);
	lf_npc_set_service(seller, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(seller, key);
	g_assert_true(lf_ui_merchant_services_open(ui, seller, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		LfUiFrame *frame;

		frame = lf_ui_manager_get_frame(ui, names[i]);
		g_assert_nonnull(frame);
		g_assert_false(lf_ui_frame_is_shown(frame));
	}
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_courier_printer(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) seller = NULL;
	g_autoptr(GPtrArray) messages = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *buttons[] = {
		"MerchantServicesWindowPressPass",
		"MerchantServicesWindowNextSheet",
		"MerchantServicesWindowSideNote",
		"MerchantServicesWindowIssue"
	};
	const gchar *mains[] = { "firstsheet", "secondrun", "thirdnotice", "lastedition" };
	const gchar *sides[] = {
		"docknote", "guildwhisper", "stormreport", "marketcount",
		"nightwatch", "lostletter", "quietrumour"
	};
	LfQuestMachine *machine;
	LfEntity *player;
	gint key;
	gint gold;
	guint i;
	guint64 dock;
	gboolean posted;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "quests-courier", TRUE, "start-tutorial", FALSE,
	             "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(session, "message", G_CALLBACK(on_message), messages);
	start_game(session, world.config);
	player = LF_ENTITY(lf_session_get_player(session));
	machine = lf_session_get_quest_machine(session);
	lf_entity_set_gold(player, 200);
	ui = install_ui(&world, session);
	key = lf_tm6_add_building(session, LF_BUILDING_TYPE_BOOKSELLER, 4, 4, 1, 10, 0, "Invented Press");
	seller = lf_npc_new(LF_NPC_KIND_STATIC, 7202);
	lf_npc_set_service(seller, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(seller, key);
	lf_npc_manager_add(lf_session_get_npcs(session), seller);

	enter_city(session, "Wayrest");
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(session), session, seller,
	                                   LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES));
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, buttons[i])));
	gold = player_gold(session);
	click(ui, "MerchantServicesWindowPressPass");
	g_assert_cmpint(player_gold(session), ==, gold);
	g_assert_false(inventory_has(player, LF_COURIER_PASS_NAME));

	enter_city(session, "Daggerfall");
	click(ui, "MerchantServicesWindowPressPass");
	g_assert_cmpint(player_gold(session), ==, gold - LF_COURIER_PASS_PRICE);
	g_assert_true(inventory_has(player, LF_COURIER_PASS_NAME));
	g_assert_true(lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, key, &error));
	g_assert_no_error(error);
	confirm_named(ui, LF_COURIER_PASS_NAME);
	g_assert_cmpint(player_gold(session), ==, gold - 2 * LF_COURIER_PASS_PRICE);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRADE);

	for (i = 0; i < G_N_ELEMENTS(mains); i++) {
		click(ui, "MerchantServicesWindowNextSheet");
		g_assert_cmpuint(lf_quest_machine_find_quest(machine, mains[i]), !=, 0);
	}
	for (i = 0; i < G_N_ELEMENTS(sides); i++) {
		click(ui, "MerchantServicesWindowSideNote");
		g_assert_cmpuint(lf_quest_machine_find_quest(machine, sides[i]), !=, 0);
	}
	dock = lf_quest_machine_find_quest(machine, "docknote");
	click(ui, "MerchantServicesWindowSideNote");
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "docknote"), ==, dock);
	click(ui, "MerchantServicesWindowIssue");
	posted = FALSE;
	for (i = 0; i < messages->len; i++) {
		if (strstr((const gchar *)g_ptr_array_index(messages, i), "The City Sheet") != NULL)
			posted = TRUE;
	}
	g_assert_true(posted);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* bards                                                               */
/* ------------------------------------------------------------------ */

static void
test_bards_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) keeper = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *names[] = { "TavernWindowPerform", "TavernWindowJoin", "TavernWindowRequest" };
	guint i;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "guilds-bards", FALSE, "start-tutorial", FALSE, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	ui = install_ui(&world, session);
	keeper = lf_npc_new(LF_NPC_KIND_STATIC, 7301);
	lf_npc_set_service(keeper, LF_NPC_SERVICE_TAVERN);
	g_assert_true(lf_ui_tavern_window_open(ui, keeper, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		LfUiFrame *frame;

		frame = lf_ui_manager_get_frame(ui, names[i]);
		g_assert_nonnull(frame);
		g_assert_false(lf_ui_frame_is_shown(frame));
	}
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_bards_tavern_and_guild(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) keeper = NULL;
	g_autoptr(LfNpc) witch = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *player;
	LfMusic *music;
	LfQuestMachine *machine;
	gint gold;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_society_data(world.arena2);
	g_object_set(world.config, "guilds-bards", TRUE, "start-tutorial", FALSE, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	player = LF_ENTITY(lf_session_get_player(session));
	music = lf_session_get_music(session);
	machine = lf_session_get_quest_machine(session);
	g_assert_nonnull(music);
	g_assert_nonnull(machine);
	lf_entity_set_permanent_attribute(player, LF_ATTRIBUTE_PERSONALITY, 50);
	ui = install_ui(&world, session);
	keeper = lf_npc_new(LF_NPC_KIND_STATIC, 7302);
	lf_npc_set_service(keeper, LF_NPC_SERVICE_TAVERN);
	g_assert_true(lf_ui_tavern_window_open(ui, keeper, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TavernWindowPerform")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TavernWindowJoin")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TavernWindowRequest")));
	gold = lf_entity_get_gold(player);
	click(ui, "TavernWindowPerform");
	g_assert_cmpint(lf_entity_get_gold(player), >, gold);
	g_assert_cmpstr(lf_music_get_song(music), ==, "D1.HMI");
	g_assert_false(lf_bards_is_member(lf_bards_get_for_session(session)));
	click(ui, "TavernWindowJoin");
	g_assert_true(lf_bards_is_member(lf_bards_get_for_session(session)));

	witch = lf_npc_new(LF_NPC_KIND_STATIC, 7303);
	lf_npc_set_faction_id(witch, LF_TM6S_COVEN);
	g_assert_true(lf_ui_guild_window_open(ui, witch, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "GuildServicesWindowServiceTwo")));
	click(ui, "GuildServicesWindowServiceTwo");
	/* the coven's own offer may close the hall; the singer's job is the proof */
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "laneballad"), !=, 0);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TAVERN)) {
		g_assert_true(lf_ui_tavern_window_open(ui, keeper, &error));
		g_assert_no_error(error);
	}

	click(ui, "TavernWindowRequest");
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "hallrequest"), !=, 0);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/m23/airship/off", test_airship_off);
	g_test_add_func("/m23/airship/wrong-city", test_airship_wrong_city);
	g_test_add_func("/m23/airship/sale", test_airship_sale_and_flight);
	g_test_add_func("/m23/airship/charter", test_airship_charter);
	g_test_add_func("/m23/courier/off", test_courier_off);
	g_test_add_func("/m23/courier/printer", test_courier_printer);
	g_test_add_func("/m23/bards/off", test_bards_off);
	g_test_add_func("/m23/bards/tavern", test_bards_tavern_and_guild);
	return g_test_run();
}
