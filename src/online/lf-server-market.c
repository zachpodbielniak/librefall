/*
 * lf-server-market.c - player trade and the auction houses on the realm
 * server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  The ledger is libregnum's LrgMmoMarket on the server
 * store: purses are "coins" balances, every traded item is a unique
 * market item whose metadata is its lf_market_item_to_variant() bytes,
 * auctions are lots (escrow, deposit, buyout, cut) and trades are
 * exchanges, each one transaction.  This file keeps what the ledger does
 * not: the houses' listings for search and their price history (house
 * records), the players' deliveries (the delivery queue) and the trades
 * in progress (memory; their escrowed items are mailbox entries, so a
 * disconnect or a crash returns them).
 *
 * Two stores are written for one action (the ledger and a record), so
 * the order matters and the start reconciles:
 *   - a listing is written "pending" before its lot is created; a
 *     pending listing without a lot at the start returns its item;
 *   - a lot settled in the ledger but still listed is finished at the
 *     start (sold: history and deliveries; unsold: returned);
 *   - accounts holding trade escrow are named in the realm's "market"
 *     section; at the start their escrow entries follow the ledger's
 *     owner (still theirs: returned; the partner's: delivered to them).
 * Deliveries of an item are written before the record that closes what
 * produced them, and are written once per item (deliver_item()), so a
 * crash between the two at most repeats a step the start finishes.
 *
 * Goods crossing between a client's game and the ledger (sell, offer,
 * deposit, withdraw, collect) carry the client's intent id; the ledger
 * operation (or the minted item's id) is derived from the account and
 * the intent, so a request is carried out at most once and RESOLVE can
 * tell a client that lost its connection what happened.  Bids, buyouts
 * and trades use operation ids from this process's nonce and a serial,
 * never reused.
 */

#include "librefall.h"

#include <string.h>
#include <libregnum.h>

/* the house's fee account in the ledger: "house-realm", "house-region-17" */
#define HOUSE_ACCOUNT_PREFIX "house-"

/* sale prices kept per item kind and house */
#define HISTORY_PER_KIND (32)

/* item kinds a house keeps a history for */
#define HISTORY_KINDS (512)

typedef struct {
	gint64  price;
	gint64  time;
	gchar  *buyer;          /* the gaps unit: the buyer's name, "" before */
} Sale;

/* frees a sale's buyer (the clear function of a history list) */
static void
sale_clear(gpointer data)
{
	g_free(((Sale *)data)->buyer);
}

/* an empty history list of a kind */
static GArray *
sales_new(void)
{
	GArray *sales;

	sales = g_array_new(FALSE, FALSE, sizeof(Sale));
	g_array_set_clear_func(sales, sale_clear);
	return sales;
}

typedef struct {
	gchar        *lot;
	gchar        *seller;
	gchar        *seller_name;
	LfMarketItem *item;
	gint64        minimum;
	gint64        buyout;
	gint64        deposit;
	guint         cut;
	gint64        created;
	gint64        expiry;
	gchar        *bidder;       /* "" for none */
	gint64        bid;
	gboolean      pending;      /* written, lot not yet created */
	/* the gaps unit: a bulk listing (a ledger stock) sold by the unit;
	 * minimum is the unit price, item the units left (its stack) */
	guint         units;        /* 0: an auction lot; else the units left */
	guint         sold;         /* units whose sale this server finished */
} Listing;

/* the gaps unit: a standing buy order (a ledger buy order) */
typedef struct {
	gchar    *id;
	gchar    *buyer;
	gchar    *buyer_name;
	gchar    *kind;             /* GROUP:INDEX */
	gchar    *name;
	gint64    unit_price;
	guint     units;            /* wanted in all */
	guint     bought;           /* units whose purchase this server finished */
	guint     cut;
	gint64    created;
	gint64    expiry;
	gboolean  pending;          /* written, the ledger order not yet created */
} BuyOrder;

/* the gaps unit: a sale into a buy order, written before the ledger's
 * fill so a crash between the two returns or finishes it */
typedef struct {
	gchar        *order;
	gchar        *seller;
	gchar        *buyer;
	gint64        unit_price;
	LfMarketItem *item;         /* the piece sold, with its market id */
	gchar        *source;       /* the minted stack a split made it from, "" for none */
	gchar        *operation;
} Fill;

typedef struct {
	gchar      *id;
	gint        region;
	GPtrArray  *listings;       /* Listing* */
	GHashTable *history;        /* kind -> GArray of Sale, oldest first */
	GPtrArray  *orders;         /* BuyOrder* (the gaps unit) */
	GPtrArray  *fills;          /* Fill* in progress (the gaps unit) */
} House;

typedef struct {
	LfMarketItem *item;
	guint64       entry;        /* the escrow entry in the owner's queue */
} Offered;

typedef struct {
	guint64       id;
	gchar        *account[2];   /* [0] invited [1] */
	gchar        *name[2];
	GPtrArray    *items[2];     /* Offered* */
	gint64        coins[2];
	gboolean      confirmed[2];
	LfTradeState  state;        /* INVITING (from [0]'s view) or OPEN */
} Trade;

typedef struct {
	gdouble tokens;
	gint64  last_us;
} Bucket;

struct _LfServerMarket {
	GObject                parent_instance;
	LfServer              *server;      /* borrowed: the server owns the market */
	LfServerStore         *store;
	LfServerConfig        *config;
	LrgMmoMarket          *ledger;
	LfServerItemAuthority *authority;
	LfServerDeliveryQueue *deliveries;
	LfServerMarketClock    clock;
	gpointer               clock_data;
	GDestroyNotify         clock_notify;
	guint64                next_lot;
	guint64                next_item;
	guint64                next_trade;
	GHashTable            *escrow;      /* accounts holding trade escrow (set) */
	GHashTable            *houses;      /* id -> House* */
	GHashTable            *trades;      /* id -> Trade* */
	GHashTable            *trade_of;    /* account -> Trade* (borrowed) */
	GHashTable            *buckets;     /* account -> Bucket* */
	gint64                 last_sweep;
	gchar                 *nonce;       /* this process's operation id prefix */
	guint64                serial;      /* operations taken under the nonce */
};

G_DEFINE_FINAL_TYPE(LfServerMarket, lf_server_market, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Small helpers                                                      */

static void
listing_free(gpointer data)
{
	Listing *listing;

	listing = (Listing *)data;
	g_free(listing->lot);
	g_free(listing->seller);
	g_free(listing->seller_name);
	g_clear_pointer(&listing->item, lf_market_item_unref);
	g_free(listing->bidder);
	g_free(listing);
}

static void
buy_order_free(gpointer data)
{
	BuyOrder *order;

	order = (BuyOrder *)data;
	g_free(order->id);
	g_free(order->buyer);
	g_free(order->buyer_name);
	g_free(order->kind);
	g_free(order->name);
	g_free(order);
}

static void
fill_free(gpointer data)
{
	Fill *fill;

	fill = (Fill *)data;
	g_free(fill->order);
	g_free(fill->seller);
	g_free(fill->buyer);
	g_clear_pointer(&fill->item, lf_market_item_unref);
	g_free(fill->source);
	g_free(fill->operation);
	g_free(fill);
}

static void
house_free(gpointer data)
{
	House *house;

	house = (House *)data;
	g_free(house->id);
	g_ptr_array_unref(house->listings);
	g_hash_table_unref(house->history);
	g_ptr_array_unref(house->orders);
	g_ptr_array_unref(house->fills);
	g_free(house);
}

static void
offered_free(gpointer data)
{
	Offered *offered;

	offered = (Offered *)data;
	lf_market_item_unref(offered->item);
	g_free(offered);
}

static void
trade_free(gpointer data)
{
	Trade *trade;
	guint i;

	trade = (Trade *)data;
	for (i = 0; i < 2; i++) {
		g_free(trade->account[i]);
		g_free(trade->name[i]);
		g_ptr_array_unref(trade->items[i]);
	}
	g_free(trade);
}

/* a durable operation id from the parts of an intent: "PREFIX-<40 hex>" */
static gchar *
operation_id(
	const gchar *prefix,
	const gchar *format,
	...
) G_GNUC_PRINTF(2, 3);

static gchar *
operation_id(
	const gchar *prefix,
	const gchar *format,
	...
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *digest = NULL;
	va_list args;

	va_start(args, format);
	text = g_strdup_vprintf(format, args);
	va_end(args);
	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, text, -1);
	return g_strdup_printf("%s-%s", prefix, digest);
}

/* an operation id that is never reused: the process nonce and a serial */
static gchar *
fresh_operation(
	LfServerMarket *self,
	const gchar    *prefix,
	const gchar    *what
){
	self->serial++;
	return operation_id(prefix, "%s/%" G_GUINT64_FORMAT "/%s", self->nonce, self->serial, what);
}

/* the intent of a goods-moving request: the client's (validated), else a
 * fresh one (such a request cannot be resolved later); NULL when bad */
static gchar *
request_intent(const gchar *given)
{
	if (given == NULL || given[0] == '\0')
		return g_uuid_string_random();
	if (!lf_online_account_is_valid(given))
		return NULL;
	return g_strdup(given);
}

/* the operations and item ids derived from an account's intent */
static gchar *
deposit_operation(
	const gchar *account,
	const gchar *intent
){
	return operation_id("dep", "%s/%s", account, intent);
}

static gchar *
withdraw_operation(
	const gchar *account,
	const gchar *intent
){
	return operation_id("wd", "%s/%s", account, intent);
}

static gchar *
collect_operation(
	const gchar *account,
	const gchar *intent,
	const gchar *item
){
	return operation_id("col", "%s/%s/%s", account, intent, item);
}

static gchar *
intent_item_id(
	const gchar *account,
	const gchar *intent
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *digest = NULL;

	text = g_strdup_printf("%s/%s", account, intent);
	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, text, -1);
	return g_strconcat("i", digest, NULL);
}

static gchar *
house_account(const gchar *house)
{
	return g_strconcat(HOUSE_ACCOUNT_PREFIX, house, NULL);
}

static gint64
now_seconds(LfServerMarket *self)
{
	if (self->clock != NULL)
		return self->clock(self->clock_data);
	return g_get_real_time() / G_USEC_PER_SEC;
}

static gint64
ledger_clock(gpointer user_data)
{
	return now_seconds(LF_SERVER_MARKET(user_data));
}

static const gchar *
player_name(
	LfServerMarket *self,
	const gchar    *account
){
	const gchar *name;

	name = lf_server_get_player_display_name(self->server, account);
	return name != NULL ? name : account;
}

/* ------------------------------------------------------------------ */
/* Replies                                                            */

static void
send_reply(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	LfMarketStatus  status,
	GVariant       *body
){
	GVariant *owned;

	owned = body != NULL ? body : g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0);
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_MARKET_REPLY,
	                  g_variant_new("(tuu@a{sv})", request, (guint32)action, (guint32)status, owned));
}

static void
refuse(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	LfMarketStatus  status,
	const gchar    *message
){
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "message", "s", message != NULL ? message : "");
	send_reply(self, account, request, action, status, g_variant_dict_end(&body));
}

/* a refusal after the item entered the ledger: it waits as a delivery,
 * so the client must not put its own copy back into the pack */
static void
refuse_returned(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	LfMarketStatus  status,
	const gchar    *message
){
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "message", "s", message);
	g_variant_dict_insert(&body, "returned", "b", TRUE);
	send_reply(self, account, request, action, status, g_variant_dict_end(&body));
}

gint64
lf_server_market_get_purse(
	LfServerMarket *self,
	const gchar    *account
){
	g_autoptr(GError) error = NULL;
	gint64 coins;

	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), -1);

	coins = lrg_mmo_market_get_balance(self->ledger, account, "coins", &error);
	if (coins < 0)
		g_warning("online market: purse of %s: %s", account, error->message);
	return coins;
}

/* a pushed event: what happened, a line, the purse after */
static void
notify(
	LfServerMarket       *self,
	const gchar          *account,
	LfMarketDeliveryKind  kind,
	const gchar          *text
){
	GVariantDict body;

	if (lf_server_get_player_display_name(self->server, account) == NULL)
		return;
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "kind", "u", (guint32)kind);
	g_variant_dict_insert(&body, "text", "s", text);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, 0, LF_MARKET_ACTION_NOTIFY, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

/* queues a delivery; a failure is logged loudly: the goods stay in the
 * ledger under the account and an administrator can deliver them */
static guint64
deliver(
	LfServerMarket       *self,
	const gchar          *account,
	LfMarketDeliveryKind  kind,
	LfMarketItem         *item,
	gint64                coins,
	const gchar          *from,
	const gchar          *house,
	const gchar          *note
){
	g_autoptr(LfServerDelivery) delivery = NULL;
	g_autoptr(GError) error = NULL;
	guint64 id;

	delivery = lf_server_delivery_new(kind, item, coins, from, house, note);
	lf_server_delivery_set_created(delivery, now_seconds(self));
	id = lf_server_delivery_queue_deliver(self->deliveries, account, delivery, &error);
	if (id == 0)
		g_warning("online market: cannot deliver %s to %s (%s): %s",
		          item != NULL ? lf_market_item_get_id(item) : "a notice", account,
		          lf_enum_to_nick(LF_TYPE_MARKET_DELIVERY_KIND, (gint)kind), error->message);
	return id;
}

static gchar *
item_owner(
	LfServerMarket *self,
	const gchar    *id
);

/* the entry of @account's queue holding the market item @id, 0 for none */
static guint64
queued_entry(
	LfServerMarket *self,
	const gchar    *account,
	const gchar    *id
){
	g_autoptr(GPtrArray) entries = NULL;
	guint i;

	entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
	for (i = 0; entries != NULL && i < entries->len; i++) {
		LfServerDelivery *entry;
		LfMarketItem *item;

		entry = (LfServerDelivery *)g_ptr_array_index(entries, i);
		item = lf_server_delivery_get_item(entry);
		if (item != NULL && g_strcmp0(lf_market_item_get_id(item), id) == 0)
			return lf_server_delivery_get_id(entry);
	}
	return 0;
}

/*
 * deliver_item:
 * An item's delivery, written once: the ledger must name @account the
 * item's owner (a collected item is burned, one that moved on is
 * someone else's) and a queue entry holding the item already stands for
 * it.  Steps that a crash may repeat (closing a lot, ending a trade)
 * deliver through here, so repeating them never doubles an item.
 * Returns: the entry's id, 0 when skipped or failed
 */
static guint64
deliver_item(
	LfServerMarket       *self,
	const gchar          *account,
	LfMarketDeliveryKind  kind,
	LfMarketItem         *item,
	gint64                coins,
	const gchar          *from,
	const gchar          *house,
	const gchar          *note
){
	g_autofree gchar *owner = NULL;
	const gchar *id;
	guint64 entry;

	id = lf_market_item_get_id(item);
	if (id != NULL) {
		owner = item_owner(self, id);
		if (g_strcmp0(owner, account) != 0) {
			g_message("online market: %s is not %s's (owner %s); no delivery", id, account,
			          owner != NULL ? owner : "unknown");
			return 0;
		}
		entry = queued_entry(self, account, id);
		if (entry != 0)
			return entry;
	}
	return deliver(self, account, kind, item, coins, from, house, note);
}

static guint
collectable_count(
	LfServerMarket *self,
	const gchar    *account,
	guint          *total
){
	g_autoptr(GPtrArray) entries = NULL;
	guint count;
	guint i;

	entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
	count = 0;
	if (total != NULL)
		*total = entries != NULL ? entries->len : 0;
	for (i = 0; entries != NULL && i < entries->len; i++) {
		if (lf_server_delivery_is_collectable((LfServerDelivery *)g_ptr_array_index(entries, i)))
			count++;
	}
	return count;
}

/* ------------------------------------------------------------------ */
/* Counters and the escrow index (the realm's "market" section)       */

static gboolean
save_counters(
	LfServerMarket  *self,
	GError         **error
){
	GVariantBuilder escrow;
	GVariantDict market;
	GHashTableIter iter;
	gpointer key;

	g_variant_builder_init(&escrow, G_VARIANT_TYPE_STRING_ARRAY);
	g_hash_table_iter_init(&iter, self->escrow);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_variant_builder_add(&escrow, "s", (const gchar *)key);
	g_variant_dict_init(&market, NULL);
	g_variant_dict_insert(&market, "next-lot", "t", self->next_lot);
	g_variant_dict_insert(&market, "next-item", "t", self->next_item);
	g_variant_dict_insert(&market, "next-trade", "t", self->next_trade);
	g_variant_dict_insert_value(&market, "escrow", g_variant_builder_end(&escrow));
	return lf_server_store_save_realm_section(self->store, "market", g_variant_dict_end(&market),
	                                          error);
}

/* a new id, durable before anything uses it */
static gchar *
take_id(
	LfServerMarket  *self,
	guint64         *counter,
	const gchar     *prefix,
	GError         **error
){
	guint64 value;

	value = (*counter)++;
	if (!save_counters(self, error)) {
		(*counter)--;
		return NULL;
	}
	return g_strdup_printf("%s%" G_GUINT64_FORMAT, prefix, value);
}

/* ------------------------------------------------------------------ */
/* Houses                                                             */

static GVariant *
listing_to_variant(Listing *listing)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "lot", "s", listing->lot);
	g_variant_dict_insert(&dict, "seller", "s", listing->seller);
	g_variant_dict_insert(&dict, "seller-name", "s", listing->seller_name);
	g_variant_dict_insert_value(&dict, "item", lf_market_item_to_variant(listing->item));
	g_variant_dict_insert(&dict, "minimum", "x", listing->minimum);
	g_variant_dict_insert(&dict, "buyout", "x", listing->buyout);
	g_variant_dict_insert(&dict, "deposit", "x", listing->deposit);
	g_variant_dict_insert(&dict, "cut", "u", (guint32)listing->cut);
	g_variant_dict_insert(&dict, "created", "x", listing->created);
	g_variant_dict_insert(&dict, "expiry", "x", listing->expiry);
	g_variant_dict_insert(&dict, "bidder", "s", listing->bidder);
	g_variant_dict_insert(&dict, "bid", "x", listing->bid);
	g_variant_dict_insert(&dict, "pending", "b", listing->pending);
	/* listings v2 (the gaps unit) */
	g_variant_dict_insert(&dict, "units", "u", (guint32)listing->units);
	g_variant_dict_insert(&dict, "sold", "u", (guint32)listing->sold);
	return g_variant_dict_end(&dict);
}

static GVariant *
buy_order_to_variant(BuyOrder *order)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "order", "s", order->id);
	g_variant_dict_insert(&dict, "buyer", "s", order->buyer);
	g_variant_dict_insert(&dict, "buyer-name", "s", order->buyer_name);
	g_variant_dict_insert(&dict, "kind", "s", order->kind);
	g_variant_dict_insert(&dict, "name", "s", order->name);
	g_variant_dict_insert(&dict, "unit-price", "x", order->unit_price);
	g_variant_dict_insert(&dict, "units", "u", (guint32)order->units);
	g_variant_dict_insert(&dict, "bought", "u", (guint32)order->bought);
	g_variant_dict_insert(&dict, "cut", "u", (guint32)order->cut);
	g_variant_dict_insert(&dict, "created", "x", order->created);
	g_variant_dict_insert(&dict, "expiry", "x", order->expiry);
	g_variant_dict_insert(&dict, "pending", "b", order->pending);
	return g_variant_dict_end(&dict);
}

