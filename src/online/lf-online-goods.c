/*
 * lf-online-goods.c - the player's goods between the game and the realm
 * market
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  What leaves the pack is held here until the server
 * answers: listed items by request id, offered items by uid, deposits by
 * request id.  A refusal puts the goods back; a success forgets them
 * (they are in the market now, and come back only as deliveries).
 */

#include "librefall.h"

#include <string.h>

struct _LfOnlineGoods {
	GObject         parent_instance;
	LfOnlineMarket *market;
	LfSession      *session;
	gulong          reply_id;
	gulong          trade_id;
	gboolean        auto_collect;
	GHashTable     *sells;       /* request -> LfItem* */
	GHashTable     *offers;      /* uid -> LfItem* (sent, not yet in the offer) */
	GHashTable     *deposits;    /* request -> gint64* coins */
	GHashTable     *mailboxes;   /* request -> GINT_TO_POINTER(collect everything) */
};

G_DEFINE_FINAL_TYPE(LfOnlineGoods, lf_online_goods, G_TYPE_OBJECT)

enum {
	SIGNAL_ITEM_RECEIVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static LfEntity *
player(LfOnlineGoods *self)
{
	LfPlayer *found;

	found = lf_session_get_player(self->session);
	return found != NULL ? LF_ENTITY(found) : NULL;
}

static void
say(
	LfOnlineGoods *self,
	const gchar   *text
){
	if (text != NULL && text[0] != '\0')
		lf_session_post_message(self->session, text);
}

/* back into the pack */
static void
restore(
	LfOnlineGoods *self,
	LfItem        *item
){
	LfEntity *entity;

	entity = player(self);
	if (entity == NULL)
		return;
	lf_item_collection_add(lf_entity_get_items(entity), item);
	g_signal_emit(self, signals[SIGNAL_ITEM_RECEIVED], 0, item);
}

/* an item state from the market into the pack, with a fresh uid */
static void
receive_state(
	LfOnlineGoods *self,
	GVariant      *state
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;

	templates = lf_session_get_item_templates(self->session);
	if (templates == NULL) {
		g_warning("online goods: no item templates to restore a delivery");
		return;
	}
	item = lf_item_new_from_state(templates, state, &error);
	if (item == NULL) {
		/* the server keeps no copy once collected: say it loudly */
		g_warning("online goods: a delivered item does not fit this game: %s", error->message);
		return;
	}
	lf_item_renew_uid(item);
	restore(self, item);
}

static guint64
mailbox_request(
	LfOnlineGoods *self,
	gboolean       everything
){
	guint64 request;

	request = lf_online_market_request(self->market, LF_MARKET_ACTION_MAILBOX, NULL);
	if (request != 0)
		g_hash_table_replace(self->mailboxes, g_memdup2(&request, sizeof(request)),
		                     GINT_TO_POINTER(everything ? 2 : 1));
	return request;
}

/* collects the mailbox's entries: traded and returned ones, or all */
static void
collect_entries(
	LfOnlineGoods *self,
	GVariant      *entries,
	gboolean       everything
){
	GVariantIter iter;
	GVariant *entry;

	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		guint64 id;
		guint32 kind;

		if (g_variant_lookup(entry, "id", "t", &id) && g_variant_lookup(entry, "kind", "u", &kind) &&
		    kind != LF_MARKET_DELIVERY_ESCROW &&
		    (everything || kind == LF_MARKET_DELIVERY_TRADE || kind == LF_MARKET_DELIVERY_RETURNED))
			lf_online_market_collect(self->market, id);
		g_variant_unref(entry);
	}
}

