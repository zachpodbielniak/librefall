/*
 * lf-economy.c - the game's commerce: shops, the bank, taverns, training
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 *
 *   - Game/UserInterfaceWindows/DaggerfallTavernWindow.cs: renting a
 *     room (CalculateRoomCost, Heart's Day, 350 days at most, the trade
 *     price, free for knights: KnightlyOrder.FreeTavernRooms), food and drink (prices, holidays, health, hunger);
 *   - Game/UserInterfaceWindows/DaggerfallGuildServiceTraining.cs and
 *     Game/Guilds/Guild.cs: training (price, cooldown, cap, three hours,
 *     fatigue, the tally);
 *   - Game/Entities/PlayerEntity.cs: the daily bookkeeping (regional
 *     prices, expired rooms, overdue loans) and RemoveExpiredRentedRooms;
 *   - Game/Formulas/FormulaHelper.cs: RandomizeInitialRegionalPrices,
 *     UpdateRegionalPrices;
 *   - Game/PlayerActivate.cs: ActivateLootContainer (shop shelves and
 *     house containers) and PresentShopQuality;
 *   - Internal/DaggerfallInterior.cs: AddFurnitureAction (which interior
 *     models are shelves and private containers).
 *
 * The economy follows the session through hooks: entering an interior
 * collects its furniture and tells the shop's quality, activating a
 * shelf or a private container (a hit on static geometry inside a piece
 * of furniture) opens the trade window or the container, items taken
 * from a closed shop's shelves leave its stock.  Shops, rooms and
 * registered buildings are keyed by the town's map pixel and the
 * building key, since building keys repeat between towns.  Every roll
 * draws from the economy's own random stream (seeded from the session
 * seed), so commerce never shifts combat, loot or AI.  See
 * docs/economy/00_index.org.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"

#include <string.h>

/* a rented room */
typedef struct {
	gint    map_x;
	gint    map_y;
	gint    key;
	guint32 expiry;     /* classic minute */
} Room;

/* a furniture container and the day it was stocked (0: never, -1: the
 * player's own, never stocked) */
typedef struct {
	LfContainer *container;   /* owned */
	gint         stocked;
	gint         shop_key;    /* shelves: the shop's key, else LF_BUILDING_KEY_NONE */
} Furnished;

enum {
	SIGNAL_TRADE_REQUESTED,
	SIGNAL_SHOP_QUALITY,
	SIGNAL_BOOKSHELF_OPENED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfEconomy {
	GObject      parent_instance;

	LfSession   *session;      /* weak */
	LfBank      *bank;         /* owned */
	LfRandom    *random;       /* owned: the economy's own stream */
	LfTextRsc   *text;         /* owned, nullable: TEXT.RSC loaded once */
	gboolean     text_tried;

	GHashTable  *buildings;    /* "x,y:key" -> LfBuildingInfo (owned) */
	GHashTable  *shops;        /* "x,y:key" -> LfShop (owned) */
	GArray      *rooms;        /* Room */
	guint32      last_training;
	guint32      last_meal;
	gint         prices[LF_REGION_COUNT];
	guint32      last_day;     /* classic day of the last daily update, 0 none */

	/* the active interior's furniture */
	GArray      *furniture;    /* LfEconomyFurniture */
	gint         furniture_key;
	gint         furniture_type;
	GHashTable  *containers;   /* guint64 load id (boxed) -> Furnished */
	GHashTable  *bookshelves;  /* M8 (U8.8): guint64 load id (boxed) -> GArray of gint book ids */

	/* hooks */
	LfHookBus   *hooks;        /* owned */
	guint        enter_hook;
	guint        exit_hook;
	guint        activate_hook;
	guint        picked_hook;
};

G_DEFINE_FINAL_TYPE(LfEconomy, lf_economy, G_TYPE_OBJECT)

static void
furnished_free(gpointer data)
{
	Furnished *f;

	f = (Furnished *)data;
	g_clear_object(&f->container);
	g_free(f);
}

static void
lf_economy_dispose(GObject *object)
{
	LfEconomy *self;

	self = LF_ECONOMY(object);
	if (self->hooks != NULL) {
		if (self->enter_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->enter_hook);
		if (self->exit_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->exit_hook);
		if (self->activate_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->activate_hook);
		if (self->picked_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->picked_hook);
		self->enter_hook = 0;
		self->exit_hook = 0;
		self->activate_hook = 0;
		self->picked_hook = 0;
	}
	g_clear_object(&self->hooks);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->bank);
	g_clear_object(&self->random);
	g_clear_object(&self->text);
	g_clear_pointer(&self->buildings, g_hash_table_unref);
	g_clear_pointer(&self->shops, g_hash_table_unref);
	g_clear_pointer(&self->containers, g_hash_table_unref);
	g_clear_pointer(&self->bookshelves, g_hash_table_unref);
	g_clear_pointer(&self->rooms, g_array_unref);
	g_clear_pointer(&self->furniture, g_array_unref);
	G_OBJECT_CLASS(lf_economy_parent_class)->dispose(object);
}

static void
lf_economy_class_init(LfEconomyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_economy_dispose;

	signals[SIGNAL_TRADE_REQUESTED] = g_signal_new("trade-requested",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_TRADE_MODE, G_TYPE_INT);
	signals[SIGNAL_SHOP_QUALITY] = g_signal_new("shop-quality",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
	/* M8 (U8.8): a bookshelf the player may read (the load id) */
	signals[SIGNAL_BOOKSHELF_OPENED] = g_signal_new("bookshelf-opened",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_UINT64);
}

static guint
guint64_hash(gconstpointer key)
{
	return g_int64_hash(key);
}

static gboolean
guint64_equal(
	gconstpointer a,
	gconstpointer b
){
	return g_int64_equal(a, b);
}

static void
lf_economy_init(LfEconomy *self)
{
	self->bank = lf_bank_new();
	self->random = lf_random_new(LF_ECONOMY_RANDOM_STREAM);
	self->buildings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                        (GDestroyNotify)lf_building_info_free);
	self->shops = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->containers = g_hash_table_new_full(guint64_hash, guint64_equal, g_free, furnished_free);
	self->bookshelves = g_hash_table_new_full(guint64_hash, guint64_equal, g_free,
	                                          (GDestroyNotify)g_array_unref);
	self->rooms = g_array_new(FALSE, FALSE, sizeof(Room));
	self->furniture = g_array_new(FALSE, FALSE, sizeof(LfEconomyFurniture));
	self->furniture_key = LF_BUILDING_KEY_NONE;
	self->furniture_type = -1;
}

/* =========================================================================
 * Small helpers
 * ========================================================================= */

/* the current town's map pixel (-1, -1 without a world) */
static void
town_pixel(
	LfEconomy *self,
	gint      *map_x,
	gint      *map_y
){
	LfWorld *world;

	*map_x = -1;
	*map_y = -1;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL && !lf_world_get_map_pixel(world, map_x, map_y)) {
		*map_x = -1;
		*map_y = -1;
	}
}

/* "x,y:key" of @key in the current town */
static gchar *
town_key(
	LfEconomy *self,
	gint       key
){
	gint map_x;
	gint map_y;

	town_pixel(self, &map_x, &map_y);
	return g_strdup_printf("%d,%d:%d", map_x, map_y, key);
}

static gboolean
refuse(
	GError      **error,
	const gchar  *message
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, message);
	return FALSE;
}

