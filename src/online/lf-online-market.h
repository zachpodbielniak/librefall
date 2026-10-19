/*
 * lf-online-market.h - player trade and the auction houses on the
 * client: the shared vocabulary of the wire and the client's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  The enums here are the values of the trade and market
 * messages (LF_ONLINE_OPCODE_TRADE, _MARKET, _TRADE_STATE,
 * _MARKET_REPLY); both sides use them.  #LfOnlineMarket is the client's
 * end: it sends trade actions and market requests through an
 * #LfOnlineClient, keeps the last trade state, the purse and the
 * mailbox the server reported, and emits a signal for every reply.  The
 * server decides everything (docs/online/market.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_MARKET_H
#define LF_ONLINE_MARKET_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_MARKET_REALM_HOUSE:
 * The id of the realm-wide auction house, reachable from every
 * auctioneer.  Regional houses are "region-N" (N the region index).
 */
#define LF_MARKET_REALM_HOUSE "realm"

/**
 * LF_MARKET_MAX_REGIONS:
 * Regional houses exist for region indices 0 .. LF_MARKET_MAX_REGIONS - 1
 * (Daggerfall's map has 62 regions).
 */
#define LF_MARKET_MAX_REGIONS (62)

/**
 * LF_MARKET_MAX_ORDER_UNITS:
 *
 * The most units one buy order wants (the gaps unit).
 */
#define LF_MARKET_MAX_ORDER_UNITS (1000)

/**
 * LF_MARKET_LAST_ACTION:
 *
 * The last #LfMarketAction value; requests and replies above it are
 * refused.
 */
#define LF_MARKET_LAST_ACTION (LF_MARKET_ACTION_ORDERS)

/**
 * LF_MARKET_MAX_PAGE_SIZE:
 * The most listings one browse page carries.
 */
#define LF_MARKET_MAX_PAGE_SIZE (50)

/**
 * LF_TRADE_MAX_ITEMS:
 * The most items one side of a trade offers.
 */
#define LF_TRADE_MAX_ITEMS (12)

/**
 * LfTradeAction:
 * @LF_TRADE_ACTION_INVITE: ask the player named by the target account to
 *   trade; an empty target asks the nearest player near enough (nick
 *   "invite")
 * @LF_TRADE_ACTION_ACCEPT: accept the invitation from the target account
 *   (nick "accept")
 * @LF_TRADE_ACTION_DECLINE: decline the invitation (nick "decline")
 * @LF_TRADE_ACTION_OFFER_ITEM: put the item (its state) into the offer;
 *   the server escrows it (nick "offer-item")
 * @LF_TRADE_ACTION_REMOVE_ITEM: take the offered item with the index back
 *   out (nick "remove-item")
 * @LF_TRADE_ACTION_SET_GOLD: offer this much gold from the purse
 *   (nick "set-gold")
 * @LF_TRADE_ACTION_CONFIRM: accept both offers as they are; when both
 *   players have, the server swaps them at once (nick "confirm")
 * @LF_TRADE_ACTION_CANCEL: end the trade; every escrowed item comes back
 *   (nick "cancel")
 *
 * What a trade message asks for.  Any change to an offer withdraws both
 * confirmations.
 */
typedef enum {
	LF_TRADE_ACTION_INVITE,
	LF_TRADE_ACTION_ACCEPT,
	LF_TRADE_ACTION_DECLINE,
	LF_TRADE_ACTION_OFFER_ITEM,
	LF_TRADE_ACTION_REMOVE_ITEM,
	LF_TRADE_ACTION_SET_GOLD,
	LF_TRADE_ACTION_CONFIRM,
	LF_TRADE_ACTION_CANCEL
} LfTradeAction;

GType lf_trade_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRADE_ACTION (lf_trade_action_get_type())

