/*
 * test-main-menu.c - the full main menu, its pages (profiles, mods,
 * tutorials, gallery, features), the tutorial popup and the console's
 * drop-down
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  GPU-free: the front end's UI binding over a UI manager
 * without a window (the frames, their texts and clicks), the synthetic
 * world, isolated XDG directories.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#include <graylib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <utime.h>

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfUiManager *ui;
	LfFrontEnd  *front_end;
	gchar       *saves;
	gchar       *loaded;
	guint        started;
} Mm;

static void
on_started(
	LfFrontEnd *front_end,
	gpointer    user_data
){
	(void)front_end;
	((Mm *)user_data)->started++;
}

static void
on_loaded(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	Mm *t;

	(void)save;
	t = (Mm *)user_data;
	g_free(t->loaded);
	t->loaded = g_strdup(slot);
}

static void
mm_setup(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "saves-dir", t->saves, "video-intro", FALSE, NULL);
	/* the console case needs the session's console */
	if (data != NULL)
		g_object_set(t->world.config, "debug-console", TRUE, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	g_signal_connect(lf_session_get_save_game(t->session), "loaded", G_CALLBACK(on_loaded), t);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	t->front_end = lf_front_end_new(t->session);
	g_signal_connect(t->front_end, "game-started", G_CALLBACK(on_started), t);
	g_assert_true(lf_front_end_begin(t->front_end, &error));
	g_assert_true(lf_front_end_attach_ui(t->front_end, t->ui, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
mm_teardown(
	Mm            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->front_end);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_free(t->saves);
	g_free(t->loaded);
	lf_profile_set_active(NULL);
	lf_profile_request_switch(NULL, NULL);
	lf_ts_world_teardown(&t->world);
}

static LfUiFrame *
frame_of(
	Mm          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static gboolean
shown(
	Mm          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	return frame != NULL && lf_ui_frame_is_visible(frame);
}

static const gchar *
text_of(
	Mm          *t,
	const gchar *name
){
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(t, name)));
}

static void
click(
	Mm          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	if (!lf_ui_frame_is_visible(frame))
		g_error("%s is not visible", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* a quick-start game saved as @slot by another session */
static void
write_save(
	Mm          *t,
	const gchar *slot
){
	g_autoptr(LfSession) other = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	other = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	options->quick_character = TRUE;
	g_assert_true(lf_new_game_start(other, options, &error));
	g_assert_true(lf_save_game_save(lf_session_get_save_game(other), slot, LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
}

/* "text\tvalue" rows of a page, joined by newlines */
static gchar *
rows_of(
	Mm             *t,
	LfUiWindowKind  kind
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < lf_ui_frontend_window_get_row_count(t->ui, kind); i++)
		g_string_append_printf(out, "%s\n", lf_ui_frontend_window_get_row_text(t->ui, kind, i));
	return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------------ */

/* the full menu is the default; the classic title stays reachable */
static void
test_full_by_default(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar *const buttons[] = {
		"MainMenuContinue", "MainMenuNewGame", "MainMenuLoad", "MainMenuOptions", "MainMenuMods",
		"MainMenuAchievements", "MainMenuProfiles", "MainMenuTutorials", "MainMenuGallery",
		"MainMenuFeatures", "MainMenuCredits", "MainMenuQuit", "MainMenuClassic", NULL
	};
	guint i;

	(void)data;
	g_assert_cmpint(lf_front_end_get_menu_style(t->front_end), ==, LF_MAIN_MENU_STYLE_FULL);
	g_assert_true(shown(t, LF_UI_MAIN_MENU_NAME));
	g_assert_false(shown(t, LF_UI_TITLE_MENU_NAME));
	g_assert_true(lf_ui_manager_get_focus(t->ui) == frame_of(t, LF_UI_MAIN_MENU_NAME));
	for (i = 0; buttons[i] != NULL; i++)
		g_assert_true(shown(t, buttons[i]));
	g_assert_cmpstr(text_of(t, "MainMenuProfile"), ==, "Profile: default");
	g_assert_cmpstr(text_of(t, "MainMenuContinueInfo"), ==, "No saved game yet");
	g_assert_cmpstr(lf_front_end_get_item_label(LF_MAIN_MENU_ITEM_NEW_GAME), ==, "New Game");

	/* without saves Continue is greyed and refuses */
	g_assert_false(lf_front_end_item_is_available(t->front_end, LF_MAIN_MENU_ITEM_CONTINUE));
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "MainMenuContinue"))));
	g_assert_false(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_CONTINUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* Classic: Daggerfall's title for this run, back again */
	click(t, "MainMenuClassic");
	g_assert_true(shown(t, LF_UI_TITLE_MENU_NAME));
	g_assert_false(shown(t, LF_UI_MAIN_MENU_NAME));
	g_assert_cmpint(lf_front_end_get_menu_style(t->front_end), ==, LF_MAIN_MENU_STYLE_CLASSIC);
	lf_front_end_set_menu_style(t->front_end, LF_MAIN_MENU_STYLE_FULL);
	g_assert_true(shown(t, LF_UI_MAIN_MENU_NAME));
	g_assert_false(shown(t, LF_UI_TITLE_MENU_NAME));
}

/* Continue loads the newest save */
static void
test_continue_newest(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(LfSaveSlotInfo) slot = NULL;

	(void)data;
	write_save(t, "older");
	g_usleep(20000);
	write_save(t, "newer");
	slot = lf_front_end_get_continue_slot(t->front_end);
	g_assert_nonnull(slot);
	g_assert_cmpstr(slot->slot, ==, "newer");

	/* the menu reads it when it shows */
	lf_front_end_set_menu_style(t->front_end, LF_MAIN_MENU_STYLE_FULL);
	g_assert_true(g_str_has_prefix(text_of(t, "MainMenuContinueInfo"), "Continue: "));
	g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "MainMenuContinue"))));
	click(t, "MainMenuContinue");
	g_assert_cmpstr(t->loaded, ==, "newer");
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(t->started, ==, 1);
	g_assert_false(shown(t, LF_UI_MAIN_MENU_NAME));
}

