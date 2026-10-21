/*
 * lf-shop.c - one shop's stock, quality, repairs in progress
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Internal/DaggerfallLoot.cs (StockShopShelf and its daily restock by
 * CreateStockedDate), Game/UserInterfaceWindows/DaggerfallTradeWindow.cs
 * (ConfirmTrade_OnButtonClick: buying, selling with the letter of credit
 * for gold too heavy to carry, repairing with InstantRepairs and the
 * repair queue, identifying; FilterLocalItems: what a shop buys, no
 * equipped items; DoSteal: shoplifting), Game/Items/ItemRepairData.cs
 * (items left for repair, collected when done or taken back early) and
 * Game/PlayerActivate.cs (IsBuildingOpen).
 *
 * The shop's stock is the merchandise of every shelf of the building in
 * one collection (DFU's merchant services gather the shelves the same
 * way); it is rolled again on the first look of a new day.  Prices come
 * from lf-trade.c.  Every refusal is LF_ERROR_NOT_ALLOWED with a
 * player-facing reason; every success tallies Mercantile.  See
 * docs/economy/shops.org.
 */

#include "librefall.h"
#include "crime/lf-law-private.h"
#include "economy/lf-economy-private.h"

/* an item left for repair and the classic minute it is done */
typedef struct {
	LfItem  *item;     /* owned */
	guint32  due;
} Repair;

struct _LfShop {
	GObject           parent_instance;

	LfBuildingInfo   *building;   /* owned */
	LfItemCollection *stock;      /* owned */
	gint              stocked;    /* CreateStockedDate of the stock, -1 never */
	GPtrArray        *repairs;    /* Repair (owned) */
	LfRandom         *random;     /* owned */
	gint              purse;      /* G2: the gold it may pay out, -1 for no limit */
};

G_DEFINE_FINAL_TYPE(LfShop, lf_shop, G_TYPE_OBJECT)

static void
repair_free(gpointer data)
{
	Repair *repair;

	repair = (Repair *)data;
	g_clear_object(&repair->item);
	g_free(repair);
}

static void
lf_shop_dispose(GObject *object)
{
	LfShop *self;

	self = LF_SHOP(object);
	g_clear_object(&self->stock);
	g_clear_object(&self->random);
	g_clear_pointer(&self->repairs, g_ptr_array_unref);
	g_clear_pointer(&self->building, lf_building_info_free);
	G_OBJECT_CLASS(lf_shop_parent_class)->dispose(object);
}

static void
lf_shop_class_init(LfShopClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_shop_dispose;
}

static void
lf_shop_init(LfShop *self)
{
	self->stock = lf_item_collection_new();
	self->stocked = -1;
	self->repairs = g_ptr_array_new_with_free_func(repair_free);
	self->purse = -1;
}

LfShop *
lf_shop_new(const LfBuildingInfo *building)
{
	LfShop *self;

	g_return_val_if_fail(building != NULL, NULL);

	self = (LfShop *)g_object_new(LF_TYPE_SHOP, NULL);
	self->building = lf_building_info_copy(building);
	/* a stream of its own until the economy hands its stream over */
	self->random = lf_random_new((guint64)(guint32)building->key ^ LF_ECONOMY_RANDOM_STREAM);
	return self;
}

const LfBuildingInfo *
lf_shop_get_building(LfShop *self)
{
	g_return_val_if_fail(LF_IS_SHOP(self), NULL);

	return self->building;
}

gint
lf_shop_get_quality(LfShop *self)
{
	g_return_val_if_fail(LF_IS_SHOP(self), 1);

	return CLAMP(self->building->quality, 1, 20);
}

gint
lf_shop_get_guild_faction(LfShop *self)
{
	g_return_val_if_fail(LF_IS_SHOP(self), 0);

	return self->building->building_type == LF_BUILDING_TYPE_GUILD_HALL ?
	       MAX(self->building->faction_id, 0) : 0;
}

void
lf_shop_set_random(
	LfShop   *self,
	LfRandom *random
){
	g_return_if_fail(LF_IS_SHOP(self));
	g_return_if_fail(LF_IS_RANDOM(random));

	g_set_object(&self->random, random);
}

/*
 * lf_shop_is_open:
 * The building directory's answer when it knows the building (it adds
 * guild access and the building-locked hook); otherwise DFU's
 * IsBuildingOpen by type and hour.
 */
