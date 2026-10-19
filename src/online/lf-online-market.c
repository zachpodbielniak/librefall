/*
 * lf-online-market.c - player trade and the auction houses on the
 * client: the shared enums and the client's market model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  The client never decides: it sends, remembers what
 * the server last said (trade, purse, mailbox) and tells its listeners.
 * Request ids start at the wall clock in microseconds, so ids from an
 * earlier session never repeat (the server derives its durable
 * operation ids from them: a retried request is the same intent, a new
 * one never collides with an old one).
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfTradeAction, lf_trade_action,
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_INVITE, "invite"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_ACCEPT, "accept"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_DECLINE, "decline"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_OFFER_ITEM, "offer-item"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_REMOVE_ITEM, "remove-item"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_SET_GOLD, "set-gold"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_CONFIRM, "confirm"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_ACTION_CANCEL, "cancel"))

G_DEFINE_ENUM_TYPE(LfTradeState, lf_trade_state,
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_INVITING, "inviting"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_INVITED, "invited"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_OPEN, "open"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_DONE, "done"),
	G_DEFINE_ENUM_VALUE(LF_TRADE_STATE_CANCELLED, "cancelled"))

G_DEFINE_ENUM_TYPE(LfMarketAction, lf_market_action,
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_BROWSE, "browse"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_SELL, "sell"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_BID, "bid"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_BUYOUT, "buyout"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_CANCEL, "cancel"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_MINE, "mine"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_HISTORY, "history"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_PURSE, "purse"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_DEPOSIT, "deposit"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_WITHDRAW, "withdraw"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_MAILBOX, "mailbox"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_COLLECT, "collect"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_NOTIFY, "notify"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_RESOLVE, "resolve"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_ORDER, "order"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_ORDER_CANCEL, "order-cancel"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_FILL, "fill"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_ACTION_ORDERS, "orders"))

G_DEFINE_ENUM_TYPE(LfMarketStatus, lf_market_status,
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_OK, "ok"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_INVALID, "invalid"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_NOT_FOUND, "not-found"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_DENIED, "denied"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_INSUFFICIENT, "insufficient"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_LIMIT, "limit"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_RATE_LIMITED, "rate-limited"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_PRICE, "price"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_CLOSED, "closed"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_STATUS_FAILED, "failed"))

G_DEFINE_ENUM_TYPE(LfMarketSort, lf_market_sort,
	G_DEFINE_ENUM_VALUE(LF_MARKET_SORT_PRICE, "price"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_SORT_BUYOUT, "buyout"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_SORT_TIME_LEFT, "time-left"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_SORT_NAME, "name"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_SORT_TIER, "tier"))

G_DEFINE_ENUM_TYPE(LfMarketDuration, lf_market_duration,
	G_DEFINE_ENUM_VALUE(LF_MARKET_DURATION_SHORT, "short"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DURATION_MEDIUM, "medium"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DURATION_LONG, "long"))

G_DEFINE_ENUM_TYPE(LfMarketDeliveryKind, lf_market_delivery_kind,
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_SOLD, "sold"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_WON, "won"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_RETURNED, "returned"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_OUTBID, "outbid"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_TRADE, "trade"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_ESCROW, "escrow"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_CRAFTED, "crafted"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_BOUGHT, "bought"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_ORDER_CLOSED, "order-closed"),
	G_DEFINE_ENUM_VALUE(LF_MARKET_DELIVERY_LOOT, "loot"))

guint
lf_market_duration_get_seconds(LfMarketDuration duration)
{
	switch (duration) {
	case LF_MARKET_DURATION_SHORT:
		return 12 * 3600;
	case LF_MARKET_DURATION_MEDIUM:
		return 24 * 3600;
	case LF_MARKET_DURATION_LONG:
		return 48 * 3600;
	default:
		return 0;
	}
}

guint
lf_market_duration_get_deposit_factor(LfMarketDuration duration)
{
	switch (duration) {
	case LF_MARKET_DURATION_SHORT:
		return 1;
	case LF_MARKET_DURATION_MEDIUM:
		return 2;
	case LF_MARKET_DURATION_LONG:
		return 4;
	default:
		return 0;
	}
}

gboolean
lf_market_house_is_valid(
	const gchar *house,
	gint        *region
){
	const gchar *digits;
	guint64 value;
	gchar *end;

	if (region != NULL)
		*region = -1;
	if (house == NULL)
		return FALSE;
	if (g_strcmp0(house, LF_MARKET_REALM_HOUSE) == 0)
		return TRUE;
	if (!g_str_has_prefix(house, "region-"))
		return FALSE;
	digits = house + strlen("region-");
	if (!g_ascii_isdigit(digits[0]) || (digits[0] == '0' && digits[1] != '\0') || strlen(digits) > 3)
		return FALSE;
	value = g_ascii_strtoull(digits, &end, 10);
	if (*end != '\0' || value >= LF_MARKET_MAX_REGIONS)
		return FALSE;
	if (region != NULL)
		*region = (gint)value;
	return TRUE;
}

gchar *
lf_market_house_for_region(gint region)
{
	if (region < 0 || region >= LF_MARKET_MAX_REGIONS)
		return g_strdup(LF_MARKET_REALM_HOUSE);
	return g_strdup_printf("region-%d", region);
}

gchar *
lf_market_slot_class(const gchar *slot_nick)
{
	gsize len;

	if (slot_nick == NULL || slot_nick[0] == '\0')
		return g_strdup("none");
	len = strlen(slot_nick);
	/* "ring0" / "ring1" -> "ring"; "cloak1" / "cloak2" -> "cloak" */
	while (len > 1 && g_ascii_isdigit(slot_nick[len - 1]))
		len--;
	return g_strndup(slot_nick, len);
}

