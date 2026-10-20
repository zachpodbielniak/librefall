/*
 * test-ui-map.c - the one map window, the held map and lf.map.* (M10, U10.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On sessions of the synthetic world (tests/fixtures/lf-test-session.c:
 * a town at (100, 200), a dungeon next to it) with every window
 * installed on a manager without a skin: the map window's tabs as the
 * place offers them (town, region, world outside; the plan only in the
 * dungeon), the sheet painted on the CPU, a click on the world selecting
 * a place, the place filters, the keys, Travel handing the place to the
 * classic travel map, ui.map-window classic and unified, the held map's
 * raise and its sheet, the dungeon's floor and inked styles, and the
 * lf.map.* script functions headless (with the error of the windowed
 * ones).  No real game data.
 */

#include <librefall.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfUiManager *ui;
} Fx;

static void
fx_setup_in(
	Fx       *f,
	gboolean  dungeon
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_society_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "debug-god-mode", TRUE,
	             "debug-fixed-dt", 1.0 / 60.0, "start-in-dungeon", dungeon,
	             "start-cell-x", dungeon ? LF_TS_DUNGEON_X : LF_TS_TOWN_X,
	             "start-cell-y", dungeon ? LF_TS_DUNGEON_Y : LF_TS_TOWN_Y,
	             "debug-reveal-automap", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	g_assert_no_error(error);
	/* every location shows: the fixture's MAPS.BSA marks none discovered */
	lf_travel_set_reveal_all(lf_travel_get_for_session(f->session), TRUE);

	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static void
fx_setup_town(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	fx_setup_in(f, FALSE);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);
}