/* every window entry opens its window over the menu */
static void
test_items(
	Mm            *t,
	gconstpointer  data
){
	static const struct {
		LfMainMenuItem item;
		LfUiWindowKind kind;
	} entries[] = {
		{ LF_MAIN_MENU_ITEM_LOAD, LF_UI_WINDOW_KIND_LOAD },
		{ LF_MAIN_MENU_ITEM_OPTIONS, LF_UI_WINDOW_KIND_OPTIONS },
		{ LF_MAIN_MENU_ITEM_MODS, LF_UI_WINDOW_KIND_MODS },
		{ LF_MAIN_MENU_ITEM_ACHIEVEMENTS, LF_UI_WINDOW_KIND_ACHIEVEMENTS },
		{ LF_MAIN_MENU_ITEM_PROFILES, LF_UI_WINDOW_KIND_PROFILES },
		{ LF_MAIN_MENU_ITEM_TUTORIALS, LF_UI_WINDOW_KIND_TUTORIALS },
		{ LF_MAIN_MENU_ITEM_GALLERY, LF_UI_WINDOW_KIND_GALLERY },
		{ LF_MAIN_MENU_ITEM_FEATURES, LF_UI_WINDOW_KIND_FEATURES },
		{ LF_MAIN_MENU_ITEM_CREDITS, LF_UI_WINDOW_KIND_CREDITS }
	};
	g_autoptr(GError) error = NULL;
	gint status;
	guint i;

	(void)data;
	for (i = 0; i < G_N_ELEMENTS(entries); i++) {
		g_assert_true(lf_front_end_item_is_available(t->front_end, entries[i].item));
		g_assert_true(lf_front_end_activate(t->front_end, entries[i].item, &error));
		g_assert_no_error(error);
		g_assert_true(lf_ui_windows_is_open(t->ui, entries[i].kind));
		/* a window over the menu: the menu waits */
		g_assert_false(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_PROFILES, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		g_assert_true(lf_ui_windows_close(t->ui, entries[i].kind));
	}
	/* the credits are librefall's own outside an ending */
	g_assert_cmpstr(text_of(t, "CreditsWindowTitle"), ==, "librefall");

	/* the hotkeys: P profiles */
	g_assert_true(lf_ui_manager_key(t->ui, "P", TRUE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PROFILES));
	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_PROFILES));

	/* New Game opens character creation; Quit asks the session to quit */
	click(t, "MainMenuNewGame");
	g_assert_cmpint(lf_front_end_get_stage(t->front_end), ==, LF_FRONT_END_STAGE_CHARGEN);
	g_assert_false(shown(t, LF_UI_MAIN_MENU_NAME));
	lf_front_end_return_to_title(t->front_end);
	g_assert_true(shown(t, LF_UI_MAIN_MENU_NAME));
	click(t, "MainMenuQuit");
	g_assert_true(lf_session_get_quit_requested(t->session, &status));
	g_assert_cmpint(status, ==, 0);
}