LfRandom *
lf_economy_get_random(LfEconomy *self)
{
	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	return self->random;
}

LfTextRsc *
lf_economy_get_text_rsc(LfEconomy *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	if (self->text != NULL || self->text_tried)
		return self->text;
	self->text_tried = TRUE;
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs == NULL)
		return NULL;
	bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", &error);
	if (bytes != NULL)
		self->text = lf_text_rsc_new_from_bytes(bytes, &error);
	if (self->text == NULL)
		g_debug("economy: no TEXT.RSC: %s", error != NULL ? error->message : "unknown");
	return self->text;
}

/* RandomizeInitialRegionalPrices: 750 .. 1250 per mille */
static void
randomize_prices(LfEconomy *self)
{
	g_autoptr(GArray) range = NULL;
	gint lo;
	gint hi;
	guint i;

	range = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "regional-price-range");
	lo = range->len > 0 ? g_array_index(range, gint, 0) : 750;
	hi = range->len > 1 ? g_array_index(range, gint, 1) : 1250;
	for (i = 0; i < LF_REGION_COUNT; i++)
		self->prices[i] = lf_random_range_inclusive(self->random, lo, hi);
}

/* =========================================================================
 * Construction
 * ========================================================================= */

static gboolean on_interior_enter(LfHookEvent *event, gpointer user_data);
static gboolean on_interior_exit(LfHookEvent *event, gpointer user_data);
static gboolean on_activate(LfHookEvent *event, gpointer user_data);
static gboolean on_item_picked_up(LfHookEvent *event, gpointer user_data);

LfEconomy *
lf_economy_new(LfSession *session)
{
	LfEconomy *self;
	LfHookBus *hooks;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfEconomy *)g_object_new(LF_TYPE_ECONOMY, NULL);
	g_set_weak_pointer(&self->session, session);
	if (session != NULL)
		lf_random_reseed(self->random, (guint64)lf_session_get_seed(session) ^ LF_ECONOMY_RANDOM_STREAM);
	randomize_prices(self);

	/* --- the session's hooks (weak user data: the economy disconnects) --- */
	hooks = session != NULL ? lf_session_get_hooks(session) : NULL;
	if (hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(hooks);
		self->enter_hook = lf_hook_bus_connect(hooks, LF_HOOK_INTERIOR_ENTER, on_interior_enter,
		                                       self, NULL, 0);
		self->exit_hook = lf_hook_bus_connect(hooks, LF_HOOK_INTERIOR_EXIT, on_interior_exit,
		                                      self, NULL, 0);
		self->activate_hook = lf_hook_bus_connect(hooks, LF_HOOK_ACTIVATE, on_activate, self,
		                                          NULL, 50);
		self->picked_hook = lf_hook_bus_connect(hooks, LF_HOOK_ITEM_PICKED_UP, on_item_picked_up,
		                                        self, NULL, 0);
	}
	return self;
}

LfBank *
lf_economy_get_bank(LfEconomy *self)
{
	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	return self->bank;
}

/* =========================================================================
 * Buildings and shops
 * ========================================================================= */

const LfBuildingInfo *
lf_economy_lookup_building(
	LfEconomy *self,
	gint       key
){
	g_autofree gchar *name = NULL;
	LfBuildingDirectory *buildings;
	const LfBuildingInfo *info;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	buildings = self->session != NULL ? lf_session_get_buildings(self->session) : NULL;
	info = buildings != NULL ? lf_building_directory_lookup(buildings, key) : NULL;
	if (info != NULL)
		return info;
	name = town_key(self, key);
	return (const LfBuildingInfo *)g_hash_table_lookup(self->buildings, name);
}

const LfBuildingInfo *
lf_economy_add_building(
	LfEconomy            *self,
	const LfBuildingInfo *building
){
	LfBuildingInfo *copy;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);
	g_return_val_if_fail(building != NULL, NULL);

	copy = lf_building_info_copy(building);
	g_hash_table_replace(self->buildings, town_key(self, building->key), copy);
	return copy;
}

GPtrArray *
lf_economy_get_buildings(LfEconomy *self)
{
	g_autofree gchar *prefix = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GPtrArray *out;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	town_pixel(self, &map_x, &map_y);
	prefix = g_strdup_printf("%d,%d:", map_x, map_y);
	out = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->buildings);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (g_str_has_prefix((const gchar *)key, prefix))
			g_ptr_array_add(out, value);
	return out;
}

/* a ship is a counter only while travel.airships is on; the yaml stays classic */
static gboolean
airship_trades(
	LfEconomy *self,
	gint       building_type
){
	gboolean on;

	if (building_type != (gint)LF_BUILDING_TYPE_SHIP)
		return FALSE;
	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "travel-airships", &on, NULL);
	return on;
}

static gboolean
building_trades(
	LfEconomy *self,
	gint       building_type
){
	return lf_economy_is_trading_type(building_type) || airship_trades(self, building_type);
}

LfShop *
lf_economy_get_shop(
	LfEconomy *self,
	gint       key
){
	g_autofree gchar *name = NULL;
	const LfBuildingInfo *info;
	LfShop *shop;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	name = town_key(self, key);
	shop = (LfShop *)g_hash_table_lookup(self->shops, name);
	if (shop != NULL)
		return shop;
	info = lf_economy_lookup_building(self, key);
	if (info == NULL || !building_trades(self, (gint)info->building_type))
		return NULL;
	shop = lf_shop_new(info);
	lf_shop_set_random(shop, self->random);
	g_hash_table_insert(self->shops, (gchar *)g_steal_pointer(&name), shop);
	return shop;
}

LfShop *
lf_economy_add_shop(
	LfEconomy            *self,
	const LfBuildingInfo *building
){
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);
	g_return_val_if_fail(building != NULL, NULL);

	if (!building_trades(self, (gint)building->building_type))
		return NULL;
	lf_economy_add_building(self, building);
	/* a fresh record replaces an older shop of the same key */
	name = town_key(self, building->key);
	g_hash_table_remove(self->shops, name);
	return lf_economy_get_shop(self, building->key);
}

gint
lf_economy_get_price_adjustment(
	LfEconomy *self,
	gint       region
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), 1000);

	if (region < 0 || region >= LF_REGION_COUNT)
		return 1000;
	return self->prices[region];
}

void
lf_economy_set_price_adjustment(
	LfEconomy *self,
	gint       region,
	gint       per_mille
){
	g_return_if_fail(LF_IS_ECONOMY(self));
	g_return_if_fail(region >= 0 && region < LF_REGION_COUNT);

	self->prices[region] = CLAMP(per_mille, 1, 100000);
}

GStrv
lf_economy_get_shop_quality_text(
	LfEconomy *self,
	gint       quality
){
	gint id;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	/* PresentShopQuality's manual thresholds, best text first */
	if (quality <= 3)
		id = LF_ECONOMY_TEXT_SHOP_QUALITY_WORST;
	else if (quality <= 7)
		id = LF_ECONOMY_TEXT_SHOP_QUALITY_WORST - 1;
	else if (quality <= 13)
		id = LF_ECONOMY_TEXT_SHOP_QUALITY_WORST - 2;
	else if (quality <= 17)
		id = LF_ECONOMY_TEXT_SHOP_QUALITY_BEST + 1;
	else
		id = LF_ECONOMY_TEXT_SHOP_QUALITY_BEST;
	return lf_economy_text_lines(self->session, id, NULL);
}