static void
on_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	LfOnlineGoods *self;
	const gchar *message;

	(void)market;
	self = LF_ONLINE_GOODS(user_data);
	if (!g_variant_lookup(body, "message", "&s", &message))
		message = NULL;

	switch ((LfMarketAction)action) {
	case LF_MARKET_ACTION_SELL: {
		LfItem *item;

		item = (LfItem *)g_hash_table_lookup(self->sells, &request);
		if (item == NULL)
			break;
		if (status != LF_MARKET_STATUS_OK) {
			gboolean returned;

			/* refused before the market took it: back into the pack */
			if (!g_variant_lookup(body, "returned", "b", &returned) || !returned)
				restore(self, item);
			say(self, message);
		} else {
			say(self, LF_TR("The auctioneer takes the item."));
		}
		g_hash_table_remove(self->sells, &request);
		break;
	}
	case LF_MARKET_ACTION_DEPOSIT: {
		gint64 *coins;

		coins = (gint64 *)g_hash_table_lookup(self->deposits, &request);
		if (coins == NULL)
			break;
		if (status != LF_MARKET_STATUS_OK && player(self) != NULL) {
			lf_entity_set_gold(player(self), lf_entity_get_gold(player(self)) + (gint)*coins);
			say(self, message);
		}
		g_hash_table_remove(self->deposits, &request);
		break;
	}
	case LF_MARKET_ACTION_WITHDRAW: {
		gint64 withdrawn;

		if (status == LF_MARKET_STATUS_OK && g_variant_lookup(body, "withdrawn", "x", &withdrawn) &&
		    withdrawn > 0 && withdrawn <= G_MAXINT && player(self) != NULL)
			lf_entity_set_gold(player(self), lf_entity_get_gold(player(self)) + (gint)withdrawn);
		else
			say(self, message);
		break;
	}
	case LF_MARKET_ACTION_COLLECT:
		if (status == LF_MARKET_STATUS_OK) {
			g_autoptr(GVariant) entry = NULL;
			g_autoptr(GVariant) item = NULL;
			g_autoptr(GVariant) state = NULL;
			const gchar *note;

			entry = g_variant_lookup_value(body, "entry", G_VARIANT_TYPE_VARDICT);
			if (entry != NULL)
				item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
			if (item != NULL)
				state = g_variant_lookup_value(item, "state", G_VARIANT_TYPE_VARDICT);
			if (state != NULL)
				receive_state(self, state);
			if (entry != NULL && g_variant_lookup(entry, "note", "&s", &note))
				say(self, note);
		}
		break;
	case LF_MARKET_ACTION_MAILBOX: {
		gpointer mode;

		mode = g_hash_table_lookup(self->mailboxes, &request);
		if (mode == NULL)
			break;
		if (status == LF_MARKET_STATUS_OK) {
			g_autoptr(GVariant) entries = NULL;

			entries = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
			if (entries != NULL)
				collect_entries(self, entries, GPOINTER_TO_INT(mode) == 2);
		}
		g_hash_table_remove(self->mailboxes, &request);
		break;
	}
	case LF_MARKET_ACTION_NOTIFY: {
		const gchar *text;
		guint32 kind;

		if (g_variant_lookup(body, "text", "&s", &text))
			say(self, text);
		if (self->auto_collect && g_variant_lookup(body, "kind", "u", &kind) &&
		    (kind == LF_MARKET_DELIVERY_TRADE || kind == LF_MARKET_DELIVERY_RETURNED))
			mailbox_request(self, FALSE);
		break;
	}
	case LF_MARKET_ACTION_BROWSE:
	case LF_MARKET_ACTION_BID:
	case LF_MARKET_ACTION_BUYOUT:
	case LF_MARKET_ACTION_CANCEL:
	case LF_MARKET_ACTION_MINE:
	case LF_MARKET_ACTION_HISTORY:
	case LF_MARKET_ACTION_PURSE:
	default:
		break;
	}
}

/* the uids of the player's side of a trade state */
static GHashTable *
offered_uids(GVariant *trade)
{
	g_autoptr(GVariant) mine = NULL;
	GHashTable *uids;
	GVariantIter iter;
	GVariant *record;
	const gchar *id;

	uids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_variant_get_child(trade, 5, "@a(sa{sv})", &mine);
	g_variant_iter_init(&iter, mine);
	while (g_variant_iter_next(&iter, "(&s@a{sv})", &id, &record)) {
		g_autoptr(GVariant) state = NULL;
		guint64 uid;

		state = g_variant_lookup_value(record, "state", G_VARIANT_TYPE_VARDICT);
		if (state != NULL && g_variant_lookup(state, "uid", "t", &uid))
			g_hash_table_add(uids, g_memdup2(&uid, sizeof(uid)));
		g_variant_unref(record);
	}
	return uids;
}

