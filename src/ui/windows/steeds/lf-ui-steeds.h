/*
 * lf-ui-steeds.h - the merchant yard's window and the holdings window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3.  The presentation of #LfSteeds: the yard window a
 * stable's or wagon yard's post opens (the offers of
 * lf_steeds_get_offers(), Take and Exit), the holdings window (action
 * holdings) with its Steeds tab (every owned horse and wagon, where it
 * is, its care or condition; Ride, Park / Follow, Enter) and its Cargo
 * tab (what each wagon carries), and the call (action call-steed).  See
 * docs/steeds/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_STEEDS_H
#define LF_UI_STEEDS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "steeds/lf-steeds.h"

G_BEGIN_DECLS

/**
 * LF_UI_STEED_YARD_WINDOW_NAME:
 *
 * Global name of the yard window's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_STEED_YARD).  Parts: "SteedYardWindowBack",
 * "SteedYardWindowTitle", "SteedYardWindowGold", the offer rows
 * "SteedYardWindowRow0" .. "SteedYardWindowRow8" with
 * "SteedYardWindowRowUp" / "SteedYardWindowRowDown",
 * "SteedYardWindowNote", "SteedYardWindowTake", "SteedYardWindowExit".
 */
#define LF_UI_STEED_YARD_WINDOW_NAME "SteedYardWindow"

/**
 * LF_UI_HOLDINGS_WINDOW_NAME:
 *
 * Global name of the holdings window's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_HOLDINGS).  Parts: "HoldingsWindowBack",
 * "HoldingsWindowTitle", the tabs "HoldingsWindowTabSteeds" and
 * "HoldingsWindowTabCargo", the rows "HoldingsWindowRow0" ..
 * "HoldingsWindowRow7" with their arrows, "HoldingsWindowDetail",
 * "HoldingsWindowRide", "HoldingsWindowPark", "HoldingsWindowCaravan",
 * "HoldingsWindowExit".
 */
#define LF_UI_HOLDINGS_WINDOW_NAME "HoldingsWindow"

/**
 * lf_ui_steeds_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds both windows hidden and opens the yard window when the player
 * activates a yard's post (#LfSteeds::yard-activated).
 * %LF_ERROR_FAILED when installed already.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_steeds_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_steeds_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "holdings" toggles the holdings window, "call-steed" calls the parked
 * steeds (the HUD says who came); both only with steeds.enabled (else
 * the HUD says so).
 *
 * Returns: %TRUE when @action was one of them
 */
gboolean
lf_ui_steeds_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_steed_yard_window_open:
 * @ui: the UI manager
 * @kind: the yard
 * @error: return location for a #GError
 *
 * Opens the yard window on @kind's offers.
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED with steeds off,
 *   %LF_ERROR_NOT_FOUND when not installed
 */
gboolean
lf_ui_steed_yard_window_open(
	LfUiManager      *ui,
	LfSteedYardKind   kind,
	GError          **error
);

/**
 * lf_ui_steed_yard_window_take:
 * @ui: the UI manager
 * @index: an offer's row (0 the first offer)
 * @error: return location for a #GError
 *
 * Selects offer @index and takes it, as a click on its row and Take
 * (scripts, the window tests).  The note line shows the outcome.
 *
 * Returns: %TRUE when taken; the offer's error otherwise
 */
gboolean
lf_ui_steed_yard_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
);

/**
 * lf_ui_steed_yard_window_get_offer_count:
 * @ui: the UI manager
 *
 * Returns: the offers the open yard window lists (0 closed)
 */
guint
lf_ui_steed_yard_window_get_offer_count(LfUiManager *ui);

/**
 * lf_ui_holdings_window_open:
 * @ui: the UI manager
 * @cargo: open on the Cargo tab rather than the Steeds tab
 * @error: return location for a #GError
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED with steeds off,
 *   %LF_ERROR_NOT_FOUND when not installed
 */
gboolean
lf_ui_holdings_window_open(
	LfUiManager  *ui,
	gboolean      cargo,
	GError      **error
);

/**
 * lf_ui_holdings_window_get_lines:
 * @ui: the UI manager
 *
 * Returns: (transfer full) (array zero-terminated=1): the rows of the
 *   open holdings tab, every row (not only those shown), %NULL closed
 */
gchar **
lf_ui_holdings_window_get_lines(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_STEEDS_H */