/* =========================================================================
 * Taverns
 * ========================================================================= */

/* the room of @key in the current town, or NULL */
static Room *
find_room(
	LfEconomy *self,
	gint       key
){
	gint map_x;
	gint map_y;
	guint i;

	town_pixel(self, &map_x, &map_y);
	for (i = 0; i < self->rooms->len; i++) {
		Room *room;

		room = &g_array_index(self->rooms, Room, i);
		if (room->map_x == map_x && room->map_y == map_y && room->key == key)
			return room;
	}
	return NULL;
}

/* the tavern @key of the current town, or a refusal */
static const LfBuildingInfo *
tavern(
	LfEconomy  *self,
	gint        key,
	GError    **error
){
	const LfBuildingInfo *info;

	info = lf_economy_lookup_building(self, key);
	if (info == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no tavern %d here.", key);
		return NULL;
	}
	if (info->building_type != LF_BUILDING_TYPE_TAVERN) {
		refuse(error, "That is not a tavern.");
		return NULL;
	}
	return info;
}

/*
 * room_cost:
 * CalculateRoomCost: 7 gold a day; a stay over Heart's Day (day 46)
 * does not pay that day.
 */
static gint
room_cost(
	guint32 now,
	gint    days
){
	gint per_day;
	gint day;

	per_day = lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "tavern/room-cost-per-day", 7);
	day = lf_economy_day_of_year(now);
	if (day <= 46 && day + days > 46)
		return per_day * (days - 1);
	return per_day * days;
}

/*
 * knight_room:
 * M6 integration: DaggerfallTavernWindow's KnightlyOrder.FreeTavernRooms
 * (a high enough rank, or the order of the region the player is in).
 */
static gboolean
knight_room(LfEconomy *self)
{
	LfGuildManager *guilds;
	LfGuild *knight;

	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	knight = guilds != NULL ? lf_guild_manager_get_membership(guilds, LF_GUILD_KIND_KNIGHTLY_ORDER) : NULL;
	return knight != NULL && lf_guild_free_tavern_rooms(knight, lf_economy_player_region(self->session));
}

gint
lf_economy_get_room_price(
	LfEconomy *self,
	gint       key,
	gint       days
){
	const LfBuildingInfo *info;

	g_return_val_if_fail(LF_IS_ECONOMY(self), 0);

	info = lf_economy_lookup_building(self, key);
	if (info == NULL || days < 1)
		return 0;
	if (knight_room(self))
		return 0;
	return lf_economy_trade_price(self->session, room_cost(lf_economy_now(self->session), days),
	                              CLAMP(info->quality, 1, 20), FALSE);
}

gboolean
lf_economy_rent_room(
	LfEconomy  *self,
	gint        key,
	gint        days,
	GError    **error
){
	const LfBuildingInfo *info;
	Room *room;
	guint32 now;
	gint rented;
	gint price;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->session == NULL || lf_economy_player(self->session) == NULL)
		return refuse(error, "There is no one to rent a room for.");
	info = tavern(self, key, error);
	if (info == NULL)
		return FALSE;
	if (days < 1)
		return refuse(error, "Name the nights to stay.");

	/* --- days already rented count against the 350 days --- */
	now = lf_economy_now(self->session);
	room = find_room(self, key);
	rented = 0;
	if (room != NULL && room->expiry > now)
		rented = (gint)((room->expiry - now) / LF_ECONOMY_MINUTES_PER_DAY);
	if (days + rented > lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "tavern/room-max-days", 350))
		return refuse(error, "You cannot rent a room that far ahead.");

	price = lf_economy_get_room_price(self, key, days);
	if (lf_economy_gold_amount(self->session) < price)
		return refuse(error, "You do not have enough gold.");
	lf_economy_deduct_gold(self->session, price);
	if (price == 0)
		lf_session_post_message(self->session, knight_room(self) ? "The room is free for a knight such as you."
		                                                         : "The room is free for Heart's Day.");

	/* --- a new room, or more nights in the old one --- */
	if (room != NULL && room->expiry > now) {
		room->expiry += (guint32)days * LF_ECONOMY_MINUTES_PER_DAY;
	} else {
		Room fresh;

		if (room != NULL) {
			room->expiry = now + (guint32)days * LF_ECONOMY_MINUTES_PER_DAY;
		} else {
			town_pixel(self, &fresh.map_x, &fresh.map_y);
			fresh.key = key;
			fresh.expiry = now + (guint32)days * LF_ECONOMY_MINUTES_PER_DAY;
			g_array_append_val(self->rooms, fresh);
		}
	}
	return TRUE;
}

gboolean
lf_economy_has_room(
	LfEconomy *self,
	gint       key
){
	Room *room;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);

	room = find_room(self, key);
	return room != NULL && room->expiry > lf_economy_now(self->session);
}

guint32
lf_economy_get_room_expiry(
	LfEconomy *self,
	gint       key
){
	Room *room;

	g_return_val_if_fail(LF_IS_ECONOMY(self), 0);

	room = find_room(self, key);
	return room != NULL && room->expiry > lf_economy_now(self->session) ? room->expiry : 0;
}

/*
 * lf_economy_buy_food:
 * FoodAndDrink_OnItemPicked: once in four hours; New Life is free,
 * Harvest's End half price (at least 1); the meal heals twice its price.
 * DFU asks the holiday of region 0 here; kept.
 */
gboolean
lf_economy_buy_food(
	LfEconomy  *self,
	gint        key,
	guint       item,
	GError    **error
){
	g_autoptr(GArray) prices = NULL;
	LfEntity *player;
	guint32 now;
	gint price;
	gint holiday;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = lf_economy_player(self->session);
	if (player == NULL)
		return refuse(error, "There is no one to serve.");
	if (tavern(self, key, error) == NULL)
		return FALSE;
	prices = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "tavern/food-prices");
	if (item >= prices->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "The tavern has no dish %u.", item);
		return FALSE;
	}
	now = lf_economy_now(self->session);
	if (self->last_meal != 0 &&
	    now - self->last_meal < (guint32)lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE,
	                                                          "tavern/meal-interval-minutes", 240))
		return refuse(error, "You are not hungry.");

	price = g_array_index(prices, gint, item);
	holiday = lf_economy_holiday(now, 0);
	if (holiday == lf_economy_holiday_id("harvest-end"))
		price = MAX(price >> 1, 1);
	if (holiday == lf_economy_holiday_id("new-life"))
		price = 0;
	if (lf_economy_gold_amount(self->session) < price)
		return refuse(error, "You do not have enough gold.");
	lf_economy_deduct_gold(self->session, price);
	lf_entity_set_health(player, MIN(lf_entity_get_health(player) +
	                                 2 * g_array_index(prices, gint, item),
	                                 lf_entity_get_max_health(player)));
	self->last_meal = now;
	return TRUE;
}

gboolean
lf_economy_buy_drink(
	LfEconomy  *self,
	gint        key,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return lf_economy_buy_food(self, key, 0, error);
}

/* =========================================================================
 * Training
 * ========================================================================= */

/* whether a table has a node at @path */
static gboolean
table_has(
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;

	node = lf_tables_lookup(lf_tables_get_default(), table, path);
	return node != NULL;
}