static void
fx_setup_dungeon(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	fx_setup_in(f, TRUE);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* a key to the map window's root */
static void
key(
	Fx          *f,
	const gchar *name
){
	g_autoptr(LfHookEvent) args = NULL;

	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_string(args, "key", name);
	lf_ui_frame_run_script(lf_ui_manager_get_frame(f->ui, LF_UI_MAP_WINDOW_NAME), LF_UI_SCRIPT_ON_KEY_DOWN,
	                       args);
}

/* G7: @seconds of the map window's OnUpdate (the identify flashing) */
static void
elapse(
	Fx      *f,
	gdouble  seconds
){
	g_autoptr(LfHookEvent) args = NULL;

	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_double(args, "elapsed", seconds);
	lf_ui_frame_run_script(lf_ui_manager_get_frame(f->ui, LF_UI_MAP_WINDOW_NAME), LF_UI_SCRIPT_ON_UPDATE,
	                       args);
}

/* pixels of the sheet near an ink */
static guint
inked(
	LfMapCanvas *canvas,
	LfMapInk     ink,
	guint        tolerance
){
	guint8 rgba[4];

	lf_map_ink_get_color(ink, rgba);
	return lf_map_canvas_count_near(canvas, rgba, tolerance);
}

/* the sheet point of a place on the current tab, as shares of the sheet */
static void
place_point(
	Fx          *f,
	const gchar *name,
	gdouble     *u,
	gdouble     *v
){
	const LfMapPlace *places;
	LfMapTransform t;
	LfMapCanvas *canvas;
	LfMapModel *model;
	gdouble x;
	gdouble y;
	guint n;
	gint index;

	model = lf_ui_map_window_get_model(f->ui);
	canvas = lf_ui_map_window_get_canvas(f->ui);
	g_assert_nonnull(canvas);
	index = lf_map_model_find_place(model, name);
	g_assert_cmpint(index, >=, 0);
	places = lf_map_model_get_places(model, &n);
	lf_map_model_get_transform(model, lf_map_model_get_tab(model), (gdouble)lf_map_canvas_get_width(canvas),
	                           (gdouble)lf_map_canvas_get_height(canvas), &t);
	lf_map_transform_apply(&t, (gdouble)places[index].map_x + 0.5, (gdouble)places[index].map_y + 0.5, &x, &y);
	*u = x / (gdouble)lf_map_canvas_get_width(canvas);
	*v = y / (gdouble)lf_map_canvas_get_height(canvas);
}

static gboolean
shown(
	Fx          *f,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(f->ui, name);
	g_assert_nonnull(frame);
	return lf_ui_frame_is_shown(frame);
}

/* --- the town --- */

static void
test_town_tabs(
	Fx            *f,
	gconstpointer  data
){
	LfMapModel *model;
	LfMapCanvas *canvas;
	guint before;
	gdouble u;
	gdouble v;
	guint i;
	static const gchar *const filters[] = {
		"Towns", "Taverns", "Temples", "Homes", "Dungeons", "Graveyards", "Covens"
	};

	(void)data;
	model = lf_ui_map_window_get_model(f->ui);
	g_assert_nonnull(model);
	g_assert_true(lf_map_model_get_for_session(f->session) == model);
	g_assert_false(lf_ui_map_window_is_open(f->ui));

	/* the map key: the town's own sheet first */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "map"));
	g_assert_true(lf_ui_map_window_is_open(f->ui));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_MAP));
	g_assert_cmpint(lf_map_model_get_context(model), ==, LF_MAP_CONTEXT_TOWN);
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_TOWN);
	g_assert_nonnull(lf_map_model_get_town(model));
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), LF_TS_TOWN_NAME));
	canvas = lf_ui_map_window_get_canvas(f->ui);
	g_assert_nonnull(canvas);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_LINE, 30), >, 20);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_PLAYER, 12), >, 0);
	/* the dungeon tab is not offered here */
	g_assert_false(lf_ui_map_window_click(f->ui, "Dungeon"));
	g_assert_false(lf_ui_map_window_click(f->ui, "Style"));

	/* a personal map pin (M8) on the dungeon's location shows on the world */
	{
		g_autoptr(GError) error = NULL;
		LfMapPins *pins;

		pins = lf_map_pins_get_for_session(f->session);
		if (pins == NULL)
			pins = lf_map_pins_attach(f->session);
		g_assert_cmpuint(lf_map_pins_add(pins, "Crypt", LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, NULL, NULL, &error), >, 0);
		g_assert_no_error(error);
		g_assert_true(lf_map_model_refresh(model, f->session));
		g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_PIN, LF_MAP_TAB_WORLD), ==, 1);
		g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_PIN, LF_MAP_TAB_REGION), ==, 1);
	}

	/* the world: every place, the player's pixel, the pin */
	g_assert_true(lf_ui_map_window_click(f->ui, "World"));
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	/* the fixture's three locations, all revealed */
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_WORLD), ==, 3);
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), "3 places"));
	g_assert_true(shown(f, "MapWindowTowns"));
	g_assert_false(shown(f, "MapWindowTravel"));
	canvas = lf_ui_map_window_get_canvas(f->ui);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_PLAYER, 12), >, 0);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_PIN, 12), >, 0);

	/* zoomed in, a click on the dungeon's dot selects it */
	key(f, "+");
	key(f, "+");
	key(f, "+");
	key(f, "+");
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), >, 2.0);
	lf_map_model_set_tab(model, LF_MAP_TAB_REGION);
	lf_map_model_zoom(model, LF_MAP_TAB_REGION, 8.0);
	lf_map_model_centre_on(model, LF_MAP_TAB_REGION, 101.0, 200.5);
	place_point(f, LF_TS_DUNGEON_NAME, &u, &v);
	g_assert_true(lf_ui_map_window_click_sheet(f->ui, u, v));
	g_assert_cmpint(lf_map_model_get_selected(model), ==, lf_map_model_find_place(model, LF_TS_DUNGEON_NAME));
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), LF_TS_DUNGEON_NAME));
	g_assert_true(shown(f, "MapWindowTravel"));
	g_assert_false(lf_ui_map_window_click_sheet(f->ui, 2.0, 0.5));

	/* G7 (U10.1): the selection's crosshair flashes four times, half a second each */
	{
		gint ix;
		gint iy;
		guint k;

		g_assert_true(lf_ui_map_window_get_identify(f->ui, &ix, &iy));
		g_assert_cmpint(ix, ==, LF_TS_DUNGEON_X);
		g_assert_cmpint(iy, ==, LF_TS_DUNGEON_Y);
		for (k = 0; k < 4; k++) {
			elapse(f, 0.25);
			g_assert_true(lf_ui_map_window_get_identify(f->ui, NULL, NULL));
			elapse(f, 0.25);
			g_assert_false(lf_ui_map_window_get_identify(f->ui, NULL, NULL));
			elapse(f, 0.5);
			g_assert_cmpint(lf_ui_map_window_get_identify(f->ui, NULL, NULL), ==, k < 3);
		}
		elapse(f, 5.0);
		g_assert_false(lf_ui_map_window_get_identify(f->ui, NULL, NULL));
	}

	/* G7 (U10.1): the ports filter: the fixture's port town (MAPS.BSA's flag) stays,
	 * the dungeon goes */
	g_assert_true(shown(f, "MapWindowPorts"));
	before = lf_map_model_count_shown(model, LF_MAP_TAB_REGION);
	g_assert_true(lf_ui_map_window_click(f->ui, "Ports"));
	g_assert_cmpint(lf_map_model_get_filter(model) & LF_MAP_PLACE_PORTS, !=, 0);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, 1);
	g_assert_false(lf_map_model_place_shown(model, (guint)lf_map_model_find_place(model, LF_TS_DUNGEON_NAME), -1));
	{
		const LfMapPlace *places;
		guint n;
		guint k;

		places = lf_map_model_get_places(model, &n);
		for (k = 0; k < n; k++) {
			if (lf_map_model_place_shown(model, k, -1))
				g_assert_true(places[k].port);
		}
	}
	g_assert_true(lf_ui_map_window_click(f->ui, "Ports"));
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, before);
	lf_map_model_set_selected(model, lf_map_model_find_place(model, LF_TS_DUNGEON_NAME));

	/* the filters: every kind off hides every place, on again shows them */
	before = lf_map_model_count_shown(model, LF_MAP_TAB_REGION);
	g_assert_cmpuint(before, >=, 2);
	for (i = 0; i < G_N_ELEMENTS(filters); i++)
		g_assert_true(lf_ui_map_window_click(f->ui, filters[i]));
	g_assert_cmpint(lf_map_model_get_filter(model), ==, LF_MAP_PLACE_NONE);
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, 0);
	g_assert_cmpint(lf_map_model_get_selected(model), ==, -1);
	for (i = 0; i < G_N_ELEMENTS(filters); i++)
		g_assert_true(lf_ui_map_window_click(f->ui, filters[i]));
	g_assert_cmpuint(lf_map_model_count_shown(model, LF_MAP_TAB_REGION), ==, before);

	/* keys: Tab cycles the offered tabs, digits pick one, Escape closes */
	key(f, "Tab");
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_TOWN);
	key(f, "1");
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	key(f, "4");
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	g_assert_false(lf_ui_map_window_handle_key(f->ui, "F12"));
	key(f, "Escape");
	g_assert_false(lf_ui_map_window_is_open(f->ui));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_MAP));
	g_assert_false(lf_ui_map_window_handle_key(f->ui, "Tab"));
	g_assert_false(lf_ui_map_window_click(f->ui, "World"));
}

