/*
 * test-economy.c - shops, prices, repairs, banks, taverns, training (U6.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of the economy (src/economy) on the synthetic session
 * world: the ported Daggerfall Unity formulas (CalculateCost,
 * CalculateTradePrice, repair and identify costs, holidays), shop
 * stocking and the four trades with their hooks and refusals,
 * shoplifting, the bank (accounts, letters of credit, loans and
 * defaults, houses, ships and the travel flag), taverns (rooms, food),
 * training, interior furniture (shelves, private containers, the
 * activation hook), the save section with its failure path, the
 * windows (services, trade, bank, tavern) driven by clicks, and the
 * lf.economy script module in a headless run.  Buildings come from
 * lf_tm6_add_building() in block (7, 7), which the fixture town's
 * building directory does not know (the directory's records win).
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"
#include "economy/lf-economy-private.h"
#include "items/lf-items-private.h"

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;      /* borrowed */
	LfEconomy  *economy;     /* borrowed */
	GPtrArray  *bought;      /* hook events seen (names) */
	GPtrArray  *sold;
	GPtrArray  *messages;
} Ec;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

static gboolean
on_bought(
	LfHookEvent *event,
	gpointer     user_data
){
	Ec *t;

	t = (Ec *)user_data;
	g_assert_true(LF_IS_ITEM(lf_hook_event_get_subject(event)));
	g_assert_cmpint(lf_hook_event_get_int(event, "price", -1), >=, 0);
	g_assert_cmpint(lf_hook_event_get_int(event, "quality", 0), >=, 1);
	g_ptr_array_add(t->bought, g_strdup(lf_hook_event_get_string(event, "name")));
	return FALSE;
}

static gboolean
on_sold(
	LfHookEvent *event,
	gpointer     user_data
){
	Ec *t;

	t = (Ec *)user_data;
	g_ptr_array_add(t->sold, g_strdup(lf_hook_event_get_string(event, "name")));
	return FALSE;
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Ec *)user_data)->messages, g_strdup(text));
}

/* sets the clock to @hour:00 of day @day (0-based) of month @month */
static void
set_time(
	Ec  *t,
	gint month,
	gint day,
	gint hour
){
	lf_world_time_set(lf_session_get_world_time(t->session), 405, month, day, hour, 0, 0.0);
	lf_world_time_poll_changes(lf_session_get_world_time(t->session));
}

static void
go_to_town(Ec *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_economy_player_region(t->session), ==, 0);
}

static void
ec_setup(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	/* every town block with building interiors (the fixture's tavern) */
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Trader", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	t->economy = lf_session_get_economy(t->session);
	t->bought = g_ptr_array_new_with_free_func(g_free);
	t->sold = g_ptr_array_new_with_free_func(g_free);
	t->messages = g_ptr_array_new_with_free_func(g_free);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ITEM_BOUGHT, on_bought, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ITEM_SOLD, on_sold, t, NULL, 0);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);
	set_time(t, 5, 10, 12);
}

static void
ec_teardown(
	Ec            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_clear_pointer(&t->bought, g_ptr_array_unref);
	g_clear_pointer(&t->sold, g_ptr_array_unref);
	g_clear_pointer(&t->messages, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

/* a new item of @group, index @index */
static LfItem *
make_item(
	Ec          *t,
	LfItemGroup  group,
	gint         index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(lf_session_get_item_templates(t->session), group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* the player's skill and personality at 50 (DFU's neutral bargainer) */
static void
neutral_bargainer(Ec *t)
{
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_MERCANTILE, 50);
	lf_entity_set_permanent_attribute(LF_ENTITY(t->player), LF_ATTRIBUTE_PERSONALITY, 50);
}

/* ------------------------------------------------------------------ */
/* formulas                                                            */
/* ------------------------------------------------------------------ */

static void
test_formulas(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) item = NULL;
	gint price;

	(void)data;
	neutral_bargainer(t);

	/* CalculateCost without a location: no regional adjustment */
	g_assert_cmpint(lf_economy_calculate_cost(t->session, 100, 10), ==, 200);
	g_assert_cmpint(lf_economy_calculate_cost(t->session, 100, 20), ==, 220);
	g_assert_cmpint(lf_economy_calculate_cost(t->session, 100, 1), ==, 182);
	g_assert_cmpint(lf_economy_calculate_cost(t->session, 0, 10), ==, 2);

	/* CalculateTradePrice by hand: buying 144 * 200 >> 8, selling 128 * 200 >> 8 */
	g_assert_cmpint(lf_economy_trade_price(t->session, 200, 10, FALSE), ==, 112);
	g_assert_cmpint(lf_economy_trade_price(t->session, 200, 10, TRUE), ==, 100);
	/* a better bargainer pays less and earns more */
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_MERCANTILE, 100);
	g_assert_cmpint(lf_economy_trade_price(t->session, 200, 10, FALSE), <, 112);
	g_assert_cmpint(lf_economy_trade_price(t->session, 200, 10, TRUE), >, 100);
	neutral_bargainer(t);

	/* the regional adjustment applies with a location */
	go_to_town(t);
	lf_economy_set_price_adjustment(t->economy, 0, 1500);
	g_assert_cmpint(lf_economy_calculate_cost(t->session, 100, 10), ==, 300);
	lf_economy_set_price_adjustment(t->economy, 0, 1000);

	/* item prices: the fixture's template i is worth 10 + i */
	item = make_item(t, LF_ITEM_GROUP_WEAPONS, 0);
	price = lf_trade_get_price(t->session, item, LF_TRADE_MODE_BUY, 10, 0);
	g_assert_cmpint(price, ==, lf_economy_trade_price(t->session,
		lf_economy_calculate_cost(t->session, lf_item_get_value(item), 10), 10, FALSE));
	g_assert_cmpint(lf_trade_get_price(t->session, item, LF_TRADE_MODE_SELL, 10, 0), <, price);

	/* repair: nothing for an intact item; 10 % of the value at the shop's cost */
	g_assert_cmpint(lf_trade_get_repair_cost(t->session, item, 10, 0), ==, 0);
	g_assert_cmpint(lf_trade_get_repair_days(item, 10), ==, 0);
	lf_item_set_condition(item, lf_item_get_max_condition(item) / 2);
	g_assert_cmpint(lf_trade_get_repair_cost(t->session, item, 10, 0), ==,
	                lf_economy_calculate_cost(t->session, MAX(lf_item_get_value(item) / 10, 1), 10));
	g_assert_cmpint(lf_trade_get_repair_days(item, 10), ==, 1);
	g_assert_cmpint(lf_economy_repair_seconds(0, 1000), ==, 86400);
	g_assert_cmpint(lf_economy_repair_seconds(0, 3000), ==, 3 * 86400);

	/* identify: 25 / 256 of the value */
	g_assert_cmpint(lf_trade_get_identify_cost(t->session, item, 10, 0), ==,
	                (25 * lf_item_get_value(item)) >> 8);

	/* shoplifting clamps to 5 .. 95 */
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_PICKPOCKET, 100);
	g_assert_cmpint(lf_economy_shoplifting_chance(t->session, 1, 0), ==, 5);
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_PICKPOCKET, 0);
	g_assert_cmpint(lf_economy_shoplifting_chance(t->session, 20, 50), ==, 95);
}

/* unit * stack and a basket sum used to wrap, and a negative price was free */
static void
test_price_ceiling(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) basket = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) piled = NULL;
	g_autoptr(LfItem) second = NULL;
	g_autoptr(LfItem) for_sale = NULL;
	g_autoptr(LfItem) offered = NULL;
	LfItemCollection *stock;
	LfItemCollection *carried;
	LfShop *shop;
	gint buy;
	gint sell;
	gint repair;
	gint total;
	gint half_buy;
	gint key;

	(void)data;
	neutral_bargainer(t);
	piled = make_item(t, LF_ITEM_GROUP_WEAPONS, 0);
	second = make_item(t, LF_ITEM_GROUP_WEAPONS, 0);
	lf_item_set_stack_count(piled, G_MAXINT);
	lf_item_set_stack_count(second, G_MAXINT);
	buy = lf_trade_get_price(t->session, piled, LF_TRADE_MODE_BUY, 10, 0);
	sell = lf_trade_get_price(t->session, piled, LF_TRADE_MODE_SELL, 10, 0);
	half_buy = lf_economy_trade_price(t->session, G_MAXINT / 2, 10, FALSE);
	g_assert_cmpint(buy, >, 0);
	g_assert_cmpint(sell, >, 0);
	g_assert_true(buy == lf_economy_trade_price(t->session, G_MAXINT, 10, FALSE) || buy == half_buy);
	g_assert_cmpint(sell, ==, lf_economy_trade_price(t->session, G_MAXINT, 10, TRUE));
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, piled);
	g_ptr_array_add(basket, second);
	total = lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_BUY, 10, 0);
	g_assert_cmpint(total, >, 0);
	g_assert_cmpint(total, >=, buy);
	lf_item_set_condition(piled, 0);
	repair = lf_trade_get_repair_cost(t->session, piled, 10, 0);
	g_assert_cmpint(repair, >, 0);

	/* buying the stack with an empty purse must refuse; a wrapped price did not */
	go_to_town(t);
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0,
	                          "Ceiling Armory");
	shop = lf_economy_get_shop(t->economy, key);
	g_assert_nonnull(shop);
	for_sale = make_item(t, LF_ITEM_GROUP_WEAPONS, 1);
	lf_item_set_stack_count(for_sale, G_MAXINT);
	lf_item_set_unit_weight(for_sale, 0.0);
	stock = lf_shop_get_stock(shop, t->session);
	lf_item_collection_add(stock, for_sale);
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	g_ptr_array_set_size(basket, 0);
	g_ptr_array_add(basket, for_sale);
	g_assert_cmpint(lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_BUY,
	                                         lf_shop_get_quality(shop), 0), >, 0);
	g_assert_false(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_true(lf_item_collection_contains(stock, for_sale));
	carried = lf_entity_get_items(LF_ENTITY(t->player));
	g_assert_false(lf_item_collection_contains(carried, for_sale));

	/* selling it must not pay the player or grow the merchant's purse */
	offered = make_item(t, LF_ITEM_GROUP_WEAPONS, 2);
	lf_item_set_stack_count(offered, G_MAXINT);
	lf_item_set_unit_weight(offered, 0.0);
	lf_item_collection_add(carried, offered);
	lf_shop_set_purse(shop, 100);
	g_ptr_array_set_size(basket, 0);
	g_ptr_array_add(basket, offered);
	g_assert_cmpint(lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_SELL,
	                                         lf_shop_get_quality(shop), 0), >, 100);
	g_assert_false(lf_shop_sell(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_shop_get_purse(shop), ==, 100);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_true(lf_item_collection_contains(carried, offered));
}