/* the deity of a temple faction (its own id or its parent's), 0 none */
static gint
deity_of(
	LfEconomy *self,
	gint       faction
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent_path = NULL;
	LfFactionTable *factions;
	gint parent;

	path = g_strdup_printf("deities/%d", faction);
	if (table_has(LF_ECONOMY_TRAINING_TABLE, path))
		return faction;
	factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	parent = factions != NULL ? lf_faction_table_get_parent(factions, faction) : 0;
	if (parent <= 0)
		return 0;
	parent_path = g_strdup_printf("deities/%d", parent);
	return table_has(LF_ECONOMY_TRAINING_TABLE, parent_path) ? parent : 0;
}

/*
 * training_list:
 * The skills a trainer teaches (GetTrainingSkills): a temple by its
 * deity, a guild by its kind.  NULL when the trainer is unknown: then
 * any skill may be taught (a trainer outside the guilds' lists, a
 * script's training).
 */
static GStrv
training_list(
	LfEconomy *self,
	gint       faction
){
	g_autofree gchar *path = NULL;
	LfGuildManager *guilds;
	LfGuildKind kind;
	const gchar *nick;
	gint deity;

	if (faction <= 0)
		return NULL;
	deity = deity_of(self, faction);
	if (deity > 0) {
		path = g_strdup_printf("deities/%d", deity);
		return lf_economy_table_strings(LF_ECONOMY_TRAINING_TABLE, path);
	}
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	kind = guilds != NULL ? lf_guild_manager_get_guild_kind(guilds, faction) : LF_GUILD_KIND_NONE;
	nick = lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)kind);
	if (kind == LF_GUILD_KIND_NONE || nick == NULL)
		return NULL;
	path = g_strdup_printf("guilds/%s", nick);
	if (!table_has(LF_ECONOMY_TRAINING_TABLE, path))
		return NULL;
	return lf_economy_table_strings(LF_ECONOMY_TRAINING_TABLE, path);
}

GArray *
lf_economy_get_training_skills(
	LfEconomy *self,
	gint       trainer_faction
){
	g_auto(GStrv) list = NULL;
	GArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	list = training_list(self, trainer_faction);
	if (list == NULL) {
		gint skill;

		for (skill = 0; skill < LF_SKILL_COUNT; skill++)
			g_array_append_val(out, skill);
		return out;
	}
	for (i = 0; list[i] != NULL; i++) {
		gint skill;

		if (lf_enum_from_nick(LF_TYPE_SKILL, list[i], &skill))
			g_array_append_val(out, skill);
	}
	return out;
}

/* whether @skill is in @list (a NULL list teaches everything) */
static gboolean
teaches(
	GStrv   list,
	LfSkill skill
){
	const gchar *nick;
	guint i;

	if (list == NULL)
		return TRUE;
	nick = lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill);
	for (i = 0; nick != NULL && list[i] != NULL; i++)
		if (g_strcmp0(list[i], nick) == 0)
			return TRUE;
	return FALSE;
}

static gint
training_cost(
	LfEconomy *self,
	gboolean   member
){
	LfEntity *player;
	gint level;

	player = lf_economy_player(self->session);
	level = player != NULL ? MAX(lf_entity_get_level(player), 1) : 1;
	return level * lf_economy_table_int(LF_ECONOMY_TRAINING_TABLE,
	                                    member ? "member-cost-per-level" : "non-member-cost-per-level",
	                                    member ? 100 : 400);
}

/*
 * lf_economy_get_training_price:
 * Guild.GetTrainingPrice for the cheapest trainer of @skill the player
 * can use: a member's price when one of the player's guilds teaches it,
 * else a stranger's.
 */
gint
lf_economy_get_training_price(
	LfEconomy *self,
	LfSkill    skill
){
	g_autoptr(GArray) memberships = NULL;
	LfGuildManager *guilds;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), 0);

	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	memberships = guilds != NULL ? lf_guild_manager_get_memberships(guilds) : NULL;
	for (i = 0; memberships != NULL && i < memberships->len; i++) {
		g_auto(GStrv) list = NULL;

		list = training_list(self, g_array_index(memberships, gint, i));
		if (list != NULL && teaches(list, skill))
			return training_cost(self, TRUE);
	}
	return training_cost(self, FALSE);
}

gint
lf_economy_get_trainer_price(
	LfEconomy *self,
	gint       trainer_faction
){
	LfGuildManager *guilds;
	gboolean member;

	g_return_val_if_fail(LF_IS_ECONOMY(self), 0);

	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	member = guilds != NULL && trainer_faction > 0 &&
	         lf_guild_manager_is_member(guilds, trainer_faction);
	return training_cost(self, member);
}

/*
 * lf_economy_train:
 * TrainingService and TrainSkill: the trainer must teach the skill, the
 * last session must be twelve hours ago, the purse must hold the price
 * and the permanent skill must not pass the cap (50).  Then: pay, note
 * the time, three hours pass, fatigue drops, the skill is tallied by a
 * d11 + 9 times its advancement multiplier (the skill rises at the next
 * level check).
 */
gboolean
lf_economy_train(
	LfEconomy  *self,
	LfSkill     skill,
	gint        trainer_faction,
	GError    **error
){
	g_auto(GStrv) list = NULL;
	g_autoptr(GArray) tally_range = NULL;
	LfWorldTime *clock;
	LfPlayer *player;
	LfEntity *entity;
	guint32 now;
	gint price;
	gint tally;
	gint lo;
	gint hi;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (player == NULL)
		return refuse(error, "There is no one to train.");
	if ((gint)skill < 0 || (gint)skill >= LF_SKILL_COUNT)
		return refuse(error, "That is not a skill.");
	entity = LF_ENTITY(player);
	list = training_list(self, trainer_faction);
	if (!teaches(list, skill))
		return refuse(error, "That skill is not taught here.");

	now = lf_economy_now(self->session);
	if (self->last_training != 0 &&
	    now - self->last_training < (guint32)lf_economy_table_int(LF_ECONOMY_TRAINING_TABLE,
	                                                              "cooldown-minutes", 720))
		return refuse(error, "You have trained too recently; come back later.");
	price = lf_economy_get_trainer_price(self, trainer_faction);
	if (lf_economy_gold_amount(self->session) < price)
		return refuse(error, "You do not have enough gold.");
	if (lf_entity_get_skill(entity, skill) > lf_economy_table_int(LF_ECONOMY_TRAINING_TABLE, "max-skill", 50))
		return refuse(error, "You are too skilled to learn more here.");

	/* --- pay, then the three hours of the lesson --- */
	lf_economy_deduct_gold(self->session, price);
	self->last_training = now;
	clock = lf_session_get_world_time(self->session);
	if (clock != NULL)
		lf_world_time_raise_time(clock, 3600.0 * (gdouble)lf_economy_table_int(LF_ECONOMY_TRAINING_TABLE,
		                                                                        "hours", 3));
	lf_entity_set_fatigue(entity, MAX(lf_entity_get_fatigue(entity) -
	                                  lf_economy_table_int(LF_ECONOMY_TRAINING_TABLE, "fatigue-loss", 1980), 0));
	tally_range = lf_economy_table_ints(LF_ECONOMY_TRAINING_TABLE, "tally-range");
	lo = tally_range->len > 0 ? g_array_index(tally_range, gint, 0) : 10;
	hi = tally_range->len > 1 ? g_array_index(tally_range, gint, 1) : 20;
	tally = lf_random_range_inclusive(self->random, lo, hi) *
	        lf_formulas_skill_advancement_multiplier(skill);
	lf_player_tally_skill(player, skill, tally);
	lf_session_post_message(self->session, "You have finished your training.");
	return TRUE;
}

