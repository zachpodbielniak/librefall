/*
 * lf-ui-captain.h - the harbourmaster's window, the cabin's locker and
 * the ship-cabin action
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3.  The presentation of #LfCaptain: the window a
 * harbourmaster's post opens (lf_captain_get_offers(): the board's
 * contracts, the kingdom's letter of marque, the charts, the market),
 * the loot window on the cabin's locker, and "ship-cabin" (go below at
 * the helm, or back up).  See docs/sea/captain.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CAPTAIN_H
#define LF_UI_CAPTAIN_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "captain/lf-captain.h"

G_BEGIN_DECLS

/**
 * LF_UI_HARBOURMASTER_WINDOW_NAME:
 *
 * Global name of the harbourmaster's window's root frame
 * (#LfUiWindowKind %LF_UI_WINDOW_KIND_HARBOURMASTER).  Parts:
 * "HarbourmasterWindowBack", "HarbourmasterWindowTitle",
 * "HarbourmasterWindowGold", the rows "HarbourmasterWindowRow0" ..
 * "HarbourmasterWindowRow9" with "HarbourmasterWindowRowUp" /
 * "HarbourmasterWindowRowDown", "HarbourmasterWindowNote",
 * "HarbourmasterWindowTake", "HarbourmasterWindowExit".
 */
#define LF_UI_HARBOURMASTER_WINDOW_NAME "HarbourmasterWindow"

/**
 * lf_ui_captain_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the harbourmaster's window hidden; opens it when a post is
 * activated (#LfCaptain::board-activated) and the loot window on a
 * locker opened (#LfCaptain::locker-opened).
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_captain_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_harbourmaster_window_open:
 * @ui: the UI manager
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 * @error: return location for a #GError
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED with sea.captain off,
 *   %LF_ERROR_NOT_FOUND when not installed or away from a harbour
 */
gboolean
lf_ui_harbourmaster_window_open(
	LfUiManager  *ui,
	const gchar  *harbour,
	GError      **error
);

/**
 * lf_ui_harbourmaster_window_take:
 * @ui: the UI manager
 * @index: a line (0 the first)
 * @error: return location for a #GError
 *
 * Selects line @index and takes it, as a click on its row and Take.
 *
 * Returns: %TRUE when taken; the line's error otherwise
 */
gboolean
lf_ui_harbourmaster_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
);

/**
 * lf_ui_harbourmaster_window_get_lines:
 * @ui: the UI manager
 *
 * Returns: (transfer full) (nullable): the open window's lines, %NULL
 *   when closed
 */
gchar **
lf_ui_harbourmaster_window_get_lines(LfUiManager *ui);

/**
 * lf_ui_captain_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "ship-cabin" goes below to the cabin of the ship at the helm, or back
 * up from it (the HUD says why not).
 *
 * Returns: %TRUE when @action was it
 */
gboolean
lf_ui_captain_handle_action(
	LfUiManager *ui,
	const gchar *action
);

G_END_DECLS

#endif /* LF_UI_CAPTAIN_H */