static BuyOrder *
buy_order_new_from_variant(
	GVariant  *record,
	GError   **error
){
	BuyOrder *order;
	const gchar *id;
	const gchar *buyer;
	const gchar *buyer_name;
	const gchar *kind;
	const gchar *name;
	guint32 units;
	guint32 bought;
	guint32 cut;

	order = g_new0(BuyOrder, 1);
	if (!g_variant_lookup(record, "order", "&s", &id) || !g_variant_lookup(record, "buyer", "&s", &buyer) ||
	    !g_variant_lookup(record, "buyer-name", "&s", &buyer_name) ||
	    !g_variant_lookup(record, "kind", "&s", &kind) || !g_variant_lookup(record, "name", "&s", &name) ||
	    !g_variant_lookup(record, "unit-price", "x", &order->unit_price) ||
	    !g_variant_lookup(record, "units", "u", &units) || !g_variant_lookup(record, "bought", "u", &bought) ||
	    !g_variant_lookup(record, "cut", "u", &cut) || !g_variant_lookup(record, "created", "x", &order->created) ||
	    !g_variant_lookup(record, "expiry", "x", &order->expiry) ||
	    !g_variant_lookup(record, "pending", "b", &order->pending) || bought > units) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buy order: a field is missing");
		g_free(order);
		return NULL;
	}
	order->id = g_strdup(id);
	order->buyer = g_strdup(buyer);
	order->buyer_name = g_strdup(buyer_name);
	order->kind = g_strdup(kind);
	order->name = g_strdup(name);
	order->units = units;
	order->bought = bought;
	order->cut = cut;
	return order;
}

static GVariant *
fill_to_variant(Fill *fill)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "order", "s", fill->order);
	g_variant_dict_insert(&dict, "seller", "s", fill->seller);
	g_variant_dict_insert(&dict, "buyer", "s", fill->buyer);
	g_variant_dict_insert(&dict, "unit-price", "x", fill->unit_price);
	g_variant_dict_insert_value(&dict, "item", lf_market_item_to_variant(fill->item));
	g_variant_dict_insert(&dict, "source", "s", fill->source);
	g_variant_dict_insert(&dict, "operation", "s", fill->operation);
	return g_variant_dict_end(&dict);
}

static Fill *
fill_new_from_variant(
	GVariant  *record,
	GError   **error
){
	g_autoptr(GVariant) item = NULL;
	Fill *fill;
	const gchar *order;
	const gchar *seller;
	const gchar *buyer;
	const gchar *source;
	const gchar *operation;
	gint64 unit_price;

	item = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
	if (!g_variant_lookup(record, "order", "&s", &order) || !g_variant_lookup(record, "seller", "&s", &seller) ||
	    !g_variant_lookup(record, "buyer", "&s", &buyer) ||
	    !g_variant_lookup(record, "unit-price", "x", &unit_price) ||
	    !g_variant_lookup(record, "source", "&s", &source) ||
	    !g_variant_lookup(record, "operation", "&s", &operation) || item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buy order fill: a field is missing");
		return NULL;
	}
	fill = g_new0(Fill, 1);
	fill->item = lf_market_item_new_from_variant(item, error);
	if (fill->item == NULL || lf_market_item_get_id(fill->item) == NULL) {
		if (fill->item != NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buy order fill: the item has no id");
		fill_free(fill);
		return NULL;
	}
	fill->order = g_strdup(order);
	fill->seller = g_strdup(seller);
	fill->buyer = g_strdup(buyer);
	fill->unit_price = unit_price;
	fill->source = g_strdup(source);
	fill->operation = g_strdup(operation);
	return fill;
}

static Listing *
listing_new_from_variant(
	GVariant  *record,
	GError   **error
){
	g_autoptr(GVariant) item_record = NULL;
	Listing *listing;
	const gchar *lot;
	const gchar *seller;
	const gchar *seller_name;
	const gchar *bidder;
	guint32 cut;
	guint32 units;
	guint32 sold;

	listing = g_new0(Listing, 1);
	item_record = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
	if (!g_variant_lookup(record, "lot", "&s", &lot) ||
	    !g_variant_lookup(record, "seller", "&s", &seller) ||
	    !g_variant_lookup(record, "seller-name", "&s", &seller_name) ||
	    !g_variant_lookup(record, "minimum", "x", &listing->minimum) ||
	    !g_variant_lookup(record, "buyout", "x", &listing->buyout) ||
	    !g_variant_lookup(record, "deposit", "x", &listing->deposit) ||
	    !g_variant_lookup(record, "cut", "u", &cut) ||
	    !g_variant_lookup(record, "created", "x", &listing->created) ||
	    !g_variant_lookup(record, "expiry", "x", &listing->expiry) ||
	    !g_variant_lookup(record, "bidder", "&s", &bidder) ||
	    !g_variant_lookup(record, "bid", "x", &listing->bid) ||
	    !g_variant_lookup(record, "pending", "b", &listing->pending) || item_record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "house listing: a field is missing");
		g_free(listing);
		return NULL;
	}
	listing->item = lf_market_item_new_from_variant(item_record, error);
	if (listing->item == NULL) {
		g_free(listing);
		return NULL;
	}
	listing->lot = g_strdup(lot);
	listing->seller = g_strdup(seller);
	listing->seller_name = g_strdup(seller_name);
	listing->bidder = g_strdup(bidder);
	listing->cut = cut;
	/* listings v2 (the gaps unit); the store's step gives a v1 entry 0 and 0 */
	if (g_variant_lookup(record, "units", "u", &units))
		listing->units = units;
	if (g_variant_lookup(record, "sold", "u", &sold))
		listing->sold = sold;
	return listing;
}

static gboolean
write_house(
	LfServerMarket  *self,
	House           *house,
	GError         **error
){
	GVariantBuilder entries;
	GVariantBuilder kinds;
	GVariantBuilder orders;
	GVariantBuilder fills;
	GVariantDict section;
	GVariantDict sections;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_variant_builder_init(&entries, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < house->listings->len; i++)
		g_variant_builder_add_value(&entries, listing_to_variant(
			(Listing *)g_ptr_array_index(house->listings, i)));
	g_variant_builder_init(&kinds, G_VARIANT_TYPE_VARDICT);
	g_hash_table_iter_init(&iter, house->history);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		GArray *sales;
		GVariantBuilder list;
		guint j;

		sales = (GArray *)value;
		g_variant_builder_init(&list, G_VARIANT_TYPE("a(xxs)"));
		for (j = 0; j < sales->len; j++) {
			Sale *sale;

			sale = &g_array_index(sales, Sale, j);
			g_variant_builder_add(&list, "(xxs)", sale->price, sale->time, sale->buyer);
		}
		g_variant_builder_add(&kinds, "{sv}", (const gchar *)key, g_variant_builder_end(&list));
	}
	g_variant_builder_init(&orders, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < house->orders->len; i++)
		g_variant_builder_add_value(&orders, buy_order_to_variant(
			(BuyOrder *)g_ptr_array_index(house->orders, i)));
	g_variant_builder_init(&fills, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < house->fills->len; i++)
		g_variant_builder_add_value(&fills, fill_to_variant((Fill *)g_ptr_array_index(house->fills, i)));

	g_variant_dict_init(&sections, NULL);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert(&section, "id", "s", house->id);
	g_variant_dict_insert(&section, "region", "i", (gint32)house->region);
	g_variant_dict_insert_value(&sections, "house", g_variant_dict_end(&section));
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&entries));
	g_variant_dict_insert_value(&sections, "listings", g_variant_dict_end(&section));
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "kinds", g_variant_builder_end(&kinds));
	g_variant_dict_insert_value(&sections, "history", g_variant_dict_end(&section));
	/* the gaps unit: "orders" v1, the standing buy orders and the fills in progress */
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&orders));
	g_variant_dict_insert_value(&section, "fills", g_variant_builder_end(&fills));
	g_variant_dict_insert_value(&sections, "orders", g_variant_dict_end(&section));
	if (!lf_server_store_save_record(self->store, LF_SERVER_RECORD_HOUSE, house->id,
	                                   g_variant_dict_end(&sections), error))
		return FALSE;
	return TRUE;
}

/* writes a house; a failure is logged, the memory is the newer truth */
static void
store_house(
	LfServerMarket *self,
	House          *house
){
	g_autoptr(GError) error = NULL;

	if (!write_house(self, house, &error))
		g_warning("online market: cannot write house %s: %s", house->id, error->message);
}

static House *
house_new(
	const gchar *id,
	gint         region
){
	House *house;

	house = g_new0(House, 1);
	house->id = g_strdup(id);
	house->region = region;
	house->listings = g_ptr_array_new_with_free_func(listing_free);
	house->history = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)g_array_unref);
	house->orders = g_ptr_array_new_with_free_func(buy_order_free);
	house->fills = g_ptr_array_new_with_free_func(fill_free);
	return house;
}

static gboolean
load_house(
	LfServerMarket  *self,
	const gchar     *id,
	gint             region,
	GError         **error
){
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) listings = NULL;
	g_autoptr(GVariant) history = NULL;
	g_autoptr(GError) local = NULL;
	House *house;

	house = house_new(id, region);
	sections = lf_server_store_load_record(self->store, LF_SERVER_RECORD_HOUSE, id, &local);
	if (sections == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, g_steal_pointer(&local));
		house_free(house);
		return FALSE;
	}
	if (sections != NULL) {
		g_autoptr(GVariant) entries = NULL;
		g_autoptr(GVariant) kinds = NULL;
		GVariantIter iter;
		GVariant *record;
		const gchar *kind;
		GVariant *list;

		listings = g_variant_lookup_value(sections, "listings", G_VARIANT_TYPE_VARDICT);
		if (listings != NULL)
			entries = g_variant_lookup_value(listings, "entries", G_VARIANT_TYPE("aa{sv}"));
		if (entries != NULL) {
			g_variant_iter_init(&iter, entries);
			while ((record = g_variant_iter_next_value(&iter)) != NULL) {
				Listing *listing;

				listing = listing_new_from_variant(record, error);
				g_variant_unref(record);
				if (listing == NULL) {
					house_free(house);
					return FALSE;
				}
				g_ptr_array_add(house->listings, listing);
			}
		}
		history = g_variant_lookup_value(sections, "history", G_VARIANT_TYPE_VARDICT);
		if (history != NULL)
			kinds = g_variant_lookup_value(history, "kinds", G_VARIANT_TYPE_VARDICT);
		if (kinds != NULL) {
			g_variant_iter_init(&iter, kinds);
			while (g_variant_iter_next(&iter, "{&sv}", &kind, &list)) {
				if (g_variant_is_of_type(list, G_VARIANT_TYPE("a(xxs)"))) {
					GArray *sales;
					GVariantIter sale_iter;
					Sale sale;

					sales = sales_new();
					g_variant_iter_init(&sale_iter, list);
					while (g_variant_iter_next(&sale_iter, "(xxs)", &sale.price, &sale.time, &sale.buyer))
						g_array_append_val(sales, sale);
					g_hash_table_replace(house->history, g_strdup(kind), sales);
				}
				g_variant_unref(list);
			}
		}
		/* the gaps unit: "orders" (new: a record without it has none) */
		{
			g_autoptr(GVariant) orders = NULL;
			g_autoptr(GVariant) list = NULL;
			g_autoptr(GVariant) fills = NULL;

			orders = g_variant_lookup_value(sections, "orders", G_VARIANT_TYPE_VARDICT);
			if (orders != NULL) {
				list = g_variant_lookup_value(orders, "entries", G_VARIANT_TYPE("aa{sv}"));
				fills = g_variant_lookup_value(orders, "fills", G_VARIANT_TYPE("aa{sv}"));
			}
			if (list != NULL) {
				g_variant_iter_init(&iter, list);
				while ((record = g_variant_iter_next_value(&iter)) != NULL) {
					BuyOrder *order;

					order = buy_order_new_from_variant(record, error);
					g_variant_unref(record);
					if (order == NULL) {
						house_free(house);
						return FALSE;
					}
					g_ptr_array_add(house->orders, order);
				}
			}
			if (fills != NULL) {
				g_variant_iter_init(&iter, fills);
				while ((record = g_variant_iter_next_value(&iter)) != NULL) {
					Fill *fill;

					fill = fill_new_from_variant(record, error);
					g_variant_unref(record);
					if (fill == NULL) {
						house_free(house);
						return FALSE;
					}
					g_ptr_array_add(house->fills, fill);
				}
			}
		}
	}
	g_hash_table_replace(self->houses, g_strdup(id), house);
	return TRUE;
}

static House *
find_house(
	LfServerMarket *self,
	const gchar    *id
){
	if (!lf_market_house_is_valid(id, NULL))
		return NULL;
	return (House *)g_hash_table_lookup(self->houses, id);
}

static gint
find_listing(
	House       *house,
	const gchar *lot
){
	guint i;

	for (i = 0; i < house->listings->len; i++) {
		if (g_strcmp0(((Listing *)g_ptr_array_index(house->listings, i))->lot, lot) == 0)
			return (gint)i;
	}
	return -1;
}

static void
add_history(
	House       *house,
	const gchar *kind,
	gint64       price,
	gint64       time,
	const gchar *buyer
){
	GArray *sales;
	Sale sale;

	sales = (GArray *)g_hash_table_lookup(house->history, kind);
	if (sales == NULL) {
		if (g_hash_table_size(house->history) >= HISTORY_KINDS)
			return;
		sales = sales_new();
		g_hash_table_replace(house->history, g_strdup(kind), sales);
	}
	sale.price = price;
	sale.time = time;
	sale.buyer = g_strdup(buyer != NULL ? buyer : "");
	g_array_append_val(sales, sale);
	if (sales->len > HISTORY_PER_KIND)
		g_array_remove_range(sales, 0, sales->len - HISTORY_PER_KIND);
}

static guint
account_listings(
	LfServerMarket *self,
	const gchar    *account
){
	GHashTableIter iter;
	gpointer value;
	guint count;

	count = 0;
	g_hash_table_iter_init(&iter, self->houses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		House *house;
		guint i;

		house = (House *)value;
		for (i = 0; i < house->listings->len; i++) {
			if (g_strcmp0(((Listing *)g_ptr_array_index(house->listings, i))->seller, account) == 0)
				count++;
		}
		/* the gaps unit: a standing buy order takes a listing's place */
		for (i = 0; i < house->orders->len; i++) {
			if (g_strcmp0(((BuyOrder *)g_ptr_array_index(house->orders, i))->buyer, account) == 0)
				count++;
		}
	}
	return count;
}

/* ------------------------------------------------------------------ */
/* Closing lots                                                       */

/* a lot sold (buyout, or settled with a bid): history and deliveries */
static void
finish_sale(
	LfServerMarket *self,
	House          *house,
	guint           index,
	const gchar    *buyer,
	gint64          price
){
	Listing *listing;
	g_autofree gchar *text = NULL;
	gint64 cut;
	gint64 proceeds;

	g_autofree gchar *sold = NULL;

	/* the winner's item first: a crash before the house is written
	 * repeats this at the start, and deliver_item() writes it once (the
	 * seller's notice carries no goods: the ledger paid the purse) */
	listing = (Listing *)g_ptr_array_index(house->listings, index);
	cut = lrg_mmo_market_lot_cut(price, listing->cut);
	proceeds = price - cut + listing->deposit;
	text = g_strdup_printf("You won %s for %" G_GINT64_FORMAT " gold",
	                       lf_market_item_get_name(listing->item), price);
	deliver_item(self, buyer, LF_MARKET_DELIVERY_WON, listing->item, price, listing->seller, house->id,
	             text);
	sold = g_strdup_printf("%s sold for %" G_GINT64_FORMAT " gold (%" G_GINT64_FORMAT
	                       " after the house's cut, the deposit returned)",
	                       lf_market_item_get_name(listing->item), price, proceeds);
	deliver(self, listing->seller, LF_MARKET_DELIVERY_SOLD, NULL, proceeds, buyer, house->id, sold);

	listing = (Listing *)g_ptr_array_steal_index(house->listings, index);
	add_history(house, lf_market_item_get_kind(listing->item), price, now_seconds(self), player_name(self, buyer));
	store_house(self, house);
	notify(self, buyer, LF_MARKET_DELIVERY_WON, text);
	notify(self, listing->seller, LF_MARKET_DELIVERY_SOLD, sold);
	listing_free(listing);
}

/* a lot expired unsold or cancelled: the item goes back to the seller */
static void
finish_return(
	LfServerMarket *self,
	House          *house,
	guint           index,
	const gchar    *why
){
	Listing *listing;
	g_autofree gchar *text = NULL;

	/* the delivery before the house record, as in finish_sale() */
	listing = (Listing *)g_ptr_array_index(house->listings, index);
	text = g_strdup_printf("%s %s; it waits at the auctioneer", lf_market_item_get_name(listing->item),
	                       why);
	deliver_item(self, listing->seller, LF_MARKET_DELIVERY_RETURNED, listing->item, 0, NULL, house->id,
	             text);
	listing = (Listing *)g_ptr_array_steal_index(house->listings, index);
	store_house(self, house);
	notify(self, listing->seller, LF_MARKET_DELIVERY_RETURNED, text);
	listing_free(listing);
}

/* ------------------------------------------------------------------ */
/* The gaps unit: bulk listings (ledger stocks)                       */

/* an item's metadata bytes in the ledger: its record in normal form */
static GBytes *
item_metadata(LfMarketItem *item)
{
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) normal = NULL;

	record = g_variant_ref_sink(lf_market_item_to_variant(item));
	normal = g_variant_get_normal_form(record);
	return g_variant_get_data_as_bytes(normal);
}

/* a unique item of the ledger read back (its metadata is its record),
 * with its owner; NULL when it does not exist or does not read */
static LfMarketItem *
ledger_item(
	LfServerMarket  *self,
	const gchar     *id,
	gchar          **owner
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) metadata = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *who;
	LfMarketItem *item;

	record = lrg_mmo_market_get_item(self->ledger, id, &error);
	if (record == NULL)
		return NULL;
	g_variant_get(record, "(&s&s@ay)", &who, NULL, &metadata);
	value = g_variant_ref_sink(g_variant_new_from_data(G_VARIANT_TYPE_VARDICT,
		g_variant_get_data(metadata), g_variant_get_size(metadata), FALSE,
		(GDestroyNotify)g_variant_unref, g_variant_ref(metadata)));
	item = lf_market_item_new_from_variant(value, &error);
	if (item == NULL) {
		g_warning("online market: the record of %s does not read: %s", id, error->message);
		return NULL;
	}
	if (owner != NULL)
		*owner = g_strdup(who);
	return item;
}

/* the ids of a stock sale's pieces: derived from the stock and the units
 * sold before it, so the start can find a sale the ledger made */
static gchar *
stock_piece_id(
	const gchar *lot,
	const gchar *what,
	guint        sold_before
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *digest = NULL;

	text = g_strdup_printf("%s/%s/%u", lot, what, sold_before);
	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, text, -1);
	return g_strconcat("p", digest, NULL);
}

/* a stock's sale finished: the piece to the buyer (once), the seller's
 * notice, the history (by the unit price) */
static void
finish_stock_sale(
	LfServerMarket *self,
	House          *house,
	Listing        *listing,
	const gchar    *buyer,
	LfMarketItem   *piece,
	guint           units,
	gboolean        last
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *sold = NULL;
	gint64 price;
	gint64 proceeds;

	price = listing->minimum * (gint64)units;
	proceeds = price - lrg_mmo_market_lot_cut(price, listing->cut) + (last ? listing->deposit : 0);
	text = g_strdup_printf("You bought %u of %s for %" G_GINT64_FORMAT " gold", units,
	                       lf_market_item_get_name(piece), price);
	deliver_item(self, buyer, LF_MARKET_DELIVERY_WON, piece, price, listing->seller, house->id, text);
	sold = g_strdup_printf("%u of %s sold for %" G_GINT64_FORMAT " gold (%" G_GINT64_FORMAT
	                       " after the house's cut%s)", units, lf_market_item_get_name(piece), price,
	                       proceeds, last ? ", the deposit returned" : "");
	deliver(self, listing->seller, LF_MARKET_DELIVERY_SOLD, NULL, proceeds, buyer, house->id, sold);
	add_history(house, lf_market_item_get_kind(piece), listing->minimum, now_seconds(self),
	            player_name(self, buyer));
	listing->sold += units;
	notify(self, buyer, LF_MARKET_DELIVERY_WON, text);
	notify(self, listing->seller, LF_MARKET_DELIVERY_SOLD, sold);
}

