/*
 * lf-ui-frontend-windows.h - the front end's pages: profiles, mods,
 * tutorials, the gallery and the features pane; the tutorial popup and
 * the developer console's drop-down
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  Five list windows on one 320x200 layout (both skins
 * draw it): a list on the left, the selected row's details on the right
 * (the gallery shows the picture there), up to three action buttons and
 * a status line.  They open from the full main menu
 * (lf_front_end_activate()) and with lf_ui_windows_open() in the game.
 * The tutorial popup shows the pending #LfTutorials tutorial; the console
 * drops down from the top of the screen on the `console` action while
 * the session has an #LfDevConsole.  See docs/frontend/pages.org and
 * docs/frontend/console.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_FRONTEND_WINDOWS_H
#define LF_UI_FRONTEND_WINDOWS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_PROFILES_WINDOW_NAME:
 * The profiles page's root (%LF_UI_WINDOW_KIND_PROFILES).
 */
#define LF_UI_PROFILES_WINDOW_NAME "ProfilesWindow"

/**
 * LF_UI_MODS_WINDOW_NAME:
 * The mods page's root (%LF_UI_WINDOW_KIND_MODS).
 */
#define LF_UI_MODS_WINDOW_NAME "ModsWindow"

/**
 * LF_UI_TUTORIALS_WINDOW_NAME:
 * The tutorials list's root (%LF_UI_WINDOW_KIND_TUTORIALS).
 */
#define LF_UI_TUTORIALS_WINDOW_NAME "TutorialsWindow"

/**
 * LF_UI_GALLERY_WINDOW_NAME:
 * The gallery's root (%LF_UI_WINDOW_KIND_GALLERY); "GalleryWindowImage"
 * shows the selected screenshot.
 */
#define LF_UI_GALLERY_WINDOW_NAME "GalleryWindow"

/**
 * LF_UI_FEATURES_WINDOW_NAME:
 * The features pane's root (%LF_UI_WINDOW_KIND_FEATURES).
 */
#define LF_UI_FEATURES_WINDOW_NAME "FeaturesWindow"

/**
 * LF_UI_TUTORIAL_POPUP_NAME:
 * The tutorial popup's root (%LF_UI_WINDOW_KIND_TUTORIAL) with
 * "TutorialPopupTitle", "TutorialPopupText", "TutorialPopupPage" and the
 * buttons "TutorialPopupNext", "TutorialPopupClose" and
 * "TutorialPopupOff" (no more tutorials).
 */
#define LF_UI_TUTORIAL_POPUP_NAME "TutorialPopup"

/**
 * LF_UI_CONSOLE_NAME:
 * The developer console's drop-down (strata tooltip, the top of the
 * screen): "DevConsoleBack", "DevConsoleLine0" .. (the scrollback, the
 * newest at the bottom), "DevConsoleHint" (completions) and
 * "DevConsoleInput" (the line typed, after the runtime's name).
 */
#define LF_UI_CONSOLE_NAME "DevConsole"

/**
 * LF_UI_FRONTEND_WINDOW_ROWS:
 * Rows of a front-end page's list shown at once.
 */
#define LF_UI_FRONTEND_WINDOW_ROWS (14)

/**
 * LF_UI_CONSOLE_LINES:
 * Scrollback lines the drop-down shows.
 */
#define LF_UI_CONSOLE_LINES (10)

/**
 * LfUiModSettingsFunc:
 * @ui: the UI manager
 * @mod_id: the mod whose settings the player asked for
 * @user_data: (closure): the data given with the function
 *
 * Opens a mod's own settings page (the mods page's Settings button).
 * The per-mod settings of `mod.yaml` (M8 U8.7) install one with
 * lf_ui_frontend_windows_set_mod_settings_func().
 *
 * Returns: %TRUE when a page opened for @mod_id (%FALSE: the mod has no
 *   settings; the page says so)
 */
typedef gboolean (*LfUiModSettingsFunc) (LfUiManager *ui,
                                         const gchar *mod_id,
                                         gpointer     user_data);

/**
 * lf_ui_frontend_windows_install:
 * @ui: the UI manager
 * @session: the session they serve (weak)
 * @error: return location for a #GError
 *
 * Builds the five pages hidden, each as NAME > NAMEPanel (320 x 200) with
 * "NAMETitle", the list rows "NAMERow0" .. (buttons with "...Text",
 * "...Value", "...Back"), "NAMEDetails", "NAMEStatus" and the buttons
 * "NAMEUp", "NAMEDown", "NAMEClose" and "NAMEAction0" .. "NAMEAction2";
 * the tutorial popup and the console.  lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when they exist
 */
gboolean
lf_ui_frontend_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_frontend_windows_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `console` drops the console down or pulls it up, when the session has
 * an #LfDevConsole (lf_dev_console_is_enabled()).
 *
 * Returns: %TRUE when @action was handled
 */
gboolean
lf_ui_frontend_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_frontend_windows_fill_credits:
 * @ui: the UI manager
 *
 * Fills the credits window with librefall's credits (the main menu's
 * Credits; the ending's credits are lf_ui_credits_window_refresh()).
 */
