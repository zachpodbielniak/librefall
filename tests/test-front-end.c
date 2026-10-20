/*
 * test-front-end.c - the front end: title menu, stages, options window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic (U4.7): a full LfSession on the synthetic world of
 * lf-test-session plus the synthetic M3 data, an LfUiManager without a
 * GPU (320x200 canvas, scale 1) with the built-in windows and the HUD.
 * The front end's UI binding (title menu, HUD, Escape, loads from the
 * title), the options window (pages, steps, saving to the user YAML of
 * the isolated $XDG_CONFIG_HOME, key rebinding) and the lf.frontend
 * script API are driven through the public API, frame clicks and the
 * manager's pointer and key routing.  Character creation is U4.2's:
 * the tests accept both its stub (the quick start) and the real flow.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#include <math.h>
#include <string.h>

typedef struct {
	LfTsWorld    world;
	gchar       *saves;
	LfSession   *session;
	LfUiManager *ui;
	LfFrontEnd  *front_end;
	guint        stages;
	guint        started;
} Fe;

/* ------------------------------------------------------------------ */
/* fixture                                                            */
/* ------------------------------------------------------------------ */

static void
count_stage(
	LfFrontEnd      *front_end,
	LfFrontEndStage  stage,
	gpointer         user_data
){
	(void)front_end;
	(void)stage;
	((Fe *)user_data)->stages++;
}

static void
count_started(
	LfFrontEnd *front_end,
	gpointer    user_data
){
	(void)front_end;
	((Fe *)user_data)->started++;
}

static void
fe_setup(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	/* these cases are the classic title's; the full menu (M8) is
	 * test-main-menu.c's */
	g_object_set(t->world.config, "saves-dir", t->saves, "video-intro", FALSE,
	             "ui-main-menu", LF_MAIN_MENU_STYLE_CLASSIC, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	t->front_end = lf_front_end_new(t->session);
	g_signal_connect(t->front_end, "stage-changed", G_CALLBACK(count_stage), t);
	g_signal_connect(t->front_end, "game-started", G_CALLBACK(count_started), t);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
fe_teardown(
	Fe            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->front_end);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_free(t->saves);
	lf_ts_world_teardown(&t->world);
}

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

static LfUiFrame *
frame_of(
	Fe          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static gboolean
visible(
	Fe          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	return frame != NULL && lf_ui_frame_is_visible(frame);
}

static void
click(
	Fe          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	if (!lf_ui_frame_is_visible(frame))
		g_error("%s is not visible", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* a pointer click at virtual coordinates (scale 1 without a skin) */
static void
click_at(
	Fe     *t,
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
	Fe          *t,
	const gchar *name
){
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(t, name)));
}

static void
assert_rect(
	Fe          *t,
	const gchar *name,
	gfloat       x,
	gfloat       y,
	gfloat       w,
	gfloat       h
){
	LfUiRect rect;

	lf_ui_manager_layout(t->ui, 320, 200);
	g_assert_true(lf_ui_frame_get_rect(frame_of(t, name), &rect));
	if (fabsf(rect.x - x) > 0.01f || fabsf(rect.y - y) > 0.01f ||
	    fabsf(rect.width - w) > 0.01f || fabsf(rect.height - h) > 0.01f)
		g_error("%s: %g,%g %gx%g, expected %g,%g %gx%g", name, (gdouble)rect.x,
		        (gdouble)rect.y, (gdouble)rect.width, (gdouble)rect.height, (gdouble)x,
		        (gdouble)y, (gdouble)w, (gdouble)h);
}

/* the front end at the title with the UI attached */
static void
to_title(Fe *t)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_true(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_no_error(error);
}

/* a fresh session with a quick-start game, saved as @slot */
static void
write_save(
	Fe          *t,
	const gchar *slot
){
	g_autoptr(LfSession) other = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	other = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	options->quick_character = TRUE;
	g_assert_true(lf_new_game_start(other, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(other), slot,
	                                LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
}

/* the user YAML the options window writes, parsed; NULL when absent */
static LfConfig *
user_config(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfConfig *config;

	path = lf_config_get_user_yaml_path();
	if (!g_file_test(path, G_FILE_TEST_EXISTS))
		return NULL;
	config = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(config, path, &error));
	g_assert_no_error(error);
	return config;
}

/* the row of an options page showing @label (prefix), or -1 */
static gint
row_with_label(
	Fe          *t,
	const gchar *label
){
	guint i;

	for (i = 0; i < 13; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *row;
		const gchar *text;

		name = g_strdup_printf("OptionsWindowRow%u", i);
		row = frame_of(t, name);
		if (!lf_ui_frame_is_visible(row))
			continue;
		text = lf_ui_button_get_text(LF_UI_BUTTON(row));
		if (text != NULL && g_str_has_prefix(text, label))
			return (gint)i;
	}
	return -1;
}

static const gchar *
row_value(
	Fe   *t,
	gint  row
){
	g_autofree gchar *name = NULL;

	name = g_strdup_printf("OptionsWindowRow%dValue", row);
	return text_of(t, name);
}

static void
click_row(
	Fe          *t,
	gint         row,
	const gchar *part
){
	g_autofree gchar *name = NULL;

	g_assert_cmpint(row, >=, 0);
	name = g_strdup_printf("OptionsWindowRow%d%s", row, part);
	click(t, name);
}

static void
open_options_page(
	Fe   *t,
	gint  page
){
	g_autofree gchar *tab = NULL;

	if (!lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS))
		g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	tab = g_strdup_printf("OptionsWindowTab%d", page);
	click(t, tab);
}

/* ------------------------------------------------------------------ */
/* title menu                                                         */
/* ------------------------------------------------------------------ */

static void
test_title_menu(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *title;
	gint code;

	(void)data;
	to_title(t);
	g_assert_true(lf_front_end_get_ui(t->front_end) == t->ui);

	/* the classic start window, below the built-in windows */
	title = frame_of(t, LF_UI_TITLE_MENU_NAME);
	g_assert_true(lf_ui_frame_is_shown(title));
	g_assert_cmpint(lf_ui_frame_get_strata(title), ==, LF_UI_STRATA_HIGH);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "TitleMenuArt"))), ==,
	                "classic:PICK03I0.IMG");
	assert_rect(t, "TitleMenuPanel", 0, 0, 320, 200);
	assert_rect(t, "TitleMenuLoad", 72, 45, 147, 15);
	assert_rect(t, "TitleMenuNewGame", 72, 99, 147, 15);
	assert_rect(t, "TitleMenuExit", 125, 145, 41, 15);
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "TitleMenuOptions"))), ==,
	                "Options");

	/* the HUD waits for the game */
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));

	/* a pointer click on Options (not just the button's script) */
	click_at(t, 140.0f, 170.0f);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	/* the menu sits under the window: its buttons do nothing meanwhile */
	click(t, "TitleMenuLoad");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	/* Escape closes the window, not the menu */
	g_assert_true(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	/* with nothing open Escape at the title does nothing */
	g_assert_false(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_front_end_handle_action(t->front_end, "inventory"));

	/* Load opens the save window in load mode over the title */
	click(t, "TitleMenuLoad");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_true(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));

	/* Exit asks the session to quit */
	g_assert_false(lf_session_get_quit_requested(t->session, NULL));
	click(t, "TitleMenuExit");
	g_assert_true(lf_session_get_quit_requested(t->session, &code));
	g_assert_cmpint(code, ==, 0);

	/* a second attach and a taken name are refused */
	g_assert_false(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* detach removes the menu and gives the HUD back */
	lf_front_end_detach_ui(t->front_end);
	g_assert_null(lf_ui_manager_get_frame(t->ui, LF_UI_TITLE_MENU_NAME));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
	g_assert_null(lf_front_end_get_ui(t->front_end));
	lf_front_end_detach_ui(t->front_end);

	g_assert_nonnull(lf_ui_manager_create_frame(t->ui, "Frame", LF_UI_TITLE_MENU_NAME, NULL,
	                                            NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_null(lf_front_end_get_ui(t->front_end));
}

/* the intro stage hides the menu; finishing it shows the title */
static void
test_intro_stage(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_object_set(t->world.config, "video-intro", TRUE, NULL);
	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_INTRO);
	g_assert_true(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_no_error(error);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
	lf_front_end_intro_finished(t->front_end);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
	g_assert_cmpuint(t->stages, ==, 1);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_ACTION_BARS_HUD_NAME)));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_GUIDANCE_HUD_NAME)));
}

