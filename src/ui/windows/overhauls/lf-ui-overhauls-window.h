/*
 * lf-ui-overhauls-window.h - the Overhauls picker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  The window the options window's "Overhauls" button
 * opens (lf_ui_overhauls_window_open()): the replacement packs found in
 * the replacements directory (texture, UI, sound and music packs), what
 * each replaces, its place in the order and whether it is on.  "On" /
 * "Off" switches a pack, "^" and "v" move it; every change is saved to
 * the user configuration at once (lf_overhauls_save()) and used from the
 * next start, as Daggerfall Unity applies mod changes after a restart.
 * See docs/manual/overhauls.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_OVERHAULS_WINDOW_H
#define LF_UI_OVERHAULS_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "replace/lf-overhauls.h"

G_BEGIN_DECLS

/**
 * LF_UI_OVERHAULS_WINDOW_NAME:
 * The window's root (%LF_UI_WINDOW_KIND_OVERHAULS).  Its parts:
 * "OverhaulsWindowTitle", "OverhaulsWindowStatus", the rows
 * "OverhaulsWindowRow0Label" .. with "...Toggle", "...Up" and "...Down"
 * (buttons), and the buttons "OverhaulsWindowPrevious",
 * "OverhaulsWindowNext" and "OverhaulsWindowClose".
 */
#define LF_UI_OVERHAULS_WINDOW_NAME "OverhaulsWindow"

/**
 * LF_UI_OVERHAULS_WINDOW_ROWS:
 * Packs shown on one page.
 */
#define LF_UI_OVERHAULS_WINDOW_ROWS (10)

/**
 * lf_ui_overhauls_window_set_store:
 * @ui: the UI manager
 * @overhauls: (nullable): the packs (the game's #LfOverhauls)
 * @save_path: (nullable): where changes are saved; %NULL is the user
 *   configuration (lf_config_get_user_yaml_path())
 *
 * The packs the window shows and changes (kept with a reference).
 */
void
lf_ui_overhauls_window_set_store(
	LfUiManager *ui,
	LfOverhauls *overhauls,
	const gchar *save_path
);

/**
 * lf_ui_overhauls_window_get_store:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the packs
 */
LfOverhauls *
lf_ui_overhauls_window_get_store(LfUiManager *ui);

/**
 * lf_ui_overhauls_window_open:
 * @ui: the UI manager (with the game's windows installed)
 *
 * Opens the picker (built on first use, over the other windows).
 *
 * Returns: %FALSE without a store or without windows
 */
gboolean
lf_ui_overhauls_window_open(LfUiManager *ui);

/**
 * lf_ui_overhauls_window_open_from:
 * @ui: the UI manager (with the game's windows installed)
 * @back: the window the picker's Close opens again (the options window
 *   closes itself and opens the picker in its place)
 *
 * As lf_ui_overhauls_window_open(), returning to @back when closed.
 *
 * Returns: %FALSE without a store or without windows
 */
gboolean
lf_ui_overhauls_window_open_from(
	LfUiManager    *ui,
	LfUiWindowKind  back
);

/**
 * lf_ui_overhauls_window_click:
 * @ui: the UI manager
 * @part: a part's name without the window's prefix ("Row0Toggle",
 *   "Row1Up", "Row2Down", "Next", "Close")
 *
 * Clicks a part (scripts and tests).
 *
 * Returns: %TRUE when the window is open and the part is shown
 */
gboolean
lf_ui_overhauls_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_overhauls_window_get_row:
 * @ui: the UI manager
 * @row: a row of the page shown
 *
 * Returns: (transfer full) (nullable): the row's text ("1. hd-pack [on]
 *   textures, UI"), %NULL for an empty row or a closed window
 */
gchar *
lf_ui_overhauls_window_get_row(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_overhauls_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line, %NULL while
 *   closed
 */
const gchar *
lf_ui_overhauls_window_get_status(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_OVERHAULS_WINDOW_H */