static gboolean
price_ok(
	LfServerMarket *self,
	gint64          price,
	gint64          value
);

/*
 * follow_stock:
 * Brings a bulk listing to the ledger's stock: sales the ledger made
 * that this server did not finish (a crash between the two) are
 * finished, piece by piece, from the ids the sales derived; the listing
 * holds the stock's item (the units left); a closed stock is closed
 * here (sold out: gone; unsold or withdrawn: the units left return).
 * Returns: TRUE when the listing was closed
 */
static gboolean
follow_stock(
	LfServerMarket *self,
	House          *house,
	guint           index
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	Listing *listing;
	const gchar *item;
	guint32 units;
	guint32 sold;
	guchar state;

	listing = (Listing *)g_ptr_array_index(house->listings, index);
	record = lrg_mmo_market_stock_inspect(self->ledger, listing->lot, &error);
	if (record == NULL)
		return FALSE;
	g_variant_get(record, "(&s&s&sxuuxxuy)", NULL, &item, NULL, NULL, &units, &sold, NULL, NULL, NULL, &state);
	while (listing->sold < sold) {
		g_autofree gchar *piece_id = NULL;
		g_autofree gchar *owner = NULL;
		g_autoptr(LfMarketItem) piece = NULL;
		guint count;

		piece_id = stock_piece_id(listing->lot, "piece", listing->sold);
		piece = ledger_item(self, piece_id, &owner);
		if (piece == NULL) {
			/* the last units went whole: the stock's item itself */
			piece = ledger_item(self, item, &owner);
		}
		if (piece == NULL || !lf_online_account_is_valid(owner)) {
			g_warning("online market: a sale of %s cannot be found", listing->lot);
			break;
		}
		count = MIN(lf_market_item_get_units(piece), sold - listing->sold);
		finish_stock_sale(self, house, listing, owner, piece, count, listing->sold + count >= sold &&
		                  state == LRG_MMO_MARKET_STOCK_SOLD);
	}
	listing->units = units;
	if (g_strcmp0(lf_market_item_get_id(listing->item), item) != 0) {
		LfMarketItem *current;

		current = ledger_item(self, item, NULL);
		if (current != NULL) {
			lf_market_item_unref(listing->item);
			listing->item = current;
		}
	}
	switch (state) {
	case LRG_MMO_MARKET_STOCK_SOLD:
		listing_free(g_ptr_array_steal_index(house->listings, index));
		store_house(self, house);
		return TRUE;
	case LRG_MMO_MARKET_STOCK_UNSOLD:
		finish_return(self, house, index, "did not sell out");
		return TRUE;
	case LRG_MMO_MARKET_STOCK_CANCELLED:
		finish_return(self, house, index, "was withdrawn");
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * stock_purchase:
 * Buys @units of a bulk listing for @buyer: one ledger commit pays and
 * splits the stack (the piece and the rest get ids derived from the
 * units sold before), then follow_stock() finishes the sale.
 */
static gboolean
stock_purchase(
	LfServerMarket  *self,
	House           *house,
	guint            index,
	const gchar     *buyer,
	guint            units,
	GError         **error
){
	g_autoptr(LfMarketItem) piece = NULL;
	g_autoptr(LfMarketItem) rest = NULL;
	g_autoptr(GBytes) piece_bytes = NULL;
	g_autoptr(GBytes) rest_bytes = NULL;
	g_autofree gchar *piece_id = NULL;
	g_autofree gchar *rest_id = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *what = NULL;
	g_autofree gchar *lot = NULL;
	Listing *listing;
	gboolean ok;

	listing = (Listing *)g_ptr_array_index(house->listings, index);
	if (units == 0 || units > listing->units) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Only %u are left", listing->units);
		return FALSE;
	}
	lot = g_strdup(listing->lot);
	if (units < listing->units) {
		piece_id = stock_piece_id(lot, "piece", listing->sold);
		rest_id = stock_piece_id(lot, "rest", listing->sold);
		piece = lf_market_item_new_part(listing->item, units);
		lf_market_item_set_id(piece, piece_id);
		rest = lf_market_item_new_part(listing->item, listing->units - units);
		lf_market_item_set_id(rest, rest_id);
		piece_bytes = item_metadata(piece);
		rest_bytes = item_metadata(rest);
	}
	what = g_strdup_printf("%s/%s/%u", buyer, lot, units);
	operation = fresh_operation(self, "stk", what);
	ok = lrg_mmo_market_stock_buy(self->ledger, buyer, lot, units, piece_id, piece_bytes, rest_id, rest_bytes,
	                              operation, error);
	if (!ok)
		return FALSE;
	/* the listing may close: it is found again by its lot */
	follow_stock(self, house, index);
	if (find_listing(house, lot) >= 0)
		store_house(self, house);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The gaps unit: buy orders                                          */

static gint
find_order(
	House       *house,
	const gchar *id
){
	guint i;

	for (i = 0; id != NULL && i < house->orders->len; i++) {
		if (g_strcmp0(((BuyOrder *)g_ptr_array_index(house->orders, i))->id, id) == 0)
			return (gint)i;
	}
	return -1;
}

/* a fill's sale finished: the item to the buyer (once), the seller's
 * notice, the history, the order's count; the fill goes */
static void
finish_fill(
	LfServerMarket *self,
	House          *house,
	guint           index
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *sold = NULL;
	Fill *fill;
	gint64 price;
	gint64 proceeds;
	guint units;
	gint order;
	guint cut;

	fill = (Fill *)g_ptr_array_index(house->fills, index);
	units = lf_market_item_get_units(fill->item);
	order = find_order(house, fill->order);
	cut = order >= 0 ? ((BuyOrder *)g_ptr_array_index(house->orders, order))->cut
	                 : (house->region < 0 ? lf_server_config_get_market_realm_cut(self->config)
	                                      : lf_server_config_get_market_cut(self->config));
	price = fill->unit_price * (gint64)units;
	proceeds = price - lrg_mmo_market_lot_cut(price, cut);
	text = g_strdup_printf("Your buy order brought %u of %s for %" G_GINT64_FORMAT " gold", units,
	                       lf_market_item_get_name(fill->item), price);
	deliver_item(self, fill->buyer, LF_MARKET_DELIVERY_BOUGHT, fill->item, price, fill->seller, house->id, text);
	sold = g_strdup_printf("%u of %s sold to a buy order for %" G_GINT64_FORMAT " gold (%" G_GINT64_FORMAT
	                       " after the house's cut)", units, lf_market_item_get_name(fill->item), price, proceeds);
	deliver(self, fill->seller, LF_MARKET_DELIVERY_SOLD, NULL, proceeds, fill->buyer, house->id, sold);
	add_history(house, lf_market_item_get_kind(fill->item), fill->unit_price, now_seconds(self),
	            player_name(self, fill->buyer));
	if (order >= 0) {
		BuyOrder *wanted;

		wanted = (BuyOrder *)g_ptr_array_index(house->orders, order);
		wanted->bought = MIN(wanted->bought + units, wanted->units);
		if (wanted->bought >= wanted->units)
			g_ptr_array_remove_index(house->orders, (guint)order);
	}
	fill = (Fill *)g_ptr_array_steal_index(house->fills, index);
	store_house(self, house);
	notify(self, fill->buyer, LF_MARKET_DELIVERY_BOUGHT, text);
	notify(self, fill->seller, LF_MARKET_DELIVERY_SOLD, sold);
	fill_free(fill);
}

/* follows the ledger's buy order: TRUE when it closed and went */
static gboolean
follow_order(
	LfServerMarket *self,
	House          *house,
	guint           index
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	BuyOrder *order;
	guint32 bought;
	guchar state;

	order = (BuyOrder *)g_ptr_array_index(house->orders, index);
	record = lrg_mmo_market_buy_order_inspect(self->ledger, order->id, &error);
	if (record == NULL)
		return FALSE;
	g_variant_get(record, "(&s&sxuuxuy)", NULL, NULL, NULL, NULL, &bought, NULL, NULL, &state);
	switch (state) {
	case LRG_MMO_MARKET_BUY_CANCELLED:
	case LRG_MMO_MARKET_BUY_EXPIRED: {
		g_autofree gchar *text = NULL;
		gint64 refund;

		refund = order->unit_price * (gint64)(order->units - MIN(bought, order->units));
		text = g_strdup_printf("Your buy order for %s %s; %" G_GINT64_FORMAT " gold is back in your purse",
		                       order->name, state == LRG_MMO_MARKET_BUY_EXPIRED ? "ran out" : "was withdrawn",
		                       refund);
		deliver(self, order->buyer, LF_MARKET_DELIVERY_ORDER_CLOSED, NULL, refund, NULL, house->id, text);
		order = (BuyOrder *)g_ptr_array_steal_index(house->orders, index);
		store_house(self, house);
		notify(self, order->buyer, LF_MARKET_DELIVERY_ORDER_CLOSED, text);
		buy_order_free(order);
		return TRUE;
	}
	case LRG_MMO_MARKET_BUY_FILLED:
		/* every fill finished already removed it; one a crash left goes */
		if (order->bought >= order->units) {
			g_ptr_array_remove_index(house->orders, index);
			store_house(self, house);
			return TRUE;
		}
		return FALSE;
	default:
		return FALSE;
	}
}

/* returns a fill that did not happen: the piece (or, when a split never
 * made it, the stack it came from) waits for the seller; the fill goes */
static void
return_fill(
	LfServerMarket *self,
	House          *house,
	guint           index,
	const gchar    *why
){
	g_autofree gchar *owner = NULL;
	Fill *fill;

	fill = (Fill *)g_ptr_array_index(house->fills, index);
	owner = item_owner(self, lf_market_item_get_id(fill->item));
	if (owner != NULL) {
		deliver_item(self, fill->seller, LF_MARKET_DELIVERY_RETURNED, fill->item, 0, NULL, house->id, why);
	} else if (fill->source[0] != '\0') {
		g_autoptr(LfMarketItem) source = NULL;

		source = ledger_item(self, fill->source, NULL);
		if (source != NULL)
			deliver_item(self, fill->seller, LF_MARKET_DELIVERY_RETURNED, source, 0, NULL, house->id, why);
	}
	g_ptr_array_remove_index(house->fills, index);
	store_house(self, house);
}

/* a fill in progress (the gaps unit), not yet written */
static Fill *
add_fill(
	House        *house,
	BuyOrder     *order,
	const gchar  *seller,
	LfMarketItem *item,
	const gchar  *source,
	const gchar  *operation
){
	Fill *fill;

	fill = g_new0(Fill, 1);
	fill->order = g_strdup(order->id);
	fill->seller = g_strdup(seller);
	fill->buyer = g_strdup(order->buyer);
	fill->unit_price = order->unit_price;
	fill->item = lf_market_item_ref(item);
	fill->source = g_strdup(source != NULL ? source : "");
	fill->operation = g_strdup(operation);
	g_ptr_array_add(house->fills, fill);
	return fill;
}

/*
 * run_fill:
 * A written fill (the gaps unit): the ledger moves the item to the
 * buyer and the escrow's coins to the seller in one commit, then the
 * sale is finished; a refused fill returns the piece to the seller.
 * Returns: whether the order took it
 */
static gboolean
run_fill(
	LfServerMarket *self,
	House          *house,
	Fill           *fill
){
	g_autoptr(GError) error = NULL;
	guint index;

	if (!g_ptr_array_find(house->fills, fill, &index))
		return FALSE;
	if (!lrg_mmo_market_buy_order_fill(self->ledger, fill->seller, fill->order, lf_market_item_get_id(fill->item),
	                                   lf_market_item_get_units(fill->item), fill->operation, &error)) {
		g_message("online market: %s cannot fill %s: %s", fill->seller, fill->order, error->message);
		return_fill(self, house, index, "The buy order could not take it");
		return FALSE;
	}
	finish_fill(self, house, index);
	return TRUE;
}

/* the ledger operation of a fill, derived from the seller's intent */
static gchar *
fill_operation(
	const gchar *account,
	const gchar *intent,
	const gchar *part
){
	return operation_id("fill", "%s/%s/%s", account, intent, part);
}

/* the best standing order of @kind in @house that takes @units at no
 * less than @ask for them all, NULL for none */
static BuyOrder *
best_order(
	LfServerMarket *self,
	House          *house,
	const gchar    *kind,
	const gchar    *seller,
	guint           units,
	gint64          ask,
	gint64          value
){
	BuyOrder *best;
	gint64 now;
	guint i;

	best = NULL;
	now = now_seconds(self);
	for (i = 0; i < house->orders->len; i++) {
		BuyOrder *order;

		order = (BuyOrder *)g_ptr_array_index(house->orders, i);
		if (order->pending || order->expiry <= now || g_strcmp0(order->buyer, seller) == 0 ||
		    g_strcmp0(order->kind, kind) != 0 || order->units - order->bought < units ||
		    order->unit_price > G_MAXINT64 / (gint64)units || order->unit_price * (gint64)units < ask ||
		    !price_ok(self, order->unit_price, value))
			continue;
		if (best == NULL || order->unit_price > best->unit_price ||
		    (order->unit_price == best->unit_price && order->created < best->created))
			best = order;
	}
	return best;
}

/* follows the ledger's lot record: TRUE when the listing was closed */
static gboolean
follow_lot(
	LfServerMarket *self,
	House          *house,
	guint           index
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	Listing *listing;
	const gchar *bidder;
	gint64 bid;
	guchar state;

	listing = (Listing *)g_ptr_array_index(house->listings, index);
	if (listing->units > 0)
		return follow_stock(self, house, index);
	record = lrg_mmo_market_lot_inspect(self->ledger, listing->lot, &error);
	if (record == NULL)
		return FALSE;
	g_variant_get(record, "(&s&s&s&sxxxxxuy)", NULL, NULL, NULL, &bidder, NULL, &bid, NULL, NULL,
	              NULL, NULL, &state);
	switch (state) {
	case LRG_MMO_MARKET_LOT_SOLD: {
		g_autofree gchar *buyer = g_strdup(bidder);

		finish_sale(self, house, index, buyer, bid);
		return TRUE;
	}
	case LRG_MMO_MARKET_LOT_UNSOLD:
		finish_return(self, house, index, "did not sell");
		return TRUE;
	case LRG_MMO_MARKET_LOT_CANCELLED:
		finish_return(self, house, index, "was withdrawn");
		return TRUE;
	default:
		/* open: the ledger's bid is the truth */
		if (g_strcmp0(listing->bidder, bidder) != 0 || listing->bid != bid) {
			g_free(listing->bidder);
			listing->bidder = g_strdup(bidder);
			listing->bid = bid;
		}
		return FALSE;
	}
}

guint
lf_server_market_sweep(LfServerMarket *self)
{
	GHashTableIter iter;
	gpointer value;
	gint64 now;
	guint settled;

	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), 0);

	now = now_seconds(self);
	if (now == self->last_sweep)
		return 0;
	self->last_sweep = now;
	settled = 0;
	g_hash_table_iter_init(&iter, self->houses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		House *house;
		guint i;

		house = (House *)value;
		i = 0;
		while (i < house->listings->len) {
			Listing *listing;
			g_autoptr(GError) error = NULL;

			listing = (Listing *)g_ptr_array_index(house->listings, i);
			if (listing->pending || listing->expiry > now) {
				i++;
				continue;
			}
			if (!(listing->units > 0 ? lrg_mmo_market_stock_settle(self->ledger, listing->lot, &error)
			                         : lrg_mmo_market_lot_settle(self->ledger, listing->lot, &error))) {
				g_warning("online market: cannot settle %s: %s", listing->lot, error->message);
				i++;
				continue;
			}
			if (follow_lot(self, house, i))
				settled++;
			else
				i++;
		}
		/* the gaps unit: buy orders whose time ran out give their coins back */
		i = 0;
		while (i < house->orders->len) {
			BuyOrder *order;
			g_autoptr(GError) error = NULL;

			order = (BuyOrder *)g_ptr_array_index(house->orders, i);
			if (order->pending || order->expiry > now) {
				i++;
				continue;
			}
			if (!lrg_mmo_market_buy_order_settle(self->ledger, order->id, &error)) {
				g_warning("online market: cannot settle %s: %s", order->id, error->message);
				i++;
				continue;
			}
			if (follow_order(self, house, i))
				settled++;
			else
				i++;
		}
	}
	return settled;
}

/* ------------------------------------------------------------------ */
/* Ledger items                                                       */

/*
 * mint:
 * Gives a claimed item the id derived from its owner's intent and mints
 * it to @owner.  The id exists once: a second request with the same
 * intent is refused here and changes nothing, and RESOLVE learns from
 * the item's existence that the request was carried out.
 */
static gboolean
mint(
	LfServerMarket  *self,
	LfMarketItem    *item,
	const gchar     *owner,
	const gchar     *intent,
	GError         **error
){
	g_autofree gchar *id = NULL;
	g_autofree gchar *definition = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) metadata = NULL;

	(void)self;
	id = intent_item_id(owner, intent);
	lf_market_item_set_id(item, id);
	definition = g_strdup_printf("item-%d-%d", lf_market_item_get_group(item),
	                             lf_market_item_get_group_index(item));
	record = g_variant_ref_sink(lf_market_item_to_variant(item));
	normal = g_variant_get_normal_form(record);
	metadata = g_variant_get_data_as_bytes(normal);
	return lrg_mmo_market_mint_item(self->ledger, id, owner, definition, metadata, error);
}

/* the ledger's owner of an item, NULL when unknown */
static gchar *
item_owner(
	LfServerMarket *self,
	const gchar    *id
){
	g_autoptr(GVariant) record = NULL;
	gchar *owner;

	record = lrg_mmo_market_get_item(self->ledger, id, NULL);
	if (record == NULL)
		return NULL;
	g_variant_get(record, "(s&s@ay)", &owner, NULL, NULL);
	return owner;
}

/* ------------------------------------------------------------------ */
/* Trades                                                             */

static void
offer_variants(
	GVariantBuilder *builder,
	GPtrArray       *items
){
	guint i;

	g_variant_builder_init(builder, G_VARIANT_TYPE("a(sa{sv})"));
	for (i = 0; i < items->len; i++) {
		Offered *offered;

		offered = (Offered *)g_ptr_array_index(items, i);
		g_variant_builder_add(builder, "(s@a{sv})", lf_market_item_get_id(offered->item),
		                      lf_market_item_to_variant(offered->item));
	}
}

/* sends side @side the trade as it sees it */
static void
send_trade(
	LfServerMarket *self,
	Trade          *trade,
	guint           side,
	LfTradeState    final_state,
	const gchar    *message
){
	GVariantBuilder mine;
	GVariantBuilder theirs;
	LfTradeState state;
	guint other;

	other = 1 - side;
	state = final_state != LF_TRADE_STATE_NONE ? final_state :
	        trade->state == LF_TRADE_STATE_INVITING && side == 1 ? LF_TRADE_STATE_INVITED :
	        trade->state;
	offer_variants(&mine, trade->items[side]);
	offer_variants(&theirs, trade->items[other]);
	lf_server_send_to(self->server, trade->account[side], LF_ONLINE_OPCODE_TRADE_STATE,
	                  g_variant_new("(tussx@a(sa{sv})x@a(sa{sv})bbs)", trade->id, (guint32)state,
	                                trade->account[other], trade->name[other],
	                                trade->coins[side], g_variant_builder_end(&mine),
	                                trade->coins[other], g_variant_builder_end(&theirs),
	                                trade->confirmed[side], trade->confirmed[other],
	                                message != NULL ? message : ""));
}

static void
send_trade_both(
	LfServerMarket *self,
	Trade          *trade,
	LfTradeState    final_state,
	const gchar    *message
){
	send_trade(self, trade, 0, final_state, message);
	send_trade(self, trade, 1, final_state, message);
}

