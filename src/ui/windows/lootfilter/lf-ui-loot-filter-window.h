/*
 * lf-ui-loot-filter-window.h - the loot filter editor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4 (docs/items/loot-filter.org, docs/manual/loot-filter.org).
 * The window the loot window's "Filter" button opens
 * (lf_ui_loot_filter_window_open()): the filter's ordered rules, eight a
 * page, each with an On / Off switch, an action button that cycles take,
 * show, hide and leave, "-" and "+" that move the rule's main threshold
 * (tier, value, gold per kilogram, weight), "^" and "v" that reorder and
 * "x" that deletes; presets, the filter's switch, the default action,
 * "Add" with a cycling list of quick rules, a saved-profile cycler and
 * Save.  Every part is a button, so a pad drives it as well as the mouse.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_LOOT_FILTER_WINDOW_H
#define LF_UI_LOOT_FILTER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_LOOT_FILTER_WINDOW_NAME:
 * The window's root (%LF_UI_WINDOW_KIND_LOOT_FILTER).  Its parts:
 * "LootFilterWindowTitle", "LootFilterWindowStatus", the rows
 * "LootFilterWindowRow0Label" .. with "...Toggle", "...Action", "...Less",
 * "...More", "...Up", "...Down" and "...Remove" (buttons), and the buttons
 * "LootFilterWindowPreset", "...Enabled", "...Default", "...Add",
 * "...Template", "...Save", "...Profile", "...Previous", "...Next" and
 * "...Close".
 */
#define LF_UI_LOOT_FILTER_WINDOW_NAME "LootFilterWindow"

/**
 * LF_UI_LOOT_FILTER_WINDOW_ROWS:
 * Rules shown on one page.
 */
#define LF_UI_LOOT_FILTER_WINDOW_ROWS (8)

/**
 * lf_ui_loot_filter_window_set_profile_dir:
 * @ui: the UI manager
 * @dir: (nullable): where Save writes the profiles and the profile button
 *   looks; %NULL is the default (lf_loot_filter_profile_dir())
 */
void
lf_ui_loot_filter_window_set_profile_dir(
	LfUiManager *ui,
	const gchar *dir
);

/**
 * lf_ui_loot_filter_window_open:
 * @ui: the UI manager (with the game's windows installed)
 *
 * Opens the editor over the other windows (built on first use).
 *
 * Returns: %FALSE without a session's loot filter or without windows
 */
gboolean
lf_ui_loot_filter_window_open(LfUiManager *ui);

/**
 * lf_ui_loot_filter_window_click:
 * @ui: the UI manager
 * @part: a part's name without the window's name ("Preset", "Row0Toggle")
 *
 * Presses a shown button of the open editor (what a click does).
 *
 * Returns: %TRUE when a button was pressed
 */
gboolean
lf_ui_loot_filter_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_loot_filter_window_get_row:
 * @ui: the UI manager
 * @row: 0 .. %LF_UI_LOOT_FILTER_WINDOW_ROWS - 1
 *
 * Returns: (transfer full) (nullable): the row's text ("1. Gold: gold"),
 *   %NULL when the row is empty or the editor is closed
 */
gchar *
lf_ui_loot_filter_window_get_row(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_loot_filter_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line, %NULL when the
 *   editor is closed
 */
const gchar *
lf_ui_loot_filter_window_get_status(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_LOOT_FILTER_WINDOW_H */