gboolean
lf_shop_is_open(
	LfShop    *self,
	LfSession *session
){
	LfBuildingDirectory *buildings;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), FALSE);

	if (session == NULL)
		return TRUE;
	/*
	 * A ship is not in the open-hours table, and the directory treats its
	 * door as the player's sea ship. While travel.airships is on the
	 * shipwright stays open; off, it stays closed.
	 */
	if (self->building->building_type == LF_BUILDING_TYPE_SHIP) {
		gboolean on;

		on = FALSE;
		if (lf_session_get_config(session) != NULL)
			g_object_get(lf_session_get_config(session), "travel-airships", &on, NULL);
		return on;
	}
	buildings = lf_session_get_buildings(session);
	if (buildings != NULL && lf_building_directory_lookup(buildings, self->building->key) != NULL &&
	    lf_session_get_world_time(session) != NULL)
		return lf_building_directory_is_open(buildings, self->building->key,
		                                     lf_session_get_world_time(session));
	return lf_economy_type_is_open((gint)self->building->building_type,
	                               lf_economy_hour(lf_economy_now(session)));
}

/* --- stock --- */

LfItemCollection *
lf_shop_get_stock(
	LfShop    *self,
	LfSession *session
){
	gint today;

	g_return_val_if_fail(LF_IS_SHOP(self), NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	if (session == NULL)
		return self->stock;
	today = lf_economy_stocked_date(lf_economy_now(session));
	if (self->stocked < today) {
		lf_economy_stock_shop(session, self->random, self->stock,
		                      (gint)self->building->building_type, lf_shop_get_quality(self));
		self->stocked = today;
	}
	return self->stock;
}

/* --- shared checks --- */

static gboolean
refuse(
	GError      **error,
	const gchar  *message
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, message);
	return FALSE;
}

/* the player, the shop open: or a refusal */
static LfEntity *
check_trade(
	LfShop     *self,
	LfSession  *session,
	GError    **error
){
	LfEntity *player;

	player = lf_economy_player(session);
	if (player == NULL) {
		refuse(error, "There is no one to trade with.");
		return NULL;
	}
	if (!lf_shop_is_open(self, session)) {
		refuse(error, "The shop is closed.");
		return NULL;
	}
	return player;
}

/* an item the player carries and does not wear */
static gboolean
player_offers(
	LfEntity *player,
	LfItem   *item
){
	return lf_item_collection_contains(lf_entity_get_items(player), item) &&
	       lf_equip_table_get_slot(lf_entity_get_equipment(player), item) == LF_EQUIP_SLOT_NONE;
}

static void
tally_mercantile(LfSession *session)
{
	LfPlayer *player;

	player = lf_session_get_player(session);
	if (player != NULL)
		lf_player_tally_skill(player, LF_SKILL_MERCANTILE, 1);
}

/* LF_HOOK_ITEM_BOUGHT / LF_HOOK_ITEM_SOLD */
static void
emit_trade(
	LfShop      *self,
	LfSession   *session,
	LfHookPoint  point,
	LfItem      *item,
	gint         price
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *name = NULL;
	LfHookBus *hooks;

	hooks = lf_session_get_hooks(session);
	if (hooks == NULL)
		return;
	name = lf_item_get_name(item);
	event = lf_hook_event_new(point);
	lf_hook_event_set_subject(event, G_OBJECT(item));
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_int(event, "price", price);
	lf_hook_event_set_int(event, "building-key", self->building->key);
	lf_hook_event_set_int(event, "quality", lf_shop_get_quality(self));
	lf_hook_bus_emit(hooks, event);
}

/* the weight of @items in kilograms */
static gdouble
items_weight(GPtrArray *items)
{
	gdouble weight;
	guint i;

	weight = 0.0;
	for (i = 0; i < items->len; i++)
		weight += lf_item_get_weight(LF_ITEM(g_ptr_array_index(items, i)));
	return weight;
}

/* --- buying --- */

