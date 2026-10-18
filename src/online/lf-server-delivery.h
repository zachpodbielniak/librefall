/*
 * lf-server-delivery.h - the delivery queue of the market: proceeds,
 * won and returned items, trade escrow, and the store-backed mailbox
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  Whatever the market owes a player that is not gold in
 * the purse waits as an #LfServerDelivery in the player's queue until the
 * player collects it: an item won, returned (unsold, cancelled, taken
 * back out of a trade) or received in a trade, and notices (a lot sold,
 * an outbid bid refunded).  Items a trade holds wait as escrow entries,
 * so a disconnect or a crash never loses them.  #LfServerDeliveryQueue
 * is the interface; #LfServerMailbox keeps the queues in the server
 * store ("mailbox" records).  M17's mail (U17.1) can implement the same
 * interface, or carry these deliveries as attachments.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_DELIVERY_H
#define LF_SERVER_DELIVERY_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-market.h"
#include "online/lf-server-item-authority.h"
#include "online/lf-server-store.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* LfServerDelivery                                                   */

/**
 * LfServerDelivery:
 *
 * One entry of a delivery queue: its id in the queue, what it is, the
 * item (if any), gold named by the notice, who it came from, the house,
 * a note, when, and the trade that holds it (escrow).  Reference-counted
 * boxed.
 */
typedef struct _LfServerDelivery LfServerDelivery;

GType lf_server_delivery_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_DELIVERY (lf_server_delivery_get_type())

/**
 * lf_server_delivery_new:
 * @kind: what it is
 * @item: (nullable): the item, with its market id
 * @coins: gold the notice names (the gold itself is in the purse)
 * @from: (nullable): the account it came from
 * @house: (nullable): the house it came from
 * @note: (nullable): a line for the player
 *
 * Returns: (transfer full): a delivery without an id (the queue gives one)
 */
LfServerDelivery *
lf_server_delivery_new(
	LfMarketDeliveryKind  kind,
	LfMarketItem         *item,
	gint64                coins,
	const gchar          *from,
	const gchar          *house,
	const gchar          *note
);

/**
 * lf_server_delivery_new_from_variant:
 * @record: an a{sv} from lf_server_delivery_to_variant()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the delivery
 */
LfServerDelivery *
lf_server_delivery_new_from_variant(
	GVariant  *record,
	GError   **error
);

/**
 * lf_server_delivery_ref:
 * @self: an #LfServerDelivery
 *
 * Returns: (transfer full): @self
 */
LfServerDelivery *
lf_server_delivery_ref(LfServerDelivery *self);

/**
 * lf_server_delivery_unref:
 * @self: (transfer full): an #LfServerDelivery
 */
void
lf_server_delivery_unref(LfServerDelivery *self);

/**
 * lf_server_delivery_to_variant:
 * @self: an #LfServerDelivery
 * @with_state: include the item's state (the stored form, and a
 *   collected entry); listings of the mailbox leave it out
 *
 * Returns: (transfer floating): a{sv}: "id" t, "kind" u, "item" a{sv}
 *   (lf_market_item_to_variant(), when there is an item), "name" s,
 *   "coins" x, "from" s, "house" s, "note" s, "created" x, "trade" t;
 *   without the state, "item-id" s (the market item's id, "" for none)
 */
GVariant *
lf_server_delivery_to_variant(
	LfServerDelivery *self,
	gboolean          with_state
);

/**
 * lf_server_delivery_get_id:
 * @self: an #LfServerDelivery
 *
 * Returns: the id in its queue, 0 before it was queued
 */
guint64
lf_server_delivery_get_id(LfServerDelivery *self);

/**
 * lf_server_delivery_set_id:
 * @self: an #LfServerDelivery
 * @id: the id (for queue implementations)
 */
void
lf_server_delivery_set_id(
	LfServerDelivery *self,
	guint64           id
);

/**
 * lf_server_delivery_get_kind:
 * @self: an #LfServerDelivery
 *
 * Returns: what it is
 */
LfMarketDeliveryKind
lf_server_delivery_get_kind(LfServerDelivery *self);

/**
 * lf_server_delivery_set_kind:
 * @self: an #LfServerDelivery
 * @kind: the new kind (an escrow entry becoming returned or traded)
 */
void
lf_server_delivery_set_kind(
	LfServerDelivery     *self,
	LfMarketDeliveryKind  kind
);

/**
 * lf_server_delivery_get_item:
 * @self: an #LfServerDelivery
 *
 * Returns: (transfer none) (nullable): the item
 */
LfMarketItem *
lf_server_delivery_get_item(LfServerDelivery *self);

/**
 * lf_server_delivery_get_coins:
 * @self: an #LfServerDelivery
 *
 * Returns: the gold the notice names
 */
gint64
lf_server_delivery_get_coins(LfServerDelivery *self);

/**
 * lf_server_delivery_get_trade:
 * @self: an #LfServerDelivery
 *
 * Returns: the trade holding the item (escrow), 0 for none
 */