/**
 * LfTradeState:
 * @LF_TRADE_STATE_NONE: no trade (nick "none")
 * @LF_TRADE_STATE_INVITING: this player invited the partner and waits
 *   (nick "inviting")
 * @LF_TRADE_STATE_INVITED: the partner invited this player (nick "invited")
 * @LF_TRADE_STATE_OPEN: both trade windows are open (nick "open")
 * @LF_TRADE_STATE_DONE: the swap was committed (nick "done")
 * @LF_TRADE_STATE_CANCELLED: the trade ended without a swap; the message
 *   says why (nick "cancelled")
 *
 * Where a trade is.
 */
typedef enum {
	LF_TRADE_STATE_NONE,
	LF_TRADE_STATE_INVITING,
	LF_TRADE_STATE_INVITED,
	LF_TRADE_STATE_OPEN,
	LF_TRADE_STATE_DONE,
	LF_TRADE_STATE_CANCELLED
} LfTradeState;

GType lf_trade_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRADE_STATE (lf_trade_state_get_type())

/**
 * LfMarketAction:
 * @LF_MARKET_ACTION_BROWSE: search a house: args "house" s, optional
 *   "text" s, "tier" s (an #LfItemTier nick), "slot" s (an equip slot
 *   nick without its trailing digit: "ring", "head"), "group" i,
 *   "min-price" x, "max-price" x, "sort" u (#LfMarketSort),
 *   "descending" b, "page" u, "page-size" u; body "listings" aa{sv},
 *   "total" u, "page" u (nick "browse")
 * @LF_MARKET_ACTION_SELL: list an item: args "house" s, "item" a{sv} (an
 *   item state), "name" s, "slot" s, "minimum" x, "buyout" x (0: none),
 *   "duration" u (#LfMarketDuration); body "lot" s, "deposit" x
 *   (nick "sell")
 * @LF_MARKET_ACTION_BID: args "house" s, "lot" s, "amount" x (nick "bid")
 * @LF_MARKET_ACTION_BUYOUT: args "house" s, "lot" s (nick "buyout")
 * @LF_MARKET_ACTION_CANCEL: withdraw an own lot without bids: args
 *   "house" s, "lot" s (nick "cancel")
 * @LF_MARKET_ACTION_MINE: the player's lots and leading bids: optional
 *   "house" s; body "selling" aa{sv}, "bidding" aa{sv} (nick "mine")
 * @LF_MARKET_ACTION_HISTORY: recent sale prices of an item kind: args
 *   "house" s, "kind" s ("GROUP:INDEX"); body "sales" a(xx) (price,
 *   time), "count" u, "average" x, "low" x, "high" x (nick "history")
 * @LF_MARKET_ACTION_PURSE: the purse: body "coins" x (nick "purse")
 * @LF_MARKET_ACTION_DEPOSIT: put gold from the pack into the purse: args
 *   "coins" x (nick "deposit")
 * @LF_MARKET_ACTION_WITHDRAW: take gold from the purse: args "coins" x;
 *   body "coins" x (the purse after), "withdrawn" x (nick "withdraw")
 * @LF_MARKET_ACTION_MAILBOX: the deliveries waiting: body "entries"
 *   aa{sv} (nick "mailbox")
 * @LF_MARKET_ACTION_COLLECT: take a delivery: args "entry" t; body
 *   "entry" a{sv} with the item state to add to the pack (nick "collect")
 * @LF_MARKET_ACTION_NOTIFY: a pushed event, from the server only: body "kind" u
 *   (#LfMarketDeliveryKind), "text" s, "coins" x (the purse) (nick "notify")
 * @LF_MARKET_ACTION_RESOLVE: after a lost connection, which goods-moving
 *   requests the server carried out: args "pending" a(uss) (the action,
 *   the request's intent, the market item id of a collect, else ""; a
 *   trade offer is resolved as %LF_MARKET_ACTION_SELL); body "resolved"
 *   aa{sv}: "action" u, "intent" s, "applied" b, and for an applied
 *   collect "entry" a{sv} with the item (nick "resolve")
 * @LF_MARKET_ACTION_ORDER: post a buy order (the gaps unit): args "house"
 *   s, "kind" s ("GROUP:INDEX"), "name" s, "unit-price" x, "units" u (1
 *   .. %LF_MARKET_MAX_ORDER_UNITS), "duration" u (#LfMarketDuration);
 *   listings of the kind at or under the unit price are bought at once
 *   from the purse, the rest stands with its coins escrowed; body
 *   "order" s ("" when nothing is left to stand), "bought" u (units
 *   bought at once), "coins" x (nick "order")
 * @LF_MARKET_ACTION_ORDER_CANCEL: withdraw an own buy order: args
 *   "house" s, "order" s; the coins of the units not bought go back
 *   (nick "order-cancel")
 * @LF_MARKET_ACTION_FILL: sell into a buy order: args "house" s,
 *   "order" s, "item" a{sv}, "name" s, "slot" s, "intent" s; the item's
 *   units (its stack) must fit the units still wanted; body "order" s,
 *   "units" u, "coins" x; resolved as %LF_MARKET_ACTION_SELL (nick
 *   "fill")
 * @LF_MARKET_ACTION_ORDERS: a house's standing buy orders: args "house"
 *   s, optional "kind" s, "page" u; body "orders" aa{sv} ("order" s,
 *   "house" s, "kind" s, "name" s, "unit-price" x, "units" u (still
 *   wanted), "expiry" x, "time-left" x, "buyer-name" s, "mine" b),
 *   "total" u, "pages" u (nick "orders")
 *
 * A bulk listing (the gaps unit) is a %LF_MARKET_ACTION_SELL with
 * "bulk" b set: "minimum" is the price of one unit, "buyout" must be 0,
 * the item's stack is sold by the unit (%LF_MARKET_ACTION_BUYOUT with
 * "units" u buys some of it) and standing buy orders at or over the
 * unit price are filled first.  Listings in replies carry "units" u
 * (0 for an auction lot, the units left for a bulk listing).
 *
 * What a market request asks for; the reply echoes it.
 *
 * Every request that moves goods between the game and the market
 * (sell, deposit, withdraw, collect, a trade's offer-item) carries an
 * "intent" s: a client-chosen id of 1 .. 32 characters (letters, digits,
 * "-", "_"), unique per request.  The server derives the ledger's
 * durable operation (and a listed or offered item's market id) from the
 * account and the intent, so a request is carried out at most once and
 * %LF_MARKET_ACTION_RESOLVE can tell afterwards whether it was.
 */