/* a trade refusal to one player that is not part of a trade */
static void
send_trade_refusal(
	LfServerMarket *self,
	const gchar    *account,
	const gchar    *message
){
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_TRADE_STATE,
	                  g_variant_new("(tussx@a(sa{sv})x@a(sa{sv})bbs)", (guint64)0,
	                                (guint32)LF_TRADE_STATE_CANCELLED, "", "", (gint64)0,
	                                g_variant_new_array(G_VARIANT_TYPE("(sa{sv})"), NULL, 0),
	                                (gint64)0,
	                                g_variant_new_array(G_VARIANT_TYPE("(sa{sv})"), NULL, 0),
	                                FALSE, FALSE, message));
}

static void
forget_trade(
	LfServerMarket *self,
	Trade          *trade
){
	gboolean changed;
	guint i;

	changed = FALSE;
	for (i = 0; i < 2; i++) {
		g_hash_table_remove(self->trade_of, trade->account[i]);
		changed |= g_hash_table_remove(self->escrow, trade->account[i]);
	}
	if (changed) {
		g_autoptr(GError) error = NULL;

		if (!save_counters(self, &error))
			g_warning("online market: cannot update the escrow index: %s", error->message);
	}
	g_hash_table_remove(self->trades, &trade->id);
}

/* an escrowed item goes back to its owner's queue as a return */
static void
return_offered(
	LfServerMarket *self,
	const gchar    *account,
	Offered        *offered
){
	g_autoptr(GPtrArray) entries = NULL;
	guint i;

	entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
	for (i = 0; entries != NULL && i < entries->len; i++) {
		LfServerDelivery *entry;
		g_autoptr(GError) error = NULL;

		entry = (LfServerDelivery *)g_ptr_array_index(entries, i);
		if (lf_server_delivery_get_id(entry) != offered->entry)
			continue;
		lf_server_delivery_set_kind(entry, LF_MARKET_DELIVERY_RETURNED);
		lf_server_delivery_set_trade(entry, 0);
		if (!lf_server_delivery_queue_update(self->deliveries, account, entry, &error))
			g_warning("online market: cannot return %s to %s: %s",
			          lf_market_item_get_id(offered->item), account, error->message);
		return;
	}
}

static void
cancel_trade(
	LfServerMarket *self,
	Trade          *trade,
	const gchar    *message
){
	guint side;
	guint i;

	for (side = 0; side < 2; side++) {
		for (i = 0; i < trade->items[side]->len; i++)
			return_offered(self, trade->account[side],
			               (Offered *)g_ptr_array_index(trade->items[side], i));
	}
	send_trade_both(self, trade, LF_TRADE_STATE_CANCELLED, message);
	forget_trade(self, trade);
}

/* both confirmed: one exchange in the ledger, then the deliveries */
static void
commit_trade(
	LfServerMarket *self,
	Trade          *trade
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ids_a = NULL;
	g_autoptr(GPtrArray) ids_b = NULL;
	g_autofree gchar *operation = NULL;
	guint side;
	guint i;

	ids_a = g_ptr_array_new();
	ids_b = g_ptr_array_new();
	for (i = 0; i < trade->items[0]->len; i++)
		g_ptr_array_add(ids_a, (gpointer)lf_market_item_get_id(
			((Offered *)g_ptr_array_index(trade->items[0], i))->item));
	for (i = 0; i < trade->items[1]->len; i++)
		g_ptr_array_add(ids_b, (gpointer)lf_market_item_get_id(
			((Offered *)g_ptr_array_index(trade->items[1], i))->item));
	g_ptr_array_add(ids_a, NULL);
	g_ptr_array_add(ids_b, NULL);
	{
		g_autofree gchar *what = NULL;

		what = g_strdup_printf("%" G_GUINT64_FORMAT "/%s/%s", trade->id, trade->account[0],
		                       trade->account[1]);
		operation = fresh_operation(self, "trade", what);
	}
	if (!lrg_mmo_market_exchange(self->ledger, trade->account[0], (const gchar *const *)ids_a->pdata,
	                             trade->coins[0], trade->account[1],
	                             (const gchar *const *)ids_b->pdata, trade->coins[1], operation,
	                             &error)) {
		/* nothing moved: both look again */
		trade->confirmed[0] = FALSE;
		trade->confirmed[1] = FALSE;
		send_trade_both(self, trade, LF_TRADE_STATE_NONE,
		                g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		                ? "Not enough gold in a purse for this trade" : "The trade failed; nothing changed");
		g_message("online market: trade %" G_GUINT64_FORMAT " refused: %s", trade->id, error->message);
		return;
	}
	/* the ledger moved everything: the escrow entries follow it */
	for (side = 0; side < 2; side++) {
		guint other;

		other = 1 - side;
		for (i = 0; i < trade->items[side]->len; i++) {
			Offered *offered;
			g_autoptr(LfServerDelivery) taken = NULL;
			g_autoptr(GError) local = NULL;
			g_autofree gchar *text = NULL;

			/* the receiver's entry first, then the giver's escrow entry
			 * goes: a crash between them is finished by
			 * reconcile_escrow(), and deliver_item() writes once */
			offered = (Offered *)g_ptr_array_index(trade->items[side], i);
			text = g_strdup_printf("%s from %s", lf_market_item_get_name(offered->item),
			                       trade->name[side]);
			deliver_item(self, trade->account[other], LF_MARKET_DELIVERY_TRADE, offered->item, 0,
			             trade->account[side], "", text);
			taken = lf_server_delivery_queue_take(self->deliveries, trade->account[side],
			                                      offered->entry, &local);
			if (taken == NULL)
				g_warning("online market: trade %" G_GUINT64_FORMAT ": escrow entry: %s",
				          trade->id, local->message);
		}
	}
	g_message("online market: trade %" G_GUINT64_FORMAT " between %s and %s done", trade->id,
	          trade->account[0], trade->account[1]);
	send_trade_both(self, trade, LF_TRADE_STATE_DONE, "The trade is done");
	forget_trade(self, trade);
}

/* both players in the same room, close enough */
static gboolean
near_enough(
	LfServerMarket *self,
	const gchar    *a,
	const gchar    *b
){
	gdouble pa[3];
	gdouble pb[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;
	gdouble limit;

	if (g_strcmp0(lf_server_get_player_room(self->server, a),
	              lf_server_get_player_room(self->server, b)) != 0 ||
	    lf_server_get_player_room(self->server, a) == NULL ||
	    !lf_server_get_player_position(self->server, a, pa) ||
	    !lf_server_get_player_position(self->server, b, pb))
		return FALSE;
	dx = pa[0] - pb[0];
	dy = pa[1] - pb[1];
	dz = pa[2] - pb[2];
	limit = lf_server_config_get_trade_distance(self->config);
	return dx * dx + dy * dy + dz * dz <= limit * limit;
}

/* the nearest player near enough to trade with @account, not trading
 * and not a guest; NULL when there is none */
static gchar *
nearest_partner(
	LfServerMarket *self,
	const gchar    *account
){
	g_auto(GStrv) players = NULL;
	gdouble here[3];
	gdouble best;
	gchar *found;
	guint i;

	if (!lf_server_get_player_position(self->server, account, here))
		return NULL;
	players = lf_server_list_players(self->server);
	found = NULL;
	best = G_MAXDOUBLE;
	for (i = 0; players[i] != NULL; i++) {
		const gchar *other;
		gdouble there[3];
		gdouble distance;

		other = players[i];
		if (g_strcmp0(other, account) == 0 || lf_server_is_player_guest(self->server, other) ||
		    g_hash_table_contains(self->trade_of, other) || !near_enough(self, account, other) ||
		    !lf_server_get_player_position(self->server, other, there))
			continue;
		distance = (here[0] - there[0]) * (here[0] - there[0]) + (here[1] - there[1]) * (here[1] - there[1]) +
		           (here[2] - there[2]) * (here[2] - there[2]);
		/* ties go to the account that sorts first: the same answer every time */
		if (distance < best || (distance == best && g_strcmp0(other, found) < 0)) {
			best = distance;
			g_free(found);
			found = g_strdup(other);
		}
	}
	return found;
}

static void
handle_trade(
	LfServerMarket *self,
	const gchar    *account,
	GVariant       *payload
){
	g_autoptr(GVariant) item_state = NULL;
	guint32 action;
	const gchar *target;
	gint64 number;
	Trade *trade;
	guint side;

	g_variant_get(payload, "(u&sx@a{sv})", &action, &target, &number, &item_state);
	trade = (Trade *)g_hash_table_lookup(self->trade_of, account);
	side = trade != NULL && g_strcmp0(trade->account[1], account) == 0 ? 1 : 0;

	switch ((LfTradeAction)action) {
	case LF_TRADE_ACTION_INVITE: {
		g_autofree gchar *nearest = NULL;
		Trade *created;

		if (trade != NULL) {
			send_trade_refusal(self, account, "Finish your current trade first");
			return;
		}
		/* no target: the nearest player near enough */
		if (target[0] == '\0') {
			nearest = nearest_partner(self, account);
			if (nearest == NULL) {
				send_trade_refusal(self, account, "Nobody stands near enough to trade");
				return;
			}
			target = nearest;
		}
		if (g_strcmp0(target, account) == 0 || lf_server_get_player_display_name(self->server, target) == NULL ||
		    lf_server_is_player_guest(self->server, target)) {
			send_trade_refusal(self, account, "That player cannot trade now");
			return;
		}
		if (g_hash_table_contains(self->trade_of, target)) {
			send_trade_refusal(self, account, "That player is trading with someone else");
			return;
		}
		if (!near_enough(self, account, target)) {
			send_trade_refusal(self, account, "Stand next to the player you want to trade with");
			return;
		}
		{
			g_autoptr(GError) error = NULL;

			/* trade ids are durable: never reused after a restart */
			self->next_trade++;
			if (!save_counters(self, &error)) {
				self->next_trade--;
				g_warning("online market: cannot save the trade counter: %s", error->message);
				send_trade_refusal(self, account, "The server failed; nothing changed");
				return;
			}
		}
		created = g_new0(Trade, 1);
		created->id = self->next_trade - 1;
		created->account[0] = g_strdup(account);
		created->account[1] = g_strdup(target);
		created->name[0] = g_strdup(player_name(self, account));
		created->name[1] = g_strdup(player_name(self, target));
		created->items[0] = g_ptr_array_new_with_free_func(offered_free);
		created->items[1] = g_ptr_array_new_with_free_func(offered_free);
		created->state = LF_TRADE_STATE_INVITING;
		g_hash_table_replace(self->trades, &created->id, created);
		g_hash_table_replace(self->trade_of, created->account[0], created);
		g_hash_table_replace(self->trade_of, created->account[1], created);
		send_trade_both(self, created, LF_TRADE_STATE_NONE, "");
		return;
	}
	case LF_TRADE_ACTION_ACCEPT:
		if (trade == NULL || side != 1 || trade->state != LF_TRADE_STATE_INVITING ||
		    g_strcmp0(trade->account[0], target) != 0) {
			send_trade_refusal(self, account, "There is no such invitation");
			return;
		}
		if (!near_enough(self, trade->account[0], account)) {
			cancel_trade(self, trade, "The players walked apart");
			return;
		}
		trade->state = LF_TRADE_STATE_OPEN;
		send_trade_both(self, trade, LF_TRADE_STATE_NONE, "");
		return;
	case LF_TRADE_ACTION_DECLINE:
	case LF_TRADE_ACTION_CANCEL: {
		g_autofree gchar *text = NULL;

		if (trade == NULL) {
			send_trade_refusal(self, account, "There is no trade");
			return;
		}
		text = g_strdup_printf("%s %s the trade", trade->name[side],
		                       action == LF_TRADE_ACTION_DECLINE ? "declined" : "cancelled");
		cancel_trade(self, trade, text);
		return;
	}
	default:
		break;
	}

	/* --- changes to an open trade --- */
	if (trade == NULL || trade->state != LF_TRADE_STATE_OPEN) {
		send_trade_refusal(self, account, "There is no open trade");
		return;
	}
	switch ((LfTradeAction)action) {
	case LF_TRADE_ACTION_OFFER_ITEM: {
		g_autoptr(LfMarketItem) item = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *intent = NULL;
		guint total;
		Offered *offered;
		guint64 entry;

		/* an offer's intent travels in the target field */
		intent = request_intent(target);
		if (intent == NULL) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "That offer is malformed");
			return;
		}
		if (trade->items[side]->len >= LF_TRADE_MAX_ITEMS) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "No room for more items");
			return;
		}
		collectable_count(self, account, &total);
		if (total >= LF_SERVER_MAILBOX_MAX_ENTRIES) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE,
			           "Collect your deliveries at an auctioneer first");
			return;
		}
		item = lf_server_item_authority_claim_item(self->authority, account, item_state, NULL, NULL,
		                                           &error);
		if (item == NULL) {
			text = g_strdup_printf("That item cannot be traded: %s", error->message);
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, text);
			return;
		}
		/* durable before it shows in the offer: the escrow index, the item, its entry */
		if (!g_hash_table_contains(self->escrow, account)) {
			g_hash_table_add(self->escrow, g_strdup(account));
			if (!save_counters(self, &error)) {
				g_hash_table_remove(self->escrow, account);
				send_trade(self, trade, side, LF_TRADE_STATE_NONE, "The server failed; nothing changed");
				return;
			}
		}
		if (!mint(self, item, account, intent, &error)) {
			g_message("online market: %s cannot offer an item: %s", account, error->message);
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "That item cannot be offered now");
			return;
		}
		entry = deliver(self, account, LF_MARKET_DELIVERY_ESCROW, item, 0, NULL, "",
		                "held by a trade");
		if (entry == 0) {
			g_autofree gchar *operation = NULL;
			g_autoptr(GError) local = NULL;

			/* no escrow entry: the item leaves the ledger again and the
			 * refusal tells the client to keep its own copy */
			operation = fresh_operation(self, "unmint", lf_market_item_get_id(item));
			if (!lrg_mmo_market_burn_item(self->ledger, account, lf_market_item_get_id(item), operation,
			                              &local))
				g_warning("online market: cannot take back %s of %s: %s", lf_market_item_get_id(item),
				          account, local->message);
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "The server failed; nothing changed");
			return;
		}
		{
			g_autoptr(GPtrArray) entries = NULL;
			guint i;

			/* mark the entry with its trade */
			entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
			for (i = 0; entries != NULL && i < entries->len; i++) {
				LfServerDelivery *found;

				found = (LfServerDelivery *)g_ptr_array_index(entries, i);
				if (lf_server_delivery_get_id(found) == entry) {
					lf_server_delivery_set_trade(found, trade->id);
					lf_server_delivery_queue_update(self->deliveries, account, found, NULL);
				}
			}
		}
		offered = g_new0(Offered, 1);
		offered->item = lf_market_item_ref(item);
		offered->entry = entry;
		g_ptr_array_add(trade->items[side], offered);
		trade->confirmed[0] = FALSE;
		trade->confirmed[1] = FALSE;
		send_trade_both(self, trade, LF_TRADE_STATE_NONE, "");
		return;
	}
	case LF_TRADE_ACTION_REMOVE_ITEM: {
		Offered *offered;

		if (number < 0 || (guint64)number >= trade->items[side]->len) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "No such item in your offer");
			return;
		}
		offered = (Offered *)g_ptr_array_index(trade->items[side], (guint)number);
		return_offered(self, account, offered);
		g_ptr_array_remove_index(trade->items[side], (guint)number);
		trade->confirmed[0] = FALSE;
		trade->confirmed[1] = FALSE;
		send_trade_both(self, trade, LF_TRADE_STATE_NONE, "");
		return;
	}
	case LF_TRADE_ACTION_SET_GOLD: {
		gint64 purse;

		purse = lf_server_market_get_purse(self, account);
		if (number > purse) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE,
			           "Put the gold into your purse at an auctioneer first");
			return;
		}
		trade->coins[side] = number;
		trade->confirmed[0] = FALSE;
		trade->confirmed[1] = FALSE;
		send_trade_both(self, trade, LF_TRADE_STATE_NONE, "");
		return;
	}
	case LF_TRADE_ACTION_CONFIRM:
		if (trade->items[0]->len == 0 && trade->items[1]->len == 0 &&
		    trade->coins[0] == 0 && trade->coins[1] == 0) {
			send_trade(self, trade, side, LF_TRADE_STATE_NONE, "Nothing is offered");
			return;
		}
		trade->confirmed[side] = TRUE;
		if (trade->confirmed[0] && trade->confirmed[1])
			commit_trade(self, trade);
		else
			send_trade_both(self, trade, LF_TRADE_STATE_NONE, "");
		return;
	case LF_TRADE_ACTION_INVITE:
	case LF_TRADE_ACTION_ACCEPT:
	case LF_TRADE_ACTION_DECLINE:
	case LF_TRADE_ACTION_CANCEL:
	default:
		return;
	}
}

/* ------------------------------------------------------------------ */
/* Market requests                                                    */

/* the price to beat */
static gint64
current_price(Listing *listing)
{
	return listing->bid > 0 ? listing->bid : listing->minimum;
}

static GVariant *
listing_view(
	House       *house,
	Listing     *listing,
	const gchar *viewer,
	gint64       now
){
	GVariantDict dict;
	gboolean mine;

	mine = g_strcmp0(listing->seller, viewer) == 0;
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "lot", "s", listing->lot);
	g_variant_dict_insert(&dict, "house", "s", house->id);
	g_variant_dict_insert_value(&dict, "item", lf_market_item_to_variant(listing->item));
	g_variant_dict_insert(&dict, "name", "s", lf_market_item_get_name(listing->item));
	g_variant_dict_insert(&dict, "tier", "s",
	                      lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_market_item_get_tier(listing->item)));
	g_variant_dict_insert(&dict, "slot", "s", lf_market_item_get_slot(listing->item));
	g_variant_dict_insert(&dict, "seller-name", "s", listing->seller_name);
	g_variant_dict_insert(&dict, "minimum", "x", listing->minimum);
	g_variant_dict_insert(&dict, "buyout", "x", listing->buyout);
	g_variant_dict_insert(&dict, "bid", "x", listing->bid);
	g_variant_dict_insert(&dict, "price", "x", current_price(listing));
	g_variant_dict_insert(&dict, "has-bid", "b", listing->bidder[0] != '\0');
	g_variant_dict_insert(&dict, "expiry", "x", listing->expiry);
	g_variant_dict_insert(&dict, "time-left", "x", MAX(listing->expiry - now, (gint64)0));
	g_variant_dict_insert(&dict, "mine", "b", mine);
	g_variant_dict_insert(&dict, "leading", "b", g_strcmp0(listing->bidder, viewer) == 0);
	/* the gaps unit: a bulk listing's units left (price: one unit's) */
	g_variant_dict_insert(&dict, "units", "u", (guint32)listing->units);
	if (mine)
		g_variant_dict_insert(&dict, "deposit", "x", listing->deposit);
	return g_variant_dict_end(&dict);
}

typedef struct {
	LfMarketSort sort;
	gboolean     descending;
} SortSpec;