/* the profiles page: new through the name box, delete pressed twice, use */
static void
test_profiles_page(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *rows = NULL;
	gint status;

	(void)data;
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_PROFILES, &error));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==, 1);
	g_assert_cmpstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_PROFILES, 0), ==,
	                "default\tin use");
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_PROFILES, 0), ==, "Use");
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_details(t->ui, LF_UI_WINDOW_KIND_PROFILES),
	                        "the default profile"));
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 0));
	g_assert_cmpstr(lf_ui_frontend_window_get_status(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==,
	                "This profile is in use.");

	/* New: the name box asks; a bad name is refused with the reason */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 1));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	lf_ui_manager_key(t->ui, "-", TRUE);
	lf_ui_manager_key(t->ui, "x", TRUE);
	g_assert_true(lf_ui_input_box_submit(t->ui));
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_status(t->ui, LF_UI_WINDOW_KIND_PROFILES), "start with"));
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 1));
	lf_ui_manager_key(t->ui, "a", TRUE);
	lf_ui_manager_key(t->ui, "l", TRUE);
	lf_ui_manager_key(t->ui, "t", TRUE);
	g_assert_true(lf_ui_input_box_submit(t->ui));
	g_assert_cmpstr(lf_ui_frontend_window_get_status(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==, "Profile alt created.");
	rows = rows_of(t, LF_UI_WINDOW_KIND_PROFILES);
	g_assert_cmpstr(rows, ==, "default\tin use\nalt\t\n");
	g_assert_cmpstr(lf_ui_frontend_window_get_selected(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==, "alt");

	/* Delete asks first, then moves it aside */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 2));
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_PROFILES, 2), ==, "Really?");
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==, 2);
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 2));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_PROFILES), ==, 1);
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_status(t->ui, LF_UI_WINDOW_KIND_PROFILES), "deleted"));

	/* Use another profile: a restart into it, the session quits */
	g_object_unref(lf_profile_create("beta", &error));
	g_assert_no_error(error);
	lf_ui_frontend_window_refresh(t->ui, LF_UI_WINDOW_KIND_PROFILES);
	g_assert_true(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_PROFILES, "beta"));
	g_assert_false(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_PROFILES, "ghost"));
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_PROFILES, 0));
	g_assert_cmpstr(lf_profile_get_requested_switch(), ==, "beta");
	g_assert_true(lf_session_get_quit_requested(t->session, &status));
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_PROFILES, 1), "next"));
}

/* the mods page: a discovered mod, disabled and enabled for the next start */
static void
test_mods_page(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) saved = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *mod = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *user = NULL;
	g_auto(GStrv) disabled = NULL;

	(void)data;
	/* no host: the page says this run has none */
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_MODS, &error));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_MODS), ==, 0);
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_details(t->ui, LF_UI_WINDOW_KIND_MODS), "none"));

	mods = g_build_filename(t->world.root, "mods", NULL);
	mod = g_build_filename(mods, "tidy", NULL);
	g_assert_cmpint(g_mkdir_with_parents(mod, 0700), ==, 0);
	manifest = g_build_filename(mod, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(manifest, "id: tidy\nname: Tidy\nversion: \"1.2\"\ntype: data\n", -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_add_search_path(host, mods);
	g_assert_cmpuint(lf_mod_host_discover(host, &error), ==, 1);
	g_assert_no_error(error);
	lf_ui_frontend_windows_set_mod_host(t->ui, G_OBJECT(host));
	lf_ui_frontend_window_refresh(t->ui, LF_UI_WINDOW_KIND_MODS);
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_MODS), ==, 1);
	g_assert_true(g_str_has_prefix(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_MODS, 0), "tidy\t"));
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_details(t->ui, LF_UI_WINDOW_KIND_MODS), "1.2"));
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_MODS, 0), ==, "Disable");

	/* Disable: mods.disabled now and in the profile's file */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_MODS, 0));
	g_object_get(t->world.config, "mods-disabled", &disabled, NULL);
	g_assert_true(g_strv_contains((const gchar * const *)disabled, "tidy"));
	g_assert_cmpstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_MODS, 0), ==, "tidy\toff next");
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_MODS, 0), ==, "Enable");
	user = lf_config_get_user_yaml_path();
	saved = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(saved, user, &error));
	g_assert_no_error(error);
	g_strfreev(disabled);
	g_object_get(saved, "mods-disabled", &disabled, NULL);
	g_assert_true(g_strv_contains((const gchar * const *)disabled, "tidy"));
	g_strfreev(disabled);
	disabled = NULL;

	/* Enable again */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_MODS, 0));
	g_object_get(t->world.config, "mods-disabled", &disabled, NULL);
	g_assert_false(disabled != NULL && g_strv_contains((const gchar * const *)disabled, "tidy"));

	/* Settings without a page from U8.7's hook */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_MODS, 1));
	g_assert_cmpstr(lf_ui_frontend_window_get_status(t->ui, LF_UI_WINDOW_KIND_MODS), ==,
	                "This mod has no settings page.");
	lf_ui_frontend_windows_set_mod_host(t->ui, NULL);
}

