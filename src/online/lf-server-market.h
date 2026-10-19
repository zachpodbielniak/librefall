/*
 * lf-server-market.h - player trade and the auction houses on the realm
 * server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  #LfServerMarket runs on the server's thread beside
 * #LfServer: it answers the trade and market messages of logged-in
 * players and settles expired lots.  Money and goods live in libregnum's
 * LrgMmoMarket on the server store (coin balances are the players'
 * purses, items are unique market items, auctions are lots with
 * deposits, buyouts and the house's cut, trades are atomic exchanges);
 * the houses' listings and price history and the players' mailboxes are
 * versioned records of #LfServerStore.  Every item enters through the
 * #LfServerItemAuthority and leaves through the #LfServerDeliveryQueue.
 * See docs/online/market.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_MARKET_H
#define LF_SERVER_MARKET_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-market.h"
#include "online/lf-server-item-authority.h"
#include "online/lf-server-delivery.h"

G_BEGIN_DECLS

/**
 * LfServerMarketClock:
 * @user_data: the data given to lf_server_market_set_clock()
 *
 * The market's clock in Unix seconds (tests move it to expire lots).
 *
 * Returns: the time
 */
typedef gint64 (*LfServerMarketClock) (gpointer user_data);

#define LF_TYPE_SERVER_MARKET (lf_server_market_get_type())
G_DECLARE_FINAL_TYPE(LfServerMarket, lf_server_market, LF, SERVER_MARKET, GObject)

/**
 * lf_server_market_new:
 * @server: the server it serves (not referenced: the server owns it)
 * @store: the server's store
 * @config: the server's configuration (the market-* and trade-* keys)
 * @authority: (nullable): the item authority; %NULL for
 *   #LfServerItemRules without templates
 * @deliveries: (nullable): the delivery queue; %NULL for an
 *   #LfServerMailbox on @store
 * @error: return location for a #GError
 *
 * Loads every house and reconciles what a crash may have left half
 * done: listings written but never opened, lots settled but not yet
 * moved to the history, trade escrow of trades that ended with the
 * process.
 *
 * Returns: (transfer full) (nullable): the market
 */
LfServerMarket *
lf_server_market_new(
	LfServer               *server,
	LfServerStore          *store,
	LfServerConfig         *config,
	LfServerItemAuthority  *authority,
	LfServerDeliveryQueue  *deliveries,
	GError                **error
);

/**
 * lf_server_market_set_authority:
 * @self: an #LfServerMarket
 * @authority: the item authority from now on (U17.1's realm characters)
 */
void
lf_server_market_set_authority(
	LfServerMarket        *self,
	LfServerItemAuthority *authority
);

/**
 * lf_server_market_get_authority:
 * @self: an #LfServerMarket
 *
 * Returns: (transfer none): the item authority
 */
LfServerItemAuthority *
lf_server_market_get_authority(LfServerMarket *self);

/**
 * lf_server_market_get_deliveries:
 * @self: an #LfServerMarket
 *
 * Returns: (transfer none): the delivery queue
 */
LfServerDeliveryQueue *
lf_server_market_get_deliveries(LfServerMarket *self);

/**
 * lf_server_market_set_clock:
 * @self: an #LfServerMarket
 * @clock: (nullable) (scope notified) (closure user_data) (destroy notify):
 *   the clock, %NULL for the real time
 * @user_data: data for @clock
 * @notify: (nullable): frees @user_data
 *
 * Replaces the clock lots expire by (the market and libregnum's ledger
 * share it).
 */
void
lf_server_market_set_clock(
	LfServerMarket      *self,
	LfServerMarketClock  clock,
	gpointer             user_data,
	GDestroyNotify       notify
);

/**
 * lf_server_market_now:
 * @self: an #LfServerMarket
 *
 * Returns: the market clock in Unix seconds
 */
gint64
lf_server_market_now(LfServerMarket *self);

/**
 * lf_server_market_handle:
 * @self: an #LfServerMarket
 * @account: the verified sender
 * @opcode: %LF_ONLINE_OPCODE_TRADE or %LF_ONLINE_OPCODE_MARKET
 * @payload: the validated payload
 *
 * Acts on one trade or market message and answers it.  Requests over
 * the per-player rate are refused with %LF_MARKET_STATUS_RATE_LIMITED.
 */
void
lf_server_market_handle(
	LfServerMarket *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
);

/**
 * lf_server_market_sweep:
 * @self: an #LfServerMarket
 *
 * Settles every lot whose time ran out (at most once a second of the
 * market clock): sold lots pay the seller and deliver to the winner,
 * unsold ones return the item.  The server calls it every pass.
 *
 * Returns: the lots settled
 */
guint
lf_server_market_sweep(LfServerMarket *self);

/**
 * lf_server_market_get_purse:
 * @self: an #LfServerMarket
 * @account: an account
 *
 * Returns: the gold in the account's purse, -1 on a store error
 */
gint64
lf_server_market_get_purse(
	LfServerMarket *self,
	const gchar    *account
);

/**
 * lf_server_market_deliver_award:
 * @self: an #LfServerMarket
 * @account: a registered account (not a guest)
 * @state: (transfer none): the item's saved state (an a{sv})
 * @name: the item's name
 * @kind: the delivery's kind (%LF_MARKET_DELIVERY_LOOT for a party's
 *   loot)
 * @note: the line the mailbox shows
 * @error: return location for a #GError
 *
 * The gaps unit (G4): puts an item the realm gave a player who is away
 * (a party's loot award) into their mailbox: checked by the market's
 * item rules, minted to the account as a market item and delivered, so
 * it is collected like any delivery (and enters the realm character's
 * inventory once imported).
 *
 * Returns: the mailbox entry's id, 0 with @error
 */
guint64
lf_server_market_deliver_award(
	LfServerMarket        *self,
	const gchar           *account,
	GVariant              *state,
	const gchar           *name,
	LfMarketDeliveryKind   kind,
	const gchar           *note,
	GError               **error
);

/**
 * lf_server_market_get_house_balance:
 * @self: an #LfServerMarket
 * @house: a house id
 *
 * Returns: the cuts and forfeited deposits the house collected
 */
gint64
lf_server_market_get_house_balance(
	LfServerMarket *self,
	const gchar    *house
);

/**
 * lf_server_market_get_listing_count:
 * @self: an #LfServerMarket
 * @house: (nullable): a house id, %NULL for all houses
 *
 * Returns: the open lots
 */
guint
lf_server_market_get_listing_count(
	LfServerMarket *self,
	const gchar    *house
);

/**
 * lf_server_market_get_trade_count:
 * @self: an #LfServerMarket
 *
 * Returns: the trades in progress
 */
guint
lf_server_market_get_trade_count(LfServerMarket *self);

/**
 * lf_server_market_compute_deposit:
 * @minimum: a lot's minimum bid
 * @duration: its duration
 * @deposit_permille: the configured deposit per mille
 * @min_deposit: the configured smallest deposit
 *
 * The deposit of a lot: max(@min_deposit, ceil(@minimum *
 * @deposit_permille / 1000)) times the duration's factor.
 *
 * Returns: the deposit in gold
 */
gint64
lf_server_market_compute_deposit(
	gint64            minimum,
	LfMarketDuration  duration,
	guint             deposit_permille,
	guint             min_deposit
);

/**
 * lf_server_get_market:
 * @server: an #LfServer
 *
 * Returns: (transfer none): the server's market (an #LfServer method
 *   declared here, beside the type it returns)
 */
LfServerMarket *
lf_server_get_market(LfServer *server);

G_END_DECLS

#endif /* LF_SERVER_MARKET_H */