static gint
compare_listings(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	const Listing *x;
	const Listing *y;
	const SortSpec *spec;
	gint order;

	x = *(const Listing *const *)a;
	y = *(const Listing *const *)b;
	spec = (const SortSpec *)user_data;
	order = 0;
	switch (spec->sort) {
	case LF_MARKET_SORT_PRICE: {
		gint64 px;
		gint64 py;

		px = x->bid > 0 ? x->bid : x->minimum;
		py = y->bid > 0 ? y->bid : y->minimum;
		order = px < py ? -1 : px > py ? 1 : 0;
		break;
	}
	case LF_MARKET_SORT_BUYOUT: {
		/* lots without a buyout sort after every price */
		gint64 bx;
		gint64 by;

		bx = x->buyout > 0 ? x->buyout : G_MAXINT64;
		by = y->buyout > 0 ? y->buyout : G_MAXINT64;
		order = bx < by ? -1 : bx > by ? 1 : 0;
		break;
	}
	case LF_MARKET_SORT_TIME_LEFT:
		order = x->expiry < y->expiry ? -1 : x->expiry > y->expiry ? 1 : 0;
		break;
	case LF_MARKET_SORT_NAME: {
		g_autofree gchar *nx = g_utf8_casefold(lf_market_item_get_name(x->item), -1);
		g_autofree gchar *ny = g_utf8_casefold(lf_market_item_get_name(y->item), -1);

		order = g_utf8_collate(nx, ny);
		break;
	}
	case LF_MARKET_SORT_TIER:
		order = (gint)lf_market_item_get_tier(x->item) - (gint)lf_market_item_get_tier(y->item);
		break;
	default:
		break;
	}
	if (spec->descending)
		order = -order;
	if (order == 0) {
		/* stable pages: the lot id breaks every tie, by its number */
		guint64 lx;
		guint64 ly;

		lx = g_ascii_strtoull(x->lot + 1, NULL, 10);
		ly = g_ascii_strtoull(y->lot + 1, NULL, 10);
		order = lx < ly ? -1 : lx > ly ? 1 : 0;
	}
	return order;
}

/* every word of @text in the item's name, case-insensitively */
static gboolean
name_matches(
	const gchar *name,
	const gchar *text
){
	g_autofree gchar *folded = NULL;
	g_auto(GStrv) words = NULL;
	guint i;

	if (text == NULL || text[0] == '\0')
		return TRUE;
	folded = g_utf8_casefold(name, -1);
	words = g_strsplit(text, " ", -1);
	for (i = 0; words[i] != NULL; i++) {
		g_autofree gchar *word = NULL;

		if (words[i][0] == '\0')
			continue;
		word = g_utf8_casefold(words[i], -1);
		if (strstr(folded, word) == NULL)
			return FALSE;
	}
	return TRUE;
}

static void
do_browse(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GPtrArray) matches = NULL;
	GVariantBuilder listings;
	GVariantDict body;
	const gchar *text;
	const gchar *tier_nick;
	const gchar *slot;
	gint32 group;
	gint64 min_price;
	gint64 max_price;
	guint32 sort;
	gboolean descending;
	guint32 page;
	guint32 page_size;
	LfItemTier tier;
	SortSpec spec;
	gint64 now;
	guint i;

	if (!g_variant_lookup(args, "text", "&s", &text))
		text = NULL;
	if (!g_variant_lookup(args, "tier", "&s", &tier_nick))
		tier_nick = NULL;
	if (!g_variant_lookup(args, "slot", "&s", &slot))
		slot = NULL;
	if (!g_variant_lookup(args, "group", "i", &group))
		group = -1;
	if (!g_variant_lookup(args, "min-price", "x", &min_price))
		min_price = 0;
	if (!g_variant_lookup(args, "max-price", "x", &max_price))
		max_price = G_MAXINT64;
	if (!g_variant_lookup(args, "sort", "u", &sort))
		sort = LF_MARKET_SORT_PRICE;
	if (!g_variant_lookup(args, "descending", "b", &descending))
		descending = FALSE;
	if (!g_variant_lookup(args, "page", "u", &page))
		page = 0;
	if (!g_variant_lookup(args, "page-size", "u", &page_size))
		page_size = 20;
	if (sort > LF_MARKET_SORT_TIER || page_size == 0 || page_size > LF_MARKET_MAX_PAGE_SIZE ||
	    (tier_nick != NULL && tier_nick[0] != '\0' && !lf_item_tier_from_nick(tier_nick, &tier)) ||
	    (text != NULL && strlen(text) > 64) || min_price < 0 || max_price < min_price) {
		refuse(self, account, request, LF_MARKET_ACTION_BROWSE, LF_MARKET_STATUS_INVALID,
		       "bad search");
		return;
	}
	if (tier_nick != NULL && tier_nick[0] == '\0')
		tier_nick = NULL;
	if (slot != NULL && slot[0] == '\0')
		slot = NULL;

	now = now_seconds(self);
	matches = g_ptr_array_new();
	for (i = 0; i < house->listings->len; i++) {
		Listing *listing;
		gint64 price;

		listing = (Listing *)g_ptr_array_index(house->listings, i);
		price = current_price(listing);
		if (listing->pending || listing->expiry <= now)
			continue;
		if (tier_nick != NULL && lf_market_item_get_tier(listing->item) != tier)
			continue;
		if (slot != NULL && g_strcmp0(lf_market_item_get_slot(listing->item), slot) != 0)
			continue;
		if (group >= 0 && lf_market_item_get_group(listing->item) != group)
			continue;
		if (price < min_price || price > max_price)
			continue;
		if (!name_matches(lf_market_item_get_name(listing->item), text))
			continue;
		g_ptr_array_add(matches, listing);
	}
	spec.sort = (LfMarketSort)sort;
	spec.descending = descending;
	g_ptr_array_sort_with_data(matches, compare_listings, &spec);

	g_variant_builder_init(&listings, G_VARIANT_TYPE("aa{sv}"));
	for (i = page * page_size; i < matches->len && i < (page + 1) * page_size; i++)
		g_variant_builder_add_value(&listings, listing_view(house,
			(Listing *)g_ptr_array_index(matches, i), account, now));
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "house", "s", house->id);
	g_variant_dict_insert_value(&body, "listings", g_variant_builder_end(&listings));
	g_variant_dict_insert(&body, "total", "u", (guint32)matches->len);
	g_variant_dict_insert(&body, "page", "u", page);
	g_variant_dict_insert(&body, "pages", "u", (guint32)((matches->len + page_size - 1) / page_size));
	send_reply(self, account, request, LF_MARKET_ACTION_BROWSE, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

gint64
lf_server_market_compute_deposit(
	gint64            minimum,
	LfMarketDuration  duration,
	guint             deposit_permille,
	guint             min_deposit
){
	gint64 base;

	if (minimum <= 0)
		return 0;
	/* rounded up, overflow-free for any price the bounds allow */
	base = (minimum / 1000) * (gint64)deposit_permille +
	       ((minimum % 1000) * (gint64)deposit_permille + 999) / 1000;
	if (base < (gint64)min_deposit)
		base = (gint64)min_deposit;
	return base * (gint64)lf_market_duration_get_deposit_factor(duration);
}

static gboolean
price_ok(
	LfServerMarket *self,
	gint64          price,
	gint64          value
){
	guint factor;

	if (price <= 0 || price > (gint64)lf_server_config_get_market_max_price(self->config))
		return FALSE;
	factor = lf_server_config_get_market_price_factor(self->config);
	/* a junk item sold dear is a gold transfer in disguise */
	if (factor > 0) {
		gint64 basis;

		basis = MAX(value, (gint64)1);
		if (basis <= G_MAXINT64 / (gint64)factor && price > basis * (gint64)factor)
			return FALSE;
	}
	return TRUE;
}

/* the standing orders of @kind a seller may sell into at @unit_price or
 * more, best first (the highest price, then the oldest); borrowed */
static GPtrArray *
eligible_orders(
	LfServerMarket *self,
	House          *house,
	const gchar    *kind,
	const gchar    *seller,
	gint64          unit_price,
	gint64          value
){
	GPtrArray *orders;
	gint64 now;
	guint i;
	guint j;

	orders = g_ptr_array_new();
	now = now_seconds(self);
	for (i = 0; i < house->orders->len; i++) {
		BuyOrder *order;

		order = (BuyOrder *)g_ptr_array_index(house->orders, i);
		if (order->pending || order->expiry <= now || g_strcmp0(order->buyer, seller) == 0 ||
		    g_strcmp0(order->kind, kind) != 0 || order->bought >= order->units ||
		    order->unit_price < unit_price || !price_ok(self, order->unit_price, value))
			continue;
		/* insertion into the order of preference */
		for (j = 0; j < orders->len; j++) {
			BuyOrder *other;

			other = (BuyOrder *)g_ptr_array_index(orders, j);
			if (order->unit_price > other->unit_price ||
			    (order->unit_price == other->unit_price && order->created < other->created))
				break;
		}
		g_ptr_array_insert(orders, (gint)j, order);
	}
	return orders;
}

/* a sale into one order with the whole item (the gaps unit): the reply
 * of a listing or a fill that an order took */
static void
sell_whole_to_order(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	House          *house,
	BuyOrder       *order,
	LfMarketItem   *item,
	const gchar    *intent
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *order_id = NULL;
	GVariantDict body;
	Fill *fill;
	guint units;

	if (!mint(self, item, account, intent, &error)) {
		g_message("online market: cannot sell for %s: %s", account, error->message);
		refuse(self, account, request, action, LF_MARKET_STATUS_FAILED,
		       "The auctioneer could not take it; nothing changed");
		return;
	}
	units = lf_market_item_get_units(item);
	order_id = g_strdup(order->id);
	operation = fill_operation(account, intent, "whole");
	fill = add_fill(house, order, account, item, NULL, operation);
	if (!write_house(self, house, &error)) {
		g_ptr_array_remove(house->fills, fill);
		deliver_item(self, account, LF_MARKET_DELIVERY_RETURNED, item, 0, NULL, house->id,
		             "The auctioneer could not sell it");
		refuse_returned(self, account, request, action, LF_MARKET_STATUS_FAILED,
		                "The auctioneer could not sell it; it waits in your deliveries");
		return;
	}
	if (!run_fill(self, house, fill)) {
		refuse_returned(self, account, request, action, LF_MARKET_STATUS_FAILED,
		                "The buy order could not take it; it waits in your deliveries");
		return;
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "lot", "s", "");
	g_variant_dict_insert(&body, "order", "s", order_id);
	g_variant_dict_insert(&body, "house", "s", house->id);
	g_variant_dict_insert(&body, "units", "u", (guint32)units);
	g_variant_dict_insert(&body, "filled", "u", (guint32)units);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* writes a listing pending (before its lot or stock exists) */
static Listing *
pending_listing(
	LfServerMarket *self,
	House          *house,
	const gchar    *lot,
	const gchar    *account,
	LfMarketItem   *item,
	gint64          minimum,
	gint64          buyout,
	gint64          deposit,
	guint           cut,
	LfMarketDuration duration,
	guint           units
){
	Listing *listing;

	listing = g_new0(Listing, 1);
	listing->lot = g_strdup(lot);
	listing->seller = g_strdup(account);
	listing->seller_name = g_strdup(player_name(self, account));
	listing->item = lf_market_item_ref(item);
	listing->minimum = minimum;
	listing->buyout = buyout;
	listing->deposit = deposit;
	listing->cut = cut;
	listing->created = now_seconds(self);
	listing->expiry = listing->created + lf_market_duration_get_seconds(duration);
	listing->bidder = g_strdup("");
	listing->pending = TRUE;
	listing->units = units;
	g_ptr_array_add(house->listings, listing);
	return listing;
}

/* opens a written listing in the ledger: a lot, or a stock (units > 0) */
static gboolean
open_listing(
	LfServerMarket    *self,
	House             *house,
	Listing           *listing,
	LfMarketDuration   duration,
	GError           **error
){
	g_autofree gchar *house_fee = NULL;

	house_fee = house_account(house->id);
	if (listing->units > 0)
		return lrg_mmo_market_stock_create(self->ledger, listing->seller, listing->lot,
		                                   lf_market_item_get_id(listing->item), listing->units, house_fee,
		                                   listing->minimum, listing->deposit, listing->cut,
		                                   lf_market_duration_get_seconds(duration), error);
	return lrg_mmo_market_lot_create(self->ledger, listing->seller, listing->lot,
	                                 lf_market_item_get_id(listing->item), house_fee, listing->minimum,
	                                 listing->buyout, listing->deposit, listing->cut,
	                                 lf_market_duration_get_seconds(duration), error);
}

/*
 * sell_bulk_to_orders:
 * A bulk listing that standing orders take (part of): the minted stack
 * is split into a piece per order and the rest, every fill and the
 * rest's listing written before the split, so the start returns or
 * finishes what a crash cut.  Then each fill runs and the rest opens
 * as a stock.  Returns the lot of the rest ("" for none) in @lot.
 */
static gboolean
sell_bulk_to_orders(
	LfServerMarket    *self,
	const gchar       *account,
	House             *house,
	LfMarketItem      *item,
	const gchar       *intent,
	GPtrArray         *orders,
	gint64             unit_price,
	gint64             deposit,
	guint              cut,
	LfMarketDuration   duration,
	guint             *filled,
	gchar            **lot,
	GError           **error
){
	g_autoptr(GPtrArray) fills = NULL;
	g_autoptr(LfMarketItem) rest = NULL;
	g_autofree gchar *split = NULL;
	g_autoptr(GVariant) parts_list = NULL;
	GVariantBuilder parts;
	Listing *listing;
	guint remaining;
	guint i;

	fills = g_ptr_array_new();
	remaining = lf_market_item_get_units(item);
	listing = NULL;
	*filled = 0;
	/* the pieces: one per order, at most 63 so the rest fits a split */
	for (i = 0; i < orders->len && remaining > 0 && i < LRG_MMO_MARKET_MAX_EXCHANGE_ITEMS - 1; i++) {
		g_autoptr(LfMarketItem) piece = NULL;
		g_autofree gchar *part = NULL;
		g_autofree gchar *piece_id = NULL;
		g_autofree gchar *operation = NULL;
		BuyOrder *order;
		guint units;

		order = (BuyOrder *)g_ptr_array_index(orders, i);
		units = MIN(remaining, order->units - order->bought);
		part = g_strdup_printf("%s/part-%u", intent, i);
		piece_id = intent_item_id(account, part);
		piece = lf_market_item_new_part(item, units);
		lf_market_item_set_id(piece, piece_id);
		operation = fill_operation(account, intent, part);
		g_ptr_array_add(fills, add_fill(house, order, account, piece, lf_market_item_get_id(item), operation));
		remaining -= units;
	}
	if (remaining > 0) {
		g_autofree gchar *part = NULL;
		g_autofree gchar *rest_id = NULL;

		*lot = take_id(self, &self->next_lot, "l", error);
		if (*lot == NULL)
			goto unwind;
		part = g_strdup_printf("%s/rest", intent);
		rest_id = intent_item_id(account, part);
		rest = lf_market_item_new_part(item, remaining);
		lf_market_item_set_id(rest, rest_id);
		listing = pending_listing(self, house, *lot, account, rest, unit_price, 0, deposit, cut, duration,
		                          remaining);
	} else {
		*lot = g_strdup("");
	}
	/* 1. every fill and the rest, durable before the split */
	if (!write_house(self, house, error))
		goto unwind;
	/* 2. the split: the stack burned, the pieces and the rest minted */
	g_variant_builder_init(&parts, G_VARIANT_TYPE("a(say)"));
	for (i = 0; i < fills->len; i++) {
		Fill *fill;
		g_autoptr(GBytes) bytes = NULL;

		fill = (Fill *)g_ptr_array_index(fills, i);
		bytes = item_metadata(fill->item);
		g_variant_builder_add(&parts, "(s@ay)", lf_market_item_get_id(fill->item),
		                      g_variant_new_from_bytes(G_VARIANT_TYPE("ay"), bytes, TRUE));
	}
	if (rest != NULL) {
		g_autoptr(GBytes) bytes = item_metadata(rest);

		g_variant_builder_add(&parts, "(s@ay)", lf_market_item_get_id(rest),
		                      g_variant_new_from_bytes(G_VARIANT_TYPE("ay"), bytes, TRUE));
	}
	split = operation_id("split", "%s/%s", account, intent);
	parts_list = g_variant_ref_sink(g_variant_builder_end(&parts));
	if (!lrg_mmo_market_split_item(self->ledger, account, lf_market_item_get_id(item), parts_list, split,
	                               error))
		goto unwind;
	/* 3. the fills */
	for (i = 0; i < fills->len; i++) {
		Fill *fill;
		guint units;

		fill = (Fill *)g_ptr_array_index(fills, i);
		units = lf_market_item_get_units(fill->item);
		if (run_fill(self, house, fill))
			*filled += units;
	}
	/* 4. the rest opens as a stock */
	if (listing != NULL) {
		g_autoptr(GError) local = NULL;
		gint index;

		if (!open_listing(self, house, listing, duration, &local)) {
			g_message("online market: the rest of %s did not open: %s", account, local->message);
			index = find_listing(house, *lot);
			if (index >= 0)
				g_ptr_array_remove_index(house->listings, (guint)index);
			store_house(self, house);
			deliver_item(self, account, LF_MARKET_DELIVERY_RETURNED, rest, 0, NULL, house->id,
			             "The auctioneer could not list the rest");
			g_free(*lot);
			*lot = g_strdup("");
		} else {
			listing->pending = FALSE;
			store_house(self, house);
		}
	}
	return TRUE;

unwind:
	/* nothing reached the ledger but the minted stack: it goes back */
	for (i = 0; i < fills->len; i++)
		g_ptr_array_remove(house->fills, g_ptr_array_index(fills, i));
	if (listing != NULL)
		g_ptr_array_remove(house->listings, listing);
	store_house(self, house);
	deliver_item(self, account, LF_MARKET_DELIVERY_RETURNED, item, 0, NULL, house->id,
	             "The auctioneer could not sell it");
	g_clear_pointer(lot, g_free);
	return FALSE;
}

static void
do_sell(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *lot = NULL;
	GVariantDict body;
	const gchar *name;
	const gchar *slot;
	gint64 minimum;
	gint64 buyout;
	guint32 duration;
	gint64 deposit;
	gint64 purse;
	guint total;
	guint cut;
	guint units;
	guint filled;
	gboolean bulk;
	Listing *listing;
	gint index;
	const gchar *given;
	g_autofree gchar *intent = NULL;

	if (!g_variant_lookup(args, "intent", "&s", &given))
		given = NULL;
	intent = request_intent(given);
	state = g_variant_lookup_value(args, "item", G_VARIANT_TYPE_VARDICT);
	if (!g_variant_lookup(args, "name", "&s", &name))
		name = NULL;
	if (!g_variant_lookup(args, "slot", "&s", &slot))
		slot = NULL;
	/* the gaps unit: a bulk listing sells the stack by the unit */
	if (!g_variant_lookup(args, "bulk", "b", &bulk))
		bulk = FALSE;
	if (intent == NULL || state == NULL || !g_variant_lookup(args, "minimum", "x", &minimum) ||
	    !g_variant_lookup(args, "buyout", "x", &buyout) ||
	    !g_variant_lookup(args, "duration", "u", &duration) || duration > LF_MARKET_DURATION_LONG ||
	    (bulk && buyout != 0)) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_INVALID, "bad listing");
		return;
	}
	if (account_listings(self, account) >= lf_server_config_get_market_max_listings(self->config)) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_LIMIT,
		       "You have as many lots as an auctioneer takes");
		return;
	}
	if (house->listings->len >= lf_server_config_get_market_house_listings(self->config)) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_LIMIT,
		       "This house takes no more lots today");
		return;
	}
	collectable_count(self, account, &total);
	if (total >= LF_SERVER_MAILBOX_MAX_ENTRIES) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_LIMIT,
		       "Collect your deliveries first");
		return;
	}
	item = lf_server_item_authority_claim_item(self->authority, account, state, name, slot, &error);
	if (item == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_ITEM, error->message);
		return;
	}
	units = lf_market_item_get_units(item);
	if (!price_ok(self, minimum, lf_market_item_get_value(item)) ||
	    (buyout != 0 && (buyout < minimum || !price_ok(self, buyout, lf_market_item_get_value(item))))) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_PRICE,
		       "That price is out of bounds");
		return;
	}
	/* a bulk listing's deposit is the whole stack's */
	deposit = lf_server_market_compute_deposit(bulk ? minimum * (gint64)units : minimum,
	                                           (LfMarketDuration)duration,
	                                           lf_server_config_get_market_deposit(self->config),
	                                           lf_server_config_get_market_min_deposit(self->config));
	purse = lf_server_market_get_purse(self, account);
	if (purse < deposit) {
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_INSUFFICIENT,
		       "Your purse cannot pay the deposit");
		return;
	}
	cut = house->region < 0 ? lf_server_config_get_market_realm_cut(self->config)
	                        : lf_server_config_get_market_cut(self->config);

	/* the gaps unit: standing buy orders that pay the asking price take it first */
	if (!bulk) {
		BuyOrder *order;

		order = best_order(self, house, lf_market_item_get_kind(item), account, units,
		                   buyout > 0 ? buyout : minimum, lf_market_item_get_value(item));
		if (order != NULL) {
			sell_whole_to_order(self, account, request, LF_MARKET_ACTION_SELL, house, order, item, intent);
			return;
		}
	} else {
		g_autoptr(GPtrArray) orders = NULL;

		orders = eligible_orders(self, house, lf_market_item_get_kind(item), account, minimum,
		                         lf_market_item_get_value(item));
		if (orders->len > 0) {
			BuyOrder *first;

			first = (BuyOrder *)g_ptr_array_index(orders, 0);
			if (first->units - first->bought >= units) {
				sell_whole_to_order(self, account, request, LF_MARKET_ACTION_SELL, house, first, item, intent);
				return;
			}
			if (!mint(self, item, account, intent, &error)) {
				g_message("online market: cannot list for %s: %s", account, error->message);
				refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_FAILED,
				       "The auctioneer could not take it; nothing changed");
				return;
			}
			if (!sell_bulk_to_orders(self, account, house, item, intent, orders, minimum, deposit, cut,
			                         (LfMarketDuration)duration, &filled, &lot, &error)) {
				g_message("online market: bulk listing of %s failed: %s", account, error->message);
				refuse_returned(self, account, request, LF_MARKET_ACTION_SELL,
				                g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
				                ? LF_MARKET_STATUS_INSUFFICIENT : LF_MARKET_STATUS_FAILED,
				                "The auctioneer could not sell it; it waits in your deliveries");
				return;
			}
			index = lot[0] != '\0' ? find_listing(house, lot) : -1;
			g_variant_dict_init(&body, NULL);
			g_variant_dict_insert(&body, "lot", "s", lot);
			g_variant_dict_insert(&body, "house", "s", house->id);
			g_variant_dict_insert(&body, "units", "u", (guint32)units);
			g_variant_dict_insert(&body, "filled", "u", (guint32)filled);
			g_variant_dict_insert(&body, "deposit", "x", index >= 0 ? deposit : (gint64)0);
			g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
			send_reply(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_OK,
			           g_variant_dict_end(&body));
			return;
		}
	}

	/* 1. the ids and the item, minted to the seller (a repeated intent
	 * is refused by the mint: nothing changed, the client keeps it) */
	lot = take_id(self, &self->next_lot, "l", &error);
	if (lot == NULL || !mint(self, item, account, intent, &error)) {
		g_message("online market: cannot list for %s: %s", account, error->message);
		refuse(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_FAILED,
		       "The auctioneer could not take it; nothing changed");
		return;
	}
	/* 2. the listing, pending, durable before the lot */
	listing = pending_listing(self, house, lot, account, item, minimum, buyout, deposit, cut,
	                          (LfMarketDuration)duration, bulk ? units : 0);
	if (!write_house(self, house, &error)) {
		g_ptr_array_remove(house->listings, listing);
		deliver_item(self, account, LF_MARKET_DELIVERY_RETURNED, item, 0, NULL, house->id,
		             "The auctioneer could not list it");
		refuse_returned(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_FAILED,
		                "The auctioneer could not list it; it waits in your deliveries");
		return;
	}
	/* 3. the lot (or the stock): item and deposit escrowed in one transaction */
	if (!open_listing(self, house, listing, (LfMarketDuration)duration, &error)) {
		g_message("online market: lot %s for %s refused: %s", lot, account, error->message);
		index = find_listing(house, lot);
		if (index >= 0)
			g_ptr_array_remove_index(house->listings, (guint)index);
		store_house(self, house);
		deliver_item(self, account, LF_MARKET_DELIVERY_RETURNED, item, 0, NULL, house->id,
		             "The auctioneer could not list it");
		refuse_returned(self, account, request, LF_MARKET_ACTION_SELL,
		                g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		                ? LF_MARKET_STATUS_INSUFFICIENT : LF_MARKET_STATUS_FAILED,
		                "The lot was not opened; the item waits in your deliveries");
		return;
	}
	/* 4. open */
	listing->pending = FALSE;
	store_house(self, house);

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "lot", "s", lot);
	g_variant_dict_insert(&body, "house", "s", house->id);
	g_variant_dict_insert(&body, "deposit", "x", deposit);
	g_variant_dict_insert(&body, "expiry", "x", listing->expiry);
	g_variant_dict_insert(&body, "units", "u", (guint32)(bulk ? units : 0));
	g_variant_dict_insert(&body, "filled", "u", (guint32)0);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_SELL, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

