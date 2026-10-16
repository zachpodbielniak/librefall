/*
 * lf-ui-player-history-window.h - the character's backstory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallPlayerHistoryWindow
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop): the
 * LGBK00I0.IMG art, 21 lines of FONT0003 from (20, 25), the page and
 * exit buttons.  The character sheet's history button opens it.  See
 * docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PLAYER_HISTORY_WINDOW_H
#define LF_UI_PLAYER_HISTORY_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_PLAYER_HISTORY_WINDOW_NAME:
 *
 * Global name of the history window's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_PLAYER_HISTORY).  Parts: "PlayerHistoryWindowArt",
 * "PlayerHistoryWindowLine0" .. "PlayerHistoryWindowLine20",
 * "PlayerHistoryWindowNext", "PlayerHistoryWindowPrevious",
 * "PlayerHistoryWindowExit".
 */
#define LF_UI_PLAYER_HISTORY_WINDOW_NAME "PlayerHistoryWindow"

/**
 * LF_UI_PLAYER_HISTORY_LINES:
 *
 * DaggerfallPlayerHistoryWindow.maxPageLines.
 */
#define LF_UI_PLAYER_HISTORY_LINES (21)

/**
 * lf_ui_player_history_window_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the window hidden (lf_ui_parity_install() calls it).
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_player_history_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_player_history_window_open:
 * @ui: the UI manager
 *
 * Opens the window on the first page of the session's
 * #LfPlayerHistory (word wrapped; a character without a backstory, such
 * as a quick start, shows a note instead).
 *
 * Returns: %FALSE when the window is not installed
 */
gboolean
lf_ui_player_history_window_open(LfUiManager *ui);

/**
 * lf_ui_player_history_window_turn:
 * @ui: the UI manager
 * @pages: pages to turn (negative: back)
 *
 * MoveNextPage / MovePreviousPage.
 *
 * Returns: %TRUE when the page changed
 */
gboolean
lf_ui_player_history_window_turn(
	LfUiManager *ui,
	gint         pages
);

/**
 * lf_ui_player_history_window_get_page:
 * @ui: the UI manager
 * @out_count: (out) (optional): the pages
 *
 * Returns: the shown page (0 based)
 */
guint
lf_ui_player_history_window_get_page(
	LfUiManager *ui,
	guint       *out_count
);

G_END_DECLS

#endif /* LF_UI_PLAYER_HISTORY_WINDOW_H */