gboolean
lf_shop_buy(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
){
	g_autoptr(GPtrArray) held = NULL;
	g_autoptr(GArray) prices = NULL;
	LfItemCollection *stock;
	LfEntity *player;
	gint price;
	gint handled;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = check_trade(self, session, error);
	if (player == NULL)
		return FALSE;
	if (items->len == 0)
		return refuse(error, "Nothing was chosen.");
	stock = lf_shop_get_stock(self, session);
	for (i = 0; i < items->len; i++)
		if (!lf_item_collection_contains(stock, LF_ITEM(g_ptr_array_index(items, i))))
			return refuse(error, "That is not for sale here.");

	/*
	 * Airship and press-pass tokens are price 0 on the shelf. The feature
	 * charges the real gold and the token is removed, not carried home.
	 */
	handled = lf_airship_fulfill_purchase(session, stock, items, error);
	if (handled == 0)
		return FALSE;
	if (handled < 0)
		handled = lf_courier_fulfill_purchase(session, stock, items, error);
	if (handled == 0)
		return FALSE;
	if (handled > 0)
		return TRUE;

	/* --- the price of the basket, the purse and the load --- */
	price = lf_trade_get_total_price(session, items, LF_TRADE_MODE_BUY, lf_shop_get_quality(self),
	                                 lf_shop_get_guild_faction(self));
	if (lf_economy_gold_amount(session) < price)
		return refuse(error, "You do not have enough gold.");
	if (!lf_economy_can_carry(session, items_weight(items)))
		return refuse(error, "You cannot carry that much.");

	/* --- per item prices for the hooks, before the stock changes --- */
	held = g_ptr_array_new_with_free_func(g_object_unref);
	prices = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < items->len; i++) {
		LfItem *item;
		gint each;

		item = LF_ITEM(g_ptr_array_index(items, i));
		g_ptr_array_add(held, g_object_ref(item));
		each = lf_trade_get_price(session, item, LF_TRADE_MODE_BUY, lf_shop_get_quality(self),
		                          lf_shop_get_guild_faction(self));
		g_array_append_val(prices, each);
	}

	/* --- pay, take, tell --- */
	lf_economy_deduct_gold(session, price);
	if (self->purse >= 0)
		self->purse = (gint)MIN((gint64)self->purse + price, (gint64)G_MAXINT);
	for (i = 0; i < held->len; i++)
		lf_item_collection_transfer(stock, LF_ITEM(g_ptr_array_index(held, i)),
		                            lf_entity_get_items(player));
	tally_mercantile(session);
	for (i = 0; i < held->len; i++) {
		emit_trade(self, session, LF_HOOK_ITEM_BOUGHT, LF_ITEM(g_ptr_array_index(held, i)),
		           g_array_index(prices, gint, i));
		lf_economy_inventory_changed(session, "buy", LF_ITEM(g_ptr_array_index(held, i)));
	}
	return TRUE;
}

/* --- selling --- */

gboolean
lf_shop_accepts(
	LfShop *self,
	LfItem *item
){
	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS ||
	    lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY || lf_economy_is_letter_of_credit(item))
		return FALSE;
	/* guild halls buy enchanted items (SellMagic), shops by type */
	if (self->building->building_type == LF_BUILDING_TYPE_GUILD_HALL)
		return lf_item_is_enchanted(item);
	return lf_economy_shop_buys((gint)self->building->building_type, lf_item_get_group(item));
}