static void
test_calendar(
	Ec            *t,
	gconstpointer  data
){
	guint32 day46;

	(void)t;
	(void)data;
	/* GetHolidayId: Heart's Day (10) on day 46 everywhere; holiday 2 only in
	 * region 24 (the table's 25, 1-based) on day 2 */
	day46 = 45u * 1440u + 600u;
	g_assert_cmpint(lf_economy_day_of_year(day46), ==, 46);
	g_assert_cmpint(lf_economy_holiday(day46, 0), ==, lf_economy_holiday_id("hearts-day"));
	g_assert_cmpint(lf_economy_holiday(1440u, 24), ==, 2);
	g_assert_cmpint(lf_economy_holiday(1440u, 0), ==, 0);
	g_assert_cmpint(lf_economy_holiday(356u * 1440u, 0), ==, 0);
	g_assert_cmpint(lf_economy_holiday_id("nonsense"), ==, -1);
	g_assert_cmpint(lf_economy_stocked_date(518400u * 2u + 1440u * 3u), ==, 2004);
	g_assert_cmpint(lf_economy_hour(1440u + 61u), ==, 1);

	/* opening hours by type: shops 9 .. 19 (armorer), taverns always */
	g_assert_false(lf_economy_type_is_open(LF_BUILDING_TYPE_ARMORER, 8));
	g_assert_true(lf_economy_type_is_open(LF_BUILDING_TYPE_ARMORER, 9));
	g_assert_false(lf_economy_type_is_open(LF_BUILDING_TYPE_ARMORER, 19));
	g_assert_true(lf_economy_type_is_open(LF_BUILDING_TYPE_TAVERN, 3));
	g_assert_false(lf_economy_type_is_open(LF_BUILDING_TYPE_HOUSE1, 12));
	g_assert_false(lf_economy_type_is_open(-1, 12));
	g_assert_true(lf_economy_is_shop_type(LF_BUILDING_TYPE_PAWN_SHOP));
	g_assert_false(lf_economy_is_shop_type(LF_BUILDING_TYPE_GUILD_HALL));
	g_assert_true(lf_economy_is_trading_type(LF_BUILDING_TYPE_GUILD_HALL));
	g_assert_true(lf_economy_shop_buys(LF_BUILDING_TYPE_ARMORER, LF_ITEM_GROUP_WEAPONS));
	g_assert_false(lf_economy_shop_buys(LF_BUILDING_TYPE_ARMORER, LF_ITEM_GROUP_BOOKS));
}

/* ------------------------------------------------------------------ */
/* shops                                                               */
/* ------------------------------------------------------------------ */

static void
test_shop_trade(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) basket = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) book = NULL;
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(LfItem) quest = NULL;
	LfItemCollection *stock;
	LfItem *good;
	LfShop *shop;
	gint key;
	gint price;
	gint gold;
	guint count;

	(void)data;
	neutral_bargainer(t);
	go_to_town(t);
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0, "Invented Armory");
	shop = lf_economy_get_shop(t->economy, key);
	g_assert_nonnull(shop);
	g_assert_true(lf_economy_get_shop(t->economy, key) == shop);
	g_assert_cmpint(lf_shop_get_quality(shop), ==, 10);
	g_assert_cmpint(lf_shop_get_guild_faction(shop), ==, 0);
	/* a house does not trade */
	g_assert_null(lf_economy_get_shop(t->economy,
		lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE1, 0, 0, 1, 5, 0, NULL)));
	g_assert_null(lf_economy_get_shop(t->economy, 12345));

	/* --- the stock: armor and weapons, the same all day, new the next --- */
	stock = lf_shop_get_stock(shop, t->session);
	count = lf_item_collection_get_count(stock);
	g_assert_cmpuint(count, >, 0);
	g_assert_true(lf_shop_get_stock(shop, t->session) == stock);
	g_assert_cmpuint(lf_item_collection_get_count(stock), ==, count);
	good = lf_item_collection_get_item(stock, 0);
	g_assert_true(lf_item_get_group(good) == LF_ITEM_GROUP_ARMOR ||
	              lf_item_get_group(good) == LF_ITEM_GROUP_WEAPONS);

	/* --- buying: gold first --- */
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, good);
	price = lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_BUY, 10, 0);
	g_assert_cmpint(price, >, 0);
	g_assert_false(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(t->player), price + 7);
	g_assert_true(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 7);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), good));
	g_assert_false(lf_item_collection_contains(stock, good));
	g_assert_cmpuint(t->bought->len, ==, 1);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, LF_SKILL_MERCANTILE), ==, 1);
	/* not in the stock any more */
	g_assert_false(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- selling: what the shop buys, not worn, never quest items --- */
	book = make_item(t, LF_ITEM_GROUP_BOOKS, 0);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), book);
	g_ptr_array_set_size(basket, 0);
	g_ptr_array_add(basket, book);
	g_assert_false(lf_shop_accepts(shop, book));
	g_assert_false(lf_shop_sell(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	if (lf_item_template_table_get_group_count(lf_session_get_item_templates(t->session),
	                                           LF_ITEM_GROUP_QUEST_ITEMS) > 0) {
		quest = make_item(t, LF_ITEM_GROUP_QUEST_ITEMS, 0);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), quest);
		g_ptr_array_set_size(basket, 0);
		g_ptr_array_add(basket, quest);
		g_assert_false(lf_shop_sell(shop, t->session, basket, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}

	blade = make_item(t, LF_ITEM_GROUP_WEAPONS, 1);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), blade);
	g_ptr_array_set_size(basket, 0);
	g_ptr_array_add(basket, blade);
	price = lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_SELL, 10, 0);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	/* G2: a merchant with a purse too small cannot buy; one that can pays from it */
	g_assert_cmpint(lf_shop_get_purse(shop), ==, -1);
	lf_shop_set_purse(shop, price - 1);
	g_assert_false(lf_shop_sell(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	lf_shop_set_purse(shop, price + 5);
	g_assert_true(lf_shop_sell(shop, t->session, basket, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_shop_get_purse(shop), ==, 5);
	lf_shop_set_purse(shop, -1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + price);
	g_assert_true(lf_item_collection_contains(stock, blade));
	g_assert_cmpuint(t->sold->len, ==, 1);

	/* --- a closed shop refuses --- */
	set_time(t, 5, 10, 3);
	g_assert_false(lf_shop_is_open(shop, t->session));
	g_assert_false(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- a new day restocks --- */
	set_time(t, 5, 11, 12);
	stock = lf_shop_get_stock(shop, t->session);
	g_assert_false(lf_item_collection_contains(stock, blade));
}

static void
test_shop_repair_identify(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) armor = NULL;
	g_autoptr(LfItem) charm = NULL;
	g_autoptr(GPtrArray) repairs = NULL;
	g_autoptr(GError) error = NULL;
	LfItemCollection *items;
	LfShop *shop;
	gint key;
	gint max;

	(void)data;
	neutral_bargainer(t);
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_WEAPON_SMITH, 7, 7, 0, 12, 0, NULL);
	shop = lf_economy_get_shop(t->economy, key);
	items = lf_entity_get_items(LF_ENTITY(t->player));

	armor = make_item(t, LF_ITEM_GROUP_ARMOR, 0);
	lf_item_collection_add(items, armor);
	max = lf_item_get_max_condition(armor);

	/* intact: refused */
	g_assert_false(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* damaged, no gold: refused; with gold the shop keeps it a day */
	lf_item_set_condition(armor, max / 4);
	g_assert_false(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(t->player), 10000);
	g_assert_true(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), <, 10000);
	g_assert_false(lf_item_collection_contains(items, armor));
	repairs = lf_shop_get_repairs(shop);
	g_assert_cmpuint(repairs->len, ==, 1);
	g_assert_cmpuint(lf_shop_get_repair_due(shop, armor), >, lf_economy_now(t->session));
	g_assert_cmpuint(lf_shop_collect_repairs(shop, t->session), ==, 0);

	/* a day later it is repaired and handed back */
	set_time(t, 5, 12, 12);
	g_assert_cmpuint(lf_shop_collect_repairs(shop, t->session), ==, 1);
	g_assert_true(lf_item_collection_contains(items, armor));
	g_assert_cmpint(lf_item_get_condition(armor), ==, max);

	/* taken back early: unrepaired */
	lf_item_set_condition(armor, max / 2);
	g_assert_true(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_true(lf_shop_take_back(shop, t->session, armor, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_condition(armor), ==, max / 2);
	g_assert_false(lf_shop_take_back(shop, t->session, armor, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* instant repairs */
	g_object_set(t->world.config, "controls-instant-repairs", TRUE, NULL);
	g_assert_true(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_cmpint(lf_item_get_condition(armor), ==, max);
	g_assert_true(lf_item_collection_contains(items, armor));

	/* magic items only with allow-magic-repairs */
	charm = make_item(t, LF_ITEM_GROUP_WEAPONS, 2);
	lf_item_add_enchantment(charm, 0, 1);
	lf_item_set_condition(charm, 1);
	lf_item_collection_add(items, charm);
	g_assert_false(lf_shop_repair(shop, t->session, charm, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(t->world.config, "controls-allow-magic-repairs", TRUE, NULL);
	g_assert_true(lf_shop_repair(shop, t->session, charm, &error));
	g_assert_no_error(error);

	/* identify */
	lf_item_set_identified(charm, FALSE);
	g_assert_true(lf_shop_identify(shop, t->session, charm, &error));
	g_assert_no_error(error);
	g_assert_true(lf_item_is_identified(charm));
	g_assert_false(lf_shop_identify(shop, t->session, charm, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_shop_steal(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfItemCollection *stock;
	LfShop *shop;
	gboolean got_away;
	gboolean seen;
	guint tries;
	gint key;

	(void)data;
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_GENERAL_STORE, 7, 7, 0, 20, 0, NULL);
	shop = lf_economy_get_shop(t->economy, key);
	stock = lf_shop_get_stock(shop, t->session);
	g_assert_cmpuint(lf_item_collection_get_count(stock), >, 0);

	/* a master pickpocket gets away mostly, a clumsy one is seen mostly */
	got_away = FALSE;
	seen = FALSE;
	for (tries = 0; tries < 60 && !(got_away && seen) && lf_item_collection_get_count(stock) > 0; tries++) {
		g_autoptr(GPtrArray) basket = NULL;
		LfItem *item;
		gboolean caught;

		lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_PICKPOCKET, tries % 2 == 0 ? 100 : 0);
		item = lf_item_collection_get_item(stock, 0);
		basket = g_ptr_array_new();
		g_ptr_array_add(basket, item);
		g_assert_true(lf_shop_steal(shop, t->session, basket, &caught, &error));
		g_assert_no_error(error);
		if (caught) {
			seen = TRUE;
			g_assert_true(lf_item_collection_contains(stock, item));
		} else {
			got_away = TRUE;
			g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), item));
		}
	}
	g_assert_true(got_away);
	g_assert_true(seen);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, LF_SKILL_PICKPOCKET), >, 0);
}

/* ------------------------------------------------------------------ */
/* the bank                                                            */
/* ------------------------------------------------------------------ */

static void
test_bank_accounts(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBank *bank;
	LfItem *letter;
	LfItemCollection *items;
	guint i;

	(void)data;
	bank = lf_economy_get_bank(t->economy);
	items = lf_entity_get_items(LF_ENTITY(t->player));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 0);
	g_assert_cmpint(lf_bank_get_balance(bank, -1), ==, 0);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, LF_REGION_COUNT,
	                                10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* deposits and withdrawals */
	lf_entity_set_gold(LF_ENTITY(t->player), 3000);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0, 5000, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0, 0, &error));
	g_clear_error(&error);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0, 2500, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 2500);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 500);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0, 400, &error));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 2100);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 900);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0, 99999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* accounts are per region */
	g_assert_cmpint(lf_bank_get_balance(bank, 1), ==, 0);

	/* letters of credit: at least 100, 1 % commission */
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_LOC, 0, 50, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_LOC, 0, 1000, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 2100 - 1010);
	letter = NULL;
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		if (lf_economy_is_letter_of_credit(lf_item_collection_get_item(items, i)))
			letter = lf_item_collection_get_item(items, i);
	g_assert_nonnull(letter);
	g_assert_cmpint(lf_item_get_value(letter), ==, 1000);
	g_assert_cmpint(lf_economy_gold_amount(t->session), ==, 900 + 1000);

	/* paying more than the purse uses the letter (the rest a new letter) */
	g_assert_cmpint(lf_economy_deduct_gold(t->session, 1200), ==, 0);
	g_assert_cmpint(lf_economy_gold_amount(t->session), ==, 700);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 700);

	/* depositing letters */
	{
		g_autoptr(LfItem) extra = NULL;

		extra = lf_economy_new_letter_of_credit(lf_session_get_item_templates(t->session), 300);
		lf_item_collection_add(items, extra);
	}
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_LOC, 0, 0, &error));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 1090 + 300);
	g_assert_cmpint(lf_economy_gold_amount(t->session), ==, 700);

	/* gold too heavy to carry becomes a letter when selling */
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	g_assert_true(lf_economy_pay_player(t->session, 100000000));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_cmpint(lf_economy_gold_amount(t->session), ==, 100000000);
}