typedef enum {
	LF_MARKET_ACTION_BROWSE,
	LF_MARKET_ACTION_SELL,
	LF_MARKET_ACTION_BID,
	LF_MARKET_ACTION_BUYOUT,
	LF_MARKET_ACTION_CANCEL,
	LF_MARKET_ACTION_MINE,
	LF_MARKET_ACTION_HISTORY,
	LF_MARKET_ACTION_PURSE,
	LF_MARKET_ACTION_DEPOSIT,
	LF_MARKET_ACTION_WITHDRAW,
	LF_MARKET_ACTION_MAILBOX,
	LF_MARKET_ACTION_COLLECT,
	LF_MARKET_ACTION_NOTIFY,
	LF_MARKET_ACTION_RESOLVE,
	LF_MARKET_ACTION_ORDER,
	LF_MARKET_ACTION_ORDER_CANCEL,
	LF_MARKET_ACTION_FILL,
	LF_MARKET_ACTION_ORDERS
} LfMarketAction;

GType lf_market_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_ACTION (lf_market_action_get_type())

/**
 * LfMarketStatus:
 * @LF_MARKET_STATUS_OK: done (nick "ok")
 * @LF_MARKET_STATUS_INVALID: a malformed or impossible request
 *   (nick "invalid")
 * @LF_MARKET_STATUS_NOT_FOUND: no such house, lot, entry or player
 *   (nick "not-found")
 * @LF_MARKET_STATUS_DENIED: not allowed: a self-bid, someone else's lot,
 *   a lot with bids, too far away, a closed lot (nick "denied")
 * @LF_MARKET_STATUS_INSUFFICIENT: not enough gold in the purse
 *   (nick "insufficient")
 * @LF_MARKET_STATUS_LIMIT: too many listings or items (nick "limit")
 * @LF_MARKET_STATUS_RATE_LIMITED: too many requests of this kind
 *   (nick "rate-limited")
 * @LF_MARKET_STATUS_PRICE: a price out of bounds (nick "price")
 * @LF_MARKET_STATUS_ITEM: the item failed validation (nick "item")
 * @LF_MARKET_STATUS_CLOSED: the market is closed on this server, or for
 *   guests (nick "closed")
 * @LF_MARKET_STATUS_FAILED: the server failed; nothing changed
 *   (nick "failed")
 *
 * How the server answered a market request.
 */