/* =========================================================================
 * Furniture
 * ========================================================================= */

void
lf_economy_set_furniture(
	LfEconomy *self,
	gint       building_key,
	gint       building_type,
	GArray    *furniture
){
	g_return_if_fail(LF_IS_ECONOMY(self));

	g_array_set_size(self->furniture, 0);
	if (furniture != NULL && furniture->len > 0)
		g_array_append_vals(self->furniture, furniture->data, furniture->len);
	self->furniture_key = building_key;
	self->furniture_type = building_type;
}

GArray *
lf_economy_get_furniture(LfEconomy *self)
{
	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	return self->furniture;
}

LfContainer *
lf_economy_get_furniture_container(
	LfEconomy *self,
	guint64    load_id
){
	Furnished *f;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	f = (Furnished *)g_hash_table_lookup(self->containers, &load_id);
	return f != NULL ? f->container : NULL;
}

/* the record of a piece's container, created on first use */
static Furnished *
furnished(
	LfEconomy                *self,
	const LfEconomyFurniture *piece
){
	Furnished *f;
	guint64 *key;
	gfloat bottom[3];

	f = (Furnished *)g_hash_table_lookup(self->containers, &piece->load_id);
	if (f != NULL)
		return f;
	bottom[0] = (piece->lo[0] + piece->hi[0]) * 0.5f;
	bottom[1] = piece->lo[1];
	bottom[2] = (piece->lo[2] + piece->hi[2]) * 0.5f;
	f = g_new0(Furnished, 1);
	f->container = lf_container_new(piece->kind, piece->load_id, bottom);
	f->shop_key = LF_BUILDING_KEY_NONE;
	key = g_new(guint64, 1);
	*key = piece->load_id;
	g_hash_table_insert(self->containers, key, f);
	return f;
}

/* whether the player owns the house @key of the current region */
static gboolean
owned_house(
	LfEconomy *self,
	gint       key
){
	gint region;

	region = lf_economy_player_region(self->session);
	return region >= 0 && lf_bank_owns_house(self->bank, region) &&
	       lf_bank_get_house_key(self->bank, region) == key;
}

/*
 * lf_economy_use_furniture:
 * The piece whose bounds (10 cm of slack) hold @point; the smallest
 * wins where pieces overlap.
 */
gboolean
lf_economy_use_furniture(
	LfEconomy    *self,
	LfSession    *session,
	const gfloat *point
){
	const LfEconomyFurniture *best;
	gfloat best_volume;
	Furnished *f;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	best = NULL;
	best_volume = G_MAXFLOAT;
	for (i = 0; i < self->furniture->len; i++) {
		const LfEconomyFurniture *piece;
		gfloat volume;
		gint axis;
		gboolean inside;

		piece = &g_array_index(self->furniture, LfEconomyFurniture, i);
		inside = TRUE;
		for (axis = 0; axis < 3; axis++)
			if (point[axis] < piece->lo[axis] - 0.1f || point[axis] > piece->hi[axis] + 0.1f)
				inside = FALSE;
		if (!inside)
			continue;
		volume = (piece->hi[0] - piece->lo[0]) * (piece->hi[1] - piece->lo[1]) *
		         (piece->hi[2] - piece->lo[2]);
		if (volume < best_volume) {
			best = piece;
			best_volume = volume;
		}
	}
	if (best == NULL)
		return FALSE;

	/* --- M8 (U8.8): a library's, guild hall's or temple's bookshelf --- */
	if (best->bookshelf) {
		g_autoptr(GError) refusal = NULL;

		if (!lf_economy_bookshelf_allowed(self, session, &refusal))
			lf_session_post_message(session, refusal->message);
		else
			g_signal_emit(self, signals[SIGNAL_BOOKSHELF_OPENED], 0, best->load_id);
		return TRUE;
	}

	/* --- shop shelves: an open shop trades, a closed one is robbed --- */
	if (best->kind == LF_CONTAINER_KIND_SHOP_SHELVES) {
		LfShop *shop;
		LfItemCollection *stock;
		LfItemCollection *shelf;

		shop = lf_economy_get_shop(self, self->furniture_key);
		if (shop == NULL)
			return FALSE;
		if (lf_shop_is_open(shop, session)) {
			g_signal_emit(self, signals[SIGNAL_TRADE_REQUESTED], 0, LF_TRADE_MODE_BUY,
			              self->furniture_key);
			return TRUE;
		}
		stock = lf_shop_get_stock(shop, session);
		f = furnished(self, best);
		f->shop_key = self->furniture_key;
		shelf = lf_container_get_items(f->container);
		lf_item_collection_clear(shelf);
		for (i = 0; i < lf_item_collection_get_count(stock); i++)
			lf_item_collection_add(shelf, lf_item_collection_get_item(stock, i));
		lf_session_open_container(session, f->container);
		return TRUE;
	}

	/* --- house containers: the player's own keep, others are stocked daily --- */
	f = furnished(self, best);
	if (owned_house(self, self->furniture_key)) {
		f->stocked = -1;
	} else {
		gint today;

		today = lf_economy_stocked_date(lf_economy_now(session));
		if (f->stocked >= 0 && f->stocked < today) {
			lf_economy_stock_house_container(session, self->random, lf_container_get_items(f->container),
			                                 self->furniture_type, (gint)(best->model_id % 100u));
			f->stocked = today;
		}
		if (lf_item_collection_get_count(lf_container_get_items(f->container)) == 0)
			return TRUE;
		{
			g_autofree gchar *text = NULL;

			text = lf_economy_text(session, LF_ECONOMY_TEXT_PRIVATE_PROPERTY, NULL);
			lf_session_post_message(session, text != NULL ? text : "This is private property.");
		}
	}
	lf_session_open_container(session, f->container);
	return TRUE;
}

/* =========================================================================
 * Hooks
 * ========================================================================= */

/*
 * on_interior_enter:
 * The interior's furniture from its RMB block (the event names the
 * block and the record), then PresentShopQuality for shops: the
 * "shop-quality" signal (the windows' popup) or HUD lines, as
 * ui.shop-quality says.
 */