/*
 * test_bank_gold_ceiling:
 * A deposit, a letter, a withdrawal and a sale must not wrap a gint
 * balance.  The account and the purse stay where they were, and the
 * refused gold stays with the player.
 */
static void
test_bank_gold_ceiling(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) letter = NULL;
	LfBank *bank;
	LfEntity *player;
	LfItemCollection *items;
	gboolean saw_letter;
	guint i;

	(void)data;
	bank = lf_economy_get_bank(t->economy);
	player = LF_ENTITY(t->player);
	items = lf_entity_get_items(player);

	lf_entity_set_gold(player, G_MAXINT);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0,
	                               G_MAXINT, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, G_MAXINT);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 0);

	lf_entity_set_gold(player, 1);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0,
	                                1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "account cannot hold"));
	g_clear_error(&error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, G_MAXINT);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 1);

	letter = lf_economy_new_letter_of_credit(lf_session_get_item_templates(t->session), 100);
	g_assert_nonnull(letter);
	lf_item_collection_add(items, letter);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_LOC, 0,
	                                0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, G_MAXINT);
	g_assert_true(lf_item_collection_contains(items, letter));

	/* light gold, so the carry check is not what refuses the withdrawal */
	lf_player_set_gold_per_kilogram(t->player, G_MAXINT);
	lf_entity_set_gold(player, G_MAXINT - 5);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 0,
	                                10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "purse cannot hold"));
	g_clear_error(&error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, G_MAXINT);
	g_assert_cmpint(lf_entity_get_gold(player), ==, G_MAXINT - 5);

	g_assert_true(lf_economy_pay_player(t->session, 10));
	g_assert_cmpint(lf_entity_get_gold(player), ==, G_MAXINT - 5);
	saw_letter = FALSE;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_economy_is_letter_of_credit(item) && lf_item_get_value(item) == 10)
			saw_letter = TRUE;
	}
	g_assert_true(saw_letter);
	g_assert_cmpint(lf_economy_gold_amount(t->session), ==, G_MAXINT);
}

/* the potions on a shelf: bottles with a recipe */
static guint
count_potions(LfItemCollection *shelf)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < lf_item_collection_get_count(shelf); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(shelf, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS1 && lf_item_get_potion_recipe(item) != 0)
			count += (guint)MAX(lf_item_get_stack_count(item), 1);
	}
	return count;
}

