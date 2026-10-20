/*
 * test-travel-map.c - the travel map's rules and window (M8 lane travel, U8.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  LfTravelMap on the synthetic MAPS.BSA of lf-test-maps with
 * a test placement of region 0's first map image over its locations
 * (data/tables/travel-map.yaml puts the real one elsewhere), then the
 * travel map window on an LfUiManager without a GPU over the session
 * of lf-test-session: open, a region, a click on a dot, the popup, the
 * countdown and the trip, find, Escape, and the refusal indoors.
 */

#include <librefall.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-session.h"

#include <string.h>

/* region 0's first image over (90, 190): Sentinel Docks at panel (10, 10) */
static const gchar *test_table =
	"provenance:\n  source: test\n  license: test\n"
	"data:\n"
	"  dot-colors: [237, 240, 243, 246, 0, 53, 51, 55, 96, 101, 39, 33, 35, 37]\n"
	"  identify-color: 244\n"
	"  maps:\n"
	"    - {name: FMAPAI00.IMG, x: 90, y: 190, scale: 1}\n"
	"    - {name: FMAPBI00.IMG, x: 200, y: 190, scale: 1}\n"
	"    - {name: FMAP0I02.IMG, x: 0, y: 0, scale: 4}\n";

static LfTables *
test_tables(void)
{
	g_autoptr(GError) error = NULL;
	LfTables *tables;

	tables = lf_tables_new();
	g_assert_true(lf_tables_load_data(tables, "travel-map", test_table, &error));
	g_assert_no_error(error);
	return tables;
}

/* ------------------------------------------------------------------ */
/* the rules                                                           */
/* ------------------------------------------------------------------ */

static void
test_names_and_places(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTravelMap) builtin = NULL;
	g_auto(GStrv) zero = NULL;
	g_auto(GStrv) one = NULL;
	g_auto(GStrv) five = NULL;
	gint x;
	gint y;
	gint scale;

	zero = lf_travel_map_get_region_map_names(0);
	g_assert_cmpuint(g_strv_length(zero), ==, 2);
	g_assert_cmpstr(zero[1], ==, "FMAPBI00.IMG");
	one = lf_travel_map_get_region_map_names(16);
	g_assert_cmpuint(g_strv_length(one), ==, 4);
	g_assert_cmpstr(one[3], ==, "FMAPDI16.IMG");
	five = lf_travel_map_get_region_map_names(5);
	g_assert_cmpstr(five[0], ==, "FMAP0I05.IMG");
	g_assert_null(five[1]);

	/* the built-in table */
	maps = lf_tm_open_fixture();
	builtin = lf_travel_map_new(maps, NULL);
	g_assert_true(lf_travel_map_get_map_origin(builtin, 5, 0, &x, &y, &scale));
	g_assert_cmpint(x, ==, 381);
	g_assert_cmpint(y, ==, 4);
	g_assert_cmpint(scale, ==, 1);
	g_assert_true(lf_travel_map_get_map_origin(builtin, 19, 0, &x, &y, &scale));
	g_assert_cmpint(scale, ==, 4);
	g_assert_cmpuint(lf_travel_map_get_map_count(builtin, 1), ==, 4);
	g_assert_cmpuint(lf_travel_map_get_map_count(builtin, 0), ==, 2);
	/* regions without an image (the sea regions) cannot be opened */
	g_assert_cmpuint(lf_travel_map_get_map_count(builtin, 2), ==, 0);
	g_assert_false(lf_travel_map_get_map_origin(builtin, 5, 1, NULL, NULL, NULL));

	/* the arrows */
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 1, 0, FALSE), ==, 1);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 1, 1, FALSE), ==, 0);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 1, 0, TRUE), ==, 2);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 1, 3, TRUE), ==, 1);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 0, 0, TRUE), ==, 0);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 0, 1, FALSE), ==, 0);
	g_assert_cmpuint(lf_travel_map_next_map(builtin, 5, 0, FALSE), ==, 0);
}