/* ------------------------------------------------------------------ */
/* LfOnlineMarket                                                     */

struct _LfOnlineMarket {
	GObject         parent_instance;
	LfOnlineClient *client;
	gulong          message_handler;
	gulong          state_handler;
	guint64         next_request;
	GVariant       *trade;
	gint64          purse;
	GVariant       *mailbox;
};

G_DEFINE_FINAL_TYPE(LfOnlineMarket, lf_online_market, G_TYPE_OBJECT)

enum {
	SIGNAL_REPLY,
	SIGNAL_TRADE_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the server's word on the purse and the mailbox, whichever reply says it */
static void
remember(
	LfOnlineMarket *self,
	guint32         action,
	guint32         status,
	GVariant       *body
){
	gint64 coins;

	if (g_variant_lookup(body, "coins", "x", &coins) && coins >= 0)
		self->purse = coins;
	if (action == LF_MARKET_ACTION_MAILBOX && status == LF_MARKET_STATUS_OK) {
		g_clear_pointer(&self->mailbox, g_variant_unref);
		self->mailbox = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
	}
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlineMarket *self;

	(void)client;
	self = LF_ONLINE_MARKET(user_data);
	if (opcode == LF_ONLINE_OPCODE_TRADE_STATE) {
		g_clear_pointer(&self->trade, g_variant_unref);
		self->trade = g_variant_ref(payload);
		g_signal_emit(self, signals[SIGNAL_TRADE_CHANGED], 0);
	} else if (opcode == LF_ONLINE_OPCODE_MARKET_REPLY) {
		g_autoptr(GVariant) body = NULL;
		guint64 request;
		guint32 action;
		guint32 status;

		g_variant_get(payload, "(tuu@a{sv})", &request, &action, &status, &body);
		remember(self, action, status, body);
		g_signal_emit(self, signals[SIGNAL_REPLY], 0, request, (gint)action, (gint)status, body);
	}
}

/* a lost connection ends the trade on the server: forget it here too */
static void
on_client_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineMarket *self;

	(void)client;
	self = LF_ONLINE_MARKET(user_data);
	if (state == LF_ONLINE_STATE_ONLINE || self->trade == NULL)
		return;
	g_clear_pointer(&self->trade, g_variant_unref);
	g_signal_emit(self, signals[SIGNAL_TRADE_CHANGED], 0);
}

static void
lf_online_market_dispose(GObject *object)
{
	LfOnlineMarket *self;

	self = LF_ONLINE_MARKET(object);
	if (self->client != NULL && self->message_handler != 0)
		g_signal_handler_disconnect(self->client, self->message_handler);
	if (self->client != NULL && self->state_handler != 0)
		g_signal_handler_disconnect(self->client, self->state_handler);
	self->message_handler = 0;
	self->state_handler = 0;
	g_clear_object(&self->client);
	G_OBJECT_CLASS(lf_online_market_parent_class)->dispose(object);
}

static void
lf_online_market_finalize(GObject *object)
{
	LfOnlineMarket *self;

	self = LF_ONLINE_MARKET(object);
	g_clear_pointer(&self->trade, g_variant_unref);
	g_clear_pointer(&self->mailbox, g_variant_unref);
	G_OBJECT_CLASS(lf_online_market_parent_class)->finalize(object);
}