/*
 * The intro and the title hide every shown low-strata gameplay root, not
 * only HudFrame, and the game brings back just those.  A root that was
 * already hidden (the fishing HUD) stays hidden.  The action bars stay
 * hidden while they are raised over a window.
 */
static void
test_hud_roots_wait(
	Fe            *t,
	gconstpointer  data
){
	static const gchar *const roots[] = {
		LF_UI_HUD_NAME, LF_UI_ACTION_BARS_HUD_NAME, LF_UI_GUIDANCE_HUD_NAME,
		LF_UI_HUD_PIECES_NAME, LF_UI_HUD_EXTRAS_NAME, LF_UI_EXPLORE_HUD_NAME
	};
	g_autoptr(GError) error = NULL;
	LfUiFrame *extra;
	LfUiFrame *fishing;
	guint i;

	(void)data;
	extra = lf_ui_manager_create_frame(t->ui, "Frame", "LowHudSibling", NULL, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_strata(extra, LF_UI_STRATA_LOW);
	lf_ui_frame_show(extra);
	lf_ui_frame_set_strata(frame_of(t, LF_UI_ACTION_BARS_HUD_NAME), LF_UI_STRATA_FULLSCREEN_DIALOG);
	fishing = lf_ui_manager_get_frame(t->ui, LF_UI_FISHING_HUD_NAME);
	if (fishing != NULL)
		g_assert_false(lf_ui_frame_is_shown(fishing));

	to_title(t);
	for (i = 0; i < G_N_ELEMENTS(roots); i++)
		g_assert_false(visible(t, roots[i]));
	g_assert_false(visible(t, "LowHudSibling"));
	g_assert_true(visible(t, LF_UI_TITLE_MENU_NAME));

	/* a panel built after attach, and a root an update showed again */
	extra = lf_ui_manager_create_frame(t->ui, "Frame", "LateHud", NULL, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_strata(extra, LF_UI_STRATA_LOW);
	lf_ui_frame_show(extra);
	lf_ui_frame_show(frame_of(t, LF_UI_HUD_NAME));
	lf_front_end_conceal_hud(t->front_end);
	g_assert_false(visible(t, "LateHud"));
	g_assert_false(visible(t, LF_UI_HUD_NAME));
	g_assert_true(visible(t, LF_UI_TITLE_MENU_NAME));
	if (fishing != NULL)
		g_assert_false(lf_ui_frame_is_shown(fishing));

	g_object_set(t->world.config, "start-quick-character", TRUE, NULL);
	g_assert_true(lf_front_end_new_game(t->front_end, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	for (i = 0; i < G_N_ELEMENTS(roots); i++)
		g_assert_true(visible(t, roots[i]));
	g_assert_true(visible(t, "LowHudSibling"));
	g_assert_true(visible(t, "LateHud"));
	g_assert_false(visible(t, LF_UI_TITLE_MENU_NAME));
	if (fishing != NULL)
		g_assert_false(lf_ui_frame_is_shown(fishing));
	g_assert_false(visible(t, LF_UI_HUNT_TRACKER_NAME));
}

/*
 * New Game from the title: the quick start (configured, or while
 * character creation is a stub), else the chargen stage with the
 * creation windows and Escape stepping back.
 */
static void
test_new_game(
	Fe            *t,
	gconstpointer  data
){
	(void)data;
	to_title(t);
	click(t, "TitleMenuNewGame");

	if (lf_front_end_get_stage(t->front_end) == LF_FRONT_END_STAGE_CHARGEN) {
		/* U4.2 is real: the creation windows replace the title */
		g_assert_nonnull(lf_front_end_get_chargen(t->front_end));
		g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
		g_assert_nonnull(lf_ui_manager_get_frame(t->ui, LF_UI_CHARGEN_WINDOW_NAME));
		g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
		/*
		 * Escape at the race step cancels back to the title.  The race
		 * pane has the keyboard focus, so the front end leaves the
		 * action alone and the key reaches the pane the way
		 * lf_game_route_ui_input() sends it.
		 */
		g_assert_false(lf_front_end_handle_action(t->front_end, "pause"));
		g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));
		g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
		g_assert_null(lf_ui_manager_get_frame(t->ui, LF_UI_CHARGEN_WINDOW_NAME));
		g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
		/* the quick start skips the windows */
		g_object_set(t->world.config, "start-quick-character", TRUE, NULL);
		click(t, "TitleMenuNewGame");
	}

	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	g_assert_nonnull(lf_session_get_player(t->session));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
	g_assert_null(lf_front_end_get_message(t->front_end));

	/* the menus are done: Escape belongs to the game's windows now */
	g_assert_false(lf_front_end_handle_action(t->front_end, "pause"));
	/* the menu's buttons are inert once the game runs */
	lf_ui_frame_show(frame_of(t, LF_UI_TITLE_MENU_NAME));
	click(t, "TitleMenuNewGame");
	g_assert_cmpuint(t->started, ==, 1);
}

/* the windows opened from the title close when the game starts */
static void
test_game_closes_windows(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	to_title(t);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_front_end_start_game(t->front_end, NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_cmpuint(t->started, ==, 1);
}

/* a load from the title's load window starts the game */
static void
test_load_from_title(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	write_save(t, "first");
	to_title(t);
	click(t, "TitleMenuLoad");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));

	/* what the load window's Load button does */
	g_assert_true(lf_save_game_load(lf_session_get_save_game(t->session), "first", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));

	/* a load in the running game is the game's own: no second start */
	g_assert_true(lf_front_end_load_game(t->front_end, "first", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(t->started, ==, 1);
}

/* lf_front_end_load_game(): one start, failures keep the title */
static void
test_load_game(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	write_save(t, "second");
	to_title(t);
	g_assert_false(lf_front_end_load_game(t->front_end, "missing", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_cmpuint(t->started, ==, 0);

	g_assert_true(lf_front_end_load_game(t->front_end, "second", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	g_assert_nonnull(lf_session_get_player(t->session));
}

/* a new game that cannot start keeps the title and says why */
static void
test_new_game_failure(
	Fe            *t,
	gconstpointer  data
){
	(void)data;
	to_title(t);
	/* an unknown start location fails the new game */
	g_object_set(t->world.config, "start-quick-character", TRUE,
	             "start-location", "Nowhere At All", NULL);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "front end: new game:*");
	click(t, "TitleMenuNewGame");
	g_test_assert_expected_messages();
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_nonnull(lf_front_end_get_message(t->front_end));
	g_assert_cmpstr(text_of(t, "TitleMenuMessage"), ==, lf_front_end_get_message(t->front_end));
	g_assert_cmpuint(t->started, ==, 0);
}

/*
 * The title's hotkeys (DFU DialogShortcuts.txt: L load, S start, E exit;
 * O options): the menu holds the keyboard while it is shown and keys
 * do nothing while a window covers it.
 */
static void
test_title_hotkeys(
	Fe            *t,
	gconstpointer  data
){
	LfUiFrame *title;
	gint code;

	(void)data;
	to_title(t);
	title = frame_of(t, LF_UI_TITLE_MENU_NAME);
	g_assert_true(lf_ui_manager_get_focus(t->ui) == title);

	/* L: the load window; keys are inert under it; Escape closes it */
	g_assert_true(lf_ui_manager_key(t->ui, "L", TRUE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	lf_ui_manager_key(t->ui, "E", TRUE);
	g_assert_false(lf_session_get_quit_requested(t->session, NULL));
	g_assert_true(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* the menu takes the keyboard back on its next update */
	lf_ui_manager_set_focus(t->ui, NULL);
	lf_ui_manager_update(t->ui, 0.016);
	g_assert_true(lf_ui_manager_get_focus(t->ui) == title);

	/* O: the options window (lower case as typed) */
	g_assert_true(lf_ui_manager_key(t->ui, "o", TRUE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	lf_ui_manager_update(t->ui, 0.016);

	/* other keys do nothing */
	lf_ui_manager_key(t->ui, "X", TRUE);
	lf_ui_manager_key(t->ui, "Escape", TRUE);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* S: New Game (the quick start here) */
	g_object_set(t->world.config, "start-quick-character", TRUE, NULL);
	lf_ui_manager_key(t->ui, "S", TRUE);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	/* the hidden menu gives the focus up */
	g_assert_false(lf_ui_manager_get_focus(t->ui) == title);

	/* E at a fresh title: Exit */
	lf_front_end_return_to_title(t->front_end);
	g_assert_true(lf_ui_manager_get_focus(t->ui) == title);
	lf_ui_manager_key(t->ui, "e", TRUE);
	g_assert_true(lf_session_get_quit_requested(t->session, &code));
	g_assert_cmpint(code, ==, 0);
}

/*
 * A death in a game the front end started returns to the title menu
 * (DFU: PlayerDeath back to the start state); New Game and Load work
 * from there again.
 */
static void
test_death_returns_to_title(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint i;

	(void)data;
	write_save(t, "before");
	to_title(t);
	g_object_set(t->world.config, "start-quick-character", TRUE, NULL);
	click(t, "TitleMenuNewGame");
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);

	/* the player dies: the death screen, its art after three seconds */
	g_signal_emit_by_name(t->session, "player-died", NULL);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
	for (i = 0; i < 4; i++)
		lf_ui_manager_update(t->ui, 1.0);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "DeathScreenImage")));

	/* a click: back to the title, not to the load window */
	click_at(t, 10.0f, 10.0f);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
	g_assert_cmpuint(t->started, ==, 1);

	/* leaving the load window at the title stays at the title */
	click(t, "TitleMenuLoad");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_true(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_TITLE_MENU_NAME)));

	/* Load from the title starts the game again */
	click(t, "TitleMenuLoad");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_true(lf_save_game_load(lf_session_get_save_game(t->session), "before", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 2);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(lf_session_get_player(t->session))));

	/* a second death, then New Game from the title */
	g_signal_emit_by_name(t->session, "player-died", NULL);
	for (i = 0; i < 4; i++)
		lf_ui_manager_update(t->ui, 1.0);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
	click(t, "TitleMenuNewGame");
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 3);
}

/* a focused keyboard frame keeps Escape: the UI routing delivers it */
static void
test_escape_focus(
	Fe            *t,
	gconstpointer  data
){
	(void)data;
	to_title(t);
	click(t, "TitleMenuOptions");
	click(t, "OptionsWindowTab3");
	click_at(t, 40.0f, 34.0f);
	g_assert_nonnull(lf_ui_manager_get_focus(t->ui));
	g_assert_false(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	/* what the routing does with it: the capture ends, then the window */
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	/* a hidden focus no longer counts */
	g_assert_false(lf_front_end_handle_action(t->front_end, "pause"));
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_TITLE);
}

/* ------------------------------------------------------------------ */
/* options window                                                     */
/* ------------------------------------------------------------------ */

static void
test_options_layout(
	Fe            *t,
	gconstpointer  data
){
	LfUiFrame *root;
	gint page;
	gint row;

	(void)data;
	root = frame_of(t, LF_UI_OPTIONS_WINDOW_NAME);
	g_assert_false(lf_ui_frame_is_shown(root));
	g_assert_cmpint(lf_ui_frame_get_strata(root), ==, LF_UI_STRATA_FULLSCREEN);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	assert_rect(t, "OptionsWindowPanel", 0, 0, 320, 200);
	assert_rect(t, "OptionsWindowTab0", 10, 15, 41, 10);
	assert_rect(t, "OptionsWindowTab5", 225, 15, 41, 10);
	assert_rect(t, "OptionsWindowTab6", 268, 15, 41, 10);
	assert_rect(t, "OptionsWindowRow0", 12, 30, 174, 9);
	assert_rect(t, "OptionsWindowRow12More", 288, 150, 12, 9);
	assert_rect(t, "OptionsWindowClose", 258, 184, 50, 11);

	/* the video page by default: resolution first, restart marks */
	row = row_with_label(t, "Resolution");
	g_assert_cmpint(row, ==, 0);
	g_assert_cmpstr(row_value(t, row), ==, "1280x720");
	g_assert_cmpstr(text_of(t, "OptionsWindowNote"), ==, "* takes effect on the next start");
	g_assert_true(visible(t, "OptionsWindowRow0Less"));

	/* every page shows rows with values */
	for (page = 0; page < 7; page++) {
		open_options_page(t, page);
		g_assert_true(visible(t, "OptionsWindowRow0"));
		g_assert_nonnull(row_value(t, 0));
		g_assert_cmpstr(row_value(t, 0), !=, "?");
		/* the keys page has no arrows */
		g_assert_cmpint(visible(t, "OptionsWindowRow0More"), ==, page != 3);
	}
	open_options_page(t, 1);
	g_assert_cmpstr(row_value(t, row_with_label(t, "Music volume")), ==, "70%");
	g_assert_cmpstr(row_value(t, row_with_label(t, "SoundFont")), ==, "Auto");
	open_options_page(t, 4);
	g_assert_cmpstr(row_value(t, row_with_label(t, "Start in dungeon")), ==, "On");
	g_assert_cmpint(row_with_label(t, "Start cell X"), >=, 0);
	/* the audio page's fifteen rows (M14 added the immersive audio's
	 * seven, its gaps the generated sounds) scroll down to the last row
	 * at the bottom, nothing past it */
	open_options_page(t, 1);
	g_assert_true(visible(t, "OptionsWindowRow12"));
	g_assert_cmpint(row_with_label(t, "Generated sounds"), <, 0);
	g_assert_true(visible(t, "OptionsWindowScrollDown"));
	click(t, "OptionsWindowScrollDown");
	g_assert_cmpint(row_with_label(t, "Sound bed volume"), ==, 11);
	g_assert_cmpint(row_with_label(t, "Generated sounds"), ==, 12);
	g_assert_cmpstr(row_value(t, 12), ==, "On");
	g_assert_cmpint(row_with_label(t, "Master volume"), <, 0);
	g_assert_false(visible(t, "OptionsWindowScrollDown"));
	click(t, "OptionsWindowScrollUp");

	/* a page longer than the window scrolls: the controls' last rows */
	open_options_page(t, 2);
	g_assert_true(visible(t, "OptionsWindowRow12"));
	g_assert_cmpint(row_with_label(t, "Stick full speed at"), <, 0);
	g_assert_true(visible(t, "OptionsWindowScrollDown"));
	g_assert_false(visible(t, "OptionsWindowScrollUp"));
	click(t, "OptionsWindowScrollDown");
	g_assert_cmpint(row_with_label(t, "Stick full speed at"), >=, 0);
	g_assert_cmpint(row_with_label(t, "Mouse sensitivity"), <, 0);
	g_assert_true(visible(t, "OptionsWindowScrollUp"));
	g_assert_false(visible(t, "OptionsWindowScrollDown"));
	/* a row stepped there is the row shown */
	{
		gdouble before;
		gdouble after;

		g_object_get(t->world.config, "controls-joystick-movement-threshold", &before, NULL);
		click_row(t, row_with_label(t, "Stick full speed at"), "More");
		g_object_get(t->world.config, "controls-joystick-movement-threshold", &after, NULL);
		g_assert_cmpfloat(after, !=, before);
	}
	click(t, "OptionsWindowScrollUp");
	g_assert_cmpint(row_with_label(t, "Mouse sensitivity"), ==, 0);

	/* M8 (U8.8): the look page: the preset cycles classic -> bright */
	open_options_page(t, 6);
	g_assert_cmpint(row_with_label(t, "Colour preset"), ==, 0);
	{
		gint preset;

		click_row(t, row_with_label(t, "Colour preset"), "More");
		g_object_get(t->world.config, "colour-preset", &preset, NULL);
		g_assert_cmpint(preset, ==, LF_COLOUR_PRESET_BRIGHT);
		click_row(t, row_with_label(t, "Colour preset"), "Less");
		g_object_get(t->world.config, "colour-preset", &preset, NULL);
		g_assert_cmpint(preset, ==, LF_COLOUR_PRESET_CLASSIC);
	}
	open_options_page(t, 4);

	/* the page stays when the window reopens; Close closes */
	click(t, "OptionsWindowClose");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_cmpint(row_with_label(t, "Start in dungeon"), >=, 0);
}

static void
test_options_steps(
	Fe            *t,
	gconstpointer  data
){
	gdouble volume;
	gint width;
	gint height;
	gboolean in_dungeon;
	LfHandedness hand;
	gint cell;
	gint row;

	(void)data;
	/* booleans toggle, by the row or either arrow */
	open_options_page(t, 4);
	row = row_with_label(t, "Start in dungeon");
	click_row(t, row, "");
	g_object_get(t->world.config, "start-in-dungeon", &in_dungeon, NULL);
	g_assert_false(in_dungeon);
	g_assert_cmpstr(row_value(t, row), ==, "Off");
	g_assert_cmpstr(text_of(t, "OptionsWindowStatus"), ==, "Saved.");
	click_row(t, row, "Less");
	g_object_get(t->world.config, "start-in-dungeon", &in_dungeon, NULL);
	g_assert_true(in_dungeon);

	/* integers step and clamp */
	row = row_with_label(t, "Start cell Y");
	g_object_set(t->world.config, "start-cell-y", 499, NULL);
	click_row(t, row, "More");
	g_object_get(t->world.config, "start-cell-y", &cell, NULL);
	g_assert_cmpint(cell, ==, 499);
	click_row(t, row, "Less");
	g_object_get(t->world.config, "start-cell-y", &cell, NULL);
	g_assert_cmpint(cell, ==, 498);

	/* numbers snap to the step and stay in range */
	open_options_page(t, 1);
	row = row_with_label(t, "Master volume");
	click_row(t, row, "More");
	g_object_get(t->world.config, "audio-master-volume", &volume, NULL);
	g_assert_cmpfloat(volume, ==, 1.0);
	click_row(t, row, "Less");
	g_object_get(t->world.config, "audio-master-volume", &volume, NULL);
	g_assert_cmpfloat_with_epsilon(volume, 0.95, 1e-9);
	g_assert_cmpstr(row_value(t, row), ==, "95%");
	g_object_set(t->world.config, "audio-master-volume", 0.03, NULL);
	click_row(t, row, "Less");
	g_object_get(t->world.config, "audio-master-volume", &volume, NULL);
	g_assert_cmpfloat(volume, ==, 0.0);

	/* enums cycle both ways */
	open_options_page(t, 2);
	row = row_with_label(t, "Handedness");
	click_row(t, row, "More");
	g_object_get(t->world.config, "controls-handedness", &hand, NULL);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HANDEDNESS, (gint)hand), ==, "left");
	click_row(t, row, "Less");
	click_row(t, row, "Less");
	g_object_get(t->world.config, "controls-handedness", &hand, NULL);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HANDEDNESS, (gint)hand), ==, "dual-wield");
	g_assert_cmpstr(row_value(t, row), ==, "dual-wield");

	/* the resolution steps through the presets */
	open_options_page(t, 0);
	row = row_with_label(t, "Resolution");
	click_row(t, row, "More");
	g_object_get(t->world.config, "video-width", &width, "video-height", &height, NULL);
	g_assert_cmpint(width, ==, 1280);
	g_assert_cmpint(height, ==, 800);
	click_row(t, row, "Less");
	click_row(t, row, "Less");
	g_object_get(t->world.config, "video-width", &width, "video-height", &height, NULL);
	g_assert_cmpint(width, ==, 1024);
	g_assert_cmpint(height, ==, 640);
	/* a custom size steps to the nearest preset */
	g_object_set(t->world.config, "video-width", 1300, "video-height", 731, NULL);
	click_row(t, row, "More");
	g_object_get(t->world.config, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 1280);
	g_object_get(t->world.config, "video-height", &height, NULL);
	g_assert_cmpint(height, ==, 800);
}

