/*
 * lf-online-goods.h - the player's goods between the game and the realm
 * market: items and gold leaving the pack, deliveries arriving in it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  #LfOnlineGoods binds an #LfOnlineMarket to a session's
 * player: listing an item or offering it in a trade takes it out of the
 * pack (and puts it back when the server refuses), putting gold into the
 * purse takes it from the pack (refunded on a refusal), a withdrawal and
 * a collected delivery put gold and items back.  Items received from
 * another player get a fresh uid.  With auto-collect on (the online
 * feature's default) traded and returned items come back into the pack
 * as soon as the server reports them; auction wins and proceeds wait for
 * the auctioneer.
 *
 * Every such request is held with its own intent id until the server
 * answers.  A lost connection puts nothing back (the server may have
 * carried the request out); once online again the goods ask the server
 * (%LF_MARKET_ACTION_RESOLVE) and put back exactly what it did not take,
 * and hand over what it did, so nothing is lost or doubled.  Requests
 * still unanswered when the goods are destroyed stay in the journal
 * (lf_online_goods_set_journal_dir()) and are resolved at the account's
 * next log-in.
 * See docs/online/market.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_GOODS_H
#define LF_ONLINE_GOODS_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-market.h"

G_BEGIN_DECLS

/**
 * LF_ONLINE_GOODS_JOURNAL_VERSION:
 *
 * The layout version of the market journal file
 * ("market-REALM-ACCOUNT.journal": a GVariant a{sv} in normal form,
 * "version" u and "pending" aa{sv}; see docs/online/market.org).
 */
#define LF_ONLINE_GOODS_JOURNAL_VERSION (1)

#define LF_TYPE_ONLINE_GOODS (lf_online_goods_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineGoods, lf_online_goods, LF, ONLINE_GOODS, GObject)

/**
 * lf_online_goods_new:
 * @market: the client's market end (kept by reference)
 * @session: the session whose player trades (kept by reference)
 *
 * Returns: (transfer full): the goods keeper
 */
LfOnlineGoods *
lf_online_goods_new(
	LfOnlineMarket *market,
	LfSession      *session
);

/**
 * lf_online_goods_get_market:
 * @self: an #LfOnlineGoods
 *
 * Returns: (transfer none): the market end
 */
LfOnlineMarket *
lf_online_goods_get_market(LfOnlineGoods *self);

/**
 * lf_online_goods_get_session:
 * @self: an #LfOnlineGoods
 *
 * Returns: (transfer none): the session whose player trades
 */
LfSession *
lf_online_goods_get_session(LfOnlineGoods *self);

/**
 * lf_online_goods_set_journal_dir:
 * @self: an #LfOnlineGoods
 * @dir: (nullable): the directory of the market journals (the online
 *   feature uses "online" under the saves directory), %NULL for none
 *
 * Journals the pending requests per realm and account: written
 * atomically and durably before every request is sent and after every
 * answer, loaded at the next log-in of that account (in this run or a
 * later one) and resolved with %LF_MARKET_ACTION_RESOLVE, so a game that
 * stops with requests unanswered loses nothing and doubles nothing.
 */
void
lf_online_goods_set_journal_dir(
	LfOnlineGoods *self,
	const gchar   *dir
);

/**
 * lf_online_goods_get_journal_path:
 * @self: an #LfOnlineGoods
 *
 * Returns: (transfer none) (nullable): the journal file of the account
 *   logged in last, %NULL without a journal directory or before a log-in
 */
const gchar *
lf_online_goods_get_journal_path(LfOnlineGoods *self);

/**
 * lf_online_goods_set_auto_collect:
 * @self: an #LfOnlineGoods
 * @auto_collect: collect traded and returned items at once
 */
void
lf_online_goods_set_auto_collect(
	LfOnlineGoods *self,
	gboolean       auto_collect
);

/**
 * lf_online_goods_get_auto_collect:
 * @self: an #LfOnlineGoods
 *
 * Returns: whether traded and returned items are collected at once
 */
gboolean
lf_online_goods_get_auto_collect(LfOnlineGoods *self);

/**
 * lf_online_goods_can_trade:
 * @self: an #LfOnlineGoods
 * @item: an item
 * @error: return location for a #GError
 *
 * The client's own check before anything leaves the pack: the item is
 * carried, not worn, not gold and not a quest item (the server checks
 * again).
 *
 * Returns: %TRUE when @item may be listed or offered
 */
gboolean
lf_online_goods_can_trade(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
);