static gboolean
on_interior_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GArray) furniture = NULL;
	g_autoptr(GError) error = NULL;
	const LfBuildingInfo *info;
	LfEconomy *self;
	LfBlocksFile *blocks;
	LfWorld *world;
	const gchar *name;
	guint index;
	gint record;
	gint type;
	gint key;

	self = LF_ECONOMY(user_data);
	if (self->session == NULL)
		return FALSE;
	record = (gint)lf_hook_event_get_int(event, "building-index", -1);
	type = (gint)lf_hook_event_get_int(event, "building-type", -1);
	key = lf_building_directory_make_key((guint)lf_hook_event_get_int(event, "block-x", 0),
	                                     (guint)lf_hook_event_get_int(event, "block-y", 0),
	                                     (guint)MAX(record, 0));
	name = lf_hook_event_get_string(event, "block-name");
	world = lf_session_get_world(self->session);
	blocks = world != NULL ? lf_world_get_blocks(world) : NULL;

	/* --- the furniture --- */
	if (name != NULL && blocks != NULL && record >= 0 && lf_blocks_file_find_block(blocks, name, &index))
		block = lf_blocks_file_get_rmb(blocks, index, &error);
	if (block != NULL)
		furniture = lf_economy_collect_furniture(block, (guint)record, key, type,
		                                         owned_house(self, key),
		                                         lf_session_get_assets(self->session));
	lf_economy_set_furniture(self, key, type, furniture);

	/* --- the shop's quality --- */
	info = lf_economy_lookup_building(self, key);
	if (info != NULL && lf_economy_is_shop_type((gint)info->building_type)) {
		LfShopQualityPresentation how;

		how = LF_SHOP_QUALITY_PRESENTATION_POPUP;
		g_object_get(lf_session_get_config(self->session), "ui-shop-quality", &how, NULL);
		if (how == LF_SHOP_QUALITY_PRESENTATION_HUD) {
			g_auto(GStrv) lines = NULL;
			gint delay;
			guint i;

			/* AddHUDText(text, ShopQualityHUDDelay) */
			delay = 4;
			g_object_get(lf_session_get_config(self->session), "ui-shop-quality-hud-delay", &delay, NULL);
			lines = lf_economy_get_shop_quality_text(self, CLAMP(info->quality, 1, 20));
			for (i = 0; lines != NULL && lines[i] != NULL; i++)
				lf_session_post_message_for(self->session, lines[i], (gdouble)delay);
		} else if (how == LF_SHOP_QUALITY_PRESENTATION_POPUP) {
			g_signal_emit(self, signals[SIGNAL_SHOP_QUALITY], 0, key, CLAMP(info->quality, 1, 20));
		}
	}
	return FALSE;
}

static gboolean
on_interior_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_economy_set_furniture(LF_ECONOMY(user_data), LF_BUILDING_KEY_NONE, -1, NULL);
	return FALSE;
}

/* a hit on static geometry inside the active interior's furniture */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEconomy *self;
	gfloat point[3];

	self = LF_ECONOMY(user_data);
	if (self->session == NULL || self->furniture->len == 0 ||
	    !lf_hook_event_get_boolean(event, "hit", FALSE) ||
	    lf_hook_event_get_int(event, "load-id", -1) != -1 ||
	    lf_hook_event_get_double(event, "distance", 1e9) > (gdouble)LF_LOOT_SYSTEM_REACH)
		return FALSE;
	point[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	point[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	point[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	return lf_economy_use_furniture(self, self->session, point);
}

/* an item taken from a closed shop's shelves leaves the shop's stock */
static gboolean
on_item_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEconomy *self;
	Furnished *f;
	LfShop *shop;
	LfItemCollection *stock;
	LfItem *item;
	guint64 load_id;

	self = LF_ECONOMY(user_data);
	load_id = (guint64)lf_hook_event_get_int(event, "container-load-id", 0);
	f = (Furnished *)g_hash_table_lookup(self->containers, &load_id);
	if (f == NULL || f->shop_key == LF_BUILDING_KEY_NONE)
		return FALSE;
	shop = lf_economy_get_shop(self, f->shop_key);
	if (shop == NULL)
		return FALSE;
	stock = lf_shop_get_stock(shop, NULL);
	item = lf_item_collection_find(stock, (guint64)lf_hook_event_get_int(event, "uid", 0));
	if (item != NULL)
		lf_item_collection_remove(stock, item);
	return FALSE;
}

/* =========================================================================
 * The clock
 * ========================================================================= */

/*
 * update_prices:
 * UpdateRegionalPrices once per day passed: the price of a region with
 * a ruling faction drifts 2 % up or down against the merchants' power,
 * clamped to 250 .. 4000 per mille.
 */
static void
update_prices(
	LfEconomy *self,
	gint       days
){
	g_autoptr(GArray) clamp = NULL;
	const LfFactionData *merchants;
	LfFactionTable *factions;
	gint lo;
	gint hi;
	gint region;

	factions = lf_session_get_factions(self->session);
	merchants = factions != NULL ?
	            lf_faction_table_get_faction(factions,
	                                         lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE,
	                                                              "merchants-faction", 510)) : NULL;
	if (merchants == NULL)
		return;
	clamp = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "regional-price-clamp");
	lo = clamp->len > 0 ? g_array_index(clamp, gint, 0) : 250;
	hi = clamp->len > 1 ? g_array_index(clamp, gint, 1) : 4000;
	days = MIN(days, lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "regional-price-max-days", 360));
	for (region = 0; region < LF_REGION_COUNT; region++) {
		const LfFactionData *ruler;
		gint id;
		gint j;

		id = lf_faction_table_get_region_faction(factions, region);
		ruler = id > 0 ? lf_faction_table_get_faction(factions, id) : NULL;
		if (ruler == NULL)
			continue;
		for (j = 0; j < days; j++) {
			gint rise;

			rise = (merchants->power - ruler->power) / 5 + 50 - (self->prices[region] - 1000) / 25;
			if (!lf_random_success_roll(self->random, rise))
				self->prices[region] = 49 * self->prices[region] / 50;
			else
				self->prices[region] = 51 * self->prices[region] / 50;
			self->prices[region] = CLAMP(self->prices[region], lo, hi);
		}
	}
}

/*
 * lf_economy_update:
 * PlayerEntity's daily bookkeeping when the day changes: regional
 * prices drift, expired rooms are given up, overdue loans are checked.
 */
void
lf_economy_update(
	LfEconomy *self,
	LfSession *session
){
	guint32 now;
	guint32 day;
	guint i;

	g_return_if_fail(LF_IS_ECONOMY(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (session == NULL)
		return;
	now = lf_economy_now(session);
	day = now / LF_ECONOMY_MINUTES_PER_DAY;
	if (self->last_day == 0) {
		self->last_day = day;
		return;
	}
	if (day <= self->last_day)
		return;

	update_prices(self, (gint)(day - self->last_day));
	i = 0;
	while (i < self->rooms->len) {
		if (g_array_index(self->rooms, Room, i).expiry <= now)
			g_array_remove_index(self->rooms, i);
		else
			i++;
	}
	lf_bank_check_loans(self->bank, session);
	self->last_day = day;
}

void
lf_economy_reset(LfEconomy *self)
{
	g_return_if_fail(LF_IS_ECONOMY(self));

	lf_bank_reset(self->bank);
	g_hash_table_remove_all(self->buildings);
	g_hash_table_remove_all(self->shops);
	g_hash_table_remove_all(self->containers);
	g_array_set_size(self->rooms, 0);
	g_array_set_size(self->furniture, 0);
	self->furniture_key = LF_BUILDING_KEY_NONE;
	self->furniture_type = -1;
	self->last_training = 0;
	self->last_meal = 0;
	self->last_day = 0;
	if (self->session != NULL)
		lf_random_reseed(self->random,
		                 (guint64)lf_session_get_seed(self->session) ^ LF_ECONOMY_RANDOM_STREAM);
	randomize_prices(self);
	lf_bank_sync_travel(self->bank, self->session);
}

/* =========================================================================
 * State
 * ========================================================================= */

/* the fields of a building record (the shop's or a registered one) */
static GVariant *
building_state(const LfBuildingInfo *info)
{
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "key", g_variant_new_int32(info->key));
	g_variant_builder_add(&builder, "{sv}", "block-x", g_variant_new_int32((gint32)info->block_x));
	g_variant_builder_add(&builder, "{sv}", "block-y", g_variant_new_int32((gint32)info->block_y));
	g_variant_builder_add(&builder, "{sv}", "record", g_variant_new_int32((gint32)info->record));
	g_variant_builder_add(&builder, "{sv}", "type", g_variant_new_int32((gint32)info->building_type));
	g_variant_builder_add(&builder, "{sv}", "faction", g_variant_new_int32(info->faction_id));
	g_variant_builder_add(&builder, "{sv}", "quality", g_variant_new_int32(info->quality));
	g_variant_builder_add(&builder, "{sv}", "name",
	                      g_variant_new_string(info->name != NULL ? info->name : ""));
	return g_variant_builder_end(&builder);
}

/* a building record from building_state() (stack record, borrowed name) */
static gboolean
read_building(
	GVariant       *state,
	LfBuildingInfo *out
){
	gint32 key;
	gint32 block_x;
	gint32 block_y;
	gint32 record;
	gint32 type;
	gint32 faction;
	gint32 quality;
	const gchar *name;

	memset(out, 0, sizeof(*out));
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "key", "i", &key) || !g_variant_lookup(state, "type", "i", &type))
		return FALSE;
	if (!g_variant_lookup(state, "block-x", "i", &block_x))
		block_x = 0;
	if (!g_variant_lookup(state, "block-y", "i", &block_y))
		block_y = 0;
	if (!g_variant_lookup(state, "record", "i", &record))
		record = 0;
	if (!g_variant_lookup(state, "faction", "i", &faction))
		faction = 0;
	if (!g_variant_lookup(state, "quality", "i", &quality))
		quality = 1;
	if (!g_variant_lookup(state, "name", "&s", &name))
		name = "";
	out->key = key;
	out->block_x = (guint)MAX(block_x, 0);
	out->block_y = (guint)MAX(block_y, 0);
	out->record = (guint)MAX(record, 0);
	out->building_type = (LfBuildingType)type;
	out->faction_id = faction;
	out->quality = quality;
	out->name = name[0] != '\0' ? (gchar *)name : NULL;
	return TRUE;
}