/* only the window's edits reach the user file; overrides do not */
static void
test_options_save(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(LfConfig) saved = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;
	gboolean bobbing;
	gboolean invert;
	gboolean in_dungeon;
	gdouble fov;
	gint width;
	gint row;

	(void)data;
	path = lf_config_get_user_yaml_path();
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* the user file says invert-y; this run overrides the fov */
	dir = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, "camera:\n  invert-y: true\n", -1, &error));
	g_assert_no_error(error);
	g_object_set(t->world.config, "video-fov", 99.0, NULL);

	open_options_page(t, 2);
	click_row(t, row_with_label(t, "Head bobbing"), "");
	open_options_page(t, 4);
	click_row(t, row_with_label(t, "Start in dungeon"), "");
	open_options_page(t, 0);
	click_row(t, row_with_label(t, "Resolution"), "More");

	saved = user_config();
	g_assert_nonnull(saved);
	g_object_get(saved, "controls-head-bobbing", &bobbing, "camera-invert-y", &invert,
	             "start-in-dungeon", &in_dungeon, "video-fov", &fov,
	             "video-width", &width, NULL);
	g_assert_false(bobbing);
	g_assert_false(in_dungeon);
	g_assert_true(invert);              /* the user's own setting stays */
	g_assert_cmpfloat(fov, ==, 65.0);   /* the override is not saved */
	g_assert_cmpint(width, ==, 1280);
	g_object_get(saved, "video-height", &width, NULL);
	g_assert_cmpint(width, ==, 800);

	/* a user file that does not parse is never written over */
	g_assert_true(g_file_set_contents(path, "camera: [unclosed\n", -1, &error));
	g_assert_no_error(error);
	open_options_page(t, 2);
	row = row_with_label(t, "Toggle sneak");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "options:*");
	click_row(t, row, "");
	g_test_assert_expected_messages();
	g_assert_true(g_str_has_prefix(text_of(t, "OptionsWindowStatus"), "Not saved"));
	{
		g_autofree gchar *contents = NULL;

		g_assert_true(g_file_get_contents(path, &contents, NULL, &error));
		g_assert_cmpstr(contents, ==, "camera: [unclosed\n");
	}
}