static void
test_geometry(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfTravelMap) map = NULL;
	gint px;
	gint py;
	gint mx;
	gint my;

	maps = lf_tm_open_fixture();
	tables = test_tables();
	map = lf_travel_map_new(maps, tables);

	g_assert_true(lf_travel_map_pixel_to_panel(map, 0, 0, 100, 200, &px, &py));
	g_assert_cmpint(px, ==, 10);
	g_assert_cmpint(py, ==, 10);
	g_assert_true(lf_travel_map_panel_to_pixel(map, 0, 0, px, py, &mx, &my));
	g_assert_cmpint(mx, ==, 100);
	g_assert_cmpint(my, ==, 200);
	g_assert_false(lf_travel_map_pixel_to_panel(map, 0, 0, 80, 200, &px, &py));
	g_assert_false(lf_travel_map_pixel_to_panel(map, 0, 0, 90 + 320, 200, &px, &py));

	/* a 4x map: four panel pixels per map pixel, back to the same pixel */
	g_assert_true(lf_travel_map_pixel_to_panel(map, 2, 0, 10, 20, &px, &py));
	g_assert_cmpint(px, ==, 40);
	g_assert_cmpint(py, ==, 80);
	g_assert_true(lf_travel_map_panel_to_pixel(map, 2, 0, 43, 83, &mx, &my));
	g_assert_cmpint(mx, ==, 10);
	g_assert_cmpint(my, ==, 20);

	/* the picker: index - 128, the sea and the frame are -1 */
	{
		const guint8 picker[8] = { 128, 129, 64, 0, 130, 128 + 61, 255, 128 };

		g_assert_cmpint(lf_travel_map_region_at(map, 0, 0), ==, -1);
		lf_travel_map_set_picker(map, 4, 2, picker, sizeof(picker));
		g_assert_cmpint(lf_travel_map_region_at(map, 0, 0), ==, 0);
		g_assert_cmpint(lf_travel_map_region_at(map, 1, 0), ==, 1);
		g_assert_cmpint(lf_travel_map_region_at(map, 2, 0), ==, -1);
		g_assert_cmpint(lf_travel_map_region_at(map, 0, 1), ==, 2);
		/* the fixture has three regions: 61 is not one of them */
		g_assert_cmpint(lf_travel_map_region_at(map, 1, 1), ==, -1);
		g_assert_cmpint(lf_travel_map_region_at(map, 4, 0), ==, -1);
		g_assert_cmpint(lf_travel_map_region_at(map, -1, 0), ==, -1);
	}
}

