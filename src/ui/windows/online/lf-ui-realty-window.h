/*
 * lf-ui-realty-window.h - the realty window: the realm's houses,
 *   businesses, shares and the wagon warden
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  The player-facing side of the online estate
 * (docs/online/estate.org): six tabs (Holdings, Market, Claim, Business,
 * Shares, Warden) of rows with up to two buttons each, an information
 * line with the realm purse and a status line with the realm's last
 * answer.  Everything shown comes from the realm's answers to the
 * window's own requests (#LfOnlineEstate), and every button sends a
 * request; amounts, names and roles are typed in the input box.  Built
 * on first open; opens only while online.  See docs/manual/online.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_REALTY_WINDOW_H
#define LF_UI_REALTY_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-estate.h"

G_BEGIN_DECLS

/**
 * LF_UI_REALTY_WINDOW_NAME:
 * The window's root (%LF_UI_WINDOW_KIND_REALTY).  Its parts:
 * "RealtyWindowTitle", "RealtyWindowInfo", "RealtyWindowStatus",
 * the rows "RealtyWindowRow<N>Label", "RealtyWindowRow<N>A" and
 * "RealtyWindowRow<N>B" (N from 0), the tabs "RealtyWindowTool0" ..
 * "RealtyWindowTool5" and "RealtyWindowPrevious", "RealtyWindowNext",
 * "RealtyWindowRefresh", "RealtyWindowClose".
 */
#define LF_UI_REALTY_WINDOW_NAME "RealtyWindow"

/**
 * LF_UI_REALTY_ROWS:
 * Rows on one page of the window.
 */
#define LF_UI_REALTY_ROWS (9)

/**
 * LfUiRealtyTab:
 * @LF_UI_REALTY_TAB_HOLDINGS: owned deeds (Sell / Unsell, Let / End),
 *   rented homes (Leave) and the inbox (nick "holdings")
 * @LF_UI_REALTY_TAB_MARKET: deeds for sale (Buy), for rent (Rent) and
 *   shares on offer (Invest) (nick "market")
 * @LF_UI_REALTY_TAB_CLAIM: the buildings of the current town the realm
 *   sells (Price, Claim) (nick "claim")
 * @LF_UI_REALTY_TAB_BUSINESS: the player's buildings and businesses
 *   (Open, Hire, Fire, Price, Payout, Shares, Close) (nick "business")
 * @LF_UI_REALTY_TAB_SHARES: shares held and ventures opened (Pay,
 *   Close) (nick "shares")
 * @LF_UI_REALTY_TAB_WARDEN: the player's wagons in the warden's care
 *   (Park, Unpark, Fetch, Key) (nick "warden")
 *
 * The window's tabs, in the order of its tool buttons.
 */
typedef enum {
	LF_UI_REALTY_TAB_HOLDINGS,
	LF_UI_REALTY_TAB_MARKET,
	LF_UI_REALTY_TAB_CLAIM,
	LF_UI_REALTY_TAB_BUSINESS,
	LF_UI_REALTY_TAB_SHARES,
	LF_UI_REALTY_TAB_WARDEN
} LfUiRealtyTab;

GType lf_ui_realty_tab_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_REALTY_TAB (lf_ui_realty_tab_get_type())

/**
 * lf_ui_realty_window_set_estate:
 * @ui: the UI manager
 * @estate: (nullable): the online feature's estate service
 *
 * What the window asks and shows (kept with a reference); the feature
 * hands it over when it activates and clears it when it stops.
 */
void
lf_ui_realty_window_set_estate(
	LfUiManager    *ui,
	LfOnlineEstate *estate
);

/**
 * lf_ui_realty_window_get_estate:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the estate service
 */
LfOnlineEstate *
lf_ui_realty_window_get_estate(LfUiManager *ui);

/**
 * lf_ui_realty_window_ensure:
 * @ui: the UI manager
 *
 * Builds the window the first time (lf_ui_windows_open() of its kind
 * calls it).
 *
 * Returns: %TRUE when the window exists and the player is online
 */
gboolean
lf_ui_realty_window_ensure(LfUiManager *ui);

/**
 * lf_ui_realty_window_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "realty" opens the window (or closes it); offline it says so on the
 * message line.
 *
 * Returns: %TRUE when @action was "realty"
 */
gboolean
lf_ui_realty_window_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_realty_window_show_tab:
 * @ui: the UI manager
 * @tab: the tab
 *
 * Shows @tab of the open window and asks the realm for its contents.
 *
 * Returns: %TRUE when the window is open
 */
gboolean
lf_ui_realty_window_show_tab(
	LfUiManager   *ui,
	LfUiRealtyTab  tab
);

/**
 * lf_ui_realty_window_click:
 * @ui: the UI manager
 * @part: a part after "RealtyWindow" ("Row0A", "Tool2", "Close", ...)
 *
 * Clicks a shown button of the open window (tests, scripts).
 *
 * Returns: %TRUE when it was clicked
 */
gboolean
lf_ui_realty_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_realty_window_get_row:
 * @ui: the UI manager
 * @row: a row of the current page
 *
 * Returns: (transfer full) (nullable): the row's label, %NULL past the
 *   last row or while closed
 */
gchar *
lf_ui_realty_window_get_row(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_realty_window_find_row:
 * @ui: the UI manager
 * @text: text a row's label contains
 *
 * Turns to the page that shows it.
 *
 * Returns: the row on that page, -1 when no row contains @text
 */
gint
lf_ui_realty_window_find_row(
	LfUiManager *ui,
	const gchar *text
);

/**
 * lf_ui_realty_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line, %NULL while
 *   closed
 */
const gchar *
lf_ui_realty_window_get_status(LfUiManager *ui);

/**
 * lf_ui_realty_window_is_waiting:
 * @ui: the UI manager
 *
 * Returns: %TRUE while a request of the window is unanswered
 */
gboolean
lf_ui_realty_window_is_waiting(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_REALTY_WINDOW_H */