typedef enum {
	LF_MARKET_STATUS_OK,
	LF_MARKET_STATUS_INVALID,
	LF_MARKET_STATUS_NOT_FOUND,
	LF_MARKET_STATUS_DENIED,
	LF_MARKET_STATUS_INSUFFICIENT,
	LF_MARKET_STATUS_LIMIT,
	LF_MARKET_STATUS_RATE_LIMITED,
	LF_MARKET_STATUS_PRICE,
	LF_MARKET_STATUS_ITEM,
	LF_MARKET_STATUS_CLOSED,
	LF_MARKET_STATUS_FAILED
} LfMarketStatus;

GType lf_market_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_STATUS (lf_market_status_get_type())

/**
 * LfMarketSort:
 * @LF_MARKET_SORT_PRICE: by the price to beat (the bid, else the
 *   minimum) (nick "price")
 * @LF_MARKET_SORT_BUYOUT: by buyout, lots without one last (nick "buyout")
 * @LF_MARKET_SORT_TIME_LEFT: by expiry (nick "time-left")
 * @LF_MARKET_SORT_NAME: by item name (nick "name")
 * @LF_MARKET_SORT_TIER: by gear tier (nick "tier")
 *
 * The order of a browse; ties are broken by lot id, so pages are stable.
 */
typedef enum {
	LF_MARKET_SORT_PRICE,
	LF_MARKET_SORT_BUYOUT,
	LF_MARKET_SORT_TIME_LEFT,
	LF_MARKET_SORT_NAME,
	LF_MARKET_SORT_TIER
} LfMarketSort;

GType lf_market_sort_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_SORT (lf_market_sort_get_type())

/**
 * LfMarketDuration:
 * @LF_MARKET_DURATION_SHORT: 12 hours, the deposit once (nick "short")
 * @LF_MARKET_DURATION_MEDIUM: 24 hours, the deposit twice (nick "medium")
 * @LF_MARKET_DURATION_LONG: 48 hours, the deposit four times (nick "long")
 *
 * How long a lot runs.
 */
typedef enum {
	LF_MARKET_DURATION_SHORT,
	LF_MARKET_DURATION_MEDIUM,
	LF_MARKET_DURATION_LONG
} LfMarketDuration;

GType lf_market_duration_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_DURATION (lf_market_duration_get_type())

/**
 * lf_market_duration_get_seconds:
 * @duration: an #LfMarketDuration
 *
 * Returns: its length in seconds (0 for an unknown value)
 */
guint
lf_market_duration_get_seconds(LfMarketDuration duration);

/**
 * lf_market_duration_get_deposit_factor:
 * @duration: an #LfMarketDuration
 *
 * Returns: how many base deposits a lot of this length costs (1, 2, 4)
 */
guint
lf_market_duration_get_deposit_factor(LfMarketDuration duration);