/* the first save without a user file starts from the defaults */
static void
test_options_save_fresh(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(LfConfig) saved = NULL;
	gboolean intro;
	gboolean in_dungeon;
	gdouble volume;

	(void)data;
	g_object_set(t->world.config, "audio-music-volume", 0.3, NULL);   /* not edited */
	open_options_page(t, 0);
	click_row(t, row_with_label(t, "Intro cinematics"), "");
	saved = user_config();
	g_assert_nonnull(saved);
	g_object_get(saved, "video-intro", &intro, "start-in-dungeon", &in_dungeon,
	             "audio-music-volume", &volume, NULL);
	/* the fixture runs with video.intro off: the toggle turned it on */
	g_assert_true(intro);
	g_assert_true(in_dungeon);
	g_assert_cmpfloat_with_epsilon(volume, 0.7, 1e-9);
}

/* the keys page: click an action, press a key */
static void
test_options_keys(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(LfConfig) saved = NULL;
	const gchar * const *keys;
	gint row;
	gfloat y;

	(void)data;
	open_options_page(t, 3);
	row = row_with_label(t, "character-sheet");
	if (row < 0) {
		/* further down the list */
		while (row < 0 && visible(t, "OptionsWindowScrollDown")) {
			click(t, "OptionsWindowScrollDown");
			row = row_with_label(t, "character-sheet");
		}
	}
	g_assert_cmpint(row, >=, 0);
	g_assert_cmpstr(row_value(t, row), ==, "F7");

	/* a pointer click focuses the row and waits for a key */
	y = 30.0f + 10.0f * (gfloat)row + 4.0f;
	click_at(t, 40.0f, y);
	g_assert_cmpstr(row_value(t, row), ==, "...");
	g_assert_nonnull(lf_ui_manager_get_focus(t->ui));
	g_assert_true(lf_ui_manager_key(t->ui, "c", TRUE));
	keys = lf_config_get_binding(t->world.config, "character-sheet");
	g_assert_nonnull(keys);
	g_assert_cmpstr(keys[0], ==, "C");
	g_assert_cmpstr(row_value(t, row), ==, "C");
	g_assert_nonnull(strstr(text_of(t, "OptionsWindowStatus"), "saved"));

	/* the binding is saved in the user file */
	saved = user_config();
	g_assert_nonnull(saved);
	keys = lf_config_get_binding(saved, "character-sheet");
	g_assert_nonnull(keys);
	g_assert_cmpstr(keys[0], ==, "C");

	/* Escape cancels a capture, Backspace unbinds */
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));
	g_assert_cmpstr(text_of(t, "OptionsWindowStatus"), ==, "Cancelled.");
	g_assert_cmpstr(lf_config_get_binding(t->world.config, "character-sheet")[0], ==, "C");
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, "Backspace", TRUE));
	keys = lf_config_get_binding(t->world.config, "character-sheet");
	g_assert_nonnull(keys);
	g_assert_null(keys[0]);
	g_assert_cmpstr(row_value(t, row), ==, "-");
	g_clear_object(&saved);
	saved = user_config();
	keys = lf_config_get_binding(saved, "character-sheet");
	g_assert_nonnull(keys);
	g_assert_null(keys[0]);

	/* named keys and punctuation; a used key names the other action */
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, "F9", TRUE));
	g_assert_cmpstr(lf_config_get_binding(t->world.config, "character-sheet")[0], ==, "F9");
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, ",", TRUE));
	g_assert_cmpstr(lf_config_get_binding(t->world.config, "character-sheet")[0], ==, "Comma");
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, "w", TRUE));
	g_assert_nonnull(strstr(text_of(t, "OptionsWindowStatus"), "move-forward"));

	/* a key that is no key keeps waiting */
	click_at(t, 40.0f, y);
	g_assert_true(lf_ui_manager_key(t->ui, "!", TRUE));
	g_assert_cmpstr(row_value(t, row), ==, "...");
	/* another click ends the capture (the current tab: the page stays) */
	click(t, "OptionsWindowTab3");
	g_assert_cmpstr(text_of(t, "OptionsWindowStatus"), ==, "Cancelled.");

	/* without a capture the focused row passes Escape to the window */
	open_options_page(t, 3);
	click_at(t, 40.0f, 34.0f);
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));   /* cancels the capture */
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));   /* closes the window */
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
}