/* Travel hands the place to the classic travel map's popup */
static void
test_town_travel(
	Fx            *f,
	gconstpointer  data
){
	LfMapModel *model;

	(void)data;
	g_assert_true(lf_ui_map_window_open(f->ui, LF_MAP_TAB_WORLD));
	model = lf_ui_map_window_get_model(f->ui);
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	g_assert_false(lf_ui_map_window_click(f->ui, "Travel"));
	lf_map_model_set_selected(model, lf_map_model_find_place(model, LF_TS_DUNGEON_NAME));
	key(f, "Home");
	g_assert_true(lf_ui_map_window_click(f->ui, "Travel"));
	g_assert_false(lf_ui_map_window_is_open(f->ui));
	g_assert_true(lf_ui_travel_map_window_is_open(f->ui));
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(f->ui, NULL, NULL), ==, LF_TS_DUNGEON_NAME);
}

/* ui.map-window: classic keeps M and V; unified sends both here */
static void
test_town_styles(
	Fx            *f,
	gconstpointer  data
){
	LfMapModel *model;

	(void)data;
	model = lf_ui_map_window_get_model(f->ui);
	g_assert_false(lf_ui_map_window_handle_action(f->ui, "automap"));
	g_assert_false(lf_ui_map_window_handle_action(f->ui, "travel-map"));
	g_assert_false(lf_ui_map_window_handle_action(f->ui, "inventory"));

	g_object_set(f->world.config, "ui-map-window", LF_MAP_WINDOW_STYLE_UNIFIED, NULL);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_true(lf_ui_map_window_is_open(f->ui));
	g_assert_false(lf_ui_exterior_automap_window_is_open(f->ui));
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_TOWN);
	/* the travel key moves to the world, then closes */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "travel-map"));
	g_assert_true(lf_ui_map_window_is_open(f->ui));
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "travel-map"));
	g_assert_false(lf_ui_map_window_is_open(f->ui));
	g_assert_false(lf_ui_travel_map_window_is_open(f->ui));
	/* opened on the world from the travel key */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "travel-map"));
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_WORLD);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_false(lf_ui_map_window_is_open(f->ui));
}

