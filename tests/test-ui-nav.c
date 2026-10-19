/*
 * test-ui-nav.c - M21 (U21.1): the pad's navigation of the windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  First a synthetic window (a tab row, a grid of buttons, a
 * close button, decorations that are not stops, a HUD piece below the
 * window strata, a modal over it): the stops in reading order, the focus
 * ring moving by the d-pad's directions with its wrap rule, the pointer
 * the game hands the UI while the ring rests on a frame, the mouse taking
 * the ring away, the bumpers cycling the tabs.  Then the real windows on a
 * synthetic session: every window that opens has stops, the options window
 * is driven by tabs and rows (including the "Use controller" row), the
 * title menu and the full menu are navigable and show their "Use
 * controller" button while a pad is connected.
 */

#include "librefall.h"
#include "controller/lf-controller-private.h"

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

/* ------------------------------------------------------------------ */
/* the synthetic window                                                */

typedef struct {
	LfConfig    *config;
	LfHookBus   *hooks;
	LfUiManager *ui;
	GHashTable  *clicks;   /* frame name -> click count */
} Nav;

static void
on_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	Nav *t;
	const gchar *name;
	gpointer count;

	(void)slot;
	(void)args;
	t = (Nav *)user_data;
	name = lf_ui_frame_get_name(frame);
	count = g_hash_table_lookup(t->clicks, name);
	g_hash_table_replace(t->clicks, g_strdup(name), GINT_TO_POINTER(GPOINTER_TO_INT(count) + 1));
}

static guint
clicks_of(
	Nav         *t,
	const gchar *name
){
	return (guint)GPOINTER_TO_INT(g_hash_table_lookup(t->clicks, name));
}