/**
 * LfMarketDeliveryKind:
 * @LF_MARKET_DELIVERY_SOLD: a lot sold: the proceeds are in the purse
 *   (nick "sold")
 * @LF_MARKET_DELIVERY_WON: a lot won: the item waits (nick "won")
 * @LF_MARKET_DELIVERY_RETURNED: an unsold, cancelled or traded-back item
 *   waits (nick "returned")
 * @LF_MARKET_DELIVERY_OUTBID: someone outbid the player: the bid is back
 *   in the purse (nick "outbid")
 * @LF_MARKET_DELIVERY_TRADE: an item received in a trade waits
 *   (nick "trade")
 * @LF_MARKET_DELIVERY_ESCROW: an item held by an open trade (never
 *   collectable; it becomes "returned" or "trade" when the trade ends)
 *   (nick "escrow")
 * @LF_MARKET_DELIVERY_CRAFTED: a crafted item waits (nick "crafted")
 * @LF_MARKET_DELIVERY_BOUGHT: an item bought through a buy order waits
 *   (the gaps unit; nick "bought")
 * @LF_MARKET_DELIVERY_ORDER_CLOSED: a buy order closed (expired or
 *   withdrawn): the coins of the units not bought are back in the purse
 *   (the gaps unit; nick "order-closed")
 * @LF_MARKET_DELIVERY_LOOT: an item a party's loot rule gave the player
 *   while away (the gaps unit, G4; nick "loot")
 *
 * What a mailbox entry (or a pushed notice) is.
 */
typedef enum {
	LF_MARKET_DELIVERY_SOLD,
	LF_MARKET_DELIVERY_WON,
	LF_MARKET_DELIVERY_RETURNED,
	LF_MARKET_DELIVERY_OUTBID,
	LF_MARKET_DELIVERY_TRADE,
	LF_MARKET_DELIVERY_ESCROW,
	LF_MARKET_DELIVERY_CRAFTED,
	LF_MARKET_DELIVERY_BOUGHT,
	LF_MARKET_DELIVERY_ORDER_CLOSED,
	LF_MARKET_DELIVERY_LOOT
} LfMarketDeliveryKind;

GType lf_market_delivery_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARKET_DELIVERY_KIND (lf_market_delivery_kind_get_type())

/**
 * lf_market_house_is_valid:
 * @house: (nullable): a house id
 * @region: (out) (optional): the region index, -1 for the realm house
 *
 * Returns: %TRUE for %LF_MARKET_REALM_HOUSE and "region-N" with N below
 *   %LF_MARKET_MAX_REGIONS (no leading zeros)
 */
gboolean
lf_market_house_is_valid(
	const gchar *house,
	gint        *region
);

/**
 * lf_market_house_for_region:
 * @region: a region index, or -1
 *
 * Returns: (transfer full): "region-N", or %LF_MARKET_REALM_HOUSE for a
 *   negative or out-of-range index
 */
gchar *
lf_market_house_for_region(gint region);

/**
 * lf_market_slot_class:
 * @slot_nick: (nullable): an #LfEquipSlot nick ("ring0", "head", "none")
 *
 * The filterable slot of an item: the nick without a trailing digit
 * ("ring0" and "ring1" are both "ring").
 *
 * Returns: (transfer full): the class, "none" for %NULL
 */
gchar *
lf_market_slot_class(const gchar *slot_nick);

/* ------------------------------------------------------------------ */
/* LfOnlineMarket                                                     */

#define LF_TYPE_ONLINE_MARKET (lf_online_market_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineMarket, lf_online_market, LF, ONLINE_MARKET, GObject)

/**
 * lf_online_market_new:
 * @client: the client to talk through (kept by reference)
 *
 * Returns: (transfer full): the client's market end
 */
LfOnlineMarket *
lf_online_market_new(LfOnlineClient *client);

/**
 * lf_online_market_get_client:
 * @self: an #LfOnlineMarket
 *
 * Returns: (transfer none): the client
 */
LfOnlineClient *
lf_online_market_get_client(LfOnlineMarket *self);

/**
 * lf_online_market_request:
 * @self: an #LfOnlineMarket
 * @action: what to ask (not %LF_MARKET_ACTION_NOTIFY)
 * @args: (transfer floating) (nullable): the arguments, an a{sv}
 *
 * Sends a market request; the answer arrives as #LfOnlineMarket::reply
 * with the returned id.
 *
 * Returns: the request id, 0 when not online or the request is malformed
 */