static gboolean
settings_func(
	LfUiManager *ui,
	const gchar *mod_id,
	gpointer     user_data
){
	(void)ui;
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup(mod_id);
	return TRUE;
}

/* the settings hook gets the selected mod */
static void
test_mod_settings_hook(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *mod = NULL;
	g_autofree gchar *manifest = NULL;
	gchar *asked;

	(void)data;
	mods = g_build_filename(t->world.root, "mods", NULL);
	mod = g_build_filename(mods, "tidy", NULL);
	g_assert_cmpint(g_mkdir_with_parents(mod, 0700), ==, 0);
	manifest = g_build_filename(mod, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(manifest, "id: tidy\nname: Tidy\nversion: \"1\"\ntype: data\n", -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_add_search_path(host, mods);
	g_assert_cmpuint(lf_mod_host_discover(host, &error), ==, 1);
	lf_ui_frontend_windows_set_mod_host(t->ui, G_OBJECT(host));
	asked = NULL;
	lf_ui_frontend_windows_set_mod_settings_func(t->ui, settings_func, &asked, NULL);
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_MODS, &error));
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_MODS, 1));
	g_assert_cmpstr(asked, ==, "tidy");
	g_free(asked);
	lf_ui_frontend_windows_set_mod_settings_func(t->ui, NULL, NULL, NULL);
	lf_ui_frontend_windows_set_mod_host(t->ui, NULL);
}

/* the features pane: groups, a toggle written to the profile's file */
static void
test_features_page(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) saved = NULL;
	g_autofree gchar *rows = NULL;
	g_autofree gchar *user = NULL;
	gboolean value;

	(void)data;
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_FEATURES, &error));
	rows = rows_of(t, LF_UI_WINDOW_KIND_FEATURES);
	g_assert_nonnull(strstr(rows, "Modern HUD\t\n"));
	g_assert_nonnull(strstr(rows, "Quick loot\toff\n"));
	g_assert_nonnull(strstr(rows, "Enhancements\t\n"));
	g_assert_nonnull(strstr(rows, "Tutorials\toff\n"));
	g_assert_true(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_FEATURES, "ui-quick-loot"));
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_details(t->ui, LF_UI_WINDOW_KIND_FEATURES), "Quick loot: off"));
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_FEATURES, 0), ==, "Turn on");
	/* headers are not selectable */
	g_assert_false(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_FEATURES, "Modern HUD"));

	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_FEATURES, 0));
	g_object_get(t->world.config, "ui-quick-loot", &value, NULL);
	g_assert_true(value);
	user = lf_config_get_user_yaml_path();
	saved = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(saved, user, &error));
	g_object_get(saved, "ui-quick-loot", &value, NULL);
	g_assert_true(value);
	/* nothing else changed in the file: saves-dir is this run's override */
	{
		g_autofree gchar *dir = NULL;

		g_object_get(saved, "saves-dir", &dir, NULL);
		g_assert_null(dir);
	}
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_FEATURES, 0));
	g_object_get(t->world.config, "ui-quick-loot", &value, NULL);
	g_assert_false(value);
}

