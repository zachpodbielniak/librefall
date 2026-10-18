/*
 * lf-ui-world-quests.h - the world quest board window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org, "The board").  The board
 * of the player's region (%LF_UI_WINDOW_KIND_WORLD_QUESTS, the
 * "world-quests" action): one row per quest with its kind, time left
 * and rewards, the selected quest's objective and spot, the emissary's
 * count, and buttons to take a quest up (tracked in the quest log),
 * show it on the travel map and close.  The model is #LfWorldQuests.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_WORLD_QUESTS_H
#define LF_UI_WORLD_QUESTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_WORLD_QUESTS_WINDOW_NAME:
 *
 * The root frame of the board (%LF_UI_WINDOW_KIND_WORLD_QUESTS).
 */
#define LF_UI_WORLD_QUESTS_WINDOW_NAME "WorldQuestsWindow"

/**
 * LF_UI_WORLD_QUESTS_ROWS:
 *
 * Rows of the board (one per quest; a board holds at most eight).
 */
#define LF_UI_WORLD_QUESTS_ROWS (8)

/**
 * lf_ui_world_quests_install:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Readies the board (built on its first open).  The windows install
 * calls it.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_world_quests_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_world_quests_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "world-quests" opens the board (with `worldquests.enabled`) or closes
 * it.
 *
 * Returns: %TRUE when @action was the board's
 */
gboolean
lf_ui_world_quests_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_world_quests_open:
 * @ui: the UI manager
 *
 * Builds (the first time) and opens the board of the player's region.
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_world_quests_open(LfUiManager *ui);

/**
 * lf_ui_world_quests_refresh:
 * @ui: the UI manager
 *
 * Reads the board again.
 *
 * Returns: %TRUE when the window is open
 */
gboolean
lf_ui_world_quests_refresh(LfUiManager *ui);

/**
 * lf_ui_world_quests_get_line:
 * @ui: the UI manager
 * @row: a row below %LF_UI_WORLD_QUESTS_ROWS
 *
 * Returns: (transfer none) (nullable): the row's text of the open board
 */
const gchar *
lf_ui_world_quests_get_line(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_world_quests_get_details:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the selected quest's details
 */
const gchar *
lf_ui_world_quests_get_details(LfUiManager *ui);

/**
 * lf_ui_world_quests_select:
 * @ui: the UI manager
 * @row: a row of the open board
 *
 * Returns: %TRUE when the row holds a quest and is now selected
 */
gboolean
lf_ui_world_quests_select(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_world_quests_click:
 * @ui: the UI manager
 * @button: "Take", "Map", "Up", "Down" or "Close"
 *
 * Clicks a button of the open board as the player would.
 *
 * Returns: %TRUE when the button exists
 */
gboolean
lf_ui_world_quests_click(
	LfUiManager *ui,
	const gchar *button
);

G_END_DECLS

#endif /* LF_UI_WORLD_QUESTS_H */