static void
lf_online_market_class_init(LfOnlineMarketClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_market_dispose;
	object_class->finalize = lf_online_market_finalize;

	/* LfOnlineMarket::reply (guint64 request, gint action, gint status, GVariant body) */
	signals[SIGNAL_REPLY] = g_signal_new("reply", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_UINT64, G_TYPE_INT, G_TYPE_INT,
		G_TYPE_VARIANT);
	/* LfOnlineMarket::trade-changed () */
	signals[SIGNAL_TRADE_CHANGED] = g_signal_new("trade-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_online_market_init(LfOnlineMarket *self)
{
	self->purse = -1;
	self->next_request = (guint64)g_get_real_time();
}

LfOnlineMarket *
lf_online_market_new(LfOnlineClient *client)
{
	LfOnlineMarket *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineMarket *)g_object_new(LF_TYPE_ONLINE_MARKET, NULL);
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->message_handler = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_handler = g_signal_connect(client, "state-changed", G_CALLBACK(on_client_state), self);
	return self;
}

LfOnlineClient *
lf_online_market_get_client(LfOnlineMarket *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), NULL);
	return self->client;
}

guint64
lf_online_market_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	GVariant       *args
){
	g_autoptr(GVariant) owned = NULL;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);

	owned = args != NULL ? g_variant_ref_sink(args)
	                     : g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	if (action == LF_MARKET_ACTION_NOTIFY || action > LF_MARKET_LAST_ACTION ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT) ||
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return 0;
	request = ++self->next_request;
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_MARKET,
	                           g_variant_new("(tu@a{sv})", request, (guint32)action, owned)))
		return 0;
	return request;
}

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
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	if (text != NULL && text[0] != '\0')
		g_variant_dict_insert(&args, "text", "s", text);
	if (tier != NULL && tier[0] != '\0')
		g_variant_dict_insert(&args, "tier", "s", tier);
	if (slot != NULL && slot[0] != '\0')
		g_variant_dict_insert(&args, "slot", "s", slot);
	g_variant_dict_insert(&args, "sort", "u", (guint32)sort);
	g_variant_dict_insert(&args, "descending", "b", descending);
	g_variant_dict_insert(&args, "page", "u", (guint32)page);
	g_variant_dict_insert(&args, "page-size", "u", (guint32)page_size);
	return lf_online_market_request(self, LF_MARKET_ACTION_BROWSE, g_variant_dict_end(&args));
}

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
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && item_state != NULL, 0);

	g_variant_dict_init(&args, NULL);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert_value(&args, "item", item_state);
	g_variant_dict_insert(&args, "name", "s", name != NULL ? name : "");
	g_variant_dict_insert(&args, "slot", "s", slot != NULL ? slot : "none");
	g_variant_dict_insert(&args, "minimum", "x", minimum);
	g_variant_dict_insert(&args, "buyout", "x", buyout);
	g_variant_dict_insert(&args, "duration", "u", (guint32)duration);
	return lf_online_market_request(self, LF_MARKET_ACTION_SELL, g_variant_dict_end(&args));
}

/* the gaps unit: a stack listed by the unit */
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
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && item_state != NULL, 0);

	g_variant_dict_init(&args, NULL);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert_value(&args, "item", item_state);
	g_variant_dict_insert(&args, "name", "s", name != NULL ? name : "");
	g_variant_dict_insert(&args, "slot", "s", slot != NULL ? slot : "none");
	g_variant_dict_insert(&args, "minimum", "x", unit_price);
	g_variant_dict_insert(&args, "buyout", "x", (gint64)0);
	g_variant_dict_insert(&args, "duration", "u", (guint32)duration);
	g_variant_dict_insert(&args, "bulk", "b", TRUE);
	return lf_online_market_request(self, LF_MARKET_ACTION_SELL, g_variant_dict_end(&args));
}

guint64
lf_online_market_buy_units(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *lot,
	guint           units
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && lot != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "lot", "s", lot);
	g_variant_dict_insert(&args, "units", "u", (guint32)units);
	return lf_online_market_request(self, LF_MARKET_ACTION_BUYOUT, g_variant_dict_end(&args));
}

guint64
lf_online_market_post_order(
	LfOnlineMarket   *self,
	const gchar      *house,
	const gchar      *kind,
	const gchar      *name,
	gint64            unit_price,
	guint             units,
	LfMarketDuration  duration
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && kind != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "kind", "s", kind);
	g_variant_dict_insert(&args, "name", "s", name != NULL ? name : "");
	g_variant_dict_insert(&args, "unit-price", "x", unit_price);
	g_variant_dict_insert(&args, "units", "u", (guint32)units);
	g_variant_dict_insert(&args, "duration", "u", (guint32)duration);
	return lf_online_market_request(self, LF_MARKET_ACTION_ORDER, g_variant_dict_end(&args));
}

guint64
lf_online_market_cancel_order(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *order
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && order != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "order", "s", order);
	return lf_online_market_request(self, LF_MARKET_ACTION_ORDER_CANCEL, g_variant_dict_end(&args));
}