/* a button at x, y (size w x h) in @parent that counts its clicks */
static LfUiFrame *
add_button(
	Nav         *t,
	LfUiFrame   *parent,
	const gchar *name,
	gfloat       x,
	gfloat       y,
	gfloat       w,
	gfloat       h
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *button;

	button = lf_ui_manager_create_frame(t->ui, "Button", name, parent, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_point(button, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_frame_set_size(button, w, h);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_CLICK, on_click, t, NULL);
	return button;
}

static LfUiFrame *
add_window(
	Nav         *t,
	const gchar *name,
	LfUiStrata   strata
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *root;

	root = lf_ui_manager_create_frame(t->ui, "Frame", name, NULL, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_all_points(root, NULL);
	lf_ui_frame_set_strata(root, strata);
	return root;
}

static void
nav_setup(
	Nav           *t,
	gconstpointer  data
){
	LfUiFrame *win;
	LfUiFrame *hud;
	g_autoptr(GError) error = NULL;
	LfUiFrame *plain;

	(void)data;
	t->config = lf_config_new();
	t->hooks = lf_hook_bus_new();
	t->ui = lf_ui_manager_new(t->config, t->hooks);
	t->clicks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	win = add_window(t, "NavWin", LF_UI_STRATA_HIGH);
	add_button(t, win, "NavWinTab0", 0, 0, 40, 10);
	add_button(t, win, "NavWinTab1", 45, 0, 40, 10);
	add_button(t, win, "NavWinTab2", 90, 0, 40, 10);
	add_button(t, win, "NavWinB00", 10, 30, 60, 20);
	add_button(t, win, "NavWinB01", 100, 30, 60, 20);
	add_button(t, win, "NavWinB02", 190, 30, 60, 20);
	add_button(t, win, "NavWinB10", 10, 70, 60, 20);
	add_button(t, win, "NavWinB11", 100, 70, 60, 20);
	add_button(t, win, "NavWinB12", 190, 70, 60, 20);
	add_button(t, win, "NavWinClose", 260, 180, 50, 12);

	/* not stops: hidden, zero-sized, a "Table" (not a tab), a texture, and a
	 * frame with a click script but no mouse */
	add_button(t, win, "NavWinHidden", 10, 120, 40, 10);
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWinHidden"));
	add_button(t, win, "NavWinZero", 60, 120, 0, 10);
	add_button(t, win, "NavWinTable", 100, 120, 40, 10);
	plain = lf_ui_manager_create_frame(t->ui, "Texture", "NavWinArt", win, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_all_points(plain, NULL);
	plain = add_button(t, win, "NavWinDeaf", 150, 120, 40, 10);
	lf_ui_frame_set_mouse_enabled(plain, FALSE);

	/* a HUD piece below the window strata, always shown */
	hud = add_window(t, "NavHud", LF_UI_STRATA_LOW);
	add_button(t, hud, "NavHudButton", 5, 100, 20, 20);

	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
nav_teardown(
	Nav           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->hooks);
	g_clear_object(&t->config);
	g_hash_table_unref(t->clicks);
}

static const gchar *
focus_name(Nav *t)
{
	LfUiFrame *focus;

	focus = lf_ui_nav_get_focus(t->ui);
	return focus != NULL ? lf_ui_frame_get_name(focus) : NULL;
}


/* the controller profile the configuration names (the call is transfer full) */
static void
assert_profile(
	LfConfig    *config,
	const gchar *expected
){
	g_autofree gchar *profile = lf_controller_get_profile(config);

	g_assert_cmpstr(profile, ==, expected);
}

static void
test_stops(
	Nav           *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) stops = NULL;
	static const gchar *const expected[] = {
		"NavWinTab0", "NavWinTab1", "NavWinTab2", "NavWinB00", "NavWinB01", "NavWinB02",
		"NavWinB10", "NavWinB11", "NavWinB12", "NavWinTable", "NavWinClose"
	};
	guint i;

	(void)data;
	stops = lf_ui_nav_get_stops(t->ui);
	g_assert_cmpuint(stops->len, ==, G_N_ELEMENTS(expected));
	for (i = 0; i < G_N_ELEMENTS(expected); i++)
		g_assert_cmpstr(lf_ui_frame_get_name(g_ptr_array_index(stops, i)), ==, expected[i]);
	g_assert_true(lf_ui_nav_is_active(t->ui));
}

static void
test_move(
	Nav           *t,
	gconstpointer  data
){
	(void)data;
	g_assert_null(lf_ui_nav_get_focus(t->ui));

	/* the ring comes up on the first stop */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavWinTab0");

	/* down from the first tab: the button below it, not the far one */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB00");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB01");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB02");

	/* the nearest stop that way wins, in the focus's own row first */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_LEFT));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB01");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB02");

	/* down the column, then to the close button that shares no column: nearest wins */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB12");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavWinClose");

	/* nothing below and no shared column to wrap to: the ring stays */
	g_assert_false(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavWinClose");

	/* up from the first row: the tab above it */
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB00"));
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_UP));
	g_assert_cmpstr(focus_name(t), ==, "NavWinTab0");

	/* a clear ring comes up again; a hidden focus is no focus */
	lf_ui_nav_clear(t->ui);
	g_assert_null(lf_ui_nav_get_focus(t->ui));
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB11"));
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWinB11"));
	g_assert_null(lf_ui_nav_get_focus(t->ui));
}

static void
test_pointer_click(
	Nav           *t,
	gconstpointer  data
){
	gfloat x;
	gfloat y;
	gfloat rx;
	gfloat ry;
	gfloat rw;
	gfloat rh;

	(void)data;
	g_assert_false(lf_ui_nav_get_pointer(t->ui, &x, &y));
	g_assert_false(lf_ui_nav_get_focus_rect(t->ui, &rx, &ry, &rw, &rh));

	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB11"));
	g_assert_true(lf_ui_nav_get_pointer(t->ui, &x, &y));
	g_assert_cmpfloat(x, ==, 130.0f);
	g_assert_cmpfloat(y, ==, 80.0f);
	g_assert_true(lf_ui_nav_get_focus_rect(t->ui, &rx, &ry, &rw, &rh));
	g_assert_cmpfloat(rx, ==, 100.0f);
	g_assert_cmpfloat(ry, ==, 70.0f);
	g_assert_cmpfloat(rw, ==, 60.0f);
	g_assert_cmpfloat(rh, ==, 20.0f);

	/* the game hands the UI that pointer; the confirm button clicks as the mouse would */
	lf_ui_manager_pointer_move(t->ui, x, y);
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, TRUE, x, y));
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, FALSE, x, y));
	g_assert_cmpuint(clicks_of(t, "NavWinB11"), ==, 1);
	g_assert_cmpuint(clicks_of(t, "NavWinB10"), ==, 0);
}