GVariant *
lf_economy_save_state(LfEconomy *self)
{
	GVariantBuilder builder;
	GVariantBuilder shops;
	GVariantBuilder buildings;
	GVariantBuilder rooms;
	GVariantBuilder containers;
	GVariantBuilder prices;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	/* --- shops with their building records --- */
	g_variant_builder_init(&shops, G_VARIANT_TYPE_VARDICT);
	g_hash_table_iter_init(&iter, self->shops);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autoptr(GVariant) shop = NULL;
		GVariantBuilder entry;

		shop = lf_shop_save_state(LF_SHOP(value));
		g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&entry, "{sv}", "building", building_state(lf_shop_get_building(LF_SHOP(value))));
		g_variant_builder_add(&entry, "{sv}", "shop", shop);
		g_variant_builder_add(&shops, "{sv}", (const gchar *)key, g_variant_builder_end(&entry));
	}
	g_variant_builder_init(&buildings, G_VARIANT_TYPE_VARDICT);
	g_hash_table_iter_init(&iter, self->buildings);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&buildings, "{sv}", (const gchar *)key,
		                      building_state((const LfBuildingInfo *)value));

	/* --- rooms, furniture containers, prices --- */
	g_variant_builder_init(&rooms, G_VARIANT_TYPE("a(iiiu)"));
	for (i = 0; i < self->rooms->len; i++) {
		Room *room;

		room = &g_array_index(self->rooms, Room, i);
		g_variant_builder_add(&rooms, "(iiiu)", room->map_x, room->map_y, room->key, room->expiry);
	}
	g_variant_builder_init(&containers, G_VARIANT_TYPE("a(tiv)"));
	g_hash_table_iter_init(&iter, self->containers);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		Furnished *f;

		f = (Furnished *)value;
		if (f->shop_key != LF_BUILDING_KEY_NONE)
			continue;   /* shelves are views of the shop's stock */
		{
			g_autoptr(GVariant) items = NULL;

			items = lf_item_collection_save_state(lf_container_get_items(f->container));
			g_variant_builder_add(&containers, "(tiv)", *(guint64 *)key, (gint32)f->stocked, items);
		}
	}
	g_variant_builder_init(&prices, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_REGION_COUNT; i++)
		g_variant_builder_add(&prices, "i", self->prices[i]);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_ECONOMY_STATE_VERSION));
	lf_economy_builder_add_owned(&builder, "bank", lf_bank_save_state(self->bank));
	g_variant_builder_add(&builder, "{sv}", "shops", g_variant_builder_end(&shops));
	g_variant_builder_add(&builder, "{sv}", "buildings", g_variant_builder_end(&buildings));
	g_variant_builder_add(&builder, "{sv}", "rooms", g_variant_builder_end(&rooms));
	g_variant_builder_add(&builder, "{sv}", "containers", g_variant_builder_end(&containers));
	g_variant_builder_add(&builder, "{sv}", "prices", g_variant_builder_end(&prices));
	g_variant_builder_add(&builder, "{sv}", "training", g_variant_new_uint32(self->last_training));
	g_variant_builder_add(&builder, "{sv}", "meal", g_variant_new_uint32(self->last_meal));
	g_variant_builder_add(&builder, "{sv}", "day", g_variant_new_uint32(self->last_day));
	lf_economy_builder_add_owned(&builder, "random", lf_random_get_state(self->random));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_economy_restore_state:
 * Builds every part beside the economy first (shops, buildings, rooms,
 * containers, a scratch bank); only a fully read state replaces the
 * economy's.  On error the economy is reset, as the header promises.
 */