/* a capture swallows the game's input actions */
static void
test_options_capture_consumes(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)data;
	open_options_page(t, 3);
	click_at(t, 40.0f, 34.0f);
	event = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(event, "action", "inventory");
	lf_hook_event_set_boolean(event, "pressed", TRUE);
	g_assert_true(lf_hook_bus_emit(t->world.hooks, event));
	/* hiding the window ends the capture and the consumption */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_OPTIONS);
	g_assert_false(lf_hook_bus_emit(t->world.hooks, event));
}

/* the pause menu's Options button opens the window over it */
static void
test_pause_options(
	Fe            *t,
	gconstpointer  data
){
	(void)data;
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "PauseMenuOptionsButton"))),
	                ==, "Options");
	click(t, "PauseMenuOptionsButton");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	/* Escape goes back to the pause menu */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	/* the controls button opens the keys page (M7 parity) */
	click(t, "PauseMenuControls");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_cmpstr(text_of(t, "OptionsWindowNote"), ==, "Click an action, then press its new key.");
}

/* ------------------------------------------------------------------ */
/* lf.frontend                                                        */
/* ------------------------------------------------------------------ */

static gboolean
lua_boolean(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;
	gboolean result;

	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner)),
	                                       name, &value, &error));
	g_assert_no_error(error);
	if (!G_VALUE_HOLDS_BOOLEAN(&value))
		g_error("%s is not a boolean", name);
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static const gchar script_frontend[] =
	"function probe(ev)\n"
	"  no_game = not pcall(lf.frontend.stage)\n"
	"end\n"
	"lf.on('startup', 'probe')\n"
	"function run(ev)\n"
	"  intro = lf.frontend.stage() == 'intro'\n"
	"  skipped = lf.frontend.skip_video()\n"
	"  title = lf.frontend.stage() == 'title'\n"
	"  skipped_again = lf.frontend.skip_video()\n"
	"  bad_arity = not pcall(lf.frontend.load)\n"
	"  missing = not pcall(lf.frontend.load, 'missing')\n"
	"  back = lf.frontend.title() and lf.frontend.stage() == 'title'\n"
	"  started = lf.frontend.new_game()\n"
	"  stage = lf.frontend.stage()\n"
	"  again = not pcall(lf.frontend.new_game)\n"
	"  no_title = not pcall(lf.frontend.title)\n"
	"end\n"
	"lf.on('shutdown', 'run')\n";