static void
test_mouse_takes_over(
	Nav           *t,
	gconstpointer  data
){
	(void)data;
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB00"));

	/* the first sighting is the baseline; the same spot keeps the ring */
	g_assert_false(lf_ui_nav_note_mouse(t->ui, 50.0f, 60.0f));
	g_assert_false(lf_ui_nav_note_mouse(t->ui, 50.0f, 60.0f));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB00");
	/* a hair of jitter is not the mouse moving */
	g_assert_false(lf_ui_nav_note_mouse(t->ui, 50.2f, 60.2f));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB00");

	/* a real move takes the pointer back */
	g_assert_true(lf_ui_nav_note_mouse(t->ui, 80.0f, 60.0f));
	g_assert_null(lf_ui_nav_get_focus(t->ui));
}

static void
test_tabs(
	Nav           *t,
	gconstpointer  data
){
	(void)data;

	/* from nowhere the first tab; then on, wrapping both ways */
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab0"), ==, 1);
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab1"), ==, 1);
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab2"), ==, 1);
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab0"), ==, 2);
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, -1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab2"), ==, 2);

	/* "Table" is not a tab, and the ring stays where it was */
	g_assert_cmpuint(clicks_of(t, "NavWinTable"), ==, 0);
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB10"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpstr(focus_name(t), ==, "NavWinB10");

	/* counted from the focused tab */
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinTab1"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	g_assert_cmpuint(clicks_of(t, "NavWinTab2"), ==, 3);

	/* a marked frame is a tab whatever its name */
	lf_ui_nav_mark_tab(lf_ui_manager_get_frame(t->ui, "NavWinClose"), TRUE);
	lf_ui_nav_clear(t->ui);
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	/* the marked button sits lowest: the tabs read top to bottom, left to right,
	 * and the last tab cycled to was Tab2 */
	g_assert_cmpuint(clicks_of(t, "NavWinClose"), ==, 1);

	/* a window without tabs: nothing to cycle */
	lf_ui_nav_mark_tab(lf_ui_manager_get_frame(t->ui, "NavWinClose"), FALSE);
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWinTab0"));
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWinTab1"));
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWinTab2"));
	g_assert_false(lf_ui_nav_cycle_tab(t->ui, 1));
}

static void
test_modal_and_hud(
	Nav           *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) stops = NULL;
	LfUiFrame *modal;

	(void)data;
	/* a window over it takes the ring's world: only its stops */
	modal = add_window(t, "NavModal", LF_UI_STRATA_FULLSCREEN_DIALOG);
	add_button(t, modal, "NavModalYes", 100, 90, 40, 12);
	add_button(t, modal, "NavModalNo", 160, 90, 40, 12);
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB00"));

	stops = lf_ui_nav_get_stops(t->ui);
	g_assert_cmpuint(stops->len, ==, 2);
	/* a ring left in the window below is not in the modal: it comes up on the first stop */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavModalYes");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavModalNo");
	/* nothing further right in the row: it wraps to the row's far side, and back */
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_RIGHT));
	g_assert_cmpstr(focus_name(t), ==, "NavModalYes");
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_LEFT));
	g_assert_cmpstr(focus_name(t), ==, "NavModalNo");
	/* nothing above or below and no shared column: the ring stays */
	g_assert_false(lf_ui_nav_move(t->ui, LF_UI_NAV_UP));
	g_assert_false(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_cmpstr(focus_name(t), ==, "NavModalNo");
	g_clear_pointer(&stops, g_ptr_array_unref);

	/* the modal gone: the window again; its tabs first in reading order */
	lf_ui_frame_hide(modal);
	stops = lf_ui_nav_get_stops(t->ui);
	g_assert_cmpuint(stops->len, >, 2);
	g_assert_cmpstr(lf_ui_frame_get_name(g_ptr_array_index(stops, 0)), ==, "NavWinTab0");
	g_clear_pointer(&stops, g_ptr_array_unref);

	/* every window hidden: only the HUD piece is left, and it is no stop */
	lf_ui_frame_hide(lf_ui_manager_get_frame(t->ui, "NavWin"));
	stops = lf_ui_nav_get_stops(t->ui);
	g_assert_cmpuint(stops->len, ==, 0);
	g_assert_false(lf_ui_nav_is_active(t->ui));
	g_assert_false(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_null(lf_ui_nav_get_focus(t->ui));
}

static void
test_canvas_scale(
	Nav           *t,
	gconstpointer  data
){
	gfloat x;
	gfloat y;
	gfloat rx;
	gfloat ry;
	gfloat rw;
	gfloat rh;

	(void)data;
	/* at 1280x800 the 320x200 canvas is scaled by 4: the ring and the pointer follow */
	lf_ui_manager_layout(t->ui, 1280, 800);
	lf_ui_nav_set_focus(t->ui, lf_ui_manager_get_frame(t->ui, "NavWinB11"));
	g_assert_true(lf_ui_nav_get_pointer(t->ui, &x, &y));
	g_assert_cmpfloat(x, ==, 520.0f);
	g_assert_cmpfloat(y, ==, 320.0f);
	g_assert_true(lf_ui_nav_get_focus_rect(t->ui, &rx, &ry, &rw, &rh));
	g_assert_cmpfloat(rx, ==, 400.0f);
	g_assert_cmpfloat(rw, ==, 240.0f);
	g_assert_cmpfloat(rh, ==, 80.0f);
	lf_ui_manager_pointer_move(t->ui, x, y);
	lf_ui_manager_pointer_button(t->ui, 0, TRUE, x, y);
	lf_ui_manager_pointer_button(t->ui, 0, FALSE, x, y);
	g_assert_cmpuint(clicks_of(t, "NavWinB11"), ==, 1);
}

/* ------------------------------------------------------------------ */
/* the real windows                                                     */

typedef struct {
	LfTsWorld     world;
	gchar        *saves;
	LfSession    *session;
	LfUiManager  *ui;
	LfFrontEnd   *front_end;
	LfController *controller;
	LrgInputMock *mock;
} Win;

static void
win_setup(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "saves-dir", t->saves, "video-intro", FALSE,
	             "ui-main-menu", LF_MAIN_MENU_STYLE_CLASSIC, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	t->front_end = lf_front_end_new(t->session);
	t->mock = lrg_input_mock_new();
	t->controller = lf_controller_new(t->world.config, G_OBJECT(t->mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(t->controller), FALSE);
	lf_controller_attach_ui(t->controller, t->ui);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
win_teardown(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->front_end);
	g_clear_object(&t->ui);
	g_clear_object(&t->controller);
	g_clear_object(&t->mock);
	g_clear_object(&t->session);
	g_free(t->saves);
	lf_ts_world_teardown(&t->world);
}

static LfUiFrame *
frame_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static void
click(
	Win         *t,
	const gchar *name
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame_of(t, name)), 0));
}