static Listing *
lot_argument(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	House          *house,
	GVariant       *args,
	gint           *index
){
	const gchar *lot;
	Listing *listing;

	if (!g_variant_lookup(args, "lot", "&s", &lot)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "no lot named");
		return NULL;
	}
	*index = find_listing(house, lot);
	if (*index < 0) {
		refuse(self, account, request, action, LF_MARKET_STATUS_NOT_FOUND, "That lot is gone");
		return NULL;
	}
	listing = (Listing *)g_ptr_array_index(house->listings, (guint)*index);
	if (listing->pending || listing->expiry <= now_seconds(self)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "That lot is closed");
		return NULL;
	}
	return listing;
}

static void
lot_done(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	const gchar    *lot
){
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "lot", "s", lot);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static LfMarketStatus
ledger_status(GError *error)
{
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE))
		return LF_MARKET_STATUS_INSUFFICIENT;
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
		return LF_MARKET_STATUS_DENIED;
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT))
		return LF_MARKET_STATUS_INVALID;
	return LF_MARKET_STATUS_FAILED;
}

static void
do_bid(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	House          *house,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *previous = NULL;
	g_autofree gchar *lot = NULL;
	Listing *listing;
	gint64 amount;
	gint64 previous_bid;
	gboolean ok;
	gint index;

	listing = lot_argument(self, account, request, action, house, args, &index);
	if (listing == NULL)
		return;
	if (g_strcmp0(listing->seller, account) == 0) {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "You cannot bid on your own lot");
		return;
	}
	/* the gaps unit: a bulk listing is bought by the unit, never bid on */
	if (listing->units > 0) {
		guint32 units;

		if (action == LF_MARKET_ACTION_BID) {
			refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "That is sold by the unit");
			return;
		}
		if (!g_variant_lookup(args, "units", "u", &units))
			units = listing->units;
		lot = g_strdup(listing->lot);
		if (!stock_purchase(self, house, (guint)index, account, units, &error)) {
			refuse(self, account, request, action, ledger_status(error),
			       g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
			       ? "Your purse does not hold that much" : error->message);
			return;
		}
		lot_done(self, account, request, action, lot);
		return;
	}
	if (action == LF_MARKET_ACTION_BID) {
		if (!g_variant_lookup(args, "amount", "x", &amount)) {
			refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "no amount");
			return;
		}
		if (amount <= 0 || amount > (gint64)lf_server_config_get_market_max_price(self->config)) {
			refuse(self, account, request, action, LF_MARKET_STATUS_PRICE, "That bid is out of bounds");
			return;
		}
		if (amount < listing->minimum || amount <= listing->bid) {
			refuse(self, account, request, action, LF_MARKET_STATUS_PRICE,
			       "Bid more than the current price");
			return;
		}
	} else if (listing->buyout <= 0) {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "That lot has no buyout");
		return;
	} else {
		amount = listing->buyout;
	}

	previous = g_strdup(listing->bidder);
	previous_bid = listing->bid;
	lot = g_strdup(listing->lot);
	/* a fresh operation: a bid moves no goods out of a game, so it is
	 * never resolved, and a reused request id must not make a new bid a
	 * "retry" the ledger skips */
	{
		g_autofree gchar *what = NULL;

		what = g_strdup_printf("%s/%s/%" G_GUINT64_FORMAT, account, lot, request);
		operation = fresh_operation(self, action == LF_MARKET_ACTION_BID ? "bid" : "buy", what);
	}
	ok = action == LF_MARKET_ACTION_BID
	     ? lrg_mmo_market_lot_bid(self->ledger, account, lot, amount, operation, &error)
	     : lrg_mmo_market_lot_buyout(self->ledger, account, lot, operation, &error);
	if (!ok) {
		refuse(self, account, request, action, ledger_status(error),
		       g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		       ? "Your purse does not hold that much" : error->message);
		return;
	}
	/* the outbid bidder: the gold is back in the purse */
	if (previous[0] != '\0' && g_strcmp0(previous, account) != 0) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You were outbid on %s; your %" G_GINT64_FORMAT
		                       " gold is back in your purse",
		                       lf_market_item_get_name(listing->item), previous_bid);
		deliver(self, previous, LF_MARKET_DELIVERY_OUTBID, NULL, previous_bid, NULL, house->id, text);
		notify(self, previous, LF_MARKET_DELIVERY_OUTBID, text);
	}
	/* a bid at the buyout sold it; follow_lot finishes either way */
	follow_lot(self, house, (guint)index);
	if (find_listing(house, lot) >= 0)
		store_house(self, house);
	lot_done(self, account, request, action, lot);
}

static void
do_cancel(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *lot = NULL;
	Listing *listing;
	gint index;

	listing = lot_argument(self, account, request, LF_MARKET_ACTION_CANCEL, house, args, &index);
	if (listing == NULL)
		return;
	if (g_strcmp0(listing->seller, account) != 0) {
		refuse(self, account, request, LF_MARKET_ACTION_CANCEL, LF_MARKET_STATUS_DENIED,
		       "That lot is not yours");
		return;
	}
	if (listing->bidder[0] != '\0') {
		refuse(self, account, request, LF_MARKET_ACTION_CANCEL, LF_MARKET_STATUS_DENIED,
		       "A lot with a bid cannot be withdrawn");
		return;
	}
	lot = g_strdup(listing->lot);
	if (!(listing->units > 0 ? lrg_mmo_market_stock_cancel(self->ledger, account, lot, &error)
	                         : lrg_mmo_market_lot_cancel(self->ledger, account, lot, &error))) {
		refuse(self, account, request, LF_MARKET_ACTION_CANCEL, ledger_status(error), error->message);
		return;
	}
	follow_lot(self, house, (guint)index);
	lot_done(self, account, request, LF_MARKET_ACTION_CANCEL, lot);
}

/* the gaps unit: a buy order as the orders list and Mine show it */
static GVariant *
order_view(
	House       *house,
	BuyOrder    *order,
	const gchar *viewer,
	gint64       now
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "order", "s", order->id);
	g_variant_dict_insert(&dict, "house", "s", house->id);
	g_variant_dict_insert(&dict, "kind", "s", order->kind);
	g_variant_dict_insert(&dict, "name", "s", order->name);
	g_variant_dict_insert(&dict, "unit-price", "x", order->unit_price);
	g_variant_dict_insert(&dict, "units", "u", (guint32)(order->units - order->bought));
	g_variant_dict_insert(&dict, "expiry", "x", order->expiry);
	g_variant_dict_insert(&dict, "time-left", "x", MAX(order->expiry - now, (gint64)0));
	g_variant_dict_insert(&dict, "buyer-name", "s", order->buyer_name);
	g_variant_dict_insert(&dict, "mine", "b", g_strcmp0(order->buyer, viewer) == 0);
	return g_variant_dict_end(&dict);
}