static void
test_dots(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfTravelMap) map = NULL;
	g_autoptr(LfTravel) travel = NULL;
	g_autoptr(GArray) all = NULL;
	g_autoptr(GArray) towns_hidden = NULL;
	g_autoptr(GArray) discovered = NULL;
	LfTravelMapDot dot;
	guint8 rgb[3];

	/* GetPixelColorIndex and the filters */
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_DUNGEON_LABYRINTH, 0), ==, 0);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_COVEN, 0), ==, 4);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_HOME_POOR, 0), ==, 7);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_RELIGION_CULT, 0), ==, 9);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_TOWN_VILLAGE, 0), ==, 13);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_HOME_YOUR_SHIPS, 0), ==, -1);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_GRAVEYARD,
	                                           LF_TRAVEL_MAP_FILTER_DUNGEONS), ==, -1);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_GRAVEYARD,
	                                           LF_TRAVEL_MAP_FILTER_TOWNS), ==, 3);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_HOME_FARMS,
	                                           LF_TRAVEL_MAP_FILTER_HOMES), ==, -1);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_RELIGION_TEMPLE,
	                                           LF_TRAVEL_MAP_FILTER_TEMPLES), ==, -1);
	g_assert_cmpint(lf_travel_map_get_dot_kind(LF_LOCATION_TYPE_TAVERN,
	                                           LF_TRAVEL_MAP_FILTER_TOWNS), ==, -1);

	maps = lf_tm_open_fixture();
	tables = test_tables();
	map = lf_travel_map_new(maps, tables);

	/* without FMAP_PAL.COL: DFU's documented colours */
	lf_travel_map_get_dot_color(map, 11, rgb);
	g_assert_cmpuint(rgb[0], ==, 227);
	g_assert_cmpuint(rgb[1], ==, 180);

	/* Sentinel Docks, a city; Castle Test's pixel is not region 0's */
	all = lf_travel_map_list_dots(map, NULL, 0, 0, LF_TRAVEL_MAP_FILTER_NONE);
	g_assert_cmpuint(all->len, ==, 1);
	dot = g_array_index(all, LfTravelMapDot, 0);
	g_assert_cmpint(dot.panel_x, ==, 10);
	g_assert_cmpint(dot.panel_y, ==, 10);
	g_assert_cmpint(dot.kind, ==, 11);
	g_assert_cmpuint(dot.location_index, ==, 0);
	towns_hidden = lf_travel_map_list_dots(map, NULL, 0, 0, LF_TRAVEL_MAP_FILTER_TOWNS);
	g_assert_cmpuint(towns_hidden->len, ==, 0);

	/* Sentinel Docks is flagged discovered in the fixture */
	travel = lf_travel_new();
	discovered = lf_travel_map_list_dots(map, travel, 0, 0, LF_TRAVEL_MAP_FILTER_NONE);
	g_assert_cmpuint(discovered->len, ==, 1);

	/* a click within two pixels finds it */
	g_assert_true(lf_travel_map_location_at(map, travel, 0, 0, 11, 12, 0, &dot));
	g_assert_cmpint(dot.map_x, ==, 100);
	g_assert_false(lf_travel_map_location_at(map, travel, 0, 0, 14, 10, 0, NULL));
	g_assert_false(lf_travel_map_location_at(map, travel, 0, 1, 10, 10, 0, NULL));

	/* politics: the pixel's region */
	g_assert_cmpint(lf_travel_map_get_region_of_pixel(map, 100, 200), ==, 0);
	g_assert_cmpint(lf_travel_map_get_region_of_pixel(map, 400, 400), ==, -1);
}

static void
test_find(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfTravelMap) map = NULL;
	g_autoptr(LfTravel) travel = NULL;
	GArray *found;

	maps = lf_tm_open_fixture();
	tables = test_tables();
	map = lf_travel_map_new(maps, tables);

#define FIND(t, name, n) \
	found = lf_travel_map_find(map, t, 0, name); \
	g_assert_cmpuint(found->len, ==, n); \
	g_array_unref(found)

	FIND(NULL, "sentinel docks", 1);
	FIND(NULL, "  Sentinel Docks ", 1);
	FIND(NULL, "sent", 1);
	FIND(NULL, "docks", 1);
	FIND(NULL, "Sentinal Docks", 1);
	FIND(NULL, "castle", 1);
	FIND(NULL, "zzz", 0);
	FIND(NULL, "", 0);

	/* Castle Test is not discovered yet */
	travel = lf_travel_new();
	FIND(travel, "castle", 0);
	lf_travel_discover(travel, 101, 200);
	FIND(travel, "castle", 1);
	FIND(travel, "t", 2);
#undef FIND

	found = lf_travel_map_find(map, NULL, 0, "Castle Test");
	g_assert_cmpuint(g_array_index(found, guint, 0), ==, 1);
	g_array_unref(found);
}

/* ------------------------------------------------------------------ */
/* the window                                                          */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfUiManager *ui;
	GPtrArray   *messages;
} Win;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup(text));
}

static void
win_open(
	Win      *t,
	gboolean  in_dungeon
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	/* the shared tables of this process get the test placement */
	g_assert_true(lf_tables_load_data(lf_tables_get_default(), "travel-map", test_table, &error));
	g_assert_no_error(error);

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	g_object_set(t->world.config, "start-in-dungeon", in_dungeon, "start-tutorial", FALSE,
	             NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(t->session)), 100);
	t->messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t->messages);

	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	/* lf_ui_windows_install() creates the travel map (M6 contract) */
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, LF_UI_TRAVEL_MAP_WINDOW_NAME));
	g_assert_null(lf_ui_travel_map_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
win_close(Win *t)
{
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_ptr_array_unref(t->messages);
	lf_ts_world_teardown(&t->world);
}

static void
click_at(
	Win    *t,
	gfloat  x,
	gfloat  y
){
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_manager_pointer_move(t->ui, x, y);
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, TRUE, x, y));
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, FALSE, x, y));
}