/**
 * lf_online_goods_sell:
 * @self: an #LfOnlineGoods
 * @item: an item in the player's pack
 * @house: the house id
 * @minimum: the lowest first bid
 * @buyout: the buy-now price, 0 for none
 * @duration: how long the lot runs
 * @error: return location for a #GError
 *
 * Takes the item out of the pack and lists it; a refused listing puts
 * it back.
 *
 * Returns: the request id, 0 with @error
 */
guint64
lf_online_goods_sell(
	LfOnlineGoods     *self,
	LfItem            *item,
	const gchar       *house,
	gint64             minimum,
	gint64             buyout,
	LfMarketDuration   duration,
	GError           **error
);

/**
 * lf_online_goods_sell_bulk:
 * @self: an #LfOnlineGoods
 * @item: a stack in the player's pack
 * @house: the house id
 * @unit_price: the price of one unit
 * @duration: how long the listing runs
 * @error: return location for a #GError
 *
 * The gaps unit: takes the stack out of the pack and lists it by the
 * unit (standing buy orders at or over the unit price take it first);
 * a refused listing puts it back.
 *
 * Returns: the request id, 0 with @error
 */
guint64
lf_online_goods_sell_bulk(
	LfOnlineGoods     *self,
	LfItem            *item,
	const gchar       *house,
	gint64             unit_price,
	LfMarketDuration   duration,
	GError           **error
);

/**
 * lf_online_goods_fill:
 * @self: an #LfOnlineGoods
 * @item: an item (or stack) in the player's pack
 * @house: the house id
 * @order: the buy order's id
 * @error: return location for a #GError
 *
 * The gaps unit: takes the item out of the pack and sells it into the
 * buy order; a refused sale puts it back.
 *
 * Returns: the request id, 0 with @error
 */
guint64
lf_online_goods_fill(
	LfOnlineGoods  *self,
	LfItem         *item,
	const gchar    *house,
	const gchar    *order,
	GError        **error
);

/**
 * lf_online_goods_offer:
 * @self: an #LfOnlineGoods
 * @item: an item in the player's pack
 * @error: return location for a #GError
 *
 * Takes the item out of the pack into the open trade's offer; a refused
 * offer puts it back.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_goods_offer(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
);

/**
 * lf_online_goods_deposit:
 * @self: an #LfOnlineGoods
 * @coins: gold from the pack
 * @error: return location for a #GError
 *
 * Puts gold into the purse (refunded to the pack on a refusal).
 *
 * Returns: the request id, 0 with @error
 */
guint64
lf_online_goods_deposit(
	LfOnlineGoods  *self,
	gint64          coins,
	GError        **error
);

/**
 * lf_online_goods_withdraw:
 * @self: an #LfOnlineGoods
 * @coins: gold from the purse, added to the pack when the server pays it
 *
 * Returns: the request id, 0 when not online
 */
guint64
lf_online_goods_withdraw(
	LfOnlineGoods *self,
	gint64         coins
);

/**
 * lf_online_goods_collect:
 * @self: an #LfOnlineGoods
 * @entry: a mailbox entry
 *
 * Collects a delivery into the pack.
 *
 * Returns: the request id, 0 when not online
 */
guint64
lf_online_goods_collect(
	LfOnlineGoods *self,
	guint64        entry
);

/**
 * lf_online_goods_collect_all:
 * @self: an #LfOnlineGoods
 *
 * Asks for the mailbox and collects every delivery in it.
 *
 * Returns: the request id of the mailbox request, 0 when not online
 */
guint64
lf_online_goods_collect_all(LfOnlineGoods *self);

/**
 * lf_online_goods_check_mailbox:
 * @self: an #LfOnlineGoods
 *
 * Asks for the mailbox and collects what auto-collect takes (traded,
 * returned and crafted items; M18 U18.2 calls it when the realm says a
 * crafted item waits).  Nothing with auto-collect off.
 *
 * Returns: the request id, 0 when nothing was asked
 */
guint64
lf_online_goods_check_mailbox(LfOnlineGoods *self);

/**
 * lf_online_goods_get_pending_count:
 * @self: an #LfOnlineGoods
 *
 * Returns: goods-moving requests (listings, offers, deposits,
 *   withdrawals, collects) the server has not answered yet
 */
guint
lf_online_goods_get_pending_count(LfOnlineGoods *self);

/**
 * lf_online_goods_get_unresolved_count:
 * @self: an #LfOnlineGoods
 *
 * Returns: the pending requests whose answer a lost connection took; they
 *   are resolved once online again
 */
guint
lf_online_goods_get_unresolved_count(LfOnlineGoods *self);

/**
 * LfOnlineGoods::item-received:
 * @goods: the #LfOnlineGoods
 * @item: the item put into the pack
 *
 * Emitted for every item a delivery (or a refusal) put into the pack.
 */

G_END_DECLS

#endif /* LF_ONLINE_GOODS_H */