static void
on_trade(
	LfOnlineMarket *market,
	gpointer        user_data
){
	LfOnlineGoods *self;
	g_autoptr(GHashTable) present = NULL;
	GVariant *trade;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	const gchar *message;
	guint32 state;
	gboolean ended;

	self = LF_ONLINE_GOODS(user_data);
	trade = lf_online_market_get_trade(market);
	if (trade == NULL)
		return;
	g_variant_get_child(trade, 1, "u", &state);
	g_variant_get_child(trade, 10, "&s", &message);
	ended = state == LF_TRADE_STATE_DONE || state == LF_TRADE_STATE_CANCELLED;
	present = offered_uids(trade);

	/* an offer shown is in escrow; one missing from a refusal or an
	 * ended trade was never taken: back into the pack */
	g_hash_table_iter_init(&iter, self->offers);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(present, key)) {
			g_hash_table_iter_remove(&iter);
		} else if (ended || message[0] != '\0') {
			restore(self, (LfItem *)value);
			g_hash_table_iter_remove(&iter);
		}
	}
	say(self, message);
	/* what the trade gave, or gave back, is collected at once */
	if (ended && self->auto_collect)
		mailbox_request(self, FALSE);
}

static void
lf_online_goods_dispose(GObject *object)
{
	LfOnlineGoods *self;

	self = LF_ONLINE_GOODS(object);
	if (self->market != NULL) {
		if (self->reply_id != 0)
			g_signal_handler_disconnect(self->market, self->reply_id);
		if (self->trade_id != 0)
			g_signal_handler_disconnect(self->market, self->trade_id);
	}
	self->reply_id = 0;
	self->trade_id = 0;
	/* goods still waiting for an answer go back into the pack */
	if (self->session != NULL) {
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, self->sells);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			restore(self, (LfItem *)value);
		g_hash_table_iter_init(&iter, self->offers);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			restore(self, (LfItem *)value);
		g_hash_table_iter_init(&iter, self->deposits);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			if (player(self) != NULL)
				lf_entity_set_gold(player(self), lf_entity_get_gold(player(self)) +
				                   (gint)*(gint64 *)value);
		}
	}
	g_hash_table_remove_all(self->sells);
	g_hash_table_remove_all(self->offers);
	g_hash_table_remove_all(self->deposits);
	g_clear_object(&self->market);
	g_clear_object(&self->session);
	G_OBJECT_CLASS(lf_online_goods_parent_class)->dispose(object);
}

static void
lf_online_goods_finalize(GObject *object)
{
	LfOnlineGoods *self;

	self = LF_ONLINE_GOODS(object);
	g_hash_table_unref(self->sells);
	g_hash_table_unref(self->offers);
	g_hash_table_unref(self->deposits);
	g_hash_table_unref(self->mailboxes);
	G_OBJECT_CLASS(lf_online_goods_parent_class)->finalize(object);
}

static void
lf_online_goods_class_init(LfOnlineGoodsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_goods_dispose;
	object_class->finalize = lf_online_goods_finalize;

	/* LfOnlineGoods::item-received (LfItem) */
	signals[SIGNAL_ITEM_RECEIVED] = g_signal_new("item-received", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ITEM);
}

static void
lf_online_goods_init(LfOnlineGoods *self)
{
	self->auto_collect = TRUE;
	self->sells = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->offers = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->deposits = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->mailboxes = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
}

LfOnlineGoods *
lf_online_goods_new(
	LfOnlineMarket *market,
	LfSession      *session
){
	LfOnlineGoods *self;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(market), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfOnlineGoods *)g_object_new(LF_TYPE_ONLINE_GOODS, NULL);
	self->market = (LfOnlineMarket *)g_object_ref(market);
	self->session = (LfSession *)g_object_ref(session);
	self->reply_id = g_signal_connect(market, "reply", G_CALLBACK(on_reply), self);
	self->trade_id = g_signal_connect(market, "trade-changed", G_CALLBACK(on_trade), self);
	return self;
}