static const gchar *
text_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	g_assert_nonnull(frame);
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static gboolean
visible(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	g_assert_nonnull(frame);
	return lf_ui_frame_is_visible(frame);
}

static void
test_window_travel(void)
{
	g_autoptr(GError) error = NULL;
	Win t;
	gint x;
	gint y;
	guint i;

	memset(&t, 0, sizeof(t));
	win_open(&t, FALSE);

	/* --- open: the overview --- */
	g_assert_false(lf_ui_travel_map_window_is_open(t.ui));
	g_assert_true(lf_ui_travel_map_window_toggle(t.ui, &error));
	g_assert_no_error(error);
	g_assert_true(visible(&t, LF_UI_TRAVEL_MAP_WINDOW_NAME));
	g_assert_true(visible(&t, "TravelMapWindowOverview"));
	g_assert_false(visible(&t, "TravelMapWindowRegion"));
	g_assert_cmpint(lf_ui_travel_map_window_get_region(t.ui), ==, -1);

	/* --- region 0: its image, the border, one dot --- */
	g_assert_false(lf_ui_travel_map_window_open_region(t.ui, 1));
	g_assert_true(lf_ui_travel_map_window_open_region(t.ui, 0));
	g_assert_true(visible(&t, "TravelMapWindowRegion"));
	g_assert_true(visible(&t, "TravelMapWindowBorder"));
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(lf_ui_manager_get_frame(t.ui,
	                "TravelMapWindowRegion"))), ==, "classic:FMAPAI00.IMG");
	g_assert_cmpuint(lf_ui_travel_map_window_get_dot_count(t.ui), ==, 1);
	g_assert_true(visible(&t, "TravelMapWindowDot0"));
	g_assert_true(visible(&t, "TravelMapWindowArrowH"));
	g_assert_false(visible(&t, "TravelMapWindowArrowV"));
	g_assert_cmpstr(text_of(&t, "TravelMapWindowRegionLabel"), ==, lf_maps_file_get_region_name(0));

	/* a filter hides the town */
	click_at(&t, 149.0f + 40.0f, 186.0f + 5.0f);
	g_assert_cmpuint(lf_ui_travel_map_window_get_dot_count(t.ui), ==, 0);
	click_at(&t, 149.0f + 40.0f, 186.0f + 5.0f);
	g_assert_cmpuint(lf_ui_travel_map_window_get_dot_count(t.ui), ==, 1);

	/* --- a click on the dot: the popup --- */
	click_at(&t, 10.5f, 12.0f + 10.5f);
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(t.ui, &x, &y), ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_true(visible(&t, "TravelMapWindowPopup"));
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPopupGold"), ==, "100");
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPopupCost"), ==, "5");
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPopupTime"), ==, "1");

	/* camping costs nothing (the inn / camp toggle) */
	click_at(&t, 163.0f + 50.0f, 83.0f + 4.0f);
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPopupCost"), ==, "0");
	click_at(&t, 50.0f + 50.0f, 83.0f + 4.0f);
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPopupCost"), ==, "5");

	/* --- begin: the countdown, then the trip; the window closes --- */
	click_at(&t, 222.0f + 20.0f, 98.0f + 5.0f);
	for (i = 0; i < 10 && lf_ui_travel_map_window_is_open(t.ui); i++)
		lf_ui_manager_update(t.ui, LF_UI_TRAVEL_MAP_COUNTDOWN_TICK);
	g_assert_false(lf_ui_travel_map_window_is_open(t.ui));
	g_assert_true(lf_travel_get_player_pixel(t.session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(t.session))), ==, 95);

	/* --- again: find, the popup by key, Escape backs out --- */
	g_assert_true(lf_ui_travel_map_window_open(t.ui, &error));
	g_assert_true(lf_ui_travel_map_window_open_region(t.ui, 0));
	g_assert_cmpuint(lf_ui_travel_map_window_find(t.ui, "docks"), ==, 1);
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(t.ui, NULL, NULL), ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_ui_travel_map_window_open_popup(t.ui));
	g_assert_true(lf_ui_manager_key(t.ui, "Escape", TRUE));
	g_assert_false(visible(&t, "TravelMapWindowPopup"));
	/* typing a search through the prompt */
	g_assert_true(lf_ui_manager_key(t.ui, "f", TRUE));
	g_assert_true(visible(&t, "TravelMapWindowPrompt"));
	lf_ui_manager_key(t.ui, "s", TRUE);
	lf_ui_manager_key(t.ui, "e", TRUE);
	lf_ui_manager_key(t.ui, "n", TRUE);
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPromptText"), ==, "sen_");
	lf_ui_manager_key(t.ui, "Enter", TRUE);
	g_assert_false(visible(&t, "TravelMapWindowPrompt"));
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(t.ui, NULL, NULL), ==, LF_TS_TOWN_NAME);
	/* the wheel zooms the open region, and a notch back returns to the whole map */
	g_assert_cmpfloat(lf_ui_travel_map_window_get_zoom(t.ui), ==, 1.0f);
	g_assert_true(lf_ui_travel_map_window_wheel(t.ui, 1.0f, 0.0f, 0.0f));
	g_assert_cmpfloat(lf_ui_travel_map_window_get_zoom(t.ui), >, 1.2f);
	g_assert_cmpfloat(lf_ui_travel_map_window_get_zoom(t.ui), <, 1.3f);
	g_assert_true(lf_ui_travel_map_window_wheel(t.ui, -1.0f, 0.0f, 0.0f));
	g_assert_cmpfloat(lf_ui_travel_map_window_get_zoom(t.ui), <, 1.05f);
	g_assert_true(lf_ui_manager_key(t.ui, "Escape", TRUE));
	g_assert_cmpint(lf_ui_travel_map_window_get_region(t.ui), ==, -1);
	/* Find stays on the overview and searches every region; m closes the map */
	g_assert_true(visible(&t, "TravelMapWindowFind"));
	g_assert_true(lf_ui_manager_key(t.ui, "f", TRUE));
	g_assert_true(visible(&t, "TravelMapWindowPrompt"));
	lf_ui_manager_key(t.ui, "m", TRUE);
	g_assert_cmpstr(text_of(&t, "TravelMapWindowPromptText"), ==, "m_");
	lf_ui_manager_key(t.ui, "Escape", TRUE);
	g_assert_false(visible(&t, "TravelMapWindowPrompt"));
	g_assert_cmpuint(lf_ui_travel_map_window_find(t.ui, LF_TS_TOWN_NAME), ==, 1);
	g_assert_cmpint(lf_ui_travel_map_window_get_region(t.ui), ==, 0);
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(t.ui, NULL, NULL), ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_ui_manager_key(t.ui, "m", TRUE));
	g_assert_false(lf_ui_travel_map_window_is_open(t.ui));
	win_close(&t);
}

/* indoors the map does not open; the refusal goes to the HUD */
static void
test_window_indoors(void)
{
	g_autoptr(GError) error = NULL;
	Win t;

	memset(&t, 0, sizeof(t));
	win_open(&t, TRUE);
	g_assert_false(lf_ui_travel_map_window_open(t.ui, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_false(lf_ui_travel_map_window_is_open(t.ui));
	g_assert_cmpuint(t.messages->len, >=, 1);
	g_assert_cmpstr(g_ptr_array_index(t.messages, t.messages->len - 1), ==,
	                "you cannot travel indoors");
	win_close(&t);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/travel-map/names-and-places", test_names_and_places);
	g_test_add_func("/travel-map/geometry", test_geometry);
	g_test_add_func("/travel-map/dots", test_dots);
	g_test_add_func("/travel-map/find", test_find);
	g_test_add_func("/travel-map/window/travel", test_window_travel);
	g_test_add_func("/travel-map/window/indoors", test_window_indoors);
	return g_test_run();
}
