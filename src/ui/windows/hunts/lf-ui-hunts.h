/*
 * lf-ui-hunts.h - the hunt board window, the hunt tracker, the hunt's words
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3.  The presentation of #LfHunts: the hunt board window
 * (the day's prey at a chosen difficulty, the hunt under way with its
 * rumours and its abandon button, the hunt vendor's page), the hunt
 * tracker on the HUD (the prey, the signs and where the next one lies,
 * the curses) and HUD messages for the signs, the torment, the ambush
 * and the end.  See docs/entity/hunts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUNTS_H
#define LF_UI_HUNTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "hunts/lf-prey.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUNT_BOARD_WINDOW_NAME:
 * The hunt board window's root frame (%LF_UI_WINDOW_KIND_HUNT_BOARD).
 * Its parts: "...Title", "...Marks", "...Difficulty0" .. "2" (buttons),
 * "...Page" (board or vendor), "...Row0" .. (text) with
 * "...Row0Button" .., "...Status0" .., "...Message", "...Rumour",
 * "...Abandon", "...Close".
 */
#define LF_UI_HUNT_BOARD_WINDOW_NAME "HuntBoardWindow"

/**
 * LF_UI_HUNT_TRACKER_NAME:
 * The hunt tracker's HUD frame; its lines are "...Line0" ...
 */
#define LF_UI_HUNT_TRACKER_NAME "HudHuntTracker"

/**
 * LF_UI_HUNT_BOARD_ROWS:
 * Offer (or ware) rows of the board window.
 */
#define LF_UI_HUNT_BOARD_ROWS (6)

/**
 * LF_UI_HUNT_TRACKER_LINES:
 * Lines of the hunt tracker.
 */
#define LF_UI_HUNT_TRACKER_LINES (4)

/**
 * lf_ui_hunts_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the board window and the tracker and connects the HUD messages
 * to the session's #LfHunts (only the frames without one).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_hunts_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hunts_open_board:
 * @ui: the UI manager
 * @anywhere: skip the place check (scripts)
 *
 * Opens the hunt board (lf_hunts_board_available() unless @anywhere;
 * hunts.enabled always), refreshed.
 *
 * Returns: %TRUE when it is open
 */
gboolean
lf_ui_hunts_open_board(
	LfUiManager *ui,
	gboolean     anywhere
);

/**
 * lf_ui_hunts_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "hunt-board" opens the board where there is one, or closes it.
 *
 * Returns: %TRUE when the action was the hunts'
 */
gboolean
lf_ui_hunts_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_hunts_set_difficulty:
 * @ui: the UI manager
 * @difficulty: the difficulty the board's offers are read and taken at
 */
void
lf_ui_hunts_set_difficulty(
	LfUiManager      *ui,
	LfHuntDifficulty  difficulty
);

/**
 * lf_ui_hunts_set_vendor:
 * @ui: the UI manager
 * @vendor: %TRUE for the vendor's page, %FALSE for the board's
 */
void
lf_ui_hunts_set_vendor(
	LfUiManager *ui,
	gboolean     vendor
);

/**
 * lf_ui_hunts_get_board_line:
 * @ui: the UI manager
 * @row: a row, below %LF_UI_HUNT_BOARD_ROWS
 *
 * Returns: (transfer none) (nullable): the row's text while the board
 *   is open, %NULL for an empty row
 */
const gchar *
lf_ui_hunts_get_board_line(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_hunts_get_tracker_line:
 * @ui: the UI manager
 * @row: a line, below %LF_UI_HUNT_TRACKER_LINES
 *
 * Returns: (transfer none) (nullable): the tracker's line as last drawn,
 *   %NULL when hidden or empty
 */
const gchar *
lf_ui_hunts_get_tracker_line(
	LfUiManager *ui,
	guint        row
);

G_END_DECLS

#endif /* LF_UI_HUNTS_H */