guint64
lf_online_market_fill(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *order,
	GVariant       *item_state,
	const gchar    *name,
	const gchar    *slot,
	const gchar    *intent
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && order != NULL && item_state != NULL, 0);

	g_variant_dict_init(&args, NULL);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "order", "s", order);
	g_variant_dict_insert_value(&args, "item", item_state);
	g_variant_dict_insert(&args, "name", "s", name != NULL ? name : "");
	g_variant_dict_insert(&args, "slot", "s", slot != NULL ? slot : "none");
	return lf_online_market_request(self, LF_MARKET_ACTION_FILL, g_variant_dict_end(&args));
}

guint64
lf_online_market_orders(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *kind,
	guint           page
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	if (kind != NULL)
		g_variant_dict_insert(&args, "kind", "s", kind);
	g_variant_dict_insert(&args, "page", "u", (guint32)page);
	return lf_online_market_request(self, LF_MARKET_ACTION_ORDERS, g_variant_dict_end(&args));
}

guint64
lf_online_market_bid(
	LfOnlineMarket *self,
	const gchar    *house,
	const gchar    *lot,
	gint64          amount
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && lot != NULL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "lot", "s", lot);
	g_variant_dict_insert(&args, "amount", "x", amount);
	return lf_online_market_request(self, LF_MARKET_ACTION_BID, g_variant_dict_end(&args));
}

guint64
lf_online_market_lot_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	const gchar    *house,
	const gchar    *lot
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(house != NULL && lot != NULL, 0);
	g_return_val_if_fail(action == LF_MARKET_ACTION_BUYOUT || action == LF_MARKET_ACTION_CANCEL, 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", house);
	g_variant_dict_insert(&args, "lot", "s", lot);
	return lf_online_market_request(self, action, g_variant_dict_end(&args));
}

guint64
lf_online_market_coins_request(
	LfOnlineMarket *self,
	LfMarketAction  action,
	gint64          coins,
	const gchar    *intent
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(action == LF_MARKET_ACTION_DEPOSIT || action == LF_MARKET_ACTION_WITHDRAW, 0);

	g_variant_dict_init(&args, NULL);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	g_variant_dict_insert(&args, "coins", "x", coins);
	return lf_online_market_request(self, action, g_variant_dict_end(&args));
}

guint64
lf_online_market_collect(
	LfOnlineMarket *self,
	guint64         entry,
	const gchar    *intent
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "entry", "t", entry);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	return lf_online_market_request(self, LF_MARKET_ACTION_COLLECT, g_variant_dict_end(&args));
}

guint64
lf_online_market_resolve(
	LfOnlineMarket *self,
	GVariant       *pending
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), 0);
	g_return_val_if_fail(pending != NULL && g_variant_is_of_type(pending, G_VARIANT_TYPE("a(uss)")), 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert_value(&args, "pending", pending);
	return lf_online_market_request(self, LF_MARKET_ACTION_RESOLVE, g_variant_dict_end(&args));
}

gchar *
lf_online_market_new_intent(void)
{
	GString *text;
	guint i;

	/* 128 random bits; g_random is seeded per process from /dev/urandom */
	text = g_string_sized_new(32);
	for (i = 0; i < 4; i++)
		g_string_append_printf(text, "%08x", (guint)g_random_int());
	return g_string_free(text, FALSE);
}

gboolean
lf_online_market_trade(
	LfOnlineMarket *self,
	LfTradeAction   action,
	const gchar    *target,
	gint64          number,
	GVariant       *item_state
){
	GVariant *item;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), FALSE);

	if (lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE ||
	    action > LF_TRADE_ACTION_CANCEL || number < 0)
		return FALSE;
	if (item_state != NULL && !g_variant_is_of_type(item_state, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	item = item_state != NULL ? item_state : g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0);
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_TRADE,
	                             g_variant_new("(usx@a{sv})", (guint32)action,
	                                           target != NULL ? target : "", number, item));
}

GVariant *
lf_online_market_get_trade(LfOnlineMarket *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), NULL);
	return self->trade;
}

LfTradeState
lf_online_market_get_trade_state(LfOnlineMarket *self)
{
	guint32 state;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), LF_TRADE_STATE_NONE);

	if (self->trade == NULL)
		return LF_TRADE_STATE_NONE;
	g_variant_get_child(self->trade, 1, "u", &state);
	return (LfTradeState)state;
}

gint64
lf_online_market_get_purse(LfOnlineMarket *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), -1);
	return self->purse;
}

GVariant *
lf_online_market_get_mailbox(LfOnlineMarket *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_MARKET(self), NULL);
	return self->mailbox;
}