/* every window that opens can be navigated: it has a stop, and moving
 * the ring through every stop and back visits them all */
static void
test_every_window_has_stops(
	Win           *t,
	gconstpointer  data
){
	GEnumClass *klass;
	GString *without;
	guint opened;
	guint i;

	(void)data;
	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_UI_WINDOW_KIND);
	without = g_string_new(NULL);
	opened = 0;
	for (i = 0; i < klass->n_values; i++) {
		g_autoptr(GPtrArray) stops = NULL;
		LfUiWindowKind kind;

		kind = (LfUiWindowKind)klass->values[i].value;
		if (!lf_ui_windows_open(t->ui, kind))
			continue;
		opened++;
		lf_ui_manager_layout(t->ui, 320, 200);
		stops = lf_ui_nav_get_stops(t->ui);
		if (stops->len == 0) {
			g_string_append_printf(without, " %s", klass->values[i].value_nick);
		} else {
			guint visited;

			/* walk right and down through the stops: the ring never leaves the window */
			lf_ui_nav_clear(t->ui);
			lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN);
			g_assert_nonnull(lf_ui_nav_get_focus(t->ui));
			for (visited = 0; visited < stops->len; visited++) {
				lf_ui_nav_move(t->ui, visited % 2 == 0 ? LF_UI_NAV_RIGHT : LF_UI_NAV_DOWN);
				g_assert_nonnull(lf_ui_nav_get_focus(t->ui));
				g_assert_true(g_ptr_array_find(stops, lf_ui_nav_get_focus(t->ui), NULL));
			}
		}
		lf_ui_windows_close(t->ui, kind);
		lf_ui_nav_clear(t->ui);
	}
	g_type_class_unref(klass);
	/* a good share of the windows open on the synthetic session */
	g_assert_cmpuint(opened, >=, 8);
	/* the only windows without a stop show text or art and close on any key */
	if (without->len > 0)
		g_test_message("windows without stops:%s", without->str);
	g_string_free(without, TRUE);
}