/* G9: Roleplay and Realism's loan size, condition prices and alchemists' potions */
static void
test_rr_options(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(LfItemCollection) cheap = NULL;
	g_autoptr(LfItemCollection) fine = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfBank *bank;
	gint whole;
	gint worn;
	gint condition_cheap;
	gint condition_fine;
	guint i;

	(void)data;
	neutral_bargainer(t);

	/* --- the loan per level: the classic rule, then this much --- */
	bank = lf_economy_get_bank(t->economy);
	g_assert_cmpint(lf_bank_get_max_loan(bank, t->session, 0), ==,
	                lf_entity_get_level(LF_ENTITY(t->player)) * 50000);
	g_object_set(t->world.config, "economy-loan-per-level", 12000, NULL);
	g_assert_cmpint(lf_bank_get_max_loan(bank, t->session, 0), ==,
	                lf_entity_get_level(LF_ENTITY(t->player)) * 12000);

	/* --- condition prices: a worn blade is worth less, bought and sold --- */
	blade = make_item(t, LF_ITEM_GROUP_WEAPONS, 0);
	g_assert_cmpint(lf_item_get_max_condition(blade), >, 0);
	whole = lf_trade_get_price(t->session, blade, LF_TRADE_MODE_BUY, 10, 0);
	g_assert_cmpint(lf_trade_get_price(t->session, blade, LF_TRADE_MODE_SELL, 10, 0), >, 0);
	lf_item_set_condition(blade, lf_item_get_max_condition(blade) / 2);
	g_assert_cmpint(lf_trade_get_price(t->session, blade, LF_TRADE_MODE_BUY, 10, 0), ==, whole);
	g_object_set(t->world.config, "economy-condition-prices", TRUE, NULL);
	worn = lf_trade_get_price(t->session, blade, LF_TRADE_MODE_BUY, 10, 0);
	g_assert_cmpint(worn, <, whole);
	/* a quarter plus three quarters of a half: 62.5 percent, give or take the arithmetic */
	g_assert_cmpint(worn, >, whole * 55 / 100);
	g_assert_cmpint(worn, <, whole * 70 / 100);
	lf_item_set_condition(blade, 0);
	g_assert_cmpint(lf_trade_get_price(t->session, blade, LF_TRADE_MODE_BUY, 10, 0), <, whole * 30 / 100);
	lf_item_set_condition(blade, lf_item_get_max_condition(blade));
	g_assert_cmpint(lf_trade_get_price(t->session, blade, LF_TRADE_MODE_BUY, 10, 0), ==, whole);

	/* a poor shop stocks worn pieces, a fine one nearly new */
	random = lf_random_new(4242);
	cheap = lf_item_collection_new();
	fine = lf_item_collection_new();
	lf_economy_stock_shop(t->session, random, cheap, LF_BUILDING_TYPE_WEAPON_SMITH, 1);
	lf_economy_stock_shop(t->session, random, fine, LF_BUILDING_TYPE_WEAPON_SMITH, 20);
	condition_cheap = 100;
	condition_fine = 0;
	for (i = 0; i < lf_item_collection_get_count(cheap); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(cheap, i);
		if (lf_item_get_max_condition(item) > 0)
			condition_cheap = MIN(condition_cheap, lf_item_get_condition(item) * 100 / lf_item_get_max_condition(item));
	}
	for (i = 0; i < lf_item_collection_get_count(fine); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(fine, i);
		if (lf_item_get_max_condition(item) > 0)
			condition_fine = MAX(condition_fine, lf_item_get_condition(item) * 100 / lf_item_get_max_condition(item));
	}
	g_assert_cmpint(condition_cheap, <=, 66);
	g_assert_cmpint(condition_fine, >=, 80);
	g_object_set(t->world.config, "economy-condition-prices", FALSE, NULL);

	/* --- alchemists keep ready potions --- */
	{
		g_autoptr(LfItemCollection) plain = NULL;
		g_autoptr(LfItemCollection) potions = NULL;
		guint plain_count;
		guint with_count;

		plain = lf_item_collection_new();
		potions = lf_item_collection_new();
		lf_economy_stock_shop(t->session, random, plain, LF_BUILDING_TYPE_ALCHEMIST, 15);
		plain_count = count_potions(plain);
		g_object_set(t->world.config, "economy-alchemist-potions", TRUE, NULL);
		lf_economy_stock_shop(t->session, random, potions, LF_BUILDING_TYPE_ALCHEMIST, 15);
		with_count = count_potions(potions);
		/* 1 + 15 / 5 = 4 ready potions on the shelf */
		g_assert_cmpuint(plain_count, ==, 0);
		g_assert_cmpuint(with_count, >=, 4);
	}
}

static void
test_bank_loans(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBank *bank;
	guint32 due;
	gint max;

	(void)data;
	bank = lf_economy_get_bank(t->economy);
	max = lf_bank_get_max_loan(bank, t->session, 0);
	g_assert_cmpint(max, ==, lf_entity_get_level(LF_ENTITY(t->player)) * 50000);

	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 0, 50, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 0, max + 1, &error));
	g_clear_error(&error);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_REPAY_LOAN, 0, 10, &error));
	g_clear_error(&error);

	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 0, 1000, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 1000);
	g_assert_cmpint(lf_bank_get_loan(bank, 0, &due), ==, 1100);
	g_assert_cmpuint(due, ==, lf_economy_now(t->session) + 518400u);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 0, 1000, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* repaying: the purse first, then the account; overpaying pays the loan */
	lf_entity_set_gold(LF_ENTITY(t->player), 100);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_REPAY_LOAN, 0, 300, &error));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 800);
	g_assert_cmpint(lf_bank_get_loan(bank, 0, NULL), ==, 800);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_REPAY_LOAN, 0, 800, &error));
	g_assert_cmpint(lf_bank_get_loan(bank, 0, &due), ==, 0);
	g_assert_cmpuint(due, ==, 0);

	/* an overdue loan the account cannot pay defaults once */
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 1, 5000, &error));
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, 1, 5000, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bank_check_loans(bank, t->session), ==, 0);
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 361.0 * 86400.0);
	g_assert_cmpuint(lf_bank_check_loans(bank, t->session), ==, 1);
	g_assert_true(lf_bank_has_defaulted(bank, 1));
	g_assert_cmpuint(lf_bank_check_loans(bank, t->session), ==, 0);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 1, 100, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* an overdue loan the account covers is paid from it */
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 2, 1000, &error));
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 361.0 * 86400.0);
	lf_entity_set_gold(LF_ENTITY(t->player), 500);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 2, 500, &error));
	g_assert_cmpuint(lf_bank_check_loans(bank, t->session), ==, 0);
	g_assert_cmpint(lf_bank_get_loan(bank, 2, NULL), ==, 0);
	g_assert_cmpint(lf_bank_get_balance(bank, 2), ==, 400);
	g_assert_false(lf_bank_has_defaulted(bank, 2));
}

static void
test_bank_house_ship(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) houses = NULL;
	g_autoptr(GVariant) state = NULL;
	GVariantBuilder builder;
	GVariantBuilder bank_state;
	LfBank *bank;
	gint key;
	gint price;

	(void)data;
	bank = lf_economy_get_bank(t->economy);
	go_to_town(t);
	/* the house is priced from the town's real record 0, which the
	 * building directory knows as a residence: forget the directory's
	 * town so the economy's own record of it counts */
	g_assert_true(lf_building_directory_set_location(lf_session_get_buildings(t->session), NULL, NULL, NULL,
	                                                 &error));

	/* no houses for sale yet */
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_HOUSE, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the town's building 0 for sale: priced by its model's radius */
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE_FOR_SALE, 0, 0, 0, 1, 0, "Invented Cottage");
	houses = lf_bank_get_houses_for_sale(bank, t->session);
	g_assert_cmpuint(houses->len, ==, 1);
	price = lf_bank_get_house_price(bank, t->session, key);
	g_assert_cmpint(price, >, 0);
	g_assert_cmpint(lf_bank_get_house_price(bank, t->session, LF_BUILDING_KEY_NONE), ==, 0);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_HOUSE, 0, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the purse, then the account pays */
	lf_entity_set_gold(LF_ENTITY(t->player), 10);
	lf_entity_set_gold(LF_ENTITY(t->player), price + 10);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 0, price, &error));
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_HOUSE, 0, key, &error));
	g_assert_no_error(error);
	g_assert_true(lf_bank_owns_house(bank, 0));
	g_assert_cmpint(lf_bank_get_house_key(bank, 0), ==, key);
	g_assert_cmpstr(lf_bank_get_house_town(bank, 0), ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 10);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_HOUSE, 0, key, &error));
	g_clear_error(&error);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_SELL_HOUSE, 0, 0, &error));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 10 + price * 85 / 100);
	g_assert_false(lf_bank_owns_house(bank, 0));
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_SELL_HOUSE, 0, 0, &error));
	g_clear_error(&error);

	/* ships: the fixture's town is a port; the purse and the account pay */
	g_assert_true(lf_location_is_port_town(lf_world_get_location(lf_session_get_world(t->session))));
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_SHIP, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(t->player), 100000);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_SHIP, 0, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_bank_owns_ship(bank));
	g_assert_cmpint(lf_bank_get_ship(bank), ==, 0);
	g_assert_true(lf_travel_get_owns_ship(lf_session_get_travel(t->session)));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 10 + price * 85 / 100);
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_SHIP, 0, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_SELL_SHIP, 0, 0, &error));
	g_assert_false(lf_bank_owns_ship(bank));
	g_assert_false(lf_travel_get_owns_ship(lf_session_get_travel(t->session)));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 10 + price * 85 / 100 + 85000);
	g_assert_cmpint(lf_bank_get_ship_price(0), ==, 100000);
	g_assert_cmpint(lf_bank_get_ship_price(1), ==, 200000);
	g_assert_cmpint(lf_bank_get_ship_price(2), ==, 0);

	/* a ship owned (a loaded game) sets the travel flag; selling clears it */
	g_variant_builder_init(&bank_state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&bank_state, "{sv}", "ship", g_variant_new_int32(1));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_ECONOMY_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "bank", g_variant_builder_end(&bank_state));
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_true(lf_economy_restore_state(t->economy, state, &error));
	g_assert_no_error(error);
	bank = lf_economy_get_bank(t->economy);
	g_assert_true(lf_bank_owns_ship(bank));
	g_assert_cmpint(lf_bank_get_ship(bank), ==, 1);
	g_assert_true(lf_travel_get_owns_ship(lf_session_get_travel(t->session)));
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_SELL_SHIP, 0, 0, &error));
	g_assert_cmpint(lf_bank_get_balance(bank, 0), ==, 170000);
	g_assert_false(lf_travel_get_owns_ship(lf_session_get_travel(t->session)));
	g_assert_false(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_SELL_SHIP, 0, 0, &error));
}

/* ------------------------------------------------------------------ */
/* taverns and training                                                */
/* ------------------------------------------------------------------ */