gboolean
lf_shop_sell(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
){
	g_autoptr(GPtrArray) held = NULL;
	g_autoptr(GArray) prices = NULL;
	LfTradeMode mode;
	LfEntity *player;
	gint price;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = check_trade(self, session, error);
	if (player == NULL)
		return FALSE;
	if (items->len == 0)
		return refuse(error, "Nothing was chosen.");
	for (i = 0; i < items->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(items, i));
		if (!player_offers(player, item))
			return refuse(error, "You can only sell what you carry and do not wear.");
		if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS)
			return refuse(error, "You cannot sell that.");
		/* M11: the item lock, and no merchant buys a cursed thing */
		if (lf_item_is_locked(item))
			return refuse(error, "That item is locked.");
		if (lf_item_is_cursed(item))
			return refuse(error, "No merchant will touch a cursed thing.");
		if (!lf_shop_accepts(self, item))
			return refuse(error, "The shop does not buy that.");
	}
	/* M13 (U13.8): merchants will not touch stolen goods (law.stolen-goods) */
	if (!lf_law_check_sale(session, items, error))
		return FALSE;

	/* --- the price, the hooks' prices --- */
	mode = self->building->building_type == LF_BUILDING_TYPE_GUILD_HALL ?
	       LF_TRADE_MODE_SELL_MAGIC : LF_TRADE_MODE_SELL;
	price = lf_trade_get_total_price(session, items, mode, lf_shop_get_quality(self),
	                                 lf_shop_get_guild_faction(self));
	/* G2: a merchant with a purse pays no more than it holds */
	if (self->purse >= 0 && price > self->purse)
		return refuse(error, "The merchant cannot afford that.");
	held = g_ptr_array_new_with_free_func(g_object_unref);
	prices = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < items->len; i++) {
		LfItem *item;
		gint each;

		item = LF_ITEM(g_ptr_array_index(items, i));
		g_ptr_array_add(held, g_object_ref(item));
		each = lf_trade_get_price(session, item, mode, lf_shop_get_quality(self),
		                          lf_shop_get_guild_faction(self));
		g_array_append_val(prices, each);
	}

	/* --- the goods go on the shelves, the gold (or a letter) to the player --- */
	for (i = 0; i < held->len; i++)
		lf_item_collection_transfer(lf_entity_get_items(player), LF_ITEM(g_ptr_array_index(held, i)),
		                            self->stock);
	if (self->purse >= 0)
		self->purse -= price;
	if (lf_economy_pay_player(session, price))
		lf_session_post_message(session, "You receive a letter of credit.");
	tally_mercantile(session);
	for (i = 0; i < held->len; i++) {
		emit_trade(self, session, LF_HOOK_ITEM_SOLD, LF_ITEM(g_ptr_array_index(held, i)),
		           g_array_index(prices, gint, i));
		lf_economy_inventory_changed(session, "sell", LF_ITEM(g_ptr_array_index(held, i)));
	}
	return TRUE;
}

/* --- repairing --- */

gboolean
lf_shop_repair(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	g_autoptr(LfItem) held = NULL;
	LfEntity *player;
	gboolean instant;
	gboolean magic;
	gint price;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = check_trade(self, session, error);
	if (player == NULL)
		return FALSE;
	if (!player_offers(player, item))
		return refuse(error, "You can only leave what you carry and do not wear.");
	instant = FALSE;
	magic = FALSE;
	g_object_get(lf_session_get_config(session), "controls-instant-repairs", &instant,
	             "controls-allow-magic-repairs", &magic, NULL);
	if (lf_item_is_enchanted(item) && !magic)
		return refuse(error, "Magic items cannot be repaired here.");
	if (lf_item_get_condition(item) >= lf_item_get_max_condition(item))
		return refuse(error, "That does not need to be repaired.");

	price = lf_trade_get_price(session, item, LF_TRADE_MODE_REPAIR, lf_shop_get_quality(self),
	                           lf_shop_get_guild_faction(self));
	if (lf_economy_gold_amount(session) < price)
		return refuse(error, "You do not have enough gold.");
	lf_economy_deduct_gold(session, price);
	tally_mercantile(session);

	/* --- InstantRepairs: done at once; otherwise the shop keeps it --- */
	held = (LfItem *)g_object_ref(item);
	if (instant) {
		lf_item_set_condition(item, lf_item_get_max_condition(item));
	} else {
		Repair *repair;

		repair = g_new0(Repair, 1);
		repair->due = lf_economy_now(session) +
		              (guint32)(lf_economy_repair_seconds(lf_item_get_condition(item),
		                                                  lf_item_get_max_condition(item)) / 60);
		lf_item_collection_remove(lf_entity_get_items(player), item);
		repair->item = (LfItem *)g_object_ref(held);
		g_ptr_array_add(self->repairs, repair);
	}
	lf_economy_inventory_changed(session, "repair", held);
	return TRUE;
}

GPtrArray *
lf_shop_get_repairs(LfShop *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < self->repairs->len; i++)
		g_ptr_array_add(out, g_object_ref(((Repair *)g_ptr_array_index(self->repairs, i))->item));
	return out;
}

guint32
lf_shop_get_repair_due(
	LfShop *self,
	LfItem *item
){
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	for (i = 0; i < self->repairs->len; i++) {
		Repair *repair;

		repair = (Repair *)g_ptr_array_index(self->repairs, i);
		if (repair->item == item)
			return repair->due;
	}
	return 0;
}