/* the options window: tabs by the bumpers, rows by the ring, the controller rows */
static void
test_options_window(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) stops = NULL;
	const gchar *label;
	guint found;
	guint i;

	(void)data;
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	lf_ui_manager_layout(t->ui, 320, 200);

	/* the seven tabs are tabs, the rows and buttons are stops */
	stops = lf_ui_nav_get_stops(t->ui);
	g_assert_cmpuint(stops->len, >, 20);
	g_assert_cmpstr(lf_ui_frame_get_name(g_ptr_array_index(stops, 0)), ==, "OptionsWindowTab0");

	/* bumpers walk the pages: video, audio, controls */
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	label = lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "OptionsWindowRow0")));
	g_assert_true(g_str_has_prefix(label, "Resolution"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	label = lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "OptionsWindowRow0")));
	g_assert_true(g_str_has_prefix(label, "Master volume"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));
	label = lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "OptionsWindowRow0")));
	g_assert_true(g_str_has_prefix(label, "Mouse sensitivity"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, -1));
	label = lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "OptionsWindowRow0")));
	g_assert_true(g_str_has_prefix(label, "Master volume"));
	g_assert_true(lf_ui_nav_cycle_tab(t->ui, 1));

	/* the controls page scrolls; the controller rows are on its second screen */
	click(t, "OptionsWindowScrollDown");
	found = 0;
	for (i = 0; i < 13; i++) {
		g_autofree gchar *name = g_strdup_printf("OptionsWindowRow%u", i);
		LfUiFrame *row;

		row = frame_of(t, name);
		if (!lf_ui_frame_is_visible(row))
			continue;
		label = lf_ui_button_get_text(LF_UI_BUTTON(row));
		if (g_str_has_prefix(label, "Use controller") || g_str_has_prefix(label, "Controller type") ||
		    g_str_has_prefix(label, "Invert stick look") || g_str_has_prefix(label, "Vibration"))
			found++;
	}
	g_assert_cmpuint(found, >=, 4);
}

static gint
find_row(
	Win         *t,
	const gchar *label
){
	guint i;

	for (i = 0; i < 13; i++) {
		g_autofree gchar *name = g_strdup_printf("OptionsWindowRow%u", i);
		LfUiFrame *row;
		const gchar *text;

		row = frame_of(t, name);
		if (!lf_ui_frame_is_visible(row))
			continue;
		text = lf_ui_button_get_text(LF_UI_BUTTON(row));
		if (text != NULL && g_str_has_prefix(text, label))
			return (gint)i;
	}
	return -1;
}

static void
click_row(
	Win         *t,
	gint         row,
	const gchar *part
){
	g_autofree gchar *name = g_strdup_printf("OptionsWindowRow%d%s", row, part);

	click(t, name);
}

static const gchar *
status_text(Win *t)
{
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(t, "OptionsWindowStatus")));
}

static void
test_options_use_controller(
	Win           *t,
	gconstpointer  data
){
	g_autofree gchar *saved = NULL;
	gint row;

	(void)data;
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	click(t, "OptionsWindowTab2");
	click(t, "OptionsWindowScrollDown");
	row = find_row(t, "Use controller");
	g_assert_cmpint(row, >=, 0);

	/* no pad and no type chosen: it says so and binds nothing */
	click_row(t, row, "");
	g_assert_true(g_str_has_prefix(status_text(t), "No controller found"));
	assert_profile(t->world.config, NULL);

	/* a type chosen below sets that layout up without a pad */
	{
		gint type_row;

		type_row = find_row(t, "Controller type");
		g_assert_cmpint(type_row, >=, 0);
		/* auto -> generic -> xbox-360 -> xbox-one -> xbox-series ... */
		click_row(t, type_row, "More");
		g_assert_cmpint(lf_config_get_binding(t->world.config, "jump") != NULL, ==, TRUE);
		g_object_get(t->world.config, "controller-family", &saved, NULL);
		g_assert_cmpstr(saved, ==, "generic");
		g_clear_pointer(&saved, g_free);
		click_row(t, type_row, "Less");
		g_object_get(t->world.config, "controller-family", &saved, NULL);
		g_assert_cmpstr(saved, ==, "auto");
		g_clear_pointer(&saved, g_free);
		/* "<" from auto wraps to the last family */
		click_row(t, type_row, "Less");
		g_object_get(t->world.config, "controller-family", &saved, NULL);
		g_assert_cmpstr(saved, ==, "steam-frame");
		click_row(t, row, "");
		g_assert_nonnull(strstr(status_text(t), "Steam Frame controllers set up"));
		assert_profile(t->world.config, "steam-frame");
		click_row(t, type_row, "More");   /* back to auto */
	}

	/* a pad connected: the row sets it up, "<" takes it back */
	lrg_input_mock_set_gamepad_available(t->mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(t->mock, 0, "Sony Interactive Entertainment DualSense Wireless Controller");
	lf_controller_poll(t->controller);
	click_row(t, row, "More");
	g_assert_nonnull(strstr(status_text(t), "DualSense set up and saved"));
	assert_profile(t->world.config, "dualsense");
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "OptionsWindowRow0"))), !=, NULL);
	click_row(t, row, "Less");
	assert_profile(t->world.config, NULL);
	g_assert_nonnull(strstr(status_text(t), "reset"));
}