static void
test_tavern(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gint key;
	gint price;
	gint health;

	(void)data;
	neutral_bargainer(t);
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_TAVERN, 7, 7, 1, 10, 0, "Invented Inn");

	/* not a tavern / unknown */
	g_assert_false(lf_economy_rent_room(t->economy, 999, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_economy_rent_room(t->economy, key, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* 7 gold a night bargained at the tavern's quality */
	price = lf_economy_get_room_price(t->economy, key, 2);
	g_assert_cmpint(price, ==, lf_economy_trade_price(t->session, 14, 10, FALSE));
	g_assert_false(lf_economy_rent_room(t->economy, key, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);
	g_assert_true(lf_economy_rent_room(t->economy, key, 2, &error));
	g_assert_no_error(error);
	g_assert_true(lf_economy_has_room(t->economy, key));
	g_assert_cmpuint(lf_economy_get_room_expiry(t->economy, key), ==, lf_economy_now(t->session) + 2u * 1440u);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 1000 - price);
	g_assert_true(lf_economy_rent_room(t->economy, key, 1, &error));
	g_assert_cmpuint(lf_economy_get_room_expiry(t->economy, key), ==, lf_economy_now(t->session) + 3u * 1440u);
	g_assert_false(lf_economy_rent_room(t->economy, key, 349, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* Heart's Day (day 46) is free */
	set_time(t, 1, 15, 12);
	g_assert_cmpint(lf_economy_day_of_year(lf_economy_now(t->session)), ==, 46);
	g_assert_cmpint(lf_economy_get_room_price(t->economy, key, 1), ==, 0);
	set_time(t, 5, 10, 12);

	/* food: heals twice its price, once in four hours */
	lf_entity_set_health(LF_ENTITY(t->player), 1);
	health = lf_entity_get_health(LF_ENTITY(t->player));
	g_assert_true(lf_economy_buy_food(t->economy, key, 10, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(t->player)), ==, health + 6);
	g_assert_false(lf_economy_buy_drink(t->economy, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_economy_buy_food(t->economy, key, 11, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	set_time(t, 5, 10, 17);
	g_assert_true(lf_economy_buy_drink(t->economy, key, &error));

	/* the daily bookkeeping gives the room up when it expires */
	lf_economy_update(t->economy, t->session);
	set_time(t, 5, 20, 12);
	lf_economy_update(t->economy, t->session);
	g_assert_false(lf_economy_has_room(t->economy, key));
	g_assert_cmpuint(lf_economy_get_room_expiry(t->economy, key), ==, 0);
}

static void
test_training(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) skills = NULL;
	gint level;
	gint uses;
	gint hour;

	(void)data;
	level = lf_entity_get_level(LF_ENTITY(t->player));
	g_assert_cmpint(lf_economy_get_training_price(t->economy, LF_SKILL_AXE), ==, 400 * level);
	g_assert_cmpint(lf_economy_get_trainer_price(t->economy, 0), ==, 400 * level);
	skills = lf_economy_get_training_skills(t->economy, 0);
	g_assert_cmpuint(skills->len, ==, LF_SKILL_COUNT);
	g_clear_pointer(&skills, g_array_unref);
	/* a temple teaches by its deity (Akatosh: 26) */
	skills = lf_economy_get_training_skills(t->economy, 26);
	g_assert_cmpuint(skills->len, ==, 9);

	g_assert_false(lf_economy_train(t->economy, LF_SKILL_AXE, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(t->player), 100000);
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_AXE, 20);
	g_assert_false(lf_economy_train(t->economy, LF_SKILL_AXE, 26, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	uses = lf_player_get_skill_uses(t->player, LF_SKILL_ARCHERY);
	hour = lf_world_time_get_hour(lf_session_get_world_time(t->session));
	g_assert_true(lf_economy_train(t->economy, LF_SKILL_ARCHERY, 26, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, LF_SKILL_ARCHERY), >=, uses + 10);
	g_assert_cmpint(lf_world_time_get_hour(lf_session_get_world_time(t->session)), ==, hour + 3);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 100000 - 400 * level);

	/* twelve hours between lessons */
	g_assert_false(lf_economy_train(t->economy, LF_SKILL_ARCHERY, 26, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 12.0 * 3600.0);

	/* too skilled */
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_ARCHERY, 51);
	g_assert_false(lf_economy_train(t->economy, LF_SKILL_ARCHERY, 26, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_economy_train(t->economy, (LfSkill)99, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* ------------------------------------------------------------------ */
/* furniture                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
	guint        requested;
	gint         key;
	LfContainer *opened;
} FurnitureLog;

static void
on_trade_requested(
	LfEconomy   *economy,
	LfTradeMode  mode,
	gint         key,
	gpointer     user_data
){
	FurnitureLog *log;

	(void)economy;
	log = (FurnitureLog *)user_data;
	g_assert_cmpint(mode, ==, LF_TRADE_MODE_BUY);
	log->requested++;
	log->key = key;
}

static void
on_container_opened(
	LfSession   *session,
	LfContainer *container,
	gpointer     user_data
){
	(void)session;
	((FurnitureLog *)user_data)->opened = container;
}

/* one piece of furniture: a 1 m box at (@x, 0, 0) */
static LfEconomyFurniture
piece(
	guint64          load_id,
	LfContainerKind  kind,
	guint32          model_id,
	gfloat           x
){
	LfEconomyFurniture f;

	f.load_id = load_id;
	f.kind = kind;
	f.model_id = model_id;
	f.bookshelf = FALSE;
	f.lo[0] = x;
	f.lo[1] = 0.0f;
	f.lo[2] = 0.0f;
	f.hi[0] = x + 1.0f;
	f.hi[1] = 2.0f;
	f.hi[2] = 1.0f;
	return f;
}

static void
test_furniture(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GArray) pieces = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	FurnitureLog log;
	LfEconomyFurniture f;
	LfShop *shop;
	LfItem *item;
	LfContainer *house;
	gfloat shelf_point[3] = { 0.5f, 1.0f, 0.5f };
	gfloat house_point[3] = { 5.5f, 1.0f, 0.5f };
	gfloat nowhere[3] = { 50.0f, 1.0f, 0.5f };
	guint count;
	gint key;

	(void)data;
	/* --- AddFurnitureAction's decisions --- */
	g_assert_cmpint(lf_economy_furniture_kind(41005, LF_BUILDING_TYPE_ARMORER, FALSE), ==,
	                LF_CONTAINER_KIND_SHOP_SHELVES);
	g_assert_cmpint(lf_economy_furniture_kind(41005, LF_BUILDING_TYPE_LIBRARY, FALSE), ==, -1);
	g_assert_cmpint(lf_economy_furniture_kind(41005, LF_BUILDING_TYPE_HOUSE1, FALSE), ==, -1);
	g_assert_cmpint(lf_economy_furniture_kind(41005, LF_BUILDING_TYPE_HOUSE1, TRUE), ==,
	                LF_CONTAINER_KIND_HOUSE_CONTAINER);
	g_assert_cmpint(lf_economy_furniture_kind(41003, LF_BUILDING_TYPE_HOUSE2, FALSE), ==,
	                LF_CONTAINER_KIND_HOUSE_CONTAINER);
	g_assert_cmpint(lf_economy_furniture_kind(41815, LF_BUILDING_TYPE_HOUSE2, FALSE), ==,
	                LF_CONTAINER_KIND_HOUSE_CONTAINER);
	g_assert_cmpint(lf_economy_furniture_kind(41000, LF_BUILDING_TYPE_HOUSE2, FALSE), ==, -1);
	g_assert_cmpint(lf_economy_furniture_kind(3000, LF_BUILDING_TYPE_TAVERN, FALSE), ==, -1);
	g_assert_cmpuint(lf_economy_furniture_load_id(1, 2, 3, 4), ==,
	                 ((guint64)1 << 30) | ((guint64)4 << 20) | ((guint64)6 << 10) | 8u);

	/* the fixture's tavern interior has no furniture */
	{
		g_autoptr(LfLocation) town = NULL;
		g_autoptr(GError) error = NULL;
		LfWorld *world;
		guint r;
		guint l;

		go_to_town(t);
		world = lf_session_get_world(t->session);
		g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME, &r, &l,
		                                         &error));
		town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
		g_assert_true(lf_world_enter_building(world, town, 0, 0, 1, -1, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_economy_get_furniture(t->economy)->len, ==, 0);
		g_assert_cmpint(lf_economy_current_building_key(t->session), ==,
		                lf_building_directory_make_key(0, 0, 1));
		g_assert_true(lf_world_exit_interior(world, &error));
	}

	/* --- a shop with a shelf and a cupboard (a block the town's
	 * building directory does not know, so the shop keeps its own
	 * type and hours) --- */
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ALCHEMIST, 7, 7, 0, 15, 0, NULL);
	shop = lf_economy_get_shop(t->economy, key);
	pieces = g_array_new(FALSE, FALSE, sizeof(LfEconomyFurniture));
	f = piece(lf_economy_furniture_load_id(key, 1, 0, 0), LF_CONTAINER_KIND_SHOP_SHELVES, 41005, 0.0f);
	g_array_append_val(pieces, f);
	f = piece(lf_economy_furniture_load_id(key, 2, 0, 0), LF_CONTAINER_KIND_HOUSE_CONTAINER, 41815, 5.0f);
	g_array_append_val(pieces, f);
	lf_economy_set_furniture(t->economy, key, LF_BUILDING_TYPE_ALCHEMIST, pieces);
	g_assert_cmpuint(lf_economy_get_furniture(t->economy)->len, ==, 2);

	memset(&log, 0, sizeof(log));
	g_signal_connect(t->economy, "trade-requested", G_CALLBACK(on_trade_requested), &log);
	g_signal_connect(t->session, "container-opened", G_CALLBACK(on_container_opened), &log);

	/* open: the trade window */
	g_assert_false(lf_economy_use_furniture(t->economy, t->session, nowhere));
	g_assert_true(lf_economy_use_furniture(t->economy, t->session, shelf_point));
	g_assert_cmpuint(log.requested, ==, 1);
	g_assert_cmpint(log.key, ==, key);
	g_assert_null(log.opened);

	/* the activation hook goes the same way (a hit on static geometry) */
	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	lf_hook_event_set_boolean(event, "hit", TRUE);
	lf_hook_event_set_double(event, "distance", 1.0);
	lf_hook_event_set_double(event, "x", 0.5);
	lf_hook_event_set_double(event, "y", 1.0);
	lf_hook_event_set_double(event, "z", 0.5);
	g_assert_true(lf_hook_bus_emit(t->world.hooks, event));
	g_assert_cmpuint(log.requested, ==, 2);

	/* closed: the shelves open as a container of the stock; taking robs the shop */
	set_time(t, 5, 10, 2);
	g_assert_true(lf_economy_use_furniture(t->economy, t->session, shelf_point));
	g_assert_nonnull(log.opened);
	g_assert_cmpint(lf_container_get_kind(log.opened), ==, LF_CONTAINER_KIND_SHOP_SHELVES);
	count = lf_item_collection_get_count(lf_shop_get_stock(shop, t->session));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(log.opened)), ==, count);
	if (count > 0) {
		item = lf_item_collection_get_item(lf_container_get_items(log.opened), 0);
		g_assert_true(lf_loot_system_take(lf_session_get_loot(t->session), log.opened, item));
		g_assert_cmpuint(lf_item_collection_get_count(lf_shop_get_stock(shop, t->session)), ==, count - 1);
		g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), item));
	}

	/* a private container: stocked once a day, opened with a warning */
	log.opened = NULL;
	g_assert_true(lf_economy_use_furniture(t->economy, t->session, house_point));
	house = lf_economy_get_furniture_container(t->economy, lf_economy_furniture_load_id(key, 2, 0, 0));
	g_assert_nonnull(house);
	g_assert_cmpint(lf_container_get_kind(house), ==, LF_CONTAINER_KIND_HOUSE_CONTAINER);
	if (lf_item_collection_get_count(lf_container_get_items(house)) > 0)
		g_assert_true(log.opened == house);
}

/* ------------------------------------------------------------------ */
/* saves                                                               */
/* ------------------------------------------------------------------ */

static void
test_save_restore(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(LfItem) armor = NULL;
	g_autoptr(GError) error = NULL;
	LfShop *shop;
	LfBank *bank;
	gint shop_key;
	gint inn_key;
	guint stock;

	(void)data;
	neutral_bargainer(t);
	go_to_town(t);
	bank = lf_economy_get_bank(t->economy);
	lf_entity_set_gold(LF_ENTITY(t->player), 5000);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, 3, 1234, &error));
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_LOAN, 3, 2000, &error));
	/* a block the town's building directory does not know (its records win) */
	shop_key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 9, 0, NULL);
	inn_key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_TAVERN, 7, 7, 1, 9, 0, NULL);
	shop = lf_economy_get_shop(t->economy, shop_key);
	stock = lf_item_collection_get_count(lf_shop_get_stock(shop, t->session));
	armor = make_item(t, LF_ITEM_GROUP_ARMOR, 0);
	lf_item_set_condition(armor, 1);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), armor);
	g_assert_true(lf_shop_repair(shop, t->session, armor, &error));
	g_assert_true(lf_economy_rent_room(t->economy, inn_key, 3, &error));
	g_assert_no_error(error);
	lf_economy_set_price_adjustment(t->economy, 7, 1111);

	state = lf_economy_save_state(t->economy);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));

	/* a reset forgets everything */
	lf_economy_reset(t->economy);
	bank = lf_economy_get_bank(t->economy);
	g_assert_cmpint(lf_bank_get_balance(bank, 3), ==, 0);
	g_assert_false(lf_economy_has_room(t->economy, inn_key));

	/* the restore brings it back */
	g_assert_true(lf_economy_restore_state(t->economy, state, &error));
	g_assert_no_error(error);
	bank = lf_economy_get_bank(t->economy);
	g_assert_cmpint(lf_bank_get_balance(bank, 3), ==, 3234);
	g_assert_cmpint(lf_bank_get_loan(bank, 3, NULL), ==, 2200);
	g_assert_true(lf_economy_has_room(t->economy, inn_key));
	g_assert_cmpint(lf_economy_get_price_adjustment(t->economy, 7), ==, 1111);
	shop = lf_economy_get_shop(t->economy, shop_key);
	g_assert_nonnull(shop);
	g_assert_cmpuint(lf_item_collection_get_count(lf_shop_get_stock(shop, t->session)), ==, stock);
	{
		g_autoptr(GPtrArray) repairs = NULL;

		repairs = lf_shop_get_repairs(shop);
		g_assert_cmpuint(repairs->len, ==, 1);
		g_assert_cmpuint(lf_item_get_uid(LF_ITEM(g_ptr_array_index(repairs, 0))), ==, lf_item_get_uid(armor));
	}
	g_assert_nonnull(lf_economy_lookup_building(t->economy, inn_key));

	/* a broken state: an error and a fresh economy */
	broken = g_variant_ref_sink(g_variant_new_string("nonsense"));
	g_assert_false(lf_economy_restore_state(t->economy, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_bank_get_balance(lf_economy_get_bank(t->economy), 3), ==, 0);
	{
		g_autoptr(GVariant) bad_bank = NULL;
		GVariantBuilder builder;
		GVariantBuilder bank_dict;
		GVariantBuilder accounts;

		g_variant_builder_init(&accounts, G_VARIANT_TYPE("a(iiiubiiiis)"));
		g_variant_builder_add(&accounts, "(iiiubiiiis)", 99, 1, 0, 0u, FALSE, -1, 0, 0, 0, "");
		g_variant_builder_init(&bank_dict, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&bank_dict, "{sv}", "accounts", g_variant_builder_end(&accounts));
		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&builder, "{sv}", "bank", g_variant_builder_end(&bank_dict));
		bad_bank = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_false(lf_economy_restore_state(t->economy, bad_bank, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	{
		g_autoptr(GVariant) newer = NULL;

		newer = g_variant_ref_sink(g_variant_new_parsed("{'version': <%u>}", (guint32)99));
		g_assert_false(lf_economy_restore_state(t->economy, newer, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* the session's save writes the section; a load restores it */
	g_assert_true(lf_bank_transact(lf_economy_get_bank(t->economy), t->session,
	                               LF_BANK_TRANSACTION_DEPOSIT_GOLD, 4, 77, &error));
	lf_save_game_save(lf_session_get_save_game(t->session), "economy", LF_SAVE_KIND_MANUAL, NULL, &error);
	g_assert_no_error(error);
	lf_economy_reset(t->economy);
	g_assert_true(lf_save_game_load(lf_session_get_save_game(t->session), "economy", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_bank_get_balance(lf_economy_get_bank(t->economy), 4), ==, 77);
}

/* ------------------------------------------------------------------ */
/* windows                                                             */
/* ------------------------------------------------------------------ */

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

static const gchar *
text_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
test_windows(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) keeper = NULL;
	g_autoptr(LfNpc) innkeeper = NULL;
	g_autoptr(GError) error = NULL;
	LfShop *shop;
	gint key;
	gint inn;
	gint gold;
	guint count;

	(void)data;
	neutral_bargainer(t);
	go_to_town(t);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0, "Invented Armory");
	shop = lf_economy_get_shop(t->economy, key);

	/* --- the shopkeeper: repair, talk, sell, exit --- */
	keeper = lf_npc_new(LF_NPC_KIND_STATIC, 501);
	lf_npc_set_service(keeper, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(keeper, key);
	g_assert_true(lf_ui_merchant_services_open(ui, keeper, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MerchantServicesWindowRepair")));
	/* no art in the fixture: the buttons are labelled */
	g_assert_cmpstr(text_of(ui, "MerchantServicesWindowSell"), ==, "Sell");
	click(ui, "MerchantServicesWindowSell");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE));
	g_assert_cmpstr(text_of(ui, "TradeWindowAction"), ==, "Sell");
	click(ui, "TradeWindowExit");
	g_assert_false(lf_ui_windows_any_open(ui));

	/* --- the shelves: buy the first good through the window --- */
	g_assert_false(lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, 4242, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_signal_emit_by_name(t->economy, "trade-requested", LF_TRADE_MODE_BUY, key);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE));
	g_assert_cmpstr(text_of(ui, "TradeWindowAction"), ==, "Buy");
	count = lf_item_collection_get_count(lf_shop_get_stock(shop, t->session));
	g_assert_cmpuint(count, >, 0);
	g_assert_nonnull(text_of(ui, "TradeWindowRemote0"));
	click(ui, "TradeWindowRemote0");                /* into the basket */
	g_assert_nonnull(text_of(ui, "TradeWindowLocal0"));
	g_assert_cmpstr(text_of(ui, "TradeWindowCost"), !=, "Cost: 0");
	click(ui, "TradeWindowAction");                 /* no gold: a message */
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowPopup")));
	click(ui, "TradeWindowPopup");
	lf_entity_set_gold(LF_ENTITY(t->player), 5000);
	click(ui, "TradeWindowAction");                 /* the offer */
	click(ui, "TradeWindowPopupYes");
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowPopup")));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), <, 5000);
	g_assert_cmpuint(lf_item_collection_get_count(lf_shop_get_stock(shop, t->session)), ==, count - 1);
	g_assert_cmpuint(t->bought->len, ==, 1);
	g_assert_cmpstr(text_of(ui, "TradeWindowCost"), ==, "Cost: 0");
	click(ui, "TradeWindowExit");

	/* --- the bank: deposit through the prompt --- */
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_true(lf_ui_bank_window_open(ui, -1, &error));
	g_assert_no_error(error);
	click(ui, "BankWindowDepositGold");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowPrompt")));
	{
		LfUiFrame *field;
		const gchar *digits[] = { "2", "5", NULL };
		guint i;

		field = lf_ui_manager_get_frame(ui, "BankWindowPromptField");
		g_assert_nonnull(field);
		for (i = 0; digits[i] != NULL; i++) {
			g_autoptr(LfHookEvent) ev = NULL;

			ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
			lf_hook_event_set_string(ev, "key", digits[i]);
			lf_ui_frame_run_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
		}
	}
	click(ui, "BankWindowPromptOk");
	g_assert_cmpint(lf_bank_get_balance(lf_economy_get_bank(t->economy), 0), ==, 25);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - 25);
	g_assert_cmpstr(text_of(ui, "BankWindowAccount"), ==, "25");
	/* the fixture's town is a port: the ships are offered, gold is short */
	click(ui, "BankWindowBuyShip");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowPicker")));
	click(ui, "BankWindowPickerRow0");
	g_assert_false(lf_bank_owns_ship(lf_economy_get_bank(t->economy)));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowPopup")));
	click(ui, "BankWindowPopup");
	/* the gaps unit (G4): the vault page, off by default */
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowVault")));
	g_object_set(t->world.config, "wallet-bank-vault", TRUE, "ui-item-tooltips", TRUE, NULL);
	{
		g_autoptr(LfItem) blade = NULL;
		g_autofree gchar *blade_name = NULL;
		LfBankVault *vault;
		LfUiFrame *row;
		LfUiRect rect;
		gint region;
		guint i;
		gboolean put;

		blade = lf_item_new_weapon(lf_session_get_item_templates(t->session), 2, 0, &error);
		g_assert_no_error(error);
		blade_name = lf_item_get_name(blade);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), blade);
		vault = lf_bank_vault_get_for_session(t->session);
		region = lf_economy_player_region(t->session);
		/* any action refreshes the window: the button shows now */
		click(ui, "BankWindowDepositGold");
		click(ui, "BankWindowPromptCancel");
		g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowVault")));
		click(ui, "BankWindowVault");
		g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "BankWindowPicker")));
		g_assert_cmpstr(text_of(ui, "BankWindowPickerRow0"), ==, "Put an item in...");
		click(ui, "BankWindowPickerRow0");
		/* the pack's items: the blade's row puts it in */
		put = FALSE;
		for (i = 0; i < 9 && !put; i++) {
			g_autofree gchar *name = g_strdup_printf("BankWindowPickerRow%u", i);

			if (g_strcmp0(text_of(ui, name), blade_name) == 0) {
				click(ui, name);
				put = TRUE;
			}
		}
		g_assert_true(put);
		g_assert_cmpuint(lf_bank_vault_get_count(vault, region), ==, 1);
		g_assert_false(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), blade));
		/* the vault's row shows the item's tooltip (LF_TOOLTIP_SOURCE_BANK) */
		g_assert_cmpstr(text_of(ui, "BankWindowPickerRow1"), ==, blade_name);
		lf_ui_manager_update(ui, 1.0 / 60.0);
		lf_ui_manager_layout(ui, 320, 200);
		row = lf_ui_manager_get_frame(ui, "BankWindowPickerRow1");
		g_assert_true(lf_ui_frame_get_rect(row, &rect));
		lf_ui_item_tooltip_set_pointer(ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
		lf_ui_manager_pointer_move(ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
		lf_ui_manager_update(ui, 1.0 / 60.0);
		lf_ui_item_tooltip_update(ui, 1.0);
		g_assert_true(lf_ui_item_tooltip_get_shown(ui, NULL) != NULL);
		/* picked: out again */
		click(ui, "BankWindowPickerRow1");
		g_assert_cmpuint(lf_bank_vault_get_count(vault, region), ==, 0);
		g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), blade));
		click(ui, "BankWindowPicker");
	}
	g_object_set(t->world.config, "wallet-bank-vault", FALSE, "ui-item-tooltips", FALSE, NULL);
	click(ui, "BankWindowExit");
	g_assert_false(lf_ui_windows_any_open(ui));

	/* --- the tavern through the person's service --- */
	inn = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_TAVERN, 7, 7, 1, 10, 0, NULL);
	innkeeper = lf_npc_new(LF_NPC_KIND_STATIC, 502);
	lf_npc_set_service(innkeeper, LF_NPC_SERVICE_TAVERN);
	lf_npc_set_building_key(innkeeper, inn);
	lf_npc_manager_add(lf_session_get_npcs(t->session), innkeeper);
	g_assert_true(lf_npc_manager_click(lf_session_get_npcs(t->session), t->session, innkeeper,
	                                   LF_ACTIVATION_MODE_TALK, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TAVERN));
	click(ui, "TavernWindowRoom");
	click(ui, "TavernWindowPromptOk");             /* one day, the default */
	click(ui, "TavernWindowPopupYes");
	g_assert_true(lf_economy_has_room(t->economy, inn));
	click(ui, "TavernWindowPopup");                 /* "your room is ready" */
	click(ui, "TavernWindowFood");
	click(ui, "TavernWindowMenuRow0");
	click(ui, "TavernWindowExit");
	g_assert_false(lf_ui_windows_any_open(ui));
}