void
lf_ui_frontend_windows_fill_credits(LfUiManager *ui);

/**
 * lf_ui_frontend_windows_set_mod_host:
 * @ui: the UI manager
 * @host: (nullable): the mods the mods page lists (weak)
 */
void
lf_ui_frontend_windows_set_mod_host(
	LfUiManager *ui,
	GObject     *host
);

/**
 * lf_ui_frontend_windows_set_mod_settings_func:
 * @ui: the UI manager
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   opens a mod's settings, %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * The hook the per-mod settings (U8.7) plug into: the mods page's
 * Settings button calls @func for the selected mod.
 */
void
lf_ui_frontend_windows_set_mod_settings_func(
	LfUiManager         *ui,
	LfUiModSettingsFunc  func,
	gpointer             user_data,
	GDestroyNotify       destroy
);

/**
 * lf_ui_frontend_window_refresh:
 * @ui: the UI manager
 * @kind: a front-end page (%LF_UI_WINDOW_KIND_PROFILES ..
 *   %LF_UI_WINDOW_KIND_FEATURES)
 *
 * Reads the page's model again (an open page reads it when it shows and
 * after every action).
 *
 * Returns: %TRUE when the page exists
 */
gboolean
lf_ui_frontend_window_refresh(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_frontend_window_get_row_count:
 * @ui: the UI manager
 * @kind: a front-end page
 *
 * Returns: its rows (group headers included)
 */
guint
lf_ui_frontend_window_get_row_count(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_frontend_window_get_row_text:
 * @ui: the UI manager
 * @kind: a front-end page
 * @index: a row
 *
 * Returns: (transfer none) (nullable): "text\tvalue"
 */
const gchar *
lf_ui_frontend_window_get_row_text(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           index
);

/**
 * lf_ui_frontend_window_select:
 * @ui: the UI manager
 * @kind: a front-end page
 * @key: a row's key (a profile name, mod id, tutorial id, screenshot path,
 *   feature row key)
 *
 * Returns: %TRUE when the row is listed and now selected
 */
gboolean
lf_ui_frontend_window_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *key
);

/**
 * lf_ui_frontend_window_get_selected:
 * @ui: the UI manager
 * @kind: a front-end page
 *
 * Returns: (transfer none) (nullable): the selected row's key
 */
const gchar *
lf_ui_frontend_window_get_selected(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_frontend_window_get_details:
 * @ui: the UI manager
 * @kind: a front-end page
 *
 * Returns: (transfer none) (nullable): the details pane's text
 */
const gchar *
lf_ui_frontend_window_get_details(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_frontend_window_get_status:
 * @ui: the UI manager
 * @kind: a front-end page
 *
 * Returns: (transfer none) (nullable): what the last action said
 */
const gchar *
lf_ui_frontend_window_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_frontend_window_get_action_label:
 * @ui: the UI manager
 * @kind: a front-end page
 * @action: 0 .. 2
 *
 * Returns: (transfer none) (nullable): the button's label now, %NULL for
 *   a page without that button
 */
const gchar *
lf_ui_frontend_window_get_action_label(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           action
);

/**
 * lf_ui_frontend_window_press:
 * @ui: the UI manager
 * @kind: a front-end page
 * @action: 0 .. 2
 *
 * Presses an action button.  Profiles: Use (restart into the selected
 * profile: lf_profile_request_switch() and the session quits), New (the
 * input box asks for a name), Delete (pressed twice). Mods: Enable or
 * Disable (`mods.disabled`, saved; the next start), Settings. Tutorials:
 * Show, Reset all, Tutorials on / off (`ui.tutorials`, saved). Gallery:
 * Refresh. Features: On / Off (saved).
 *
 * Returns: %TRUE when the page has the button
 */
gboolean
lf_ui_frontend_window_press(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           action
);

/**
 * lf_ui_console_is_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while the console's drop-down shows
 */
gboolean
lf_ui_console_is_open(LfUiManager *ui);

/**
 * lf_ui_console_set_open:
 * @ui: the UI manager
 * @open: whether it shows
 *
 * Returns: %TRUE when the session has a console
 */
gboolean
lf_ui_console_set_open(
	LfUiManager *ui,
	gboolean     open
);

/**
 * lf_ui_console_get_input:
 * @ui: the UI manager
 *
 * Returns: (transfer none): the line typed so far
 */
const gchar *
lf_ui_console_get_input(LfUiManager *ui);

/**
 * lf_ui_console_key:
 * @ui: the UI manager
 * @key: a key as the UI routes it: one character ("a", "("), "Space",
 *   "Backspace", "Enter", "Up", "Down", "Tab", "Escape", "Grave"
 *
 * What the open console does with a key: characters are typed, Enter
 * runs the line (lf_dev_console_run()), Up and Down walk the history, Tab
 * completes (the candidates show on the hint line), Escape and the
 * console key close it.
 *
 * Returns: %TRUE when the console was open and took the key
 */
gboolean
lf_ui_console_key(
	LfUiManager *ui,
	const gchar *key
);

G_END_DECLS

#endif /* LF_UI_FRONTEND_WINDOWS_H */