guint64
lf_server_delivery_get_trade(LfServerDelivery *self);

/**
 * lf_server_delivery_set_trade:
 * @self: an #LfServerDelivery
 * @trade: the trade id, 0 for none
 */
void
lf_server_delivery_set_trade(
	LfServerDelivery *self,
	guint64           trade
);

/**
 * lf_server_delivery_get_created:
 * @self: an #LfServerDelivery
 *
 * Returns: when it was queued (Unix seconds)
 */
gint64
lf_server_delivery_get_created(LfServerDelivery *self);

/**
 * lf_server_delivery_set_created:
 * @self: an #LfServerDelivery
 * @created: Unix seconds
 */
void
lf_server_delivery_set_created(
	LfServerDelivery *self,
	gint64            created
);

/**
 * lf_server_delivery_is_collectable:
 * @self: an #LfServerDelivery
 *
 * Returns: %TRUE unless it is escrow
 */
gboolean
lf_server_delivery_is_collectable(LfServerDelivery *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfServerDelivery, lf_server_delivery_unref)

/* ------------------------------------------------------------------ */
/* LfServerDeliveryQueue                                              */

#define LF_TYPE_SERVER_DELIVERY_QUEUE (lf_server_delivery_queue_get_type())
G_DECLARE_INTERFACE(LfServerDeliveryQueue, lf_server_delivery_queue, LF, SERVER_DELIVERY_QUEUE, GObject)

/**
 * LfServerDeliveryQueueInterface:
 * @parent_iface: the parent interface
 * @deliver: queue @delivery for @account durably; sets and returns its id
 *   (0 with an error)
 * @list: every entry of @account, oldest first
 * @take: remove and return the entry (%NULL with %LF_ERROR_NOT_FOUND)
 * @update: rewrite an entry (same id) after its kind or trade changed
 *
 * A durable per-account queue of market deliveries.
 */
struct _LfServerDeliveryQueueInterface {
	GTypeInterface parent_iface;

	guint64            (*deliver) (LfServerDeliveryQueue  *self,
	                               const gchar            *account,
	                               LfServerDelivery       *delivery,
	                               GError                **error);
	GPtrArray         *(*list)    (LfServerDeliveryQueue  *self,
	                               const gchar            *account,
	                               GError                **error);
	LfServerDelivery  *(*take)    (LfServerDeliveryQueue  *self,
	                               const gchar            *account,
	                               guint64                 id,
	                               GError                **error);
	gboolean           (*update)  (LfServerDeliveryQueue  *self,
	                               const gchar            *account,
	                               LfServerDelivery       *delivery,
	                               GError                **error);
};

/**
 * lf_server_delivery_queue_deliver:
 * @self: an #LfServerDeliveryQueue
 * @account: the receiving account
 * @delivery: the entry
 * @error: return location for a #GError
 *
 * Returns: its id, 0 with @error
 */
guint64
lf_server_delivery_queue_deliver(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
);

/**
 * lf_server_delivery_queue_list:
 * @self: an #LfServerDeliveryQueue
 * @account: an account
 * @error: return location for a #GError
 *
 * Returns: (transfer container) (element-type LfServerDelivery) (nullable):
 *   the entries, oldest first
 */
GPtrArray *
lf_server_delivery_queue_list(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	GError                **error
);

/**
 * lf_server_delivery_queue_take:
 * @self: an #LfServerDeliveryQueue
 * @account: an account
 * @id: an entry id
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the removed entry
 */
LfServerDelivery *
lf_server_delivery_queue_take(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	guint64                 id,
	GError                **error
);

/**
 * lf_server_delivery_queue_update:
 * @self: an #LfServerDeliveryQueue
 * @account: an account
 * @delivery: an entry of that account's queue, changed
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_delivery_queue_update(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
);

/* ------------------------------------------------------------------ */
/* LfServerMailbox                                                    */

/**
 * LF_SERVER_MAILBOX_MAX_ENTRIES:
 * The most entries one account's queue holds; a full queue refuses new
 * listings and trades for that account until it collects.
 */
#define LF_SERVER_MAILBOX_MAX_ENTRIES (200)

#define LF_TYPE_SERVER_MAILBOX (lf_server_mailbox_get_type())
G_DECLARE_FINAL_TYPE(LfServerMailbox, lf_server_mailbox, LF, SERVER_MAILBOX, GObject)

/**
 * lf_server_mailbox_new:
 * @store: the server store (kept by reference)
 *
 * Returns: (transfer full): the store-backed delivery queue
 */
LfServerMailbox *
lf_server_mailbox_new(LfServerStore *store);

/**
 * lf_server_mailbox_count:
 * @self: an #LfServerMailbox
 * @account: an account
 *
 * Returns: the entries waiting for @account
 */
guint
lf_server_mailbox_count(
	LfServerMailbox *self,
	const gchar     *account
);

G_END_DECLS

#endif /* LF_SERVER_DELIVERY_H */