static void
test_script_api(
	Fe            *t,
	gconstpointer  data
){
	g_autoptr(LfGame) game = NULL;
	g_autoptr(LfGame) bare = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) startup = NULL;
	g_autoptr(LfHookEvent) shutdown = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *stage = NULL;
	GValue value = G_VALUE_INIT;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	g_object_set(t->world.config, "video-intro", TRUE, "start-quick-character", TRUE, NULL);
	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_no_error(error);
	game = lf_game_new_for_session(t->world.config, t->world.hooks, t->session, "test");
	lf_game_set_front_end(game, t->front_end);
	g_assert_true(lf_game_get_front_end(game) == t->front_end);

	path = g_build_filename(t->world.root, "frontend.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_frontend, -1, &error));
	g_assert_no_error(error);
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);

	/* no game handed over yet (headless runs never have one) */
	startup = lf_hook_event_new(LF_HOOK_STARTUP);
	lf_hook_bus_emit(t->world.hooks, startup);
	g_assert_true(lua_boolean(host, owner, "no_game"));

	lf_mod_host_set_game(host, game);
	shutdown = lf_hook_event_new(LF_HOOK_SHUTDOWN);
	lf_hook_bus_emit(t->world.hooks, shutdown);
	g_assert_true(lua_boolean(host, owner, "intro"));
	g_assert_true(lua_boolean(host, owner, "skipped"));
	g_assert_true(lua_boolean(host, owner, "title"));
	g_assert_false(lua_boolean(host, owner, "skipped_again"));
	g_assert_true(lua_boolean(host, owner, "bad_arity"));
	g_assert_true(lua_boolean(host, owner, "missing"));
	g_assert_true(lua_boolean(host, owner, "back"));
	g_assert_true(lua_boolean(host, owner, "started"));
	g_assert_true(lua_boolean(host, owner, "again"));
	g_assert_true(lua_boolean(host, owner, "no_title"));
	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner)),
	                                       "stage", &value, &error));
	g_assert_no_error(error);
	stage = g_value_dup_string(&value);
	g_value_unset(&value);
	g_assert_cmpstr(stage, ==, "game");
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);

	/* a game without a front end: every call fails */
	lf_mod_host_set_game(host, NULL);
	g_clear_object(&host);
	lf_game_set_front_end(game, NULL);
	g_assert_null(lf_game_get_front_end(game));
}

