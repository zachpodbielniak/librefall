/*
 * lf-ui-market-window.h - the auction house window and the trade window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  The auctioneer (the banker of a region's capital, see
 * lf_market_capital_index()) opens the auction house window on that
 * region's house; a toggle switches to the realm-wide house.  Its tabs:
 * Browse (search, filter by tier and slot, sort, pages; bid, buyout, the
 * price history), Sell (the pack's tradable items; the minimum, the
 * buyout and the duration), Mine (the player's lots and leading bids;
 * withdraw a lot without bids) and Mailbox (collect deliveries), with
 * the purse and Deposit / Withdraw on every tab.  The trade window
 * follows the player's trade: the invitation (Accept / Decline), both
 * offers with their gold and confirmations, Offer item (pick from the
 * pack), Gold, Confirm and Cancel.  See docs/manual/online.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MARKET_WINDOW_H
#define LF_UI_MARKET_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-goods.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LF_UI_MARKET_WINDOW_NAME:
 * The auction house window's root (%LF_UI_WINDOW_KIND_MARKET).  Its
 * parts: "MarketWindowTitle", "MarketWindowPurse", the tabs
 * "MarketWindowBrowse", "...Sell", "...Mine", "...Mailbox" and
 * "...House", the rows "MarketWindowRow0" .. "MarketWindowRow7", the
 * filters "MarketWindowSearch", "...Tier", "...Slot", "...Sort",
 * "...Prev", "...Next", the line "MarketWindowStatus", the actions
 * "MarketWindowAction0" .. "MarketWindowAction2", "MarketWindowDeposit",
 * "MarketWindowWithdraw", "MarketWindowBank" (the bank window of the
 * same region) and "MarketWindowClose".
 */
#define LF_UI_MARKET_WINDOW_NAME "MarketWindow"

/**
 * LF_UI_PLAYER_TRADE_WINDOW_NAME:
 * The trade window's root (%LF_UI_WINDOW_KIND_PLAYER_TRADE).  Its parts:
 * "PlayerTradeWindowTitle", "...Mine", "...Theirs", the rows
 * "...Mine0" .. "...Mine5" and "...Theirs0" .. "...Theirs5",
 * "...Status", and the buttons "...Offer", "...Gold", "...Confirm", "...Cancel",
 * "...Accept", "...Decline" and "...Close".
 */
#define LF_UI_PLAYER_TRADE_WINDOW_NAME "PlayerTradeWindow"

/**
 * LF_UI_MARKET_WINDOW_ROWS:
 * The rows a page of the auction house window shows.
 */
#define LF_UI_MARKET_WINDOW_ROWS (8)

/**
 * lf_ui_market_window_set_goods:
 * @ui: the UI manager
 * @goods: (nullable): the player's goods keeper, %NULL when offline
 *
 * What the windows act through (the online feature sets it).  Without
 * goods neither window opens; clearing it closes them.
 */
void
lf_ui_market_window_set_goods(
	LfUiManager   *ui,
	LfOnlineGoods *goods
);

/**
 * lf_ui_market_window_get_goods:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the goods keeper
 */
LfOnlineGoods *
lf_ui_market_window_get_goods(LfUiManager *ui);

/**
 * lf_ui_market_window_open:
 * @ui: the UI manager
 * @region: the region whose house the auctioneer keeps, -1 for the
 *   realm-wide house only
 * @region_name: (nullable): its name for the title
 *
 * Opens the auction house window on the Browse tab.
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_market_window_open(
	LfUiManager *ui,
	gint         region,
	const gchar *region_name
);

/**
 * lf_ui_market_window_open_auctioneer:
 * @ui: the UI manager
 * @session: the session whose player talks to a banker
 *
 * The banker of a region's capital is its auctioneer while the player is
 * online: opens the auction house window on that region's house when
 * the player stands in the capital (lf_market_capital_index()).
 *
 * Returns: %TRUE when the window opened; %FALSE offline or elsewhere
 *   (the bank window opens instead)
 */
gboolean
lf_ui_market_window_open_auctioneer(
	LfUiManager *ui,
	LfSession   *session
);

/**
 * lf_ui_market_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the window's status line, %NULL
 *   when the window is closed
 */
const gchar *
lf_ui_market_window_get_status(LfUiManager *ui);

/**
 * lf_ui_market_window_get_house:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the house the window shows
 */
const gchar *
lf_ui_market_window_get_house(LfUiManager *ui);

/**
 * lf_ui_market_window_get_row:
 * @ui: the UI manager
 * @row: a row, 0 .. %LF_UI_MARKET_WINDOW_ROWS - 1
 *
 * Returns: (transfer none) (nullable): the text of the row, %NULL when
 *   the window is closed or the row is empty
 */
const gchar *
lf_ui_market_window_get_row(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_market_window_click:
 * @ui: the UI manager
 * @part: a part name without the "MarketWindow" prefix ("Browse",
 *   "Row2", "Action0", ...)
 *
 * Clicks a shown button of the open window (scripts, tests).
 *
 * Returns: %TRUE when a button was clicked
 */
gboolean
lf_ui_market_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_player_trade_window_open:
 * @ui: the UI manager
 *
 * Opens the trade window on the current trade (the online feature opens
 * it when an invitation arrives or a trade opens).
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_player_trade_window_open(LfUiManager *ui);

/**
 * lf_ui_player_trade_window_click:
 * @ui: the UI manager
 * @part: a part name without the "PlayerTradeWindow" prefix ("Confirm",
 *   "Mine0", ...)
 *
 * Returns: %TRUE when a button was clicked
 */
gboolean
lf_ui_player_trade_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_market_capital_index:
 * @locations: (array length=n_locations): a region's location summaries
 * @n_locations: their number
 * @region_name: (nullable): the region's name
 *
 * Which location of a region is its capital, where the auctioneer sits:
 * the city named like the region, else the region's first city in file
 * order (deterministic, no game data needed beyond the region).
 *
 * Returns: the location index, -1 when the region has no city
 */
gint
lf_market_capital_index(
	const LfLocationSummary *locations,
	guint                    n_locations,
	const gchar             *region_name
);

G_END_DECLS

#endif /* LF_UI_MARKET_WINDOW_H */