guint64
lf_online_market_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	GVariant       *args
);

/**
 * lf_online_market_browse:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @text: (nullable): words the item name must contain
 * @tier: (nullable): an #LfItemTier nick
 * @slot: (nullable): a slot class (lf_market_slot_class())
 * @sort: the order
 * @descending: reverse it
 * @page: the page, from 0
 * @page_size: listings per page, 1 .. %LF_MARKET_MAX_PAGE_SIZE
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_browse(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *text,
	const gchar    *tier,
	const gchar    *slot,
	LfMarketSort    sort,
	gboolean        descending,
	guint           page,
	guint           page_size
);

/**
 * lf_online_market_sell:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @item_state: (transfer none): the item's state (lf_item_save_state())
 * @name: the name shown in listings
 * @slot: the item's equip slot nick
 * @minimum: the lowest first bid
 * @buyout: the buy-now price, 0 for none
 * @duration: how long the lot runs
 * @intent: (nullable): the request's intent id (lf_online_market_new_intent());
 *   %NULL lets the server choose one, and the request cannot be resolved
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_sell(
	LfOnlineMarket   *self,
	const gchar      *house,
	GVariant         *item_state,
	const gchar      *name,
	const gchar      *slot,
	gint64            minimum,
	gint64            buyout,
	LfMarketDuration  duration,
	const gchar      *intent
);

/**
 * lf_online_market_bid:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @lot: the lot id
 * @amount: the total bid
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_bid(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *lot,
	gint64          amount
);

/**
 * lf_online_market_lot_request:
 * @self: an #LfOnlineMarket
 * @action: %LF_MARKET_ACTION_BUYOUT or %LF_MARKET_ACTION_CANCEL
 * @house: the house id
 * @lot: the lot id
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_lot_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	const gchar    *house,
	const gchar    *lot
);

/**
 * lf_online_market_coins_request:
 * @self: an #LfOnlineMarket
 * @action: %LF_MARKET_ACTION_DEPOSIT or %LF_MARKET_ACTION_WITHDRAW
 * @coins: how much gold
 * @intent: (nullable): the request's intent id, as for lf_online_market_sell()
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_coins_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	gint64          coins,
	const gchar    *intent
);

/**
 * lf_online_market_collect:
 * @self: an #LfOnlineMarket
 * @entry: a mailbox entry id
 * @intent: (nullable): the request's intent id, as for lf_online_market_sell()
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_collect(
	LfOnlineMarket *self,
	guint64         entry,
	const gchar    *intent
);

/**
 * lf_online_market_resolve:
 * @self: an #LfOnlineMarket
 * @pending: (transfer none): the unanswered requests, a(uss): the action
 *   (%LF_MARKET_ACTION_SELL also for a trade offer), the intent, the
 *   market item id of a collect ("" otherwise)
 *
 * Asks the server which of them it carried out (%LF_MARKET_ACTION_RESOLVE).
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_resolve(
	LfOnlineMarket *self,
	GVariant       *pending
);

/**
 * lf_online_market_sell_bulk:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @item_state: (transfer none): the stack's state (lf_item_save_state())
 * @name: the name shown in listings
 * @slot: the item's equip slot nick
 * @unit_price: the price of one unit of the stack
 * @duration: how long the listing runs
 * @intent: (nullable): the request's intent id, as for lf_online_market_sell()
 *
 * Lists a stack by the unit (the gaps unit): %LF_MARKET_ACTION_SELL with
 * "bulk".
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_sell_bulk(
	LfOnlineMarket   *self,
	const gchar      *house,
	GVariant         *item_state,
	const gchar      *name,
	const gchar      *slot,
	gint64            unit_price,
	LfMarketDuration  duration,
	const gchar      *intent
);

/**
 * lf_online_market_buy_units:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @lot: a bulk listing's id
 * @units: how many units to buy
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_buy_units(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *lot,
	guint           units
);

/**
 * lf_online_market_post_order:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @kind: the item kind wanted ("GROUP:INDEX")
 * @name: the name shown in the orders list
 * @unit_price: the price paid per unit
 * @units: how many units are wanted
 * @duration: how long the order stands
 *
 * Posts a buy order (%LF_MARKET_ACTION_ORDER).
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_post_order(
	LfOnlineMarket   *self,
	const gchar      *house,
	const gchar      *kind,
	const gchar      *name,
	gint64            unit_price,
	guint             units,
	LfMarketDuration  duration
);

/**
 * lf_online_market_cancel_order:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @order: the buy order's id
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_cancel_order(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *order
);

/**
 * lf_online_market_fill:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @order: the buy order's id
 * @item_state: (transfer none): the item sold into it
 * @name: the item's name
 * @slot: the item's equip slot nick
 * @intent: (nullable): the request's intent id, as for lf_online_market_sell()
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_fill(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *order,
	GVariant       *item_state,
	const gchar    *name,
	const gchar    *slot,
	const gchar    *intent
);

/**
 * lf_online_market_orders:
 * @self: an #LfOnlineMarket
 * @house: the house id
 * @kind: (nullable): only orders for this kind
 * @page: the page, from 0
 *
 * Returns: the request id, or 0
 */