/* the tutorials page shows one in the popup; the popup's buttons */
static void
test_tutorials_page(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTutorials *tutorials;
	gboolean value;

	(void)data;
	tutorials = lf_tutorials_get_for_session(t->session);
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_TUTORIALS, &error));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_TUTORIALS), >=, 10);
	g_assert_true(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, "inventory"));
	g_assert_cmpstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 0), ==,
	                "Your belongings\tnew");

	/* Show: the popup over the page, page by page */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 0));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));
	g_assert_cmpstr(text_of(t, "TutorialPopupTitle"), ==, "Your belongings");
	g_assert_cmpstr(text_of(t, "TutorialPopupPage"), ==, "1 / 2");
	click(t, "TutorialPopupNext");
	g_assert_cmpstr(text_of(t, "TutorialPopupPage"), ==, "2 / 2");
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "TutorialPopupNext"))), ==, "Done");
	click(t, "TutorialPopupNext");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));
	g_assert_true(lf_tutorials_is_seen(tutorials, "inventory"));
	lf_ui_frontend_window_refresh(t->ui, LF_UI_WINDOW_KIND_TUTORIALS);
	g_assert_cmpstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 0), ==,
	                "Your belongings\tseen");

	/* Escape closes the popup and counts as read */
	lf_tutorials_show(tutorials, "rest");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));
	g_assert_null(lf_tutorials_get_pending(tutorials));
	g_assert_true(lf_tutorials_is_seen(tutorials, "rest"));

	/* Turn on, then the popup's No more tips turns them off again */
	g_assert_cmpstr(lf_ui_frontend_window_get_action_label(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 2), ==, "Turn on");
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 2));
	g_object_get(t->world.config, "ui-tutorials", &value, NULL);
	g_assert_true(value);
	g_assert_true(lf_tutorials_trigger(tutorials, "travel-map"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));
	click(t, "TutorialPopupOff");
	g_object_get(t->world.config, "ui-tutorials", &value, NULL);
	g_assert_false(value);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TUTORIAL));

	/* Reset all */
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_TUTORIALS, 1));
	g_assert_false(lf_tutorials_is_seen(tutorials, "inventory"));
}

/* writes a small PNG with the modification time @mtime */
static gchar *
write_png(
	const gchar *dir,
	const gchar *name,
	gint64       mtime
){
	g_autoptr(GrlColor) color = NULL;
	g_autoptr(GrlImage) image = NULL;
	struct utimbuf times;
	gchar *path;

	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, name, NULL);
	color = grl_color_new(40, 90, 160, 255);
	image = grl_image_new_color(64, 40, color);
	g_assert_true(grl_image_export(image, path));
	times.actime = (time_t)mtime;
	times.modtime = (time_t)mtime;
	g_assert_cmpint(g_utime(path, &times), ==, 0);
	return path;
}

/* the gallery lists the profile's screenshots newest first, with the picture */
static void
test_gallery_page(
	Mm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *old = NULL;
	g_autofree gchar *fresh = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *image;

	(void)data;
	g_assert_true(lf_front_end_activate(t->front_end, LF_MAIN_MENU_ITEM_GALLERY, &error));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_GALLERY), ==, 0);
	g_assert_nonnull(strstr(lf_ui_frontend_window_get_details(t->ui, LF_UI_WINDOW_KIND_GALLERY), "No screenshots"));
	g_assert_false(shown(t, "GalleryWindowImage"));

	dir = lf_screenshots_get_dir();
	old = write_png(dir, "librefall-20260101-120000.png", 1000000);
	fresh = write_png(dir, "librefall-20260102-120000.png", 2000000);
	g_assert_true(lf_ui_frontend_window_press(t->ui, LF_UI_WINDOW_KIND_GALLERY, 0));
	g_assert_cmpuint(lf_ui_frontend_window_get_row_count(t->ui, LF_UI_WINDOW_KIND_GALLERY), ==, 2);
	g_assert_cmpstr(lf_ui_frontend_window_get_row_text(t->ui, LF_UI_WINDOW_KIND_GALLERY, 0), ==,
	                "librefall-20260102-120000.png\t");
	g_assert_cmpstr(lf_ui_frontend_window_get_selected(t->ui, LF_UI_WINDOW_KIND_GALLERY), ==, fresh);
	image = frame_of(t, "GalleryWindowImage");
	g_assert_true(lf_ui_frame_is_shown(image));
	source = g_strdup_printf("file:%s", fresh);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(image)), ==, source);
	g_assert_true(lf_ui_frontend_window_select(t->ui, LF_UI_WINDOW_KIND_GALLERY, old));
	g_free(source);
	source = g_strdup_printf("file:%s", old);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(image)), ==, source);
}