/* the held map: raised over 0.3 s, painted, lowered by Escape */
static void
test_town_held(
	Fx            *f,
	gconstpointer  data
){
	LfHeldMap *held;
	LfMapCanvas *canvas;

	(void)data;
	held = lf_ui_map_window_get_held_map(f->ui);
	g_assert_nonnull(held);
	g_assert_false(lf_held_map_is_visible(held));

	/* ui.held-map: the map key raises it instead of the window */
	g_object_set(f->world.config, "ui-held-map", TRUE, NULL);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "map"));
	g_assert_false(lf_ui_map_window_is_open(f->ui));
	g_assert_true(lf_held_map_get_held(held));
	lf_ui_manager_update(f->ui, 0.1);
	g_assert_cmpfloat(lf_held_map_get_raise(held), >, 0.0);
	g_assert_cmpfloat(lf_held_map_get_raise(held), <, 1.0);
	lf_ui_manager_update(f->ui, 0.3);
	g_assert_cmpfloat(lf_held_map_get_raise(held), ==, 1.0);
	canvas = lf_ui_map_window_get_held_canvas(f->ui);
	g_assert_nonnull(canvas);
	g_assert_cmpuint(lf_map_canvas_get_width(canvas), ==, LF_UI_HELD_MAP_SHEET_WIDTH);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_PLAYER, 12), >, 0);
	/* it follows the player while held */
	lf_ui_manager_update(f->ui, 0.6);

	/* Escape lowers it; the window opens on the map key again */
	g_assert_true(lf_ui_windows_handle_action(f->ui, "pause"));
	g_assert_false(lf_held_map_get_held(held));
	lf_ui_manager_update(f->ui, 0.4);
	g_assert_false(lf_held_map_is_visible(held));
	g_object_set(f->world.config, "ui-held-map", FALSE, NULL);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "held-map"));
	g_assert_true(lf_held_map_get_held(held));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "map"));
	g_assert_true(lf_ui_map_window_is_open(f->ui));
	g_assert_false(lf_held_map_get_held(held));
}