/* a synthetic IMG of @w x @h (a header and a pixel ramp, no game art) */
static void
write_img(
	const gchar *arena2,
	const gchar *name,
	gint         w,
	gint         h
){
	g_autoptr(GByteArray) b = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, (gint16)w, (gint16)h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, (guint8)(1 + i % 255));
	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)b->data, (gssize)b->len, &error));
	g_assert_no_error(error);
}

static const gchar *
source_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	return lf_ui_texture_get_source(LF_UI_TEXTURE(frame));
}

/* the position of @name in the draw order, -1 when not drawn */
static gint
draw_index(
	LfUiManager *ui,
	const gchar *name
){
	g_autoptr(GPtrArray) order = NULL;
	LfUiFrame *frame;
	guint i;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	order = lf_ui_manager_get_draw_order(ui);
	for (i = 0; i < order->len; i++)
		if (g_ptr_array_index(order, i) == frame)
			return (gint)i;
	return -1;
}

/*
 * test_trade_window_art:
 * With the classic art the trade window is DFU's: INVE00I0 under the
 * paper doll, the mode's action buttons (INVE08I0 buy, INVE10I0 sell),
 * SHOP00I0's cost panel with bare numbers, the container icons and the
 * item lists of icons.  A message box left open (the shop quality text)
 * draws under a window opened after it.
 */