/* hands repair @index back (@done: repaired) */
static void
hand_back(
	LfShop    *self,
	LfSession *session,
	guint      index,
	gboolean   done
){
	g_autoptr(LfItem) item = NULL;
	Repair *repair;
	LfEntity *player;

	repair = (Repair *)g_ptr_array_index(self->repairs, index);
	item = (LfItem *)g_object_ref(repair->item);
	g_ptr_array_remove_index(self->repairs, index);
	if (done)
		lf_item_set_condition(item, lf_item_get_max_condition(item));
	player = lf_economy_player(session);
	if (player != NULL) {
		lf_item_collection_add(lf_entity_get_items(player), item);
		lf_economy_inventory_changed(session, "repair", item);
	}
}

guint
lf_shop_collect_repairs(
	LfShop    *self,
	LfSession *session
){
	guint32 now;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	if (lf_economy_player(session) == NULL)
		return 0;
	now = lf_economy_now(session);
	count = 0;
	i = 0;
	while (i < self->repairs->len) {
		if (((Repair *)g_ptr_array_index(self->repairs, i))->due <= now) {
			hand_back(self, session, i, TRUE);
			count++;
		} else {
			i++;
		}
	}
	return count;
}

/* TakeItemFromRepair: an unfinished repair handed back as it is (paid) */
gboolean
lf_shop_take_back(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	guint32 now;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_economy_player(session) == NULL)
		return refuse(error, "There is no one to hand it to.");
	now = lf_economy_now(session);
	for (i = 0; i < self->repairs->len; i++) {
		Repair *repair;

		repair = (Repair *)g_ptr_array_index(self->repairs, i);
		if (repair->item == item) {
			hand_back(self, session, i, repair->due <= now);
			return TRUE;
		}
	}
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "That is not being repaired here.");
	return FALSE;
}

/* --- identifying --- */

gboolean
lf_shop_identify(
	LfShop     *self,
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	LfEntity *player;
	gint price;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = check_trade(self, session, error);
	if (player == NULL)
		return FALSE;
	if (!lf_item_collection_contains(lf_entity_get_items(player), item))
		return refuse(error, "You can only show what you carry.");
	if (lf_item_is_identified(item))
		return refuse(error, "That does not need to be identified.");
	price = lf_trade_get_price(session, item, LF_TRADE_MODE_IDENTIFY, lf_shop_get_quality(self),
	                           lf_shop_get_guild_faction(self));
	if (lf_economy_gold_amount(session) < price)
		return refuse(error, "You do not have enough gold.");
	lf_economy_deduct_gold(session, price);
	lf_item_set_identified(item, TRUE);
	tally_mercantile(session);
	return TRUE;
}

/* --- shoplifting --- */

/*
 * lf_shop_steal:
 * DoSteal: the weight plus the count of the basket raises the chance of
 * being seen; Pickpocket is tallied; unseen, the goods are the player's
 * (the thieves' guild counts it); seen, the crime system takes a
 * witnessed theft and the goods stay.
 */
gboolean
lf_shop_steal(
	LfShop     *self,
	LfSession  *session,
	GPtrArray  *items,
	gboolean   *caught,
	GError    **error
){
	g_autoptr(GPtrArray) held = NULL;
	LfItemCollection *stock;
	LfPlayer *player;
	gint chance;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (caught != NULL)
		*caught = FALSE;
	player = lf_session_get_player(session);
	if (player == NULL)
		return refuse(error, "There is no one to steal.");
	if (items->len == 0)
		return refuse(error, "Nothing was chosen.");
	stock = lf_shop_get_stock(self, session);
	for (i = 0; i < items->len; i++)
		if (!lf_item_collection_contains(stock, LF_ITEM(g_ptr_array_index(items, i))))
			return refuse(error, "That is not on the shelves.");

	chance = lf_economy_shoplifting_chance(session, lf_shop_get_quality(self),
	                                       (gint)items_weight(items) + (gint)items->len);
	lf_player_tally_skill(player, LF_SKILL_PICKPOCKET, 1);
	if (lf_random_success_roll(self->random, chance)) {
		LfCrimeSystem *crime;

		if (caught != NULL)
			*caught = TRUE;
		crime = lf_session_get_crime(session);
		if (crime != NULL)
			lf_crime_system_commit(crime, session, LF_CRIME_THEFT, TRUE);
		return TRUE;
	}
	held = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add(held, g_object_ref(g_ptr_array_index(items, i)));
	for (i = 0; i < held->len; i++) {
		lf_item_collection_transfer(stock, LF_ITEM(g_ptr_array_index(held, i)),
		                            lf_entity_get_items(LF_ENTITY(player)));
		/* M13 (U13.8): what is shoplifted carries the stolen mark */
		lf_law_note_taken(session, LF_ITEM(g_ptr_array_index(held, i)),
		                  lf_entity_get_items(LF_ENTITY(player)));
		lf_economy_inventory_changed(session, "steal", LF_ITEM(g_ptr_array_index(held, i)));
	}
	return TRUE;
}