/* classic mode: M is the local map, then the world map, then closed */
static void
test_classic_cycle_town(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_true(lf_ui_exterior_automap_window_is_open(f->ui));
	g_assert_false(lf_ui_travel_map_window_is_open(f->ui));
	g_assert_true(lf_ui_exterior_automap_window_wheel(f->ui, 1.0f));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_false(lf_ui_exterior_automap_window_is_open(f->ui));
	g_assert_true(lf_ui_travel_map_window_is_open(f->ui));
	g_assert_cmpint(lf_ui_travel_map_window_get_region(f->ui), ==, -1);
	g_assert_cmpuint(lf_ui_travel_map_window_find(f->ui, LF_TS_TOWN_NAME), ==, 1);
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(f->ui, NULL, NULL), ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_ui_travel_map_window_wheel(f->ui, 1.0f, 0.0f, 0.0f));
	g_assert_cmpfloat(lf_ui_travel_map_window_get_zoom(f->ui), >, 1.2f);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_false(lf_ui_travel_map_window_is_open(f->ui));
	g_assert_false(lf_ui_windows_any_open(f->ui));
}

/* indoors the world map is refused, so the second M closes the automap */
static void
test_classic_cycle_dungeon(
	Fx            *f,
	gconstpointer  data
){
	LfAutomapCamera *camera;
	gfloat before;

	(void)data;
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_true(lf_ui_automap_window_is_open(f->ui));
	camera = lf_ui_automap_window_get_camera(f->ui);
	g_assert_nonnull(camera);
	before = lf_automap_camera_get_zoom(camera);
	g_assert_true(lf_ui_automap_window_wheel(f->ui, 1.0f));
	g_assert_cmpfloat(lf_automap_camera_get_zoom(camera), <, before);
	g_assert_true(lf_ui_windows_handle_action(f->ui, "automap"));
	g_assert_false(lf_ui_automap_window_is_open(f->ui));
	g_assert_false(lf_ui_travel_map_window_is_open(f->ui));
}

/* unified: the wheel zooms, F finds on the world tab, m still closes */
static void
test_unified_find(
	Fx            *f,
	gconstpointer  data
){
	LfMapModel *model;
	const gchar *cursor;
	gdouble zoom;
	gchar keyname[2];

	(void)data;
	g_object_set(f->world.config, "ui-map-window", LF_MAP_WINDOW_STYLE_UNIFIED, NULL);
	g_assert_true(lf_ui_map_window_open(f->ui, LF_MAP_TAB_WORLD));
	model = lf_ui_map_window_get_model(f->ui);
	zoom = lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD);
	g_assert_true(lf_ui_map_window_wheel(f->ui, 1.0f));
	g_assert_cmpfloat(lf_map_model_get_zoom(model, LF_MAP_TAB_WORLD), >, zoom);

	key(f, "f");
	g_assert_true(g_str_has_prefix(lf_ui_map_window_get_status(f->ui), "Find: "));
	key(f, "z");
	key(f, "z");
	key(f, "Enter");
	g_assert_cmpstr(lf_ui_map_window_get_status(f->ui), ==, "No such place.");

	key(f, "f");
	keyname[1] = '\0';
	for (cursor = LF_TS_TOWN_NAME; *cursor != '\0'; cursor++) {
		keyname[0] = *cursor;
		key(f, keyname);
	}
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), "Find: "));
	key(f, "Enter");
	g_assert_cmpint(lf_map_model_get_selected(model), ==,
	                lf_map_model_find_place(model, LF_TS_TOWN_NAME));
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), LF_TS_TOWN_NAME));
	key(f, "m");
	g_assert_false(lf_ui_map_window_is_open(f->ui));
}

/* --- the dungeon --- */

