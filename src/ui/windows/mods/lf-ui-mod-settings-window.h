/*
 * lf-ui-mod-settings-window.h - one mod's settings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  The window the Mods page (U8.6) opens for a mod with
 * settings (lf_ui_mod_settings_window_open()): every declared setting
 * on a row with its label and value; booleans toggle and enums cycle on
 * a click of the value, numbers step with the "-" and "+" buttons
 * (within their range), text is shown (scripts and the values file
 * change it).  Changes are saved at once (#LfModSettings).  See
 * docs/mods/settings.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MOD_SETTINGS_WINDOW_H
#define LF_UI_MOD_SETTINGS_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "mod/lf-mod-settings.h"

G_BEGIN_DECLS

/**
 * LF_UI_MOD_SETTINGS_WINDOW_NAME:
 *
 * The window's root (%LF_UI_WINDOW_KIND_MOD_SETTINGS).  Its parts:
 * "ModSettingsWindowTitle", "ModSettingsWindowStatus", the rows
 * "ModSettingsWindowRow0Label" .. with "...Value" (a button), "...Less"
 * and "...More", and the buttons "ModSettingsWindowPrevious",
 * "ModSettingsWindowNext", "ModSettingsWindowReset" and
 * "ModSettingsWindowClose".
 */
#define LF_UI_MOD_SETTINGS_WINDOW_NAME "ModSettingsWindow"

/**
 * LF_UI_MOD_SETTINGS_WINDOW_ROWS:
 *
 * Settings shown on one page.
 */
#define LF_UI_MOD_SETTINGS_WINDOW_ROWS (10)

/**
 * lf_ui_mod_settings_window_set_store:
 * @ui: the UI manager
 * @settings: (nullable): the mod host's settings
 *   (lf_mod_host_get_settings()); #LfGame hands them over
 *
 * The store the window shows and changes (kept with a reference).
 */
void
lf_ui_mod_settings_window_set_store(
	LfUiManager   *ui,
	LfModSettings *settings
);

/**
 * lf_ui_mod_settings_window_get_store:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the store
 */
LfModSettings *
lf_ui_mod_settings_window_get_store(LfUiManager *ui);

/**
 * lf_ui_mod_settings_window_open:
 * @ui: the UI manager (with the game's windows installed)
 * @mod_id: a mod with settings
 *
 * Opens the settings of @mod_id (built on first use, over the other
 * windows).
 *
 * Returns: %FALSE without a store, without windows or when @mod_id
 *   declared no settings
 */
gboolean
lf_ui_mod_settings_window_open(
	LfUiManager *ui,
	const gchar *mod_id
);

/**
 * lf_ui_mod_settings_window_key:
 * @ui: the UI manager
 * @key: a key as the UI routes it ("a", "Space", "Backspace", "Enter",
 *   "Escape")
 *
 * G7: types into the text setting being edited (clicking the value of a
 * text setting starts it): Enter keeps the text
 * (lf_mod_settings_set_text(); a value the schema refuses stays typed
 * with the reason in the status line), Escape leaves the setting as it
 * was.  Normally the window's own OnKeyDown calls this; scripts and tests
 * call it directly.
 *
 * Returns: %TRUE when a text setting was being edited
 */
gboolean
lf_ui_mod_settings_window_key(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_ui_mod_settings_window_get_mod:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the mod shown, %NULL while closed
 */
const gchar *
lf_ui_mod_settings_window_get_mod(LfUiManager *ui);

/**
 * lf_ui_mod_settings_window_click:
 * @ui: the UI manager
 * @part: a part's name without the window's prefix ("Row0Value",
 *   "Row2More", "Reset", "Close", "Next")
 *
 * Clicks a part (scripts and tests).
 *
 * Returns: %TRUE when the window is open and the part exists
 */
gboolean
lf_ui_mod_settings_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_mod_settings_window_get_row:
 * @ui: the UI manager
 * @row: a row of the page shown
 *
 * Returns: (transfer full) (nullable): "label: value" of the row, %NULL
 *   for an empty row or a closed window
 */
gchar *
lf_ui_mod_settings_window_get_row(
	LfUiManager *ui,
	guint        row
);

G_END_DECLS

#endif /* LF_UI_MOD_SETTINGS_WINDOW_H */