LfOnlineMarket *
lf_online_goods_get_market(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), NULL);
	return self->market;
}

void
lf_online_goods_set_auto_collect(
	LfOnlineGoods *self,
	gboolean       auto_collect
){
	g_return_if_fail(LF_IS_ONLINE_GOODS(self));
	self->auto_collect = auto_collect;
}

gboolean
lf_online_goods_get_auto_collect(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	return self->auto_collect;
}

gboolean
lf_online_goods_can_trade(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
){
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	entity = player(self);
	if (entity == NULL || !lf_item_collection_contains(lf_entity_get_items(entity), item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", LF_TR("You do not carry that."));
		return FALSE;
	}
	if (lf_equip_table_get_slot(lf_entity_get_equipment(entity), item) != LF_EQUIP_SLOT_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Take it off first."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Gold goes into the purse."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_get_quest_uid(item) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Quest items cannot be traded."));
		return FALSE;
	}
	return TRUE;
}

guint64
lf_online_goods_sell(
	LfOnlineGoods     *self,
	LfItem            *item,
	const gchar       *house,
	gint64             minimum,
	gint64             buyout,
	LfMarketDuration   duration,
	GError           **error
){
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(house != NULL, 0);

	if (!lf_online_goods_can_trade(self, item, error))
		return 0;
	state = g_variant_ref_sink(lf_item_save_state(item));
	name = lf_item_get_name(item);
	request = lf_online_market_sell(self->market, house, state, name,
	                                lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)lf_item_get_equip_slot(item)),
	                                minimum, buyout, duration);
	if (request == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return 0;
	}
	/* out of the pack until the auctioneer answers */
	g_hash_table_replace(self->sells, g_memdup2(&request, sizeof(request)), g_object_ref(item));
	lf_item_collection_remove(lf_entity_get_items(player(self)), item);
	return request;
}

gboolean
lf_online_goods_offer(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
){
	g_autoptr(GVariant) state = NULL;
	guint64 uid;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!lf_online_goods_can_trade(self, item, error))
		return FALSE;
	if (lf_online_market_get_trade_state(self->market) != LF_TRADE_STATE_OPEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("There is no open trade."));
		return FALSE;
	}
	state = g_variant_ref_sink(lf_item_save_state(item));
	if (!lf_online_market_trade(self->market, LF_TRADE_ACTION_OFFER_ITEM, NULL, 0, state)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return FALSE;
	}
	uid = lf_item_get_uid(item);
	g_hash_table_replace(self->offers, g_memdup2(&uid, sizeof(uid)), g_object_ref(item));
	lf_item_collection_remove(lf_entity_get_items(player(self)), item);
	return TRUE;
}

guint64
lf_online_goods_deposit(
	LfOnlineGoods  *self,
	gint64          coins,
	GError        **error
){
	LfEntity *entity;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);

	entity = player(self);
	if (entity == NULL || coins <= 0 || coins > (gint64)lf_entity_get_gold(entity)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You do not carry that much gold."));
		return 0;
	}
	request = lf_online_market_coins_request(self->market, LF_MARKET_ACTION_DEPOSIT, coins);
	if (request == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return 0;
	}
	/* out of the pack now; refunded on a refusal */
	lf_entity_set_gold(entity, lf_entity_get_gold(entity) - (gint)coins);
	g_hash_table_replace(self->deposits, g_memdup2(&request, sizeof(request)),
	                     g_memdup2(&coins, sizeof(coins)));
	return request;
}

guint64
lf_online_goods_withdraw(
	LfOnlineGoods *self,
	gint64         coins
){
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return lf_online_market_coins_request(self->market, LF_MARKET_ACTION_WITHDRAW, coins);
}

guint64
lf_online_goods_collect(
	LfOnlineGoods *self,
	guint64        entry
){
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return lf_online_market_collect(self->market, entry);
}

guint64
lf_online_goods_collect_all(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return mailbox_request(self, TRUE);
}

guint
lf_online_goods_get_pending_count(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return g_hash_table_size(self->sells) + g_hash_table_size(self->offers) +
	       g_hash_table_size(self->deposits);
}