static void
test_dungeon(
	Fx            *f,
	gconstpointer  data
){
	LfMapModel *model;
	LfMapCanvas *canvas;
	LfMapFloorPlan *plan;

	(void)data;
	/* the whole level known (the fixture's level is too small for the scan) */
	lf_automap_reveal_all(lf_session_get_automap(f->session));
	g_assert_true(lf_ui_map_window_open(f->ui, LF_MAP_TAB_WORLD));
	model = lf_ui_map_window_get_model(f->ui);
	/* inside is inside: the plan only, whatever was asked */
	g_assert_cmpint(lf_map_model_get_context(model), ==, LF_MAP_CONTEXT_DUNGEON);
	g_assert_cmpint(lf_map_model_get_tab(model), ==, LF_MAP_TAB_DUNGEON);
	g_assert_cmpuint(lf_map_model_get_tabs(model), ==, 1u << LF_MAP_TAB_DUNGEON);
	g_assert_false(lf_ui_map_window_click(f->ui, "World"));
	g_assert_false(lf_ui_map_window_click(f->ui, "Towns"));
	g_assert_nonnull(lf_map_model_get_geometry(model));
	g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_PLAYER, LF_MAP_TAB_DUNGEON), ==, 1);
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), "Classic"));

	/* the floor plan */
	g_assert_true(lf_ui_map_window_click(f->ui, "Style"));
	g_assert_cmpint(lf_map_model_get_dungeon_style(model), ==, LF_DUNGEON_MAP_STYLE_FLOOR);
	plan = lf_map_model_get_floor_plan(model);
	g_assert_nonnull(plan);
	g_assert_cmpuint(lf_map_floor_plan_get_floor_count(plan), >=, 1);
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), "Floor"));
	canvas = lf_ui_map_window_get_canvas(f->ui);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_FLOOR, 20), >, 50);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_LINE, 30), >, 20);
	g_assert_true(lf_ui_map_window_click(f->ui, "Down"));
	g_assert_true(lf_ui_map_window_click(f->ui, "Up"));
	/* a click on the plan centres it there */
	g_assert_true(lf_ui_map_window_click_sheet(f->ui, 0.25, 0.25));

	/* the inked 3D map: turned and tilted from the keys */
	key(f, "y");
	g_assert_cmpint(lf_map_model_get_dungeon_style(model), ==, LF_DUNGEON_MAP_STYLE_INKED);
	g_assert_false(shown(f, "MapWindowUp"));
	key(f, "q");
	key(f, "r");
	{
		gfloat yaw;
		gfloat pitch;

		lf_map_model_get_ink_angles(model, &yaw, &pitch);
		g_assert_cmpfloat(yaw, ==, 345.0f);
		g_assert_cmpfloat(pitch, ==, 65.0f);
	}
	/* f still tilts a dungeon; it does not start a find */
	key(f, "f");
	{
		gfloat yaw;
		gfloat pitch;

		lf_map_model_get_ink_angles(model, &yaw, &pitch);
		g_assert_cmpfloat(pitch, ==, 55.0f);
	}
	g_assert_null(strstr(lf_ui_map_window_get_status(f->ui), "Find:"));
	canvas = lf_ui_map_window_get_canvas(f->ui);
	g_assert_cmpuint(inked(canvas, LF_MAP_INK_LINE, 30), >, 50);
	g_assert_nonnull(strstr(lf_ui_map_window_get_status(f->ui), "Inked"));
	g_assert_false(lf_ui_map_window_click_sheet(f->ui, 0.5, 0.5));

	/* and round to the classic 3D render */
	g_assert_true(lf_ui_map_window_click(f->ui, "Style"));
	g_assert_cmpint(lf_map_model_get_dungeon_style(model), ==, LF_DUNGEON_MAP_STYLE_CLASSIC);
	key(f, "PageUp");
	key(f, "w");
	key(f, "e");
	key(f, "-");
	g_assert_true(lf_ui_map_window_close(f->ui));
	g_assert_false(lf_ui_map_window_close(f->ui));
}

/* --- lf.map.* --- */

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA);
}