guint64
lf_online_market_orders(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *kind,
	guint           page
);

/**
 * lf_online_market_new_intent:
 *
 * A fresh intent id for a goods-moving request: 32 random hexadecimal
 * digits.
 *
 * Returns: (transfer full): the id
 */
gchar *
lf_online_market_new_intent(void);

/**
 * lf_online_market_trade:
 * @self: an #LfOnlineMarket
 * @action: the trade action
 * @target: (nullable): the partner's account (invite, accept, decline)
 * @number: the gold (set-gold) or the item index (remove-item)
 * @item_state: (transfer none) (nullable): the item (offer-item)
 *
 * For offer-item, @target carries the offer's intent id (nullable).
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_market_trade(
	LfOnlineMarket *self,
	LfTradeAction   action,
	const gchar    *target,
	gint64          number,
	GVariant       *item_state
);

/**
 * lf_online_market_get_trade:
 * @self: an #LfOnlineMarket
 *
 * Returns: (transfer none) (nullable): the last trade state the server
 *   sent, "(tussxa(sa{sv})xa(sa{sv})bbs)" (see the protocol page)
 */
GVariant *
lf_online_market_get_trade(LfOnlineMarket *self);

/**
 * lf_online_market_get_trade_state:
 * @self: an #LfOnlineMarket
 *
 * Returns: the state of the last trade, %LF_TRADE_STATE_NONE without one
 */
LfTradeState
lf_online_market_get_trade_state(LfOnlineMarket *self);

/**
 * lf_online_market_get_purse:
 * @self: an #LfOnlineMarket
 *
 * Returns: the purse as last reported, -1 before any report
 */
gint64
lf_online_market_get_purse(LfOnlineMarket *self);

/**
 * lf_online_market_get_mailbox:
 * @self: an #LfOnlineMarket
 *
 * Returns: (transfer none) (nullable): the mailbox entries as last
 *   reported (aa{sv}: "id" t, "kind" u, "name" s, "from" s, "coins" x,
 *   "created" x, "house" s)
 */
GVariant *
lf_online_market_get_mailbox(LfOnlineMarket *self);

/**
 * LfOnlineMarket::reply:
 * @market: the #LfOnlineMarket
 * @request: the request id (0 for a pushed notice)
 * @action: the #LfMarketAction (as an integer)
 * @status: the #LfMarketStatus (as an integer)
 * @body: the reply body, an a{sv} ("message" s on a refusal)
 *
 * Emitted for every market reply and pushed notice.
 */

/**
 * LfOnlineMarket::trade-changed:
 * @market: the #LfOnlineMarket
 *
 * Emitted when the server sent a new trade state.
 */

G_END_DECLS

#endif /* LF_ONLINE_MARKET_H */