static void
test_trade_window_art(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *quality[] = { "Sturdy shelves.", NULL };
	gint key;

	(void)data;
	neutral_bargainer(t);
	go_to_town(t);
	write_img(t->world.arena2, "INVE00I0.IMG", 320, 200);
	write_img(t->world.arena2, "INVE08I0.IMG", 39, 190);
	write_img(t->world.arena2, "SHOP00I0.IMG", 111, 9);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	assets = lf_assets_new(t->world.vfs, t->world.hooks);
	if (!lf_ui_skin_load(skin, assets, &error))
		g_clear_error(&error);       /* no fonts in the fixture: the art still decodes */
	lf_ui_manager_set_skin(ui, skin);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0, "Invented Armory");

	/* --- the shop quality box is up, the shelves open the window --- */
	g_assert_true(lf_ui_message_box_show(ui, quality, NULL, NULL, NULL, NULL));
	g_signal_emit_by_name(t->economy, "trade-requested", LF_TRADE_MODE_BUY, key);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE));
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_cmpint(draw_index(ui, "MessageBoxWindowBox"), >=, 0);
	g_assert_cmpint(draw_index(ui, "MessageBoxWindowBox"), <, draw_index(ui, "TradeWindowBackground"));
	g_assert_cmpint(draw_index(ui, "MessageBoxWindowText"), <, draw_index(ui, "TradeWindowRemote0"));

	/* --- DFU's layout and art --- */
	g_assert_cmpstr(source_of(ui, "TradeWindowBackground"), ==, "classic:INVE00I0.IMG");
	g_assert_cmpstr(source_of(ui, "TradeWindowActions"), ==, "classic:INVE08I0.IMG");
	g_assert_cmpstr(source_of(ui, "TradeWindowCostPanel"), ==, "classic:SHOP00I0.IMG");
	/* the cost panel lies over the doll's top, its numbers over it */
	g_assert_cmpint(draw_index(ui, "TradeWindowDollBackground"), <, draw_index(ui, "TradeWindowCostPanel"));
	g_assert_cmpint(draw_index(ui, "TradeWindowCostPanel"), <, draw_index(ui, "TradeWindowCost"));
	g_assert_cmpstr(source_of(ui, "TradeWindowLocalTargetArt"), ==, "cif:INVE16I0.CIF/9/0");
	g_assert_cmpstr(source_of(ui, "TradeWindowRemoteTargetArt"), ==, "cif:INVE16I0.CIF/4/0");
	g_assert_cmpstr(source_of(ui, "TradeWindowRemoteUpArrow"), ==, "classic:INVE07I0.IMG#0,0,9,16");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowSteal")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowPaperDoll")));
	g_assert_null(text_of(ui, "TradeWindowAction"));           /* the art has the word */
	g_assert_cmpstr(text_of(ui, "TradeWindowCost"), ==, "0");  /* SHOP00I0 has "Cost:" */
	{
		LfUiRect rect;

		g_assert_true(lf_ui_frame_get_rect(lf_ui_manager_get_frame(ui, "TradeWindowRemote0"), &rect));
		g_assert_cmpfloat(rect.x, ==, 270.0f);
		g_assert_cmpfloat(rect.y, ==, 48.0f);
		g_assert_cmpfloat(rect.width, ==, 50.0f);
		g_assert_cmpfloat(rect.height, ==, 38.0f);
		g_assert_true(lf_ui_frame_get_rect(lf_ui_manager_get_frame(ui, "TradeWindowAction"), &rect));
		g_assert_cmpfloat(rect.x, ==, 226.0f);
		g_assert_cmpfloat(rect.y, ==, 134.0f);
	}

	/* --- the goods are icons; one goes into the basket on the left --- */
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowRemoteItemIcon0")));
	g_assert_null(text_of(ui, "TradeWindowRemote0"));
	click(ui, "TradeWindowRemote0");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowLocalItemIcon0")));
	g_assert_cmpstr(text_of(ui, "TradeWindowCost"), !=, "0");

	/* --- info mode shows an item instead of moving it --- */
	click(ui, "TradeWindowInfo");
	click(ui, "TradeWindowLocal0");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowPopup")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowLocalItemIcon0")));
	click(ui, "TradeWindowPopup");
	click(ui, "TradeWindowExit");

	/* --- selling: the merchant and INVE10I0 --- */
	g_assert_true(lf_ui_trade_window_open(ui, LF_TRADE_MODE_SELL, key, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(source_of(ui, "TradeWindowActions"), ==, "classic:INVE10I0.IMG");
	g_assert_cmpstr(source_of(ui, "TradeWindowRemoteTargetArt"), ==, "cif:INVE16I0.CIF/6/0");
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TradeWindowSteal")));
	click(ui, "TradeWindowExit");

	/* the quality box is still there for its click */
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
}

/* ------------------------------------------------------------------ */
/* the script module, headless                                         */
/* ------------------------------------------------------------------ */

static const gchar economy_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('economy: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.economy.balance(0) == 0, 'balance')\n"
	"  check(not pcall(lf.economy.withdraw, 10, 0), 'withdraw refused')\n"
	"  check(lf.economy.max_loan(0) >= 50000, 'max loan')\n"
	"  check(lf.economy.loan(1000, 0), 'loan')\n"
	"  check(lf.economy.balance(0) == 1000, 'balance after loan')\n"
	"  check(lf.economy.loan_amount(0) == 1100, 'loan amount')\n"
	"  check(lf.economy.withdraw(500, 0), 'withdraw')\n"
	"  check(lf.economy.balance(0) == 500, 'balance after withdraw')\n"
	"  check(not lf.economy.owns_ship(), 'no ship')\n"
	"  check(not lf.economy.owns_house(0), 'no house')\n"
	"  local adj = lf.economy.price_adjustment(0)\n"
	"  check(adj >= 750 and adj <= 1250, 'price adjustment')\n"
	"  check(lf.economy.training_price('axe') > 0, 'training price')\n"
	"  check(not pcall(lf.economy.stock_count, 4242), 'no shop')\n"
	"  check(not lf.economy.has_room(4242), 'no room')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "30",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "economy.lua", NULL);
	g_assert_true(g_file_set_contents(script, economy_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

/* M8 (U8.8): the bookshelves of libraries, guild halls and temples */
static void
on_bookshelf_opened(
	LfEconomy *economy,
	guint64    load_id,
	gpointer   user_data
){
	(void)economy;
	*(guint64 *)user_data = load_id;
}

static void
test_bookshelf(
	Ec            *t,
	gconstpointer  data
){
	g_autoptr(GArray) pieces = NULL;
	g_autoptr(GArray) empty = NULL;
	g_autoptr(GArray) books = NULL;
	g_autoptr(GArray) again = NULL;
	g_autoptr(GError) error = NULL;
	LfBookCatalog *catalog;
	LfEconomyFurniture f;
	guint64 opened;
	gfloat point[3];
	gint library;
	gint hall;
	guint i;

	(void)data;
	go_to_town(t);
	/* the shelf models are bookshelves only in these three building types */
	g_assert_true(lf_economy_furniture_is_bookshelf(41005, LF_BUILDING_TYPE_LIBRARY));
	g_assert_true(lf_economy_furniture_is_bookshelf(41005, LF_BUILDING_TYPE_GUILD_HALL));
	g_assert_true(lf_economy_furniture_is_bookshelf(41005, LF_BUILDING_TYPE_TEMPLE));
	g_assert_false(lf_economy_furniture_is_bookshelf(41005, LF_BUILDING_TYPE_ALCHEMIST));
	g_assert_false(lf_economy_furniture_is_bookshelf(41815, LF_BUILDING_TYPE_LIBRARY));
	g_assert_cmpint(lf_economy_furniture_kind(41005, LF_BUILDING_TYPE_LIBRARY, FALSE), ==, -1);

	/* a library: always open */
	library = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_LIBRARY, 8, 8, 0, 10, 0, NULL);
	pieces = g_array_new(FALSE, FALSE, sizeof(LfEconomyFurniture));
	f = piece(lf_economy_furniture_load_id(library, 1, 0, 0), LF_CONTAINER_KIND_HOUSE_CONTAINER, 41005, 0.0f);
	f.bookshelf = TRUE;
	g_array_append_val(pieces, f);
	lf_economy_set_furniture(t->economy, library, LF_BUILDING_TYPE_LIBRARY, pieces);
	opened = 0;
	g_signal_connect(t->economy, "bookshelf-opened", G_CALLBACK(on_bookshelf_opened), &opened);
	point[0] = 0.5f;
	point[1] = 1.0f;
	point[2] = 0.5f;
	g_assert_true(lf_economy_bookshelf_allowed(t->economy, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_economy_use_furniture(t->economy, t->session, point));
	g_assert_true(opened == f.load_id);

	/* no book files: an empty shelf */
	empty = lf_economy_get_bookshelf_books(t->economy, t->session, f.load_id);
	g_assert_cmpuint(empty->len, ==, 0);
	/* with books: up to ten draws, untitled ones dropped, kept per shelf */
	catalog = lf_book_catalog_for_session(t->session);
	lf_book_catalog_add(catalog, 3, 300, "Invented Almanac");
	lf_book_catalog_add(catalog, 5, 400, "");
	books = lf_economy_get_bookshelf_books(t->economy, t->session, f.load_id + 1);
	g_assert_cmpuint(books->len, >, 0);
	g_assert_cmpuint(books->len, <, LF_ECONOMY_BOOKSHELF_CAPACITY);
	for (i = 0; i < books->len; i++)
		g_assert_cmpint(g_array_index(books, gint, i), ==, 3);
	again = lf_economy_get_bookshelf_books(t->economy, t->session, f.load_id + 1);
	g_assert_true(again == books);

	/* a guild hall: only for the guild's members of rank */
	hall = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_GUILD_HALL, 9, 9, 0, 10, 40, NULL);
	lf_economy_set_furniture(t->economy, hall, LF_BUILDING_TYPE_GUILD_HALL, pieces);
	opened = 0;
	g_assert_false(lf_economy_bookshelf_allowed(t->economy, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_ptr_array_set_size(t->messages, 0);
	g_assert_true(lf_economy_use_furniture(t->economy, t->session, point));
	g_assert_true(opened == 0);
	g_assert_cmpuint(t->messages->len, ==, 1);
	g_assert_nonnull(strstr(g_ptr_array_index(t->messages, 0), "members"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/economy/formulas", Ec, NULL, ec_setup, test_formulas, ec_teardown);
	g_test_add("/economy/price-ceiling", Ec, NULL, ec_setup, test_price_ceiling, ec_teardown);
	g_test_add("/economy/calendar", Ec, NULL, ec_setup, test_calendar, ec_teardown);
	g_test_add("/economy/shop/trade", Ec, NULL, ec_setup, test_shop_trade, ec_teardown);
	g_test_add("/economy/shop/repair-identify", Ec, NULL, ec_setup, test_shop_repair_identify, ec_teardown);
	g_test_add("/economy/shop/steal", Ec, NULL, ec_setup, test_shop_steal, ec_teardown);
	g_test_add("/economy/bank/accounts", Ec, NULL, ec_setup, test_bank_accounts, ec_teardown);
	g_test_add("/economy/bank/gold-ceiling", Ec, NULL, ec_setup, test_bank_gold_ceiling, ec_teardown);
	g_test_add("/economy/bank/loans", Ec, NULL, ec_setup, test_bank_loans, ec_teardown);
	g_test_add("/economy/rr-options", Ec, NULL, ec_setup, test_rr_options, ec_teardown);
	g_test_add("/economy/bank/house-ship", Ec, NULL, ec_setup, test_bank_house_ship, ec_teardown);
	g_test_add("/economy/tavern", Ec, NULL, ec_setup, test_tavern, ec_teardown);
	g_test_add("/economy/training", Ec, NULL, ec_setup, test_training, ec_teardown);
	g_test_add("/economy/furniture", Ec, NULL, ec_setup, test_furniture, ec_teardown);
	g_test_add("/economy/bookshelf", Ec, NULL, ec_setup, test_bookshelf, ec_teardown);
	g_test_add("/economy/save-restore", Ec, NULL, ec_setup, test_save_restore, ec_teardown);
	g_test_add("/economy/windows", Ec, NULL, ec_setup, test_windows, ec_teardown);
	g_test_add("/economy/trade-window-art", Ec, NULL, ec_setup, test_trade_window_art, ec_teardown);
	g_test_add_func("/economy/script", test_script);
	return g_test_run();
}