static void
do_mine(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	GVariant       *args
){
	GVariantBuilder selling;
	GVariantBuilder bidding;
	GVariantBuilder orders;
	GVariantDict body;
	GHashTableIter iter;
	gpointer value;
	const gchar *only;
	gint64 now;

	if (!g_variant_lookup(args, "house", "&s", &only) || only[0] == '\0')
		only = NULL;
	now = now_seconds(self);
	g_variant_builder_init(&selling, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&bidding, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&orders, G_VARIANT_TYPE("aa{sv}"));
	g_hash_table_iter_init(&iter, self->houses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		House *house;
		guint i;

		house = (House *)value;
		if (only != NULL && g_strcmp0(only, house->id) != 0)
			continue;
		for (i = 0; i < house->listings->len; i++) {
			Listing *listing;

			listing = (Listing *)g_ptr_array_index(house->listings, i);
			if (listing->pending)
				continue;
			if (g_strcmp0(listing->seller, account) == 0)
				g_variant_builder_add_value(&selling, listing_view(house, listing, account, now));
			else if (g_strcmp0(listing->bidder, account) == 0)
				g_variant_builder_add_value(&bidding, listing_view(house, listing, account, now));
		}
		/* the gaps unit: the player's standing buy orders */
		for (i = 0; i < house->orders->len; i++) {
			BuyOrder *order;

			order = (BuyOrder *)g_ptr_array_index(house->orders, i);
			if (!order->pending && g_strcmp0(order->buyer, account) == 0)
				g_variant_builder_add_value(&orders, order_view(house, order, account, now));
		}
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "selling", g_variant_builder_end(&selling));
	g_variant_dict_insert_value(&body, "bidding", g_variant_builder_end(&bidding));
	g_variant_dict_insert_value(&body, "orders", g_variant_builder_end(&orders));
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_MINE, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

static void
do_history(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	GVariantBuilder sales;
	GVariantBuilder buyers;
	GVariantDict body;
	const gchar *kind;
	GArray *list;
	gint64 low;
	gint64 high;
	gint64 sum;
	guint i;

	if (!g_variant_lookup(args, "kind", "&s", &kind) || strlen(kind) > 32) {
		refuse(self, account, request, LF_MARKET_ACTION_HISTORY, LF_MARKET_STATUS_INVALID, "no kind");
		return;
	}
	list = (GArray *)g_hash_table_lookup(house->history, kind);
	g_variant_builder_init(&sales, G_VARIANT_TYPE("a(xx)"));
	g_variant_builder_init(&buyers, G_VARIANT_TYPE_STRING_ARRAY);
	low = 0;
	high = 0;
	sum = 0;
	for (i = 0; list != NULL && i < list->len; i++) {
		Sale *sale;

		sale = &g_array_index(list, Sale, i);
		g_variant_builder_add(&sales, "(xx)", sale->price, sale->time);
		g_variant_builder_add(&buyers, "s", sale->buyer);
		if (i == 0 || sale->price < low)
			low = sale->price;
		if (sale->price > high)
			high = sale->price;
		/* prices are bounded far below G_MAXINT64 / HISTORY_PER_KIND */
		sum += sale->price;
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "kind", "s", kind);
	g_variant_dict_insert_value(&body, "sales", g_variant_builder_end(&sales));
	/* the gaps unit: who bought each sale ("" for a sale before buyers were kept) */
	g_variant_dict_insert_value(&body, "buyers", g_variant_builder_end(&buyers));
	g_variant_dict_insert(&body, "count", "u", (guint32)(list != NULL ? list->len : 0));
	g_variant_dict_insert(&body, "average", "x", list != NULL && list->len > 0 ? sum / (gint64)list->len : 0);
	g_variant_dict_insert(&body, "low", "x", low);
	g_variant_dict_insert(&body, "high", "x", high);
	send_reply(self, account, request, LF_MARKET_ACTION_HISTORY, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

static void
purse_reply(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	gint64          withdrawn
){
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	if (action == LF_MARKET_ACTION_WITHDRAW)
		g_variant_dict_insert(&body, "withdrawn", "x", withdrawn);
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static void
do_coins(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	LfMarketAction  action,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *intent = NULL;
	const gchar *given;
	gint64 coins;
	gboolean applied;
	gboolean ok;

	if (!g_variant_lookup(args, "intent", "&s", &given))
		given = NULL;
	intent = request_intent(given);
	if (intent == NULL || !g_variant_lookup(args, "coins", "x", &coins) || coins <= 0 ||
	    coins > LF_ONLINE_MAX_COINS) {
		refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "bad amount");
		return;
	}
	operation = action == LF_MARKET_ACTION_DEPOSIT ? deposit_operation(account, intent)
	                                               : withdraw_operation(account, intent);
	/* a request carried out before (its answer was lost) is answered
	 * again without claiming or releasing the gold a second time; the
	 * ledger checks that the repeat names the same amount */
	if (!lrg_mmo_market_has_operation(self->ledger, operation, &applied, &error)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	if (action == LF_MARKET_ACTION_DEPOSIT) {
		if (!applied && !lf_server_item_authority_claim_gold(self->authority, account, coins, &error)) {
			refuse(self, account, request, action, LF_MARKET_STATUS_PRICE, error->message);
			return;
		}
		ok = lrg_mmo_market_grant(self->ledger, account, "coins", coins, operation, &error);
		/* the purse did not take it: the claimed gold goes back */
		if (!ok && !applied)
			lf_server_item_authority_release_gold(self->authority, account, coins);
	} else {
		ok = lrg_mmo_market_revoke(self->ledger, account, "coins", coins, operation, &error);
		if (ok && !applied)
			lf_server_item_authority_release_gold(self->authority, account, coins);
	}
	if (!ok) {
		refuse(self, account, request, action, ledger_status(error),
		       action == LF_MARKET_ACTION_WITHDRAW && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		       ? "Your purse does not hold that much" : error->message);
		return;
	}
	purse_reply(self, account, request, action, coins);
}

static void
do_mailbox(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request
){
	g_autoptr(GPtrArray) entries = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder list;
	GVariantDict body;
	guint i;

	entries = lf_server_delivery_queue_list(self->deliveries, account, &error);
	if (entries == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_MAILBOX, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < entries->len; i++)
		g_variant_builder_add_value(&list, lf_server_delivery_to_variant(
			(LfServerDelivery *)g_ptr_array_index(entries, i), FALSE));
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "entries", g_variant_builder_end(&list));
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_MAILBOX, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

static void
do_collect(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	GVariant       *args
){
	g_autoptr(GPtrArray) entries = NULL;
	g_autoptr(LfServerDelivery) taken = NULL;
	g_autoptr(GError) error = NULL;
	LfServerDelivery *entry;
	GVariantDict body;
	g_autofree gchar *intent = NULL;
	const gchar *given;
	guint64 id;
	guint i;

	if (!g_variant_lookup(args, "intent", "&s", &given))
		given = NULL;
	intent = request_intent(given);
	if (intent == NULL || !g_variant_lookup(args, "entry", "t", &id)) {
		refuse(self, account, request, LF_MARKET_ACTION_COLLECT, LF_MARKET_STATUS_INVALID, "no entry");
		return;
	}
	entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
	entry = NULL;
	for (i = 0; entries != NULL && i < entries->len; i++) {
		if (lf_server_delivery_get_id((LfServerDelivery *)g_ptr_array_index(entries, i)) == id)
			entry = (LfServerDelivery *)g_ptr_array_index(entries, i);
	}
	if (entry == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_COLLECT, LF_MARKET_STATUS_NOT_FOUND,
		       "No such delivery");
		return;
	}
	if (!lf_server_delivery_is_collectable(entry)) {
		refuse(self, account, request, LF_MARKET_ACTION_COLLECT, LF_MARKET_STATUS_DENIED,
		       "A trade holds that item");
		return;
	}
	/* the item leaves the ledger first (once per intent), then the queue */
	if (lf_server_delivery_get_item(entry) != NULL) {
		g_autofree gchar *operation = NULL;
		g_autofree gchar *owner = NULL;
		const gchar *item_id;

		item_id = lf_market_item_get_id(lf_server_delivery_get_item(entry));
		operation = collect_operation(account, intent, item_id);
		owner = item_owner(self, item_id);
		/* burned but still queued: an earlier collect burned it and could
		 * not take the entry (it was refused, nothing reached the game) */
		if (g_strcmp0(owner, LRG_MMO_MARKET_OWNER_BURNED) == 0) {
			g_message("online market: %s collects %s, burned by an unfinished collect", account,
			          item_id);
		} else if (!lrg_mmo_market_burn_item(self->ledger, account, item_id, operation, &error)) {
			g_warning("online market: %s cannot collect %" G_GUINT64_FORMAT ": %s", account, id,
			          error->message);
			refuse(self, account, request, LF_MARKET_ACTION_COLLECT, ledger_status(error),
			       "That delivery cannot be collected");
			return;
		}
	}
	taken = lf_server_delivery_queue_take(self->deliveries, account, id, &error);
	if (taken == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_COLLECT, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	if (lf_server_delivery_get_item(taken) != NULL)
		lf_server_item_authority_release_item(self->authority, account, lf_server_delivery_get_item(taken));
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "entry", lf_server_delivery_to_variant(taken, TRUE));
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_COLLECT, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

/* ------------------------------------------------------------------ */
/* The gaps unit: buy order requests                                  */

/* "GROUP:INDEX" with two small non-negative numbers */
static gboolean
kind_ok(const gchar *kind)
{
	g_auto(GStrv) parts = NULL;
	guint i;

	if (kind == NULL || strlen(kind) > 32)
		return FALSE;
	parts = g_strsplit(kind, ":", -1);
	if (g_strv_length(parts) != 2)
		return FALSE;
	for (i = 0; i < 2; i++) {
		if (parts[i][0] == '\0' || strlen(parts[i]) > 5 || strspn(parts[i], "0123456789") != strlen(parts[i]))
			return FALSE;
	}
	return TRUE;
}

/* a listing's kind */
static const gchar *
listing_kind(Listing *listing)
{
	return lf_market_item_get_kind(listing->item);
}

/*
 * match_listings:
 * A new buy order first buys what the house already offers at or under
 * its unit price, cheapest first: bulk listings by the unit, auction
 * lots with a buy-out that fit the units still wanted.  Paid from the
 * buyer's purse at the seller's price.
 * Returns: the units bought
 */
static guint
match_listings(
	LfServerMarket *self,
	const gchar    *account,
	House          *house,
	const gchar    *kind,
	gint64          unit_price,
	guint           units
){
	g_autoptr(GPtrArray) lots = NULL;
	gint64 now;
	guint bought;
	guint i;

	/* the candidates by lot id (closing a lot reorders the listings) */
	lots = g_ptr_array_new_with_free_func(g_free);
	now = now_seconds(self);
	for (i = 0; i < house->listings->len; i++) {
		Listing *listing;
		gint64 per_unit;
		guint count;
		guint j;

		listing = (Listing *)g_ptr_array_index(house->listings, i);
		if (listing->pending || listing->expiry <= now || g_strcmp0(listing->seller, account) == 0 ||
		    g_strcmp0(listing_kind(listing), kind) != 0)
			continue;
		if (listing->units > 0) {
			per_unit = listing->minimum;
		} else {
			count = lf_market_item_get_units(listing->item);
			if (listing->buyout <= 0 || count > units || listing->buyout > unit_price * (gint64)count)
				continue;
			per_unit = listing->buyout / (gint64)count;
		}
		if (per_unit > unit_price)
			continue;
		/* cheapest first: insertion by the price of a unit */
		for (j = 0; j < lots->len; j++) {
			gint other;
			Listing *candidate;
			gint64 candidate_unit;

			other = find_listing(house, (const gchar *)g_ptr_array_index(lots, j));
			candidate = (Listing *)g_ptr_array_index(house->listings, (guint)other);
			candidate_unit = candidate->units > 0 ? candidate->minimum
			                 : candidate->buyout / (gint64)lf_market_item_get_units(candidate->item);
			if (per_unit < candidate_unit)
				break;
		}
		g_ptr_array_insert(lots, (gint)j, g_strdup(listing->lot));
	}

	bought = 0;
	for (i = 0; i < lots->len && bought < units; i++) {
		g_autoptr(GError) error = NULL;
		Listing *listing;
		gint index;

		index = find_listing(house, (const gchar *)g_ptr_array_index(lots, i));
		if (index < 0)
			continue;
		listing = (Listing *)g_ptr_array_index(house->listings, (guint)index);
		if (listing->units > 0) {
			guint count;

			count = MIN(listing->units, units - bought);
			if (stock_purchase(self, house, (guint)index, account, count, &error))
				bought += count;
			else
				g_message("online market: %s could not buy from %s: %s", account, listing->lot, error->message);
		} else {
			g_autofree gchar *operation = NULL;
			g_autofree gchar *what = NULL;
			g_autofree gchar *previous = NULL;
			gint64 previous_bid;
			guint count;

			count = lf_market_item_get_units(listing->item);
			if (count > units - bought)
				continue;
			previous = g_strdup(listing->bidder);
			previous_bid = listing->bid;
			what = g_strdup_printf("%s/%s/order", account, listing->lot);
			operation = fresh_operation(self, "buy", what);
			if (!lrg_mmo_market_lot_buyout(self->ledger, account, listing->lot, operation, &error)) {
				g_message("online market: %s could not buy %s: %s", account, listing->lot, error->message);
				continue;
			}
			if (previous[0] != '\0' && g_strcmp0(previous, account) != 0) {
				g_autofree gchar *text = NULL;

				text = g_strdup_printf("You were outbid on %s; your %" G_GINT64_FORMAT
				                       " gold is back in your purse",
				                       lf_market_item_get_name(listing->item), previous_bid);
				deliver(self, previous, LF_MARKET_DELIVERY_OUTBID, NULL, previous_bid, NULL, house->id, text);
				notify(self, previous, LF_MARKET_DELIVERY_OUTBID, text);
			}
			follow_lot(self, house, (guint)index);
			bought += count;
		}
	}
	return bought;
}

static void
do_order(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	g_autofree gchar *house_fee = NULL;
	GVariantDict body;
	const gchar *kind;
	const gchar *name;
	gint64 unit_price;
	guint32 units;
	guint32 duration;
	guint total;
	guint bought;
	guint cut;
	BuyOrder *order;
	gint index;

	if (!g_variant_lookup(args, "kind", "&s", &kind) || !kind_ok(kind) ||
	    !g_variant_lookup(args, "unit-price", "x", &unit_price) || !g_variant_lookup(args, "units", "u", &units) ||
	    !g_variant_lookup(args, "duration", "u", &duration) || duration > LF_MARKET_DURATION_LONG ||
	    units == 0 || units > LF_MARKET_MAX_ORDER_UNITS) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_INVALID, "bad buy order");
		return;
	}
	if (!g_variant_lookup(args, "name", "&s", &name) || g_utf8_strlen(name, -1) > 64 ||
	    !g_utf8_validate(name, -1, NULL))
		name = kind;
	if (unit_price <= 0 || unit_price > (gint64)lf_server_config_get_market_max_price(self->config)) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_PRICE,
		       "That price is out of bounds");
		return;
	}
	if (account_listings(self, account) >= lf_server_config_get_market_max_listings(self->config)) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_LIMIT,
		       "You have as many lots and orders as an auctioneer takes");
		return;
	}
	collectable_count(self, account, &total);
	if (total >= LF_SERVER_MAILBOX_MAX_ENTRIES) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_LIMIT,
		       "Collect your deliveries first");
		return;
	}
	if (lf_server_market_get_purse(self, account) < unit_price * (gint64)units) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_INSUFFICIENT,
		       "Your purse cannot hold the order's gold");
		return;
	}
	cut = house->region < 0 ? lf_server_config_get_market_realm_cut(self->config)
	                        : lf_server_config_get_market_cut(self->config);

	/* 1. what the house offers already */
	bought = match_listings(self, account, house, kind, unit_price, units);
	if (bought >= units) {
		id = g_strdup("");
		goto done;
	}
	/* 2. the rest stands: written pending, then escrowed in the ledger */
	id = take_id(self, &self->next_lot, "b", &error);
	if (id == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	order = g_new0(BuyOrder, 1);
	order->id = g_strdup(id);
	order->buyer = g_strdup(account);
	order->buyer_name = g_strdup(player_name(self, account));
	order->kind = g_strdup(kind);
	order->name = g_strdup(name);
	order->unit_price = unit_price;
	order->units = units - bought;
	order->cut = cut;
	order->created = now_seconds(self);
	order->expiry = order->created + lf_market_duration_get_seconds((LfMarketDuration)duration);
	order->pending = TRUE;
	g_ptr_array_add(house->orders, order);
	if (!write_house(self, house, &error)) {
		g_ptr_array_remove(house->orders, order);
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_FAILED,
		       "The auctioneer could not write the order down");
		return;
	}
	house_fee = house_account(house->id);
	if (!lrg_mmo_market_buy_order_create(self->ledger, account, id, house_fee, unit_price, order->units, cut,
	                                     lf_market_duration_get_seconds((LfMarketDuration)duration), &error)) {
		g_message("online market: buy order %s for %s refused: %s", id, account, error->message);
		index = find_order(house, id);
		if (index >= 0)
			g_ptr_array_remove_index(house->orders, (guint)index);
		store_house(self, house);
		refuse(self, account, request, LF_MARKET_ACTION_ORDER, ledger_status(error),
		       g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		       ? "Your purse cannot hold the order's gold" : error->message);
		return;
	}
	order->pending = FALSE;
	store_house(self, house);

done:
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "order", "s", id);
	g_variant_dict_insert(&body, "house", "s", house->id);
	g_variant_dict_insert(&body, "bought", "u", (guint32)bought);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_ORDER, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static void
do_order_cancel(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	GVariantDict body;
	const gchar *given;
	BuyOrder *order;
	gint index;

	if (!g_variant_lookup(args, "order", "&s", &given) || (index = find_order(house, given)) < 0) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER_CANCEL, LF_MARKET_STATUS_NOT_FOUND,
		       "That order is gone");
		return;
	}
	order = (BuyOrder *)g_ptr_array_index(house->orders, (guint)index);
	if (g_strcmp0(order->buyer, account) != 0 || order->pending) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER_CANCEL, LF_MARKET_STATUS_DENIED,
		       "That order is not yours");
		return;
	}
	id = g_strdup(order->id);
	if (!lrg_mmo_market_buy_order_cancel(self->ledger, account, id, &error)) {
		refuse(self, account, request, LF_MARKET_ACTION_ORDER_CANCEL, ledger_status(error), error->message);
		return;
	}
	follow_order(self, house, (guint)index);
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "order", "s", id);
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_ORDER_CANCEL, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

/* a sale into a chosen buy order: the item's units must fit it */
static void
do_fill(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *intent = NULL;
	const gchar *given;
	const gchar *id;
	const gchar *name;
	const gchar *slot;
	BuyOrder *order;
	guint total;
	gint index;

	if (!g_variant_lookup(args, "intent", "&s", &given))
		given = NULL;
	intent = request_intent(given);
	state = g_variant_lookup_value(args, "item", G_VARIANT_TYPE_VARDICT);
	if (!g_variant_lookup(args, "name", "&s", &name))
		name = NULL;
	if (!g_variant_lookup(args, "slot", "&s", &slot))
		slot = NULL;
	if (intent == NULL || state == NULL || !g_variant_lookup(args, "order", "&s", &id)) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_INVALID, "bad sale");
		return;
	}
	index = find_order(house, id);
	if (index < 0) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_NOT_FOUND, "That order is gone");
		return;
	}
	order = (BuyOrder *)g_ptr_array_index(house->orders, (guint)index);
	if (order->pending || order->expiry <= now_seconds(self) || order->bought >= order->units) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_DENIED, "That order is closed");
		return;
	}
	if (g_strcmp0(order->buyer, account) == 0) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_DENIED,
		       "You cannot sell into your own order");
		return;
	}
	collectable_count(self, account, &total);
	if (total >= LF_SERVER_MAILBOX_MAX_ENTRIES) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_LIMIT,
		       "Collect your deliveries first");
		return;
	}
	item = lf_server_item_authority_claim_item(self->authority, account, state, name, slot, &error);
	if (item == NULL) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_ITEM, error->message);
		return;
	}
	if (g_strcmp0(lf_market_item_get_kind(item), order->kind) != 0) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_ITEM,
		       "That is not what the order wants");
		return;
	}
	if (lf_market_item_get_units(item) > order->units - order->bought) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_LIMIT,
		       "The order wants fewer than that");
		return;
	}
	if (!price_ok(self, order->unit_price, lf_market_item_get_value(item))) {
		refuse(self, account, request, LF_MARKET_ACTION_FILL, LF_MARKET_STATUS_PRICE,
		       "That order's price is out of bounds for this item");
		return;
	}
	sell_whole_to_order(self, account, request, LF_MARKET_ACTION_FILL, house, order, item, intent);
}

static gint
compare_orders(
	gconstpointer a,
	gconstpointer b
){
	BuyOrder *left;
	BuyOrder *right;

	left = *(BuyOrder **)a;
	right = *(BuyOrder **)b;
	if (left->unit_price != right->unit_price)
		return left->unit_price > right->unit_price ? -1 : 1;
	return g_strcmp0(left->id, right->id);
}

static void
do_orders(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	House          *house,
	GVariant       *args
){
	g_autoptr(GPtrArray) shown = NULL;
	GVariantBuilder list;
	GVariantDict body;
	const gchar *kind;
	guint32 page;
	guint pages;
	gint64 now;
	guint i;

	if (!g_variant_lookup(args, "kind", "&s", &kind) || kind[0] == '\0')
		kind = NULL;
	if (!g_variant_lookup(args, "page", "u", &page))
		page = 0;
	now = now_seconds(self);
	shown = g_ptr_array_new();
	for (i = 0; i < house->orders->len; i++) {
		BuyOrder *order;

		order = (BuyOrder *)g_ptr_array_index(house->orders, i);
		if (!order->pending && order->expiry > now && order->bought < order->units &&
		    (kind == NULL || g_strcmp0(kind, order->kind) == 0))
			g_ptr_array_add(shown, order);
	}
	g_ptr_array_sort(shown, compare_orders);
	pages = MAX((shown->len + LF_MARKET_MAX_PAGE_SIZE - 1) / LF_MARKET_MAX_PAGE_SIZE, 1u);
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = page * LF_MARKET_MAX_PAGE_SIZE; i < shown->len && i < (page + 1) * LF_MARKET_MAX_PAGE_SIZE; i++)
		g_variant_builder_add_value(&list, order_view(house, (BuyOrder *)g_ptr_array_index(shown, i), account,
		                                              now));
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "orders", g_variant_builder_end(&list));
	g_variant_dict_insert(&body, "total", "u", (guint32)shown->len);
	g_variant_dict_insert(&body, "pages", "u", (guint32)pages);
	g_variant_dict_insert(&body, "page", "u", page);
	send_reply(self, account, request, LF_MARKET_ACTION_ORDERS, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* the most pending requests one RESOLVE names */
#define RESOLVE_MAX_PENDING (64)

/* an applied collect resolved: the item from the ledger's tombstone (its
 * metadata is the item record), and its entry taken if a crash left it;
 * returns a full reference, NULL when the item cannot be read */
static GVariant *
resolve_collect(
	LfServerMarket *self,
	const gchar    *account,
	const gchar    *item_id
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) metadata = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict entry;
	const gchar *owner;
	guint64 queued;

	record = lrg_mmo_market_get_item(self->ledger, item_id, &error);
	if (record == NULL)
		return NULL;
	g_variant_get(record, "(&s&s@ay)", &owner, NULL, &metadata);
	if (g_strcmp0(owner, LRG_MMO_MARKET_OWNER_BURNED) != 0)
		return NULL;
	value = g_variant_ref_sink(g_variant_new_from_data(G_VARIANT_TYPE_VARDICT,
		g_variant_get_data(metadata), g_variant_get_size(metadata), FALSE,
		(GDestroyNotify)g_variant_unref, g_variant_ref(metadata)));
	item = lf_market_item_new_from_variant(value, &error);
	if (item == NULL) {
		g_warning("online market: the record of %s does not read: %s", item_id, error->message);
		return NULL;
	}
	/* a crash between the burn and the take left the entry: it goes now,
	 * and the authority releases the item now; otherwise the collect
	 * released it already and the answer only repeats what it handed
	 * over (the server's own goods move once either way) */
	queued = queued_entry(self, account, item_id);
	if (queued != 0) {
		g_autoptr(LfServerDelivery) taken = NULL;

		taken = lf_server_delivery_queue_take(self->deliveries, account, queued, NULL);
		if (taken != NULL)
			lf_server_item_authority_release_item(self->authority, account, item);
	}
	g_variant_dict_init(&entry, NULL);
	g_variant_dict_insert_value(&entry, "item", lf_market_item_to_variant(item));
	g_variant_dict_insert(&entry, "name", "s", lf_market_item_get_name(item));
	g_variant_dict_insert(&entry, "note", "s", "");
	return g_variant_ref_sink(g_variant_dict_end(&entry));
}

/*
 * do_resolve:
 * A client back after a lost connection names the goods-moving requests
 * it had no answer to.  One seat per account means the old connection is
 * gone and every message it delivered was handled, so what was not
 * carried out by now never will be.  Each request is looked up where its
 * intent left a trace: a listed or offered item's market id, the
 * deposit's or withdrawal's ledger operation, a collect's burn.
 */
static void
do_resolve(
	LfServerMarket *self,
	const gchar    *account,
	guint64         request,
	GVariant       *args
){
	g_autoptr(GVariant) pending = NULL;
	GVariantBuilder resolved;
	GVariantDict body;
	GVariantIter iter;
	guint32 action;
	const gchar *intent;
	const gchar *item_id;

	pending = g_variant_lookup_value(args, "pending", G_VARIANT_TYPE("a(uss)"));
	if (pending == NULL || g_variant_n_children(pending) > RESOLVE_MAX_PENDING) {
		refuse(self, account, request, LF_MARKET_ACTION_RESOLVE, LF_MARKET_STATUS_INVALID,
		       "bad resolution");
		return;
	}
	g_variant_builder_init(&resolved, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, pending);
	while (g_variant_iter_next(&iter, "(u&s&s)", &action, &intent, &item_id)) {
		g_autoptr(GError) error = NULL;
		g_autoptr(GVariant) collected = NULL;
		g_autofree gchar *operation = NULL;
		GVariantDict outcome;
		gboolean applied;

		applied = FALSE;
		if (!lf_online_account_is_valid(intent))
			continue;
		switch ((LfMarketAction)action) {
		case LF_MARKET_ACTION_SELL: {
			g_autofree gchar *id = NULL;
			g_autoptr(GVariant) record = NULL;

			/* listed or offered: the item exists in the ledger */
			id = intent_item_id(account, intent);
			record = lrg_mmo_market_get_item(self->ledger, id, NULL);
			applied = record != NULL;
			break;
		}
		case LF_MARKET_ACTION_DEPOSIT:
		case LF_MARKET_ACTION_WITHDRAW:
			operation = action == LF_MARKET_ACTION_DEPOSIT ? deposit_operation(account, intent)
			                                               : withdraw_operation(account, intent);
			if (!lrg_mmo_market_has_operation(self->ledger, operation, &applied, &error)) {
				refuse(self, account, request, LF_MARKET_ACTION_RESOLVE, LF_MARKET_STATUS_FAILED,
				       error->message);
				return;
			}
			break;
		case LF_MARKET_ACTION_COLLECT:
			if (item_id[0] == '\0') {
				/* a coin notice: nothing reached or left the game */
				break;
			}
			operation = collect_operation(account, intent, item_id);
			if (!lrg_mmo_market_has_operation(self->ledger, operation, &applied, &error)) {
				refuse(self, account, request, LF_MARKET_ACTION_RESOLVE, LF_MARKET_STATUS_FAILED,
				       error->message);
				return;
			}
			if (applied) {
				collected = resolve_collect(self, account, item_id);
				applied = collected != NULL;
			}
			break;
		default:
			continue;
		}
		g_variant_dict_init(&outcome, NULL);
		g_variant_dict_insert(&outcome, "action", "u", action);
		g_variant_dict_insert(&outcome, "intent", "s", intent);
		g_variant_dict_insert(&outcome, "applied", "b", applied);
		if (collected != NULL)
			g_variant_dict_insert_value(&outcome, "entry", collected);
		g_variant_builder_add_value(&resolved, g_variant_dict_end(&outcome));
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "resolved", g_variant_builder_end(&resolved));
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self, account), 0));
	send_reply(self, account, request, LF_MARKET_ACTION_RESOLVE, LF_MARKET_STATUS_OK,
	           g_variant_dict_end(&body));
}