/* --- state --- */

GVariant *
lf_shop_save_state(LfShop *self)
{
	GVariantBuilder builder;
	GVariantBuilder repairs;
	guint i;

	g_return_val_if_fail(LF_IS_SHOP(self), NULL);

	g_variant_builder_init(&repairs, G_VARIANT_TYPE("av"));
	for (i = 0; i < self->repairs->len; i++) {
		GVariantBuilder entry;
		Repair *repair;

		repair = (Repair *)g_ptr_array_index(self->repairs, i);
		g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
		lf_economy_builder_add_owned(&entry, "item", lf_item_save_state(repair->item));
		g_variant_builder_add(&entry, "{sv}", "due", g_variant_new_uint32(repair->due));
		g_variant_builder_add(&repairs, "v", g_variant_builder_end(&entry));
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	lf_economy_builder_add_owned(&builder, "stock", lf_item_collection_save_state(self->stock));
	g_variant_builder_add(&builder, "{sv}", "stocked", g_variant_new_int32(self->stocked));
	g_variant_builder_add(&builder, "{sv}", "repairs", g_variant_builder_end(&repairs));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_shop_restore_state:
 * Everything is read and checked before the shop changes; a broken
 * state leaves the shop as it was.
 */
gboolean
lf_shop_restore_state(
	LfShop    *self,
	LfSession *session,
	GVariant  *state,
	GError   **error
){
	g_autoptr(LfItemCollection) stock = NULL;
	g_autoptr(GPtrArray) repairs = NULL;
	g_autoptr(GVariant) stock_state = NULL;
	g_autoptr(GVariant) repair_states = NULL;
	LfItemTemplateTable *templates;
	gint32 stocked;
	gsize i;

	g_return_val_if_fail(LF_IS_SHOP(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) || templates == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "shop: the state is not a{sv} or there are no item templates");
		return FALSE;
	}
	stock = lf_item_collection_new();
	stock_state = g_variant_lookup_value(state, "stock", G_VARIANT_TYPE("av"));
	if (stock_state != NULL && !lf_item_collection_restore_state(stock, templates, stock_state, error))
		return FALSE;
	if (!g_variant_lookup(state, "stocked", "i", &stocked))
		stocked = -1;

	repairs = g_ptr_array_new_with_free_func(repair_free);
	repair_states = g_variant_lookup_value(state, "repairs", G_VARIANT_TYPE("av"));
	for (i = 0; repair_states != NULL && i < g_variant_n_children(repair_states); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) item_state = NULL;
		Repair *repair;
		LfItem *item;
		guint32 due;

		boxed = g_variant_get_child_value(repair_states, i);
		entry = g_variant_get_variant(boxed);
		item_state = g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT) ?
		             g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT) : NULL;
		if (item_state == NULL || !g_variant_lookup(entry, "due", "u", &due)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "shop: a broken repair");
			return FALSE;
		}
		item = lf_item_new_from_state(templates, item_state, error);
		if (item == NULL)
			return FALSE;
		repair = g_new0(Repair, 1);
		repair->item = item;
		repair->due = due;
		g_ptr_array_add(repairs, repair);
	}

	/* --- commit --- */
	g_set_object(&self->stock, stock);
	self->stocked = stocked;
	g_ptr_array_unref(self->repairs);
	self->repairs = (GPtrArray *)g_steal_pointer(&repairs);
	return TRUE;
}

void
lf_shop_set_purse(
	LfShop *self,
	gint    purse
){
	g_return_if_fail(LF_IS_SHOP(self));
	self->purse = purse < 0 ? -1 : purse;
}

gint
lf_shop_get_purse(LfShop *self)
{
	g_return_val_if_fail(LF_IS_SHOP(self), -1);
	return self->purse;
}