gboolean
lf_economy_restore_state(
	LfEconomy  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GHashTable) shops = NULL;
	g_autoptr(GHashTable) buildings = NULL;
	g_autoptr(GHashTable) containers = NULL;
	g_autoptr(GArray) rooms = NULL;
	g_autoptr(LfBank) bank = NULL;
	g_autoptr(GVariant) part = NULL;
	g_autoptr(GVariant) random_state = NULL;
	LfItemTemplateTable *templates;
	GVariantIter iter;
	const gchar *name;
	GVariant *value;
	gint prices[LF_REGION_COUNT];
	guint32 version;
	guint32 training;
	guint32 meal;
	guint32 day;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_economy_restore_state: state is not a{sv}");
		lf_economy_reset(self);
		return FALSE;
	}
	if (g_variant_lookup(state, "version", "u", &version) && version > LF_ECONOMY_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "economy: state version %u is newer than %u", version, LF_ECONOMY_STATE_VERSION);
		lf_economy_reset(self);
		return FALSE;
	}
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;

	/* --- the bank --- */
	bank = lf_bank_new();
	part = g_variant_lookup_value(state, "bank", G_VARIANT_TYPE_VARDICT);
	if (part != NULL && !lf_bank_restore_state(bank, part, error))
		goto broken;
	g_clear_pointer(&part, g_variant_unref);

	/* --- buildings and shops --- */
	buildings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                  (GDestroyNotify)lf_building_info_free);
	part = g_variant_lookup_value(state, "buildings", G_VARIANT_TYPE_VARDICT);
	if (part != NULL) {
		g_variant_iter_init(&iter, part);
		while (g_variant_iter_next(&iter, "{&sv}", &name, &value)) {
			LfBuildingInfo info;
			gboolean ok;

			ok = read_building(value, &info);
			if (ok)
				g_hash_table_replace(buildings, g_strdup(name), lf_building_info_copy(&info));
			g_variant_unref(value);
			if (!ok) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "economy: a broken building %s", name);
				goto broken;
			}
		}
	}
	g_clear_pointer(&part, g_variant_unref);

	shops = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	part = g_variant_lookup_value(state, "shops", G_VARIANT_TYPE_VARDICT);
	if (part != NULL) {
		g_variant_iter_init(&iter, part);
		while (g_variant_iter_next(&iter, "{&sv}", &name, &value)) {
			g_autoptr(GVariant) building = NULL;
			g_autoptr(GVariant) shop_state = NULL;
			g_autoptr(LfShop) shop = NULL;
			LfBuildingInfo info;
			gboolean ok;

			ok = g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT);
			if (ok) {
				building = g_variant_lookup_value(value, "building", G_VARIANT_TYPE_VARDICT);
				shop_state = g_variant_lookup_value(value, "shop", G_VARIANT_TYPE_VARDICT);
				ok = building != NULL && shop_state != NULL && read_building(building, &info);
			}
			if (ok) {
				shop = lf_shop_new(&info);
				lf_shop_set_random(shop, self->random);
				ok = lf_shop_restore_state(shop, self->session, shop_state, error);
			} else {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "economy: a broken shop %s", name);
			}
			if (ok)
				g_hash_table_replace(shops, g_strdup(name), g_steal_pointer(&shop));
			g_variant_unref(value);
			if (!ok)
				goto broken;
		}
	}
	g_clear_pointer(&part, g_variant_unref);

	/* --- rooms --- */
	rooms = g_array_new(FALSE, FALSE, sizeof(Room));
	part = g_variant_lookup_value(state, "rooms", G_VARIANT_TYPE("a(iiiu)"));
	if (part != NULL) {
		Room room;

		g_variant_iter_init(&iter, part);
		while (g_variant_iter_next(&iter, "(iiiu)", &room.map_x, &room.map_y, &room.key, &room.expiry))
			g_array_append_val(rooms, room);
	}
	g_clear_pointer(&part, g_variant_unref);

	/* --- furniture containers --- */
	containers = g_hash_table_new_full(guint64_hash, guint64_equal, g_free, furnished_free);
	part = g_variant_lookup_value(state, "containers", G_VARIANT_TYPE("a(tiv)"));
	if (part != NULL) {
		guint64 load_id;
		gint32 stocked;
		GVariant *items;

		g_variant_iter_init(&iter, part);
		while (g_variant_iter_next(&iter, "(tiv)", &load_id, &stocked, &items)) {
			Furnished *f;
			guint64 *key;
			gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
			gboolean ok;

			f = g_new0(Furnished, 1);
			f->container = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, load_id, origin);
			f->stocked = stocked;
			f->shop_key = LF_BUILDING_KEY_NONE;
			ok = templates != NULL && g_variant_is_of_type(items, G_VARIANT_TYPE("av")) &&
			     lf_item_collection_restore_state(lf_container_get_items(f->container), templates,
			                                      items, error);
			g_variant_unref(items);
			if (!ok) {
				furnished_free(f);
				if (error != NULL && *error == NULL)
					g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					                    "economy: a broken furniture container");
				goto broken;
			}
			key = g_new(guint64, 1);
			*key = load_id;
			g_hash_table_replace(containers, key, f);
		}
	}
	g_clear_pointer(&part, g_variant_unref);

	/* --- prices and clocks --- */
	for (i = 0; i < LF_REGION_COUNT; i++)
		prices[i] = self->prices[i];
	part = g_variant_lookup_value(state, "prices", G_VARIANT_TYPE("ai"));
	if (part != NULL) {
		gsize n;
		const gint32 *values;

		values = (const gint32 *)g_variant_get_fixed_array(part, &n, sizeof(gint32));
		for (i = 0; i < LF_REGION_COUNT && i < n; i++)
			prices[i] = values[i] > 0 ? values[i] : 1000;
	}
	g_clear_pointer(&part, g_variant_unref);
	if (!g_variant_lookup(state, "training", "u", &training))
		training = 0;
	if (!g_variant_lookup(state, "meal", "u", &meal))
		meal = 0;
	if (!g_variant_lookup(state, "day", "u", &day))
		day = 0;
	random_state = g_variant_lookup_value(state, "random", NULL);
	if (random_state != NULL) {
		g_autoptr(LfRandom) probe = NULL;

		probe = lf_random_new(1);
		if (!lf_random_set_state(probe, random_state, error))
			goto broken;
	}

	/* --- commit --- */
	g_set_object(&self->bank, bank);
	g_hash_table_unref(self->buildings);
	self->buildings = (GHashTable *)g_steal_pointer(&buildings);
	g_hash_table_unref(self->shops);
	self->shops = (GHashTable *)g_steal_pointer(&shops);
	g_hash_table_unref(self->containers);
	self->containers = (GHashTable *)g_steal_pointer(&containers);
	g_array_unref(self->rooms);
	self->rooms = (GArray *)g_steal_pointer(&rooms);
	for (i = 0; i < LF_REGION_COUNT; i++)
		self->prices[i] = prices[i];
	self->last_training = training;
	self->last_meal = meal;
	self->last_day = day;
	if (random_state != NULL)
		lf_random_set_state(self->random, random_state, NULL);
	lf_bank_sync_travel(self->bank, self->session);
	return TRUE;

broken:
	lf_economy_reset(self);
	return FALSE;
}

/* --- M8 (U8.8): bookshelves (DaggerfallBookshelf) --- */

gboolean
lf_economy_bookshelf_allowed(
	LfEconomy  *self,
	LfSession  *session,
	GError    **error
){
	const LfBuildingInfo *info;
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	/* ReadBook: a public library never asks; a guild hall or temple asks
	 * its guild (CanAccessLibrary) */
	if (self->furniture_type != LF_BUILDING_TYPE_GUILD_HALL && self->furniture_type != LF_BUILDING_TYPE_TEMPLE)
		return TRUE;
	info = lf_economy_lookup_building(self, self->furniture_key);
	guild = info != NULL && lf_session_get_guilds(session) != NULL
	        ? lf_guild_manager_get_guild(lf_session_get_guilds(session), info->faction_id) : NULL;
	if (guild == NULL || !lf_guild_can_access_library(guild)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Only members of sufficient rank may read these books.");
		return FALSE;
	}
	return TRUE;
}

GArray *
lf_economy_get_bookshelf_books(
	LfEconomy *self,
	LfSession *session,
	guint64    load_id
){
	GArray *books;
	LfBookCatalog *catalog;
	guint64 *key;
	guint i;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	books = (GArray *)g_hash_table_lookup(self->bookshelves, &load_id);
	if (books == NULL) {
		/* Start(): ten draws once per shelf, a draw without a title dropped */
		books = g_array_new(FALSE, FALSE, sizeof(gint));
		catalog = lf_book_catalog_for_session(session);
		for (i = 0; catalog != NULL && lf_book_catalog_get_count(catalog) > 0 &&
		            i < LF_ECONOMY_BOOKSHELF_CAPACITY; i++) {
			const gchar *title;
			gint id;

			id = lf_book_catalog_random_id(catalog, self->random);
			title = NULL;
			if (id >= 0 && lf_book_catalog_lookup(catalog, id, NULL, &title) && title != NULL &&
			    title[0] != '\0')
				g_array_append_val(books, id);
		}
		key = g_new(guint64, 1);
		*key = load_id;
		g_hash_table_insert(self->bookshelves, key, books);
	}
	return g_array_ref(books);
}