/*
 * lf.chargen with a front end at character creation: begin() takes the
 * front end's own creation (its windows follow the script's steps),
 * random() finishes it, the front end starts the game, start() reports
 * the start without beginning a second game.
 */
static const gchar script_chargen[] =
	"function run(ev)\n"
	"  at_race = lf.chargen.begin() == 'race'\n"
	"  to_gender = lf.chargen.race('breton') == 'gender'\n"
	"  early_start = not pcall(lf.chargen.start)\n"
	"  name = lf.chargen.random()\n"
	"  in_game = lf.frontend.stage() == 'game'\n"
	"  started = lf.chargen.start() == true\n"
	"end\n"
	"lf.on('shutdown', 'run')\n";

static void
test_script_chargen(
	Fe            *t,
	gconstpointer  data
){
	static const gchar *const flags[] = {
		"at_race", "to_gender", "early_start", "in_game", "started"
	};
	g_autoptr(LfGame) game = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) shutdown = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LfChargen *chargen;
	guint i;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	to_title(t);
	g_assert_true(lf_front_end_new_game(t->front_end, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_CHARGEN);
	chargen = lf_front_end_get_chargen(t->front_end);
	g_assert_nonnull(chargen);
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, LF_UI_CHARGEN_WINDOW_NAME));
	game = lf_game_new_for_session(t->world.config, t->world.hooks, t->session, "test");
	lf_game_set_front_end(game, t->front_end);

	path = g_build_filename(t->world.root, "chargen.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_chargen, -1, &error));
	g_assert_no_error(error);
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	lf_mod_host_set_game(host, game);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);

	/* the front end's creation follows the script */
	g_object_ref(chargen);
	shutdown = lf_hook_event_new(LF_HOOK_SHUTDOWN);
	lf_hook_bus_emit(t->world.hooks, shutdown);
	for (i = 0; i < G_N_ELEMENTS(flags); i++)
		if (!lua_boolean(host, owner, flags[i]))
			g_error("lf.chargen with the front end: check %s failed", flags[i]);
	g_assert_cmpint(lf_chargen_get_step(chargen), ==, LF_CHARGEN_STEP_DONE);
	g_object_unref(chargen);

	/* one game, started by the front end with the script's character */
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	g_assert_nonnull(lf_session_get_player(t->session));
	g_assert_null(lf_ui_manager_get_frame(t->ui, LF_UI_CHARGEN_WINDOW_NAME));

	lf_mod_host_set_game(host, NULL);
	g_clear_object(&host);
	lf_game_set_front_end(game, NULL);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Fe, NULL, fe_setup, func, fe_teardown)
	ADD("/front-end/title-menu", test_title_menu);
	ADD("/front-end/intro-stage", test_intro_stage);
	ADD("/front-end/hud-roots-wait", test_hud_roots_wait);
	ADD("/front-end/new-game", test_new_game);
	ADD("/front-end/new-game-failure", test_new_game_failure);
	ADD("/front-end/game-closes-windows", test_game_closes_windows);
	ADD("/front-end/load-from-title", test_load_from_title);
	ADD("/front-end/load-game", test_load_game);
	ADD("/front-end/escape-focus", test_escape_focus);
	ADD("/front-end/title-hotkeys", test_title_hotkeys);
	ADD("/front-end/death-returns-to-title", test_death_returns_to_title);
	ADD("/front-end/options/layout", test_options_layout);
	ADD("/front-end/options/steps", test_options_steps);
	ADD("/front-end/options/save", test_options_save);
	ADD("/front-end/options/save-fresh", test_options_save_fresh);
	ADD("/front-end/options/keys", test_options_keys);
	ADD("/front-end/options/capture-consumes", test_options_capture_consumes);
	ADD("/front-end/options/pause-menu", test_pause_options);
	ADD("/front-end/script/lf-frontend", test_script_api);
	ADD("/front-end/script/lf-chargen", test_script_chargen);
#undef ADD

	return g_test_run();
}