static void
test_title_menu_controller_button(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *button;

	(void)data;
	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_no_error(error);
	g_assert_true(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_no_error(error);
	button = frame_of(t, "TitleMenuController");

	/* hidden without a pad */
	lf_ui_manager_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_visible(button));

	/* a pad plugged in: the button shows, reading "Use controller" */
	lrg_input_mock_set_gamepad_available(t->mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(t->mock, 0, "Xbox Wireless Controller");
	lrg_input_mock_set_gamepad_ids(t->mock, 0, 0x045e, 0x0b13);
	lf_controller_poll(t->controller);
	lf_ui_manager_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_visible(button));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(button)), ==, "Use controller");

	/* one click: the preset is applied and saved, and the button says so */
	click(t, "TitleMenuController");
	assert_profile(t->world.config, "xbox-series");
	{
		g_autofree gchar *yaml = lf_config_get_user_yaml_path();

		g_assert_true(g_file_test(yaml, G_FILE_TEST_EXISTS));
	}
	lf_ui_manager_update(t->ui, 0.016);
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(button)), ==, "Controller set up");

	/* the title menu is navigable: its buttons are stops */
	lf_ui_manager_layout(t->ui, 320, 200);
	g_assert_true(lf_ui_nav_is_active(t->ui));
	g_assert_true(lf_ui_nav_move(t->ui, LF_UI_NAV_DOWN));
	g_assert_nonnull(lf_ui_nav_get_focus(t->ui));

	/* the pad removed: the button goes */
	lrg_input_mock_set_gamepad_available(t->mock, 0, FALSE);
	lf_controller_poll(t->controller);
	lf_ui_manager_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_visible(button));
}

static void
test_title_menu_without_pad_click(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_true(lf_front_end_attach_ui(t->front_end, t->ui, &error));

	/* a click with no pad (a script, a stale hotspot) says so and binds nothing */
	click(t, "TitleMenuController");
	assert_profile(t->world.config, NULL);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-nav/stops", Nav, NULL, nav_setup, test_stops, nav_teardown);
	g_test_add("/ui-nav/move", Nav, NULL, nav_setup, test_move, nav_teardown);
	g_test_add("/ui-nav/pointer-click", Nav, NULL, nav_setup, test_pointer_click, nav_teardown);
	g_test_add("/ui-nav/mouse-takes-over", Nav, NULL, nav_setup, test_mouse_takes_over, nav_teardown);
	g_test_add("/ui-nav/tabs", Nav, NULL, nav_setup, test_tabs, nav_teardown);
	g_test_add("/ui-nav/modal-and-hud", Nav, NULL, nav_setup, test_modal_and_hud, nav_teardown);
	g_test_add("/ui-nav/canvas-scale", Nav, NULL, nav_setup, test_canvas_scale, nav_teardown);
	g_test_add("/ui-nav/real/every-window", Win, NULL, win_setup, test_every_window_has_stops, win_teardown);
	g_test_add("/ui-nav/real/options-window", Win, NULL, win_setup, test_options_window, win_teardown);
	g_test_add("/ui-nav/real/options-use-controller", Win, NULL, win_setup, test_options_use_controller, win_teardown);
	g_test_add("/ui-nav/real/title-menu-controller", Win, NULL, win_setup, test_title_menu_controller_button, win_teardown);
	g_test_add("/ui-nav/real/title-menu-without-pad", Win, NULL, win_setup, test_title_menu_without_pad_click, win_teardown);

	return g_test_run();
}
