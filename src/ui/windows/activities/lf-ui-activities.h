/*
 * lf-ui-activities.h - the bounty board, card game, mill board, arena
 *   and family tree windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  Five 320x200 windows on one layout: a title, an
 * information line, ten rows a page (a label and up to two buttons), a
 * status line, six tool buttons, Previous / Next / Close and buttons to
 * the other activity windows.  The mill board window draws its 24
 * points as buttons on the left (its rows are the notes on the right).
 * They are built the first time one opens (lf_ui_windows_open() of
 * their kinds).  The "activities" action opens the window that suits
 * the place.  Frame names and layout: docs/activities/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ACTIVITIES_H
#define LF_UI_ACTIVITIES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_BOUNTY_BOARD_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_BOUNTY_BOARD.
 */
#define LF_UI_BOUNTY_BOARD_WINDOW_NAME "BountyBoardWindow"

/**
 * LF_UI_CARD_GAME_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_CARD_GAME.
 */
#define LF_UI_CARD_GAME_WINDOW_NAME "CardGameWindow"

/**
 * LF_UI_BOARD_GAME_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_BOARD_GAME; its points are
 * "BoardGameWindowPoint0" .. "BoardGameWindowPoint23".
 */
#define LF_UI_BOARD_GAME_WINDOW_NAME "BoardGameWindow"

/**
 * LF_UI_ARENA_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_ARENA.
 */
#define LF_UI_ARENA_WINDOW_NAME "ArenaWindow"

/**
 * LF_UI_FAMILY_LINE_WINDOW_NAME:
 * The root frame of %LF_UI_WINDOW_KIND_FAMILY_LINE.
 */
#define LF_UI_FAMILY_LINE_WINDOW_NAME "FamilyLineWindow"

/**
 * LF_UI_ACTIVITIES_ROWS:
 * Rows on a page of the activity windows.
 */
#define LF_UI_ACTIVITIES_ROWS (10)

/**
 * LF_UI_ACTIVITIES_TOOLS:
 * Tool buttons of the activity windows.
 */
#define LF_UI_ACTIVITIES_TOOLS (6)

/**
 * lf_ui_activities_is_kind:
 * @kind: a window kind
 *
 * Returns: %TRUE for the five activity windows
 */
gboolean
lf_ui_activities_is_kind(LfUiWindowKind kind);

/**
 * lf_ui_activities_root_name:
 * @kind: a window kind
 *
 * Returns: (transfer none) (nullable): the root frame's name of an
 *   activity window, %NULL for other kinds
 */
const gchar *
lf_ui_activities_root_name(LfUiWindowKind kind);

/**
 * lf_ui_activities_ensure:
 * @ui: the UI manager (with the windows installed)
 *
 * Builds the five windows hidden when they do not exist yet
 * (lf_ui_windows_open() calls it for their kinds).
 *
 * Returns: %TRUE when they exist
 */
gboolean
lf_ui_activities_ensure(LfUiManager *ui);

/**
 * lf_ui_activities_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "activities" closes an open activity window, or opens the one that
 * suits the place: the card table in a tavern (tavern games on), the
 * arena in a city (arena on), else the family tree (family line on);
 * with nothing to do it says so on the message line.
 *
 * Returns: %TRUE when @action was "activities"
 */
gboolean
lf_ui_activities_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_activities_get_row:
 * @ui: the UI manager
 * @kind: one of the activity window kinds
 * @row: a row of the page shown (0 .. %LF_UI_ACTIVITIES_ROWS - 1)
 *
 * Returns: (transfer full) (nullable): the row's label, %NULL for an
 *   empty row or a closed window
 */
gchar *
lf_ui_activities_get_row(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
);

/**
 * lf_ui_activities_get_status:
 * @ui: the UI manager
 * @kind: one of the activity window kinds
 *
 * Returns: (transfer none) (nullable): the window's status line
 */
const gchar *
lf_ui_activities_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

G_END_DECLS

#endif /* LF_UI_ACTIVITIES_H */