/* the console drops down, takes keys, runs the line, walks the history */
static void
test_console_ui(
	Mm            *t,
	gconstpointer  data
){
	static const gchar *const typed[] = { "1", "Space", "+", "Space", "1", NULL };
	LfMacroRunner *runner;
	gboolean found;
	guint i;

	(void)data;
	if (!lf_macro_runner_runtime_is_available(lf_macro_runner_get_for_session(t->session), "lua")) {
		g_test_skip("the linked libregnum has no Lua runtime");
		return;
	}
	g_assert_false(lf_ui_console_is_open(t->ui));
	g_assert_true(lf_ui_frontend_windows_handle_action(t->ui, "console"));
	g_assert_true(lf_ui_console_is_open(t->ui));
	g_assert_true(lf_ui_manager_get_focus(t->ui) == frame_of(t, LF_UI_CONSOLE_NAME));
	/* keys reach the console through the UI's focus */
	for (i = 0; typed[i] != NULL; i++)
		g_assert_true(lf_ui_manager_key(t->ui, typed[i], TRUE));
	g_assert_cmpstr(lf_ui_console_get_input(t->ui), ==, "1 + 1");
	g_assert_cmpstr(text_of(t, "DevConsoleInput"), ==, "lua> 1 + 1_");
	lf_ui_manager_key(t->ui, "Backspace", TRUE);
	lf_ui_manager_key(t->ui, "2", TRUE);
	g_assert_true(lf_ui_console_key(t->ui, "Enter"));
	g_assert_cmpstr(lf_ui_console_get_input(t->ui), ==, "");
	runner = lf_macro_runner_get_for_session(t->session);
	lf_macro_runner_update(runner, 0.05);
	lf_ui_manager_update(t->ui, 0.05);
	found = FALSE;
	for (i = 0; i < LF_UI_CONSOLE_LINES; i++) {
		g_autofree gchar *name = g_strdup_printf("DevConsoleLine%u", i);

		if (g_strcmp0(text_of(t, name), "3") == 0)
			found = TRUE;
	}
	g_assert_true(found);
	g_assert_cmpstr(text_of(t, "DevConsoleLine8"), ==, "> 1 + 2");

	/* Up brings the line back; Tab completes */
	g_assert_true(lf_ui_console_key(t->ui, "Up"));
	g_assert_cmpstr(lf_ui_console_get_input(t->ui), ==, "1 + 2");
	g_assert_true(lf_ui_console_key(t->ui, "Down"));
	g_assert_cmpstr(lf_ui_console_get_input(t->ui), ==, "");
	for (i = 0; "lf.console.pri"[i] != '\0'; i++) {
		gchar key[2] = { "lf.console.pri"[i], '\0' };

		lf_ui_console_key(t->ui, key);
	}
	g_assert_true(lf_ui_console_key(t->ui, "Tab"));
	g_assert_cmpstr(lf_ui_console_get_input(t->ui), ==, "lf.console.print");

	/* the console key or Escape closes it */
	g_assert_true(lf_ui_manager_key(t->ui, "`", TRUE));
	g_assert_false(lf_ui_console_is_open(t->ui));
	g_assert_null(lf_ui_manager_get_focus(t->ui) == frame_of(t, LF_UI_CONSOLE_NAME) ? t : NULL);
	g_assert_true(lf_ui_console_set_open(t->ui, TRUE));
	g_assert_true(lf_ui_console_key(t->ui, "Escape"));
	g_assert_false(lf_ui_console_is_open(t->ui));
	g_assert_false(lf_ui_console_key(t->ui, "a"));
}

/* a session without the console: the action passes through */
static void
test_console_off(
	Mm            *t,
	gconstpointer  data
){
	(void)data;
#ifdef LF_DEBUG
	(void)t;
	g_test_skip("debug builds always have the console");
#else
	g_assert_false(lf_ui_frontend_windows_handle_action(t->ui, "console"));
	g_assert_false(lf_ui_console_set_open(t->ui, TRUE));
	g_assert_false(lf_ui_console_is_open(t->ui));
#endif
}

#define ADD(path, func) g_test_add(path, Mm, NULL, mm_setup, func, mm_teardown)

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	ADD("/main-menu/full-by-default", test_full_by_default);
	ADD("/main-menu/continue-newest", test_continue_newest);
	ADD("/main-menu/items", test_items);
	ADD("/main-menu/profiles-page", test_profiles_page);
	ADD("/main-menu/mods-page", test_mods_page);
	ADD("/main-menu/mod-settings-hook", test_mod_settings_hook);
	ADD("/main-menu/features-page", test_features_page);
	ADD("/main-menu/tutorials-page", test_tutorials_page);
	ADD("/main-menu/gallery-page", test_gallery_page);
	g_test_add("/main-menu/console-ui", Mm, "console", mm_setup, test_console_ui, mm_teardown);
	ADD("/main-menu/console-off", test_console_off);

	return g_test_run();
}