/* the per-player token bucket of trade and market messages */
static gboolean
take_token(
	LfServerMarket *self,
	const gchar    *account
){
	Bucket *bucket;
	gint64 now;
	gdouble burst;

	burst = (gdouble)lf_server_config_get_market_burst(self->config);
	now = g_get_monotonic_time();
	bucket = (Bucket *)g_hash_table_lookup(self->buckets, account);
	if (bucket == NULL) {
		bucket = g_new0(Bucket, 1);
		bucket->tokens = burst;
		bucket->last_us = now;
		g_hash_table_replace(self->buckets, g_strdup(account), bucket);
	}
	bucket->tokens = MIN(burst, bucket->tokens + (gdouble)(now - bucket->last_us) / G_USEC_PER_SEC *
	                                             lf_server_config_get_market_rate(self->config));
	bucket->last_us = now;
	if (bucket->tokens < 1.0)
		return FALSE;
	bucket->tokens -= 1.0;
	return TRUE;
}

void
lf_server_market_handle(
	LfServerMarket *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
){
	g_autoptr(GVariant) args = NULL;
	guint64 request;
	guint32 action;
	const gchar *house_id;
	House *house;

	g_return_if_fail(LF_IS_SERVER_MARKET(self));
	g_return_if_fail(account != NULL && payload != NULL);

	if (opcode == LF_ONLINE_OPCODE_TRADE) {
		if (!lf_server_config_get_market(self->config) || lf_server_is_player_guest(self->server, account)) {
			send_trade_refusal(self, account, "Trading is closed to you on this realm");
			return;
		}
		if (!take_token(self, account)) {
			send_trade_refusal(self, account, "Slow down");
			return;
		}
		handle_trade(self, account, payload);
		return;
	}
	if (opcode != LF_ONLINE_OPCODE_MARKET)
		return;

	g_variant_get(payload, "(tu@a{sv})", &request, &action, &args);
	if (!lf_server_config_get_market(self->config)) {
		refuse(self, account, request, (LfMarketAction)action, LF_MARKET_STATUS_CLOSED,
		       "This realm has no auction houses");
		return;
	}
	if (lf_server_is_player_guest(self->server, account)) {
		refuse(self, account, request, (LfMarketAction)action, LF_MARKET_STATUS_CLOSED,
		       "Guests cannot use the auction houses; register an account");
		return;
	}
	if (!take_token(self, account)) {
		refuse(self, account, request, (LfMarketAction)action, LF_MARKET_STATUS_RATE_LIMITED,
		       "Slow down");
		return;
	}

	/* the actions on one house name it */
	house = NULL;
	switch ((LfMarketAction)action) {
	case LF_MARKET_ACTION_BROWSE:
	case LF_MARKET_ACTION_SELL:
	case LF_MARKET_ACTION_BID:
	case LF_MARKET_ACTION_BUYOUT:
	case LF_MARKET_ACTION_CANCEL:
	case LF_MARKET_ACTION_HISTORY:
	case LF_MARKET_ACTION_ORDER:
	case LF_MARKET_ACTION_ORDER_CANCEL:
	case LF_MARKET_ACTION_FILL:
	case LF_MARKET_ACTION_ORDERS:
		if (!g_variant_lookup(args, "house", "&s", &house_id) ||
		    (house = find_house(self, house_id)) == NULL) {
			refuse(self, account, request, (LfMarketAction)action, LF_MARKET_STATUS_NOT_FOUND,
			       "No such auction house");
			return;
		}
		break;
	default:
		break;
	}

	switch ((LfMarketAction)action) {
	case LF_MARKET_ACTION_BROWSE:
		do_browse(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_SELL:
		do_sell(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_BID:
	case LF_MARKET_ACTION_BUYOUT:
		do_bid(self, account, request, (LfMarketAction)action, house, args);
		break;
	case LF_MARKET_ACTION_CANCEL:
		do_cancel(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_MINE:
		do_mine(self, account, request, args);
		break;
	case LF_MARKET_ACTION_HISTORY:
		do_history(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_PURSE:
		purse_reply(self, account, request, LF_MARKET_ACTION_PURSE, 0);
		break;
	case LF_MARKET_ACTION_DEPOSIT:
	case LF_MARKET_ACTION_WITHDRAW:
		do_coins(self, account, request, (LfMarketAction)action, args);
		break;
	case LF_MARKET_ACTION_MAILBOX:
		do_mailbox(self, account, request);
		break;
	case LF_MARKET_ACTION_COLLECT:
		do_collect(self, account, request, args);
		break;
	case LF_MARKET_ACTION_RESOLVE:
		do_resolve(self, account, request, args);
		break;
	case LF_MARKET_ACTION_ORDER:
		do_order(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_ORDER_CANCEL:
		do_order_cancel(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_FILL:
		do_fill(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_ORDERS:
		do_orders(self, account, request, house, args);
		break;
	case LF_MARKET_ACTION_NOTIFY:
	default:
		refuse(self, account, request, (LfMarketAction)action, LF_MARKET_STATUS_INVALID,
		       "unknown request");
		break;
	}
}

/* ------------------------------------------------------------------ */
/* Players coming and going                                           */

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display_name,
	gpointer     user_data
){
	LfServerMarket *self;
	g_autofree gchar *text = NULL;
	guint count;

	(void)server;
	(void)display_name;
	self = LF_SERVER_MARKET(user_data);
	if (!lf_server_config_get_market(self->config) || lf_server_is_player_guest(self->server, account))
		return;
	count = collectable_count(self, account, NULL);
	if (count == 0)
		return;
	text = g_strdup_printf("%u %s wait%s for you at the auctioneer", count,
	                       count == 1 ? "delivery" : "deliveries", count == 1 ? "s" : "");
	notify(self, account, LF_MARKET_DELIVERY_RETURNED, text);
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerMarket *self;
	Trade *trade;

	(void)server;
	self = LF_SERVER_MARKET(user_data);
	g_hash_table_remove(self->buckets, account);
	trade = (Trade *)g_hash_table_lookup(self->trade_of, account);
	if (trade != NULL) {
		g_autofree gchar *text = NULL;
		guint side;

		side = g_strcmp0(trade->account[1], account) == 0 ? 1 : 0;
		text = g_strdup_printf("%s left; the trade is off and every item went back", trade->name[side]);
		cancel_trade(self, trade, text);
	}
}

/* ------------------------------------------------------------------ */
/* Start: load and reconcile                                          */

static void
reconcile_houses(LfServerMarket *self)
{
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->houses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		House *house;
		gboolean changed;
		guint i;

		house = (House *)value;
		changed = FALSE;
		/* the gaps unit: fills a crash cut, finished (the buyer has the
		 * item) or returned (it never moved) */
		while (house->fills->len > 0) {
			g_autofree gchar *owner = NULL;
			Fill *fill;

			fill = (Fill *)g_ptr_array_index(house->fills, 0);
			owner = item_owner(self, lf_market_item_get_id(fill->item));
			g_message("online market: finishing the fill of %s into %s", lf_market_item_get_id(fill->item),
			          fill->order);
			if (g_strcmp0(owner, fill->buyer) == 0)
				finish_fill(self, house, 0);
			else
				return_fill(self, house, 0, "The buy order did not take it");
		}
		i = 0;
		while (i < house->listings->len) {
			Listing *listing;
			g_autoptr(GVariant) lot = NULL;
			g_autoptr(GError) error = NULL;

			listing = (Listing *)g_ptr_array_index(house->listings, i);
			lot = listing->units > 0 ? lrg_mmo_market_stock_inspect(self->ledger, listing->lot, &error)
			                         : lrg_mmo_market_lot_inspect(self->ledger, listing->lot, &error);
			if (listing->pending && lot == NULL) {
				/* written, never opened: the item (if minted) goes back */
				g_message("online market: lot %s never opened; returning its item", listing->lot);
				deliver_item(self, listing->seller, LF_MARKET_DELIVERY_RETURNED, listing->item, 0,
				             NULL, house->id, "The auctioneer could not list it");
				g_ptr_array_remove_index(house->listings, i);
				changed = TRUE;
				continue;
			}
			if (lot == NULL) {
				g_warning("online market: lot %s: %s", listing->lot, error->message);
				i++;
				continue;
			}
			if (listing->pending) {
				listing->pending = FALSE;
				changed = TRUE;
			}
			if (follow_lot(self, house, i))
				continue;
			i++;
		}
		/* the gaps unit: buy orders written but never escrowed go; the
		 * others follow the ledger */
		i = 0;
		while (i < house->orders->len) {
			BuyOrder *order;
			g_autoptr(GVariant) record = NULL;

			order = (BuyOrder *)g_ptr_array_index(house->orders, i);
			record = lrg_mmo_market_buy_order_inspect(self->ledger, order->id, NULL);
			if (record == NULL) {
				if (order->pending) {
					g_message("online market: buy order %s never opened", order->id);
					g_ptr_array_remove_index(house->orders, i);
					changed = TRUE;
					continue;
				}
				i++;
				continue;
			}
			if (order->pending) {
				order->pending = FALSE;
				changed = TRUE;
			}
			if (follow_order(self, house, i))
				continue;
			i++;
		}
		if (changed)
			store_house(self, house);
	}
}

static void
reconcile_escrow(LfServerMarket *self)
{
	g_autoptr(GPtrArray) accounts = NULL;
	GHashTableIter iter;
	gpointer key;
	guint a;

	accounts = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->escrow);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(accounts, g_strdup((const gchar *)key));
	for (a = 0; a < accounts->len; a++) {
		const gchar *account;
		g_autoptr(GPtrArray) entries = NULL;
		guint i;

		account = (const gchar *)g_ptr_array_index(accounts, a);
		entries = lf_server_delivery_queue_list(self->deliveries, account, NULL);
		for (i = 0; entries != NULL && i < entries->len; i++) {
			LfServerDelivery *entry;
			g_autofree gchar *owner = NULL;

			entry = (LfServerDelivery *)g_ptr_array_index(entries, i);
			if (lf_server_delivery_get_kind(entry) != LF_MARKET_DELIVERY_ESCROW ||
			    lf_server_delivery_get_item(entry) == NULL)
				continue;
			owner = item_owner(self, lf_market_item_get_id(lf_server_delivery_get_item(entry)));
			if (owner != NULL && g_strcmp0(owner, account) != 0 && lf_online_account_is_valid(owner)) {
				g_autoptr(LfServerDelivery) taken = NULL;

				/* the exchange committed before the process ended: the
				 * receiver's entry (once), then the escrow entry goes */
				deliver_item(self, owner, LF_MARKET_DELIVERY_TRADE, lf_server_delivery_get_item(entry),
				             0, account, "", "Received in a trade");
				taken = lf_server_delivery_queue_take(self->deliveries, account,
				                                      lf_server_delivery_get_id(entry), NULL);
			} else {
				lf_server_delivery_set_kind(entry, LF_MARKET_DELIVERY_RETURNED);
				lf_server_delivery_set_trade(entry, 0);
				lf_server_delivery_queue_update(self->deliveries, account, entry, NULL);
			}
		}
		g_message("online market: returned the trade escrow of %s", account);
	}
	if (accounts->len > 0) {
		g_autoptr(GError) error = NULL;

		g_hash_table_remove_all(self->escrow);
		if (!save_counters(self, &error))
			g_warning("online market: cannot clear the escrow index: %s", error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_market_dispose(GObject *object)
{
	LfServerMarket *self;

	self = LF_SERVER_MARKET(object);
	if (self->ledger != NULL)
		lrg_mmo_market_set_clock(self->ledger, NULL, NULL, NULL);
	if (self->clock_notify != NULL)
		self->clock_notify(self->clock_data);
	self->clock = NULL;
	self->clock_notify = NULL;
	self->clock_data = NULL;
	g_clear_object(&self->ledger);
	g_clear_object(&self->authority);
	g_clear_object(&self->deliveries);
	g_clear_object(&self->store);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_server_market_parent_class)->dispose(object);
}

static void
lf_server_market_finalize(GObject *object)
{
	LfServerMarket *self;

	self = LF_SERVER_MARKET(object);
	g_clear_pointer(&self->trade_of, g_hash_table_unref);
	g_clear_pointer(&self->trades, g_hash_table_unref);
	g_clear_pointer(&self->houses, g_hash_table_unref);
	g_clear_pointer(&self->escrow, g_hash_table_unref);
	g_clear_pointer(&self->buckets, g_hash_table_unref);
	g_free(self->nonce);
	G_OBJECT_CLASS(lf_server_market_parent_class)->finalize(object);
}

static void
lf_server_market_class_init(LfServerMarketClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_market_dispose;
	object_class->finalize = lf_server_market_finalize;
}

static void
lf_server_market_init(LfServerMarket *self)
{
	self->next_lot = 1;
	self->next_item = 1;
	self->next_trade = 1;
	self->escrow = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->houses = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, house_free);
	self->trades = g_hash_table_new_full(g_int64_hash, g_int64_equal, NULL, trade_free);
	self->trade_of = g_hash_table_new(g_str_hash, g_str_equal);
	self->buckets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->nonce = g_uuid_string_random();
}

LfServerMarket *
lf_server_market_new(
	LfServer               *server,
	LfServerStore          *store,
	LfServerConfig         *config,
	LfServerItemAuthority  *authority,
	LfServerDeliveryQueue  *deliveries,
	GError                **error
){
	g_autoptr(LfServerMarket) self = NULL;
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GVariant) escrow = NULL;
	gint region;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	g_return_val_if_fail(LF_IS_SERVER_STORE(store), NULL);
	g_return_val_if_fail(LF_IS_SERVER_CONFIG(config), NULL);

	self = (LfServerMarket *)g_object_new(LF_TYPE_SERVER_MARKET, NULL);
	self->server = server;
	self->store = (LfServerStore *)g_object_ref(store);
	self->config = (LfServerConfig *)g_object_ref(config);
	self->ledger = lrg_mmo_market_new(LRG_MMO_STORE(lf_server_store_get_backend(store)));
	lrg_mmo_market_set_clock(self->ledger, ledger_clock, self, NULL);
	self->authority = authority != NULL
	                  ? (LfServerItemAuthority *)g_object_ref(authority)
	                  : LF_SERVER_ITEM_AUTHORITY(lf_server_item_rules_new(NULL,
	                        (gint64)lf_server_config_get_market_max_deposit_gold(config)));
	self->deliveries = deliveries != NULL
	                   ? (LfServerDeliveryQueue *)g_object_ref(deliveries)
	                   : LF_SERVER_DELIVERY_QUEUE(lf_server_mailbox_new(store));

	/* the counters and the escrow index, from the realm's market section */
	market = lf_server_store_load_realm_section(store, "market", NULL);
	if (market != NULL) {
		(void)g_variant_lookup(market, "next-lot", "t", &self->next_lot);
		(void)g_variant_lookup(market, "next-item", "t", &self->next_item);
		(void)g_variant_lookup(market, "next-trade", "t", &self->next_trade);
		escrow = g_variant_lookup_value(market, "escrow", G_VARIANT_TYPE_STRING_ARRAY);
		if (escrow != NULL) {
			GVariantIter iter;
			const gchar *account;

			g_variant_iter_init(&iter, escrow);
			while (g_variant_iter_next(&iter, "&s", &account)) {
				if (lf_online_account_is_valid(account))
					g_hash_table_add(self->escrow, g_strdup(account));
			}
		}
	}
	if (self->next_lot == 0)
		self->next_lot = 1;
	if (self->next_item == 0)
		self->next_item = 1;
	if (self->next_trade == 0)
		self->next_trade = 1;

	/* every house: the realm's and one per region */
	if (!load_house(self, LF_MARKET_REALM_HOUSE, -1, error))
		return NULL;
	for (region = 0; region < LF_MARKET_MAX_REGIONS; region++) {
		g_autofree gchar *id = lf_market_house_for_region(region);

		if (!load_house(self, id, region, error))
			return NULL;
	}
	reconcile_houses(self);
	reconcile_escrow(self);

	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self,
	                        (GConnectFlags)0);
	return g_steal_pointer(&self);
}

void
lf_server_market_set_authority(
	LfServerMarket        *self,
	LfServerItemAuthority *authority
){
	g_return_if_fail(LF_IS_SERVER_MARKET(self));
	g_return_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(authority));

	g_set_object(&self->authority, authority);
}

LfServerItemAuthority *
lf_server_market_get_authority(LfServerMarket *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), NULL);
	return self->authority;
}

LfServerDeliveryQueue *
lf_server_market_get_deliveries(LfServerMarket *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), NULL);
	return self->deliveries;
}

void
lf_server_market_set_clock(
	LfServerMarket      *self,
	LfServerMarketClock  clock,
	gpointer             user_data,
	GDestroyNotify       notify
){
	g_return_if_fail(LF_IS_SERVER_MARKET(self));

	if (self->clock_notify != NULL)
		self->clock_notify(self->clock_data);
	self->clock = clock;
	self->clock_data = user_data;
	self->clock_notify = notify;
	self->last_sweep = 0;
}

gint64
lf_server_market_now(LfServerMarket *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), 0);
	return now_seconds(self);
}

guint64
lf_server_market_deliver_award(
	LfServerMarket        *self,
	const gchar           *account,
	GVariant              *state,
	const gchar           *name,
	LfMarketDeliveryKind   kind,
	const gchar           *note,
	GError               **error
){
	g_autoptr(LfMarketItem) item = NULL;
	g_autofree gchar *intent = NULL;
	LfServerItemAuthority *rules;
	guint64 entry;

	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), 0);
	g_return_val_if_fail(state != NULL, 0);

	if (account == NULL || !lf_online_account_is_valid(account) || g_str_has_prefix(account, "guest-") ||
	    lf_server_account_is_bot(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no mailbox", account);
		return 0;
	}
	/* the rules alone check the item: it comes from the realm, not from
	 * the account's realm character (the character authority would take
	 * it from there) */
	rules = LF_IS_SERVER_CHARACTER_AUTHORITY(self->authority)
	        ? lf_server_character_authority_get_rules(LF_SERVER_CHARACTER_AUTHORITY(self->authority))
	        : self->authority;
	item = lf_server_item_authority_claim_item(rules, account, state, name, "none", error);
	if (item == NULL)
		return 0;
	intent = g_uuid_string_random();
	if (!mint(self, item, account, intent, error))
		return 0;
	entry = deliver_item(self, account, kind, item, 0, NULL, "", note != NULL ? note : "");
	if (entry == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the mailbox of %s did not take %s", account,
		            lf_market_item_get_id(item));
		return 0;
	}
	notify(self, account, kind, note != NULL ? note : "");
	return entry;
}

gint64
lf_server_market_get_house_balance(
	LfServerMarket *self,
	const gchar    *house
){
	g_autofree gchar *account = NULL;

	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), -1);
	account = house_account(house);
	return lrg_mmo_market_get_balance(self->ledger, account, "coins", NULL);
}

guint
lf_server_market_get_listing_count(
	LfServerMarket *self,
	const gchar    *house
){
	GHashTableIter iter;
	gpointer value;
	guint count;

	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), 0);

	count = 0;
	g_hash_table_iter_init(&iter, self->houses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		House *found;

		found = (House *)value;
		if (house == NULL || g_strcmp0(house, found->id) == 0)
			count += found->listings->len;
	}
	return count;
}

guint
lf_server_market_get_trade_count(LfServerMarket *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MARKET(self), 0);
	return g_hash_table_size(self->trades);
}