static gchar *
lua_global(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	gchar *text;

	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_nonnull(scripting);
	/* a nil global is no value */
	if (!lrg_scripting_get_global(scripting, name, &value, &error))
		return NULL;
	if (G_VALUE_HOLDS_STRING(&value))
		text = g_value_dup_string(&value);
	else if (G_VALUE_HOLDS_BOOLEAN(&value))
		text = g_strdup(g_value_get_boolean(&value) ? "true" : "false");
	else if (G_VALUE_HOLDS_INT64(&value))
		text = g_strdup_printf("%" G_GINT64_FORMAT, g_value_get_int64(&value));
	else if (G_VALUE_HOLDS_DOUBLE(&value))
		text = g_strdup_printf("%g", g_value_get_double(&value));
	else
		text = g_strdup_value_contents(&value);
	if (G_IS_VALUE(&value))
		g_value_unset(&value);
	return text;
}

static const gchar map_script[] =
	"ok = lf.map.refresh()\n"
	"context = lf.map.context()\n"
	"tabs = lf.map.tabs()\n"
	"tab = lf.map.tab()\n"
	"to_world = lf.map.set_tab('world')\n"
	"to_dungeon = lf.map.set_tab('dungeon')\n"
	"places = lf.map.places()\n"
	"lf.map.set_filter('dungeons,covens')\n"
	"filter = lf.map.filter()\n"
	"dungeons = lf.map.places('world')\n"
	"towns_on = lf.map.toggle_filter('towns')\n"
	"bad_kind = pcall(lf.map.set_filter, 'castles')\n"
	"lf.map.set_filter('all')\n"
	"picked = lf.map.select('" LF_TS_DUNGEON_NAME "')\n"
	"selected = lf.map.selected()\n"
	"unknown = lf.map.select('Atlantis')\n"
	"added = lf.map.add_marker('camp', 300.5, 210.25)\n"
	"lf.map.refresh()\n"
	"customs = lf.map.markers('custom')\n"
	"on_world = lf.map.markers('custom', 'world')\n"
	"off_map = pcall(lf.map.add_marker, 'sea', -3, 4)\n"
	"cleared = lf.map.clear_markers()\n"
	"lf.map.refresh()\n"
	"customs_after = lf.map.markers('custom')\n"
	"zoom = lf.map.zoom(2)\n"
	"panned = lf.map.pan(0.1, 0.1)\n"
	"world_point = lf.map.convert('town', 512, 512, 'world')\n"
	"no_point = lf.map.convert('world', 3, 3, 'dungeon')\n"
	"style = lf.map.style()\n"
	"styled = lf.map.set_style('inked')\n"
	"style_after = lf.map.style()\n"
	"bad_style = pcall(lf.map.set_style, 'oil')\n"
	"floors = lf.map.floors()\n"
	"floor = lf.map.floor()\n"
	"set_floor = lf.map.set_floor(3)\n"
	"no_window = pcall(lf.map.open)\n"
	"no_held = pcall(lf.map.hold, true)\n";

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	static const gchar *const expected[][2] = {
		{ "ok", "true" },
		{ "context", "town" },
		{ "tabs", "world,region,town" },
		{ "tab", "region" },
		{ "to_world", "true" },
		{ "to_dungeon", "false" },
		{ "places", "3" },
		{ "filter", "dungeons,covens" },
		{ "towns_on", "true" },
		{ "bad_kind", "false" },
		{ "picked", "true" },
		{ "selected", LF_TS_DUNGEON_NAME },
		{ "unknown", "false" },
		{ "added", "1" },
		{ "customs", "1" },
		{ "on_world", "1" },
		{ "off_map", "false" },
		{ "cleared", "1" },
		{ "customs_after", "0" },
		{ "zoom", "2" },
		{ "panned", "true" },
		{ "no_point", "nil" },
		{ "style", "classic" },
		{ "styled", "true" },
		{ "style_after", "inked" },
		{ "bad_style", "false" },
		{ "floors", "0" },
		{ "floor", "-1" },
		{ "set_floor", "false" },
		{ "no_window", "false" },
		{ "no_held", "false" }
	};
	guint i;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	path = g_build_filename(f->world.root, "map.lua", NULL);
	g_assert_true(g_file_set_contents(path, map_script, -1, NULL));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	if (owner == NULL)
		g_error("map.lua failed to load: %s", error->message);
	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		g_autofree gchar *value = NULL;

		value = lua_global(host, owner, expected[i][0]);
		if (g_strcmp0(expected[i][1], "nil") == 0 && (value == NULL || strstr(value, "NULL") != NULL ||
		                                              *value == '\0' || strstr(value, "invalid") != NULL))
			continue;
		if (g_strcmp0(value, expected[i][1]) != 0 && strcmp(expected[i][0], "zoom") == 0 &&
		    g_strcmp0(value, "2.0") == 0)
			continue;
		if (g_strcmp0(value, expected[i][1]) != 0)
			g_error("lf.map script: %s is %s, not %s", expected[i][0], value, expected[i][1]);
	}
	/* the script's conversion is the model's; the town's middle is its
	 * map pixel's middle and back */
	{
		g_autofree gchar *point = NULL;
		g_autofree gchar *want = NULL;
		LfMapModel *model;
		gdouble w;
		gdouble h;
		gdouble x;
		gdouble y;
		gdouble rect[4];

		model = lf_map_model_get_for_session(f->session);
		g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_TOWN, 512.0, 512.0, LF_MAP_TAB_WORLD, &x, &y));
		want = g_strdup_printf("%.3f,%.3f", x, y);
		point = lua_global(host, owner, "world_point");
		g_assert_cmpstr(point, ==, want);
		g_assert_true(lf_map_model_get_extent(model, LF_MAP_TAB_TOWN, rect));
		w = rect[2];
		h = rect[3];
		g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_TOWN, w * 0.5, h * 0.5, LF_MAP_TAB_WORLD, &x, &y));
		g_assert_cmpfloat_with_epsilon(x, LF_TS_TOWN_X + 0.5, 1e-9);
		g_assert_cmpfloat_with_epsilon(y, LF_TS_TOWN_Y + 0.5, 1e-9);
		g_assert_true(lf_map_model_convert(model, LF_MAP_TAB_WORLD, x + 0.01, y, LF_MAP_TAB_TOWN, &x, &y));
		g_assert_cmpfloat_with_epsilon(x, w * 0.5 + 5.12, 1e-6);
		g_assert_cmpfloat_with_epsilon(y, h * 0.5, 1e-6);
		/* another pixel is not this town */
		g_assert_false(lf_map_model_convert(model, LF_MAP_TAB_WORLD, 3.0, 3.0, LF_MAP_TAB_TOWN, &x, &y));
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-map/town/tabs", Fx, NULL, fx_setup_town, test_town_tabs, fx_teardown);
	g_test_add("/ui-map/town/travel", Fx, NULL, fx_setup_town, test_town_travel, fx_teardown);
	g_test_add("/ui-map/town/styles", Fx, NULL, fx_setup_town, test_town_styles, fx_teardown);
	g_test_add("/ui-map/town/classic-cycle", Fx, NULL, fx_setup_town, test_classic_cycle_town, fx_teardown);
	g_test_add("/ui-map/town/find", Fx, NULL, fx_setup_town, test_unified_find, fx_teardown);
	g_test_add("/ui-map/dungeon/classic-cycle", Fx, NULL, fx_setup_dungeon, test_classic_cycle_dungeon,
	           fx_teardown);
	g_test_add("/ui-map/town/held", Fx, NULL, fx_setup_town, test_town_held, fx_teardown);
	g_test_add("/ui-map/dungeon", Fx, NULL, fx_setup_dungeon, test_dungeon, fx_teardown);
	g_test_add("/ui-map/script", Fx, NULL, fx_setup_town, test_script, fx_teardown);
	return g_test_run();
}
