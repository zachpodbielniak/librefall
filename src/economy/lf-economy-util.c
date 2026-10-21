/*
 * lf-economy-util.c - tables, calendar, purse, prices, stocking, text
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  The helpers of lf-economy-private.h that are not
 * bound to one object.  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 *
 *   - Game/Formulas/FormulaHelper.cs: GetHolidayId, CalculateCost,
 *     ApplyRegionalPriceAdjustment, CalculateTradePrice,
 *     CalculateItemRepairTime, CalculateShopliftingChance;
 *   - Game/Entities/PlayerEntity.cs: GetGoldAmount, DeductGoldAmount;
 *   - Internal/DaggerfallLoot.cs: StockShopShelf, StockHouseContainer,
 *     CreateStockedDate, RandomlyAddPotionRecipe;
 *   - Game/PlayerActivate.cs: IsBuildingOpen;
 *   - Utility/RMBLayout.cs: IsShop;
 *   - Game/UserInterfaceWindows/DaggerfallTradeWindow.cs: the sell
 *     filter (storeBuysItemType).
 *
 * Numbers live in data/tables/shops.yaml.  Every roll draws from the
 * random stream the caller passes (the economy's own stream), so
 * commerce never shifts combat, loot or AI rolls.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

/* =========================================================================
 * Tables
 * ========================================================================= */

gint
lf_economy_table_int(
	const gchar *table,
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), table, path, &value))
		return fallback;
	return (gint)value;
}

/*
 * lf_economy_table_ints:
 * Walks a sequence node element by element; elements that are not
 * integers are skipped (the YAML loader's own validation reports them).
 */
GArray *
lf_economy_table_ints(
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;
	GArray *out;
	gsize n;
	gsize i;

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	node = lf_tables_lookup(lf_tables_get_default(), table, path);
	if (node == NULL)
		return out;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(node);
		g_variant_unref(node);
		node = inner;
	}
	if (!g_variant_is_container(node))
		return out;
	n = g_variant_n_children(node);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) child = NULL;
		gint64 value;

		child = g_variant_get_child_value(node, i);
		while (g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner;

			inner = g_variant_get_variant(child);
			g_variant_unref(child);
			child = inner;
		}
		if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT64))
			value = g_variant_get_int64(child);
		else if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT32))
			value = (gint64)g_variant_get_int32(child);
		else if (g_variant_is_of_type(child, G_VARIANT_TYPE_DOUBLE))
			value = (gint64)g_variant_get_double(child);
		else
			continue;
		{
			gint v;

			v = (gint)value;
			g_array_append_val(out, v);
		}
	}
	return out;
}

GStrv
lf_economy_table_strings(
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;
	g_autoptr(GStrvBuilder) builder = NULL;
	gsize n;
	gsize i;

	builder = g_strv_builder_new();
	node = lf_tables_lookup(lf_tables_get_default(), table, path);
	if (node != NULL && g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(node);
		g_variant_unref(node);
		node = inner;
	}
	if (node != NULL && g_variant_is_container(node)) {
		n = g_variant_n_children(node);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) child = NULL;

			child = g_variant_get_child_value(node, i);
			while (g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT)) {
				GVariant *inner;

				inner = g_variant_get_variant(child);
				g_variant_unref(child);
				child = inner;
			}
			if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
				g_strv_builder_add(builder, g_variant_get_string(child, NULL));
		}
	}
	return g_strv_builder_end(builder);
}

gboolean
lf_economy_table_contains(
	const gchar *table,
	const gchar *path,
	gint         value
){
	g_autoptr(GArray) values = NULL;
	guint i;

	values = lf_economy_table_ints(table, path);
	for (i = 0; i < values->len; i++)
		if (g_array_index(values, gint, i) == value)
			return TRUE;
	return FALSE;
}

/* =========================================================================
 * Calendar
 * ========================================================================= */

guint32
lf_economy_now(LfSession *session)
{
	LfWorldTime *clock;

	if (session == NULL)
		return 0;
	clock = lf_session_get_world_time(session);
	return clock != NULL ? lf_world_time_to_classic(clock) : 0;
}

/* FormulaHelper.GetHolidayId's day: gameMinutes % 518400 / 1440 + 1 */
gint
lf_economy_day_of_year(guint32 minutes)
{
	return (gint)((minutes % LF_ECONOMY_MINUTES_PER_YEAR) / LF_ECONOMY_MINUTES_PER_DAY) + 1;
}

gint
lf_economy_hour(guint32 minutes)
{
	return (gint)((minutes % LF_ECONOMY_MINUTES_PER_DAY) / 60u);
}

/* CreateStockedDate: (year * 1000) + day of the year */
gint
lf_economy_stocked_date(guint32 minutes)
{
	return (gint)(minutes / LF_ECONOMY_MINUTES_PER_YEAR) * 1000 + lf_economy_day_of_year(minutes);
}

/*
 * lf_economy_holiday:
 * GetHolidayId: walk the 53 holidays; one counts when every region
 * keeps it (255) or the region's 1-based index matches, and its day is
 * today (only days 1 .. 355 have holidays).
 */
gint
lf_economy_holiday(
	guint32 minutes,
	gint    region
){
	g_autoptr(GArray) regions = NULL;
	g_autoptr(GArray) days = NULL;
	gint day;
	guint i;

	day = lf_economy_day_of_year(minutes);
	if (day > 355)
		return 0;
	regions = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "holiday-regions");
	days = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "holiday-days");
	for (i = 0; i < regions->len && i < days->len; i++) {
		gint who;

		who = g_array_index(regions, gint, i);
		if ((who == 255 || who == region + 1) && g_array_index(days, gint, i) == day)
			return (gint)i + 1;
	}
	return 0;
}

gint
lf_economy_holiday_id(const gchar *name)
{
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("holidays/%s", name);
	return lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, path, -1);
}

gint
lf_economy_player_region(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;

	if (session == NULL)
		return -1;
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

gint
lf_economy_current_building_key(LfSession *session)
{
	LfBuildingKey key;
	LfWorld *world;

	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL || !lf_world_get_interior(world, &key, NULL))
		return LF_BUILDING_KEY_NONE;
	return lf_building_directory_make_key(key.block_x, key.block_y, key.record);
}

gint
lf_economy_npc_building_key(
	LfSession *session,
	LfNpc     *npc
){
	gint key;

	key = npc != NULL ? lf_npc_get_building_key(npc) : LF_BUILDING_KEY_NONE;
	return key != LF_BUILDING_KEY_NONE ? key : lf_economy_current_building_key(session);
}

/* =========================================================================
 * The player's purse
 * ========================================================================= */

LfEntity *
lf_economy_player(LfSession *session)
{
	LfPlayer *player;

	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/*
 * lf_economy_new_letter_of_credit:
 * ItemBuilder.CreateItem(MiscItems, Letter_of_credit) with `value` set.
 * LfItem keeps its value private, so the letter is made through its own
 * save state with the value replaced: the public round trip every item
 * already supports.
 */
LfItem *
lf_economy_new_letter_of_credit(
	LfItemTemplateTable *templates,
	gint                 amount
){
	g_autoptr(LfItem) blank = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	LfItemGroup group;
	gint group_index;
	gint template_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);

	template_index = lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "letter-of-credit-template", 275);
	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	if (group == LF_ITEM_GROUP_NONE)
		return NULL;
	blank = lf_item_new(templates, group, group_index, &error);
	if (blank == NULL) {
		g_debug("economy: no letter of credit: %s", error->message);
		return NULL;
	}

	/* the same state with "value" replaced */
	state = lf_item_save_state(blank);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (g_strcmp0(key, "value") == 0)
			g_variant_builder_add(&builder, "{sv}", key, g_variant_new_int32(MAX(amount, 0)));
		else
			g_variant_builder_add(&builder, "{sv}", key, value);
		g_variant_unref(value);
	}
	{
		g_autoptr(GVariant) changed = NULL;
		LfItem *letter;

		changed = g_variant_ref_sink(g_variant_builder_end(&builder));
		letter = lf_item_new_from_state(templates, changed, &error);
		if (letter == NULL) {
			g_debug("economy: letter of credit state: %s", error->message);
			return NULL;
		}
		return letter;
	}
}

gboolean
lf_economy_is_letter_of_credit(LfItem *item)
{
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	return lf_item_get_template_index(item) ==
	       lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "letter-of-credit-template", 275);
}

gint
lf_economy_gold_amount(LfSession *session)
{
	LfEntity *player;
	LfItemCollection *items;
	gint64 total;
	guint i;

	player = lf_economy_player(session);
	if (player == NULL)
		return 0;
	/* letters on top of a full purse must not wrap the reported total */
	total = lf_entity_get_gold(player);
	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		gint value;

		item = lf_item_collection_get_item(items, i);
		if (!lf_economy_is_letter_of_credit(item))
			continue;
		value = lf_item_get_value(item);
		if (value > 0 && total <= (gint64)G_MAXINT - (gint64)value)
			total += value;
		else if (value > 0)
			total = G_MAXINT;
	}
	return (gint)total;
}

/* the first letter of credit of @items, or NULL */
static LfItem *
first_letter(LfItemCollection *items)
{
	guint i;

	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_economy_is_letter_of_credit(item))
			return item;
	}
	return NULL;
}

/*
 * lf_economy_deduct_gold:
 * DeductGoldAmount: the purse alone when it suffices; otherwise letters
 * of credit first (a letter worth more is replaced by one for the rest),
 * then the purse; what stays unpaid is returned.
 */
gint
lf_economy_deduct_gold(
	LfSession *session,
	gint       amount
){
	LfEntity *player;
	LfItemCollection *items;
	gint gold;

	player = lf_economy_player(session);
	if (player == NULL || amount <= 0)
		return MAX(amount, 0);
	gold = lf_entity_get_gold(player);
	if (amount <= gold) {
		lf_entity_set_gold(player, gold - amount);
		return 0;
	}

	/* --- letters of credit --- */
	items = lf_entity_get_items(player);
	while (amount > 0) {
		LfItem *letter;
		gint worth;

		letter = first_letter(items);
		if (letter == NULL)
			break;
		worth = lf_item_get_value(letter);
		if (amount < worth) {
			g_autoptr(LfItem) rest = NULL;

			rest = lf_economy_new_letter_of_credit(lf_item_get_templates(letter), worth - amount);
			lf_item_collection_remove(items, letter);
			if (rest != NULL)
				lf_item_collection_add(items, rest);
			amount = 0;
		} else {
			amount -= worth;
			lf_item_collection_remove(items, letter);
		}
	}

	/* --- then the purse --- */
	if (amount > 0) {
		gold = lf_entity_get_gold(player);
		if (amount <= gold) {
			lf_entity_set_gold(player, gold - amount);
			amount = 0;
		} else {
			amount -= gold;
			lf_entity_set_gold(player, 0);
		}
	}
	return amount;
}

gboolean
lf_economy_can_carry(
	LfSession *session,
	gdouble    kilograms
){
	LfPlayer *player;
	gdouble max;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	if (player == NULL)
		return TRUE;
	max = (gdouble)lf_formulas_max_encumbrance(lf_entity_get_attribute(LF_ENTITY(player),
	                                                                   LF_ATTRIBUTE_STRENGTH));
	return lf_player_get_encumbrance(player) + kilograms <= max;
}

/*
 * lf_economy_pay_player:
 * The trade window's sell rule: gold pieces when the player can carry
 * their weight (400 pieces a kilogram), else a letter of credit.
 */
gboolean
lf_economy_pay_player(
	LfSession *session,
	gint       amount
){
	LfEntity *player;
	gdouble weight;

	player = lf_economy_player(session);
	if (player == NULL || amount <= 0)
		return FALSE;
	weight = (gdouble)amount /
	         (gdouble)MAX(lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "gold-pieces-per-kg", 400), 1);
	/* a sum past G_MAXINT used to wrap the purse, often down to nothing */
	if (lf_economy_can_carry(session, weight) &&
	    (gint64)lf_entity_get_gold(player) + (gint64)amount <= (gint64)G_MAXINT) {
		lf_entity_set_gold(player, (gint)((gint64)lf_entity_get_gold(player) + (gint64)amount));
		return FALSE;
	} else {
		g_autoptr(LfItem) letter = NULL;
		LfItemTemplateTable *templates;

		templates = lf_session_get_item_templates(session);
		letter = templates != NULL ? lf_economy_new_letter_of_credit(templates, amount) : NULL;
		if (letter == NULL) {
			/* no template for letters: the purse, stopped at G_MAXINT */
			lf_entity_set_gold(player,
			                   (gint)MIN((gint64)lf_entity_get_gold(player) + (gint64)amount,
			                             (gint64)G_MAXINT));
			return FALSE;
		}
		lf_item_collection_add(lf_entity_get_items(player), letter);
		return TRUE;
	}
}

void
lf_economy_inventory_changed(
	LfSession   *session,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEntity *player;
	LfHookBus *hooks;

	player = lf_economy_player(session);
	hooks = session != NULL ? lf_session_get_hooks(session) : NULL;
	if (player == NULL || hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(player));
	lf_hook_event_set_string(event, "reason", reason);
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(hooks, event);
}

/* =========================================================================
 * Prices
 * ========================================================================= */

gint
lf_economy_price_adjustment(LfSession *session)
{
	LfEconomy *economy;
	gint region;

	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	region = lf_economy_player_region(session);
	if (economy == NULL || region < 0)
		return 1000;
	return lf_economy_get_price_adjustment(economy, region);
}

/*
 * lf_economy_calculate_cost:
 * CalculateCost: at least 1, the regional adjustment (at least 1; none
 * without a location), then 2 * (cost * (quality - 10) / 100 + cost).
 */
gint
lf_economy_calculate_cost(
	LfSession *session,
	gint       base_value,
	gint       quality
){
	gint cost;

	cost = MAX(base_value, 1);
	if (lf_economy_player_region(session) >= 0)
		cost = MAX((gint)((gint64)cost * lf_economy_price_adjustment(session) / 1000), 1);
	return 2 * (cost * (quality - 10) / 100 + cost);
}

/*
 * lf_economy_trade_price:
 * CalculateTradePrice: the merchant's Mercantile and Personality follow
 * the shop's quality (5 per point around 50); the player's live
 * Mercantile and Personality bargain against them.  Integer arithmetic
 * as DFU writes it, shifts and all.
 */
gint
lf_economy_trade_price(
	LfSession *session,
	gint       cost,
	gint       quality,
	gboolean   selling
){
	LfEntity *player;
	gint merchant_mercantile;
	gint merchant_personality;
	gint mercantile;
	gint personality;
	gint delta_mercantile;
	gint delta_personality;
	gint price;
	LfHookEvent *event;

	player = lf_economy_player(session);
	mercantile = player != NULL ? lf_entity_get_skill(player, LF_SKILL_MERCANTILE) : 0;
	personality = player != NULL ? lf_entity_get_attribute(player, LF_ATTRIBUTE_PERSONALITY) : 50;
	merchant_mercantile = 5 * (quality - 10) + 50;
	merchant_personality = 5 * (quality - 10) + 50;

	if (selling) {
		delta_mercantile = ((((100 - merchant_mercantile) << 8) / 200 + 128) *
		                    ((mercantile << 8) / 200 + 128)) >> 8;
		delta_personality = ((((100 - merchant_personality) << 8) / 200 + 128) *
		                     ((personality << 8) / 200 + 128)) >> 8;
		price = (gint)((((gint64)((179 * delta_mercantile) >> 8) +
		                 ((51 * delta_personality) >> 8)) * cost) >> 8);
	} else {
		delta_mercantile = (((merchant_mercantile << 8) / 200 + 128) *
		                    (((100 - mercantile) << 8) / 200 + 128)) >> 8;
		delta_personality = ((((merchant_personality << 8) / 200 + 128) *
		                      (((100 - personality) << 8) / 200 + 128)) >> 8) << 6;
		price = (gint)((((gint64)((192 * delta_mercantile) >> 8) + (delta_personality >> 8)) * cost) >> 8);
	}

	/* U8.7: a mod's prices */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_PRICE);
	if (event != NULL) {
		lf_hook_event_set_int(event, "cost", cost);
		lf_hook_event_set_int(event, "quality", quality);
		lf_hook_event_set_boolean(event, "selling", selling);
		price = lf_formula_hooks_finish_int(event, price);
		price = MAX(0, price);
	}
	return price;
}


/* CalculateItemRepairTime: damage * a day / 1000, at least a day */
gint
lf_economy_repair_seconds(
	gint condition,
	gint max_condition
){
	gint damage;

	damage = MAX(max_condition - condition, 0);
	return MAX(damage * 86400 / 1000, 86400);
}

/* CalculateShopliftingChance: 100 - Pickpocket + quality + load, 5 .. 95 */
gint
lf_economy_shoplifting_chance(
	LfSession *session,
	gint       quality,
	gint       weight_and_items
){
	g_autoptr(GArray) clamp = NULL;
	LfEntity *player;
	gint chance;
	gint lo;
	gint hi;

	player = lf_economy_player(session);
	chance = 100 - (player != NULL ? lf_entity_get_skill(player, LF_SKILL_PICKPOCKET) : 0);
	chance += quality + weight_and_items;
	/* G9: the Pickpocket master's Light Fingers make the shelf safer */
	if (session != NULL && lf_mastery_get_for_session(session) != NULL)
		chance -= lf_mastery_get_perk_bonus(lf_mastery_get_for_session(session), LF_SKILL_PICKPOCKET);
	clamp = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "shoplifting-chance");
	lo = clamp->len > 0 ? g_array_index(clamp, gint, 0) : 5;
	hi = clamp->len > 1 ? g_array_index(clamp, gint, 1) : 95;
	return CLAMP(chance, lo, hi);
}

LfGuild *
lf_economy_guild(
	LfSession *session,
	gint       faction
){
	LfGuildManager *guilds;

	if (session == NULL || faction <= 0)
		return NULL;
	guilds = lf_session_get_guilds(session);
	return guilds != NULL ? lf_guild_manager_get_guild(guilds, faction) : NULL;
}

/* =========================================================================
 * Building types
 * ========================================================================= */

gboolean
lf_economy_is_shop_type(gint building_type)
{
	return lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "shop-types", building_type);
}

gboolean
lf_economy_is_trading_type(gint building_type)
{
	return lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "trading-types", building_type);
}

/* IsBuildingOpen: openHours[type] <= hour < closeHours[type] */
gboolean
lf_economy_type_is_open(
	gint building_type,
	gint hour
){
	g_autoptr(GArray) open = NULL;
	g_autoptr(GArray) close = NULL;

	open = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "open-hours");
	close = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "close-hours");
	if (building_type < 0 || (guint)building_type >= open->len ||
	    (guint)building_type >= close->len)
		return FALSE;
	return g_array_index(open, gint, building_type) <= hour &&
	       g_array_index(close, gint, building_type) > hour;
}

gboolean
lf_economy_shop_buys(
	gint        building_type,
	LfItemGroup group
){
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("buys/%d", building_type);
	return lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, path, (gint)group);
}

/* =========================================================================
 * Stocking
 * ========================================================================= */

/* the player's level and gender, sane without a player */
static void
player_level_gender(
	LfSession      *session,
	gint           *level,
	LfMobileGender *gender
){
	LfEntity *player;

	player = lf_economy_player(session);
	*level = player != NULL ? MAX(lf_entity_get_level(player), 1) : 1;
	*gender = player != NULL ? lf_entity_get_gender(player) : LF_MOBILE_GENDER_MALE;
	if (*gender != LF_MOBILE_GENDER_FEMALE)
		*gender = LF_MOBILE_GENDER_MALE;
}

/* a random magic item, or NULL without MAGIC.DEF */
static LfItem *
random_magic_item(
	LfSession           *session,
	LfItemTemplateTable *templates,
	gint                 level,
	LfRandom            *random
){
	g_autoptr(GError) error = NULL;
	LfMagic *magic;
	LfMagicDef *def;
	LfItem *item;

	magic = lf_session_get_magic(session);
	def = magic != NULL ? lf_magic_get_magic_def(magic) : NULL;
	if (def == NULL)
		return NULL;
	item = lf_magic_items_create_random(def, templates, level, random, &error);
	if (item == NULL)
		g_debug("economy: no magic item: %s", error->message);
	return item;
}

/* RandomlyAddPotionRecipe: a recipe sheet (misc items) of a random recipe */
static void
add_potion_recipe(
	LfSession           *session,
	LfItemTemplateTable *templates,
	LfRandom            *random,
	LfItemCollection    *stock
){
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfItem) recipe = NULL;
	g_autoptr(GError) error = NULL;
	LfMagic *magic;
	LfItemGroup group;
	gint group_index;
	gint key;

	magic = lf_session_get_magic(session);
	if (magic == NULL)
		return;
	potion = lf_potion_create_random(lf_magic_get_registry(magic), templates, random, &error);
	if (potion == NULL)
		return;
	key = lf_item_get_potion_recipe(potion);
	group = lf_item_template_table_get_group(templates, 278, &group_index);
	if (key == 0 || group == LF_ITEM_GROUP_NONE)
		return;
	recipe = lf_item_new(templates, group, group_index, &error);
	if (recipe == NULL)
		return;
	lf_item_set_potion_recipe(recipe, key);
	lf_item_collection_add(stock, recipe);
}

/*
 * make_stock_item:
 * One stocked item of @group, index @index (StockShopShelf's switch):
 * weapons and armor of a random material by level, clothing of the
 * group, a random magic item, anything else plain (oil in stacks).
 */
static LfItem *
make_stock_item(
	LfSession           *session,
	LfItemTemplateTable *templates,
	LfRandom            *random,
	LfItemGroup          group,
	gint                 index,
	gint                 level,
	LfMobileGender       gender
){
	g_autoptr(GError) error = NULL;
	LfItem *item;
	gint template_index;

	template_index = lf_item_template_table_lookup(templates, group, index);
	if (template_index < 0)
		return NULL;
	switch (group) {
	case LF_ITEM_GROUP_WEAPONS:
		item = lf_item_builder_create_weapon(templates, template_index,
		                                     lf_formulas_random_weapon_material(level, random),
		                                     gender, random, &error);
		break;
	case LF_ITEM_GROUP_ARMOR:
		item = lf_item_builder_create_armor(templates, template_index,
		                                    lf_formulas_random_armor_material(level, random),
		                                    gender, random, &error);
		break;
	case LF_ITEM_GROUP_MAGIC_ITEMS:
		item = random_magic_item(session, templates, level, random);
		break;
	default:
		item = lf_item_new(templates, group, index, &error);
		if (item != NULL && group == LF_ITEM_GROUP_USELESS_ITEMS2 && index == 0) {
			g_autoptr(GArray) range = NULL;

			range = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "oil-stack");
			if (range->len == 2)
				lf_item_set_stack_count(item,
					lf_random_range_inclusive(random, g_array_index(range, gint, 0),
					                          g_array_index(range, gint, 1)));
		}
		break;
	}
	if (item == NULL && error != NULL)
		g_debug("economy: stock %d/%d: %s", (gint)group, index, error->message);
	return item;
}

/*
 * lf_economy_stock_shop:
 * StockShopShelf over the whole shop: for each (group, chance) pair of
 * the type, every template of the group whose rarity is at most the
 * quality is stocked on a success roll of chance * 5 * (21 - rarity) /
 * 100; clothing follows the player's gender; books come as a count by
 * quality.  Alchemists may add a potion recipe, general stores always
 * offer a horse and a small cart.  Furniture and the first useless group
 * are never stocked.
 */
void
lf_economy_stock_shop(
	LfSession        *session,
	LfRandom         *random,
	LfItemCollection *stock,
	gint              building_type,
	gint              quality
){
	g_autoptr(GArray) pairs = NULL;
	g_autofree gchar *path = NULL;
	LfItemTemplateTable *templates;
	LfMobileGender gender;
	gint level;
	guint i;
	gboolean stock_condition;

	g_return_if_fail(LF_IS_RANDOM(random));
	g_return_if_fail(LF_IS_ITEM_COLLECTION(stock));

	stock_condition = FALSE;
	if (session != NULL && lf_session_get_config(session) != NULL)
		g_object_get(lf_session_get_config(session), "economy-condition-prices", &stock_condition, NULL);
	lf_item_collection_clear(stock);
	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	/* M23: chalk is our own template, so a general store stocks it even
	 * when FALL.EXE templates are absent. A real shelf adds it once below. */
	if (templates == NULL) {
		if (building_type == LF_BUILDING_TYPE_GENERAL_STORE)
			lf_chalk_add_to_stock(session, stock, building_type);
		/* hermetic shops have no FALL.EXE; the service tokens are ours */
		lf_airship_add_to_stock(session, stock, building_type);
		lf_courier_add_to_stock(session, stock, building_type);
		return;
	}
	player_level_gender(session, &level, &gender);

	/* --- the type's fixed goods --- */
	if (building_type == LF_BUILDING_TYPE_ALCHEMIST &&
	    lf_random_success_roll(random, lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE,
	                                                        "alchemist-recipe-chance", 25)))
		add_potion_recipe(session, templates, random, stock);
	/* G9: Roleplay and Realism: Items' alchemists' potions
	 * (economy.alchemist-potions): ready potions on the shelf, more in
	 * a better shop */
	if (building_type == LF_BUILDING_TYPE_ALCHEMIST && session != NULL &&
	    lf_session_get_config(session) != NULL && lf_session_get_magic(session) != NULL) {
		gboolean potions;

		potions = FALSE;
		g_object_get(lf_session_get_config(session), "economy-alchemist-potions", &potions, NULL);
		for (i = 0; potions && i < (guint)(1 + quality / 5); i++) {
			g_autoptr(LfItem) potion = NULL;
			g_autoptr(GError) potion_error = NULL;

			potion = lf_potion_create_random(lf_magic_get_registry(lf_session_get_magic(session)), templates,
			                                 random, &potion_error);
			if (potion != NULL)
				lf_item_collection_add(stock, potion);
		}
	}
	if (building_type == LF_BUILDING_TYPE_GENERAL_STORE) {
		g_autoptr(GArray) goods = NULL;

		goods = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "general-store-goods");
		for (i = 0; i < goods->len; i++) {
			g_autoptr(LfItem) item = NULL;

			item = lf_item_new(templates, LF_ITEM_GROUP_TRANSPORTATION,
			                   g_array_index(goods, gint, i), NULL);
			if (item != NULL)
				lf_item_collection_add(stock, item);
		}
		lf_chalk_add_to_stock(session, stock, building_type);
	}

	/* --- the groups --- */
	path = g_strdup_printf("stock/%d", building_type);
	pairs = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, path);
	for (i = 0; i + 1 < pairs->len; i += 2) {
		LfItemGroup group;
		gint chance;
		guint count;
		guint j;

		group = (LfItemGroup)g_array_index(pairs, gint, i);
		chance = g_array_index(pairs, gint, i + 1);
		if (group == LF_ITEM_GROUP_MENS_CLOTHING && gender == LF_MOBILE_GENDER_FEMALE)
			group = LF_ITEM_GROUP_WOMENS_CLOTHING;
		else if (group == LF_ITEM_GROUP_WOMENS_CLOTHING && gender == LF_MOBILE_GENDER_MALE)
			group = LF_ITEM_GROUP_MENS_CLOTHING;
		if (group == LF_ITEM_GROUP_FURNITURE || group == LF_ITEM_GROUP_USELESS_ITEMS1)
			continue;

		if (group == LF_ITEM_GROUP_BOOKS) {
			gint books;
			gint b;

			books = (quality + 3) / 5;
			if (books >= 4)
				books--;
			books++;
			for (b = 0; b <= books; b++) {
				g_autoptr(LfItem) book = NULL;

				book = lf_item_builder_create_random_book(templates, random);
				if (book == NULL)
					continue;
				/* M7: a real title and its file's price (DFU
				 * CreateRandomBook), not the template's price */
				lf_book_catalog_apply_random(lf_book_catalog_for_session(session), book,
				                             random);
				lf_item_collection_add(stock, book);
			}
			continue;
		}

		count = lf_item_template_table_get_group_count(templates, group);
		for (j = 0; j < count; j++) {
			const LfItemTemplate *template;
			g_autoptr(LfItem) item = NULL;
			gint template_index;
			gint stock_chance;

			template_index = lf_item_template_table_lookup(templates, group, (gint)j);
			template = template_index >= 0 ?
			           lf_item_template_table_get_template(templates, template_index) : NULL;
			if (template == NULL || template->rarity > quality)
				continue;
			stock_chance = chance * 5 * (21 - template->rarity) / 100;
			if (!lf_random_success_roll(random, stock_chance))
				continue;
			item = make_stock_item(session, templates, random, group, (gint)j, level, gender);
			if (item != NULL && stock_condition && lf_item_get_max_condition(item) > 0) {
				gint share;

				/* G9: store-quality condition: a poor shop sells worn pieces
				 * (about half for quality 1), a fine one nearly new */
				share = MIN(100, 45 + 2 * quality + lf_random_range(random, 0, 11));
				lf_item_set_condition(item, lf_item_get_max_condition(item) * share / 100);
			}
			if (item != NULL)
				lf_item_collection_add(stock, item);
		}
	}
	lf_airship_add_to_stock(session, stock, building_type);
	lf_courier_add_to_stock(session, stock, building_type);
}

/* the private property row of a model record (StockHouseContainer's ladder) */
static const gchar *
private_property_key(gint model_record)
{
	if (model_record >= 15)
		return "models-15-up";
	if (model_record >= 11)
		return "models-11-14";
	if (model_record >= 4)
		return "models-4-10";
	if (model_record >= 2)
		return "models-2-3";
	return "models-0-1";
}

/*
 * lf_economy_stock_house_container:
 * StockHouseContainer: the building type's row of the model's list
 * gives the groups; one group is drawn, then items of it keep coming
 * while a d100 stays under a halving chance (100, 50, 25, ...).
 * Clothing is random clothing of the player's gender, weapons and
 * armor random by level, magic items random, the rest a random index of
 * the group.  Buildings past Town23 hold nothing.
 */
void
lf_economy_stock_house_container(
	LfSession        *session,
	LfRandom         *random,
	LfItemCollection *items,
	gint              building_type,
	gint              model_record
){
	g_autoptr(GArray) groups = NULL;
	g_autofree gchar *path = NULL;
	LfItemTemplateTable *templates;
	LfMobileGender gender;
	LfItemGroup group;
	gint level;
	gint keep_chance;

	g_return_if_fail(LF_IS_RANDOM(random));
	g_return_if_fail(LF_IS_ITEM_COLLECTION(items));

	lf_item_collection_clear(items);
	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	if (templates == NULL || building_type < 0 || building_type > LF_BUILDING_TYPE_TOWN23)
		return;
	path = g_strdup_printf("private-property/%s/%d", private_property_key(model_record),
	                       building_type);
	groups = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, path);
	if (groups->len == 0)
		return;
	player_level_gender(session, &level, &gender);

	group = (LfItemGroup)g_array_index(groups, gint, lf_random_range(random, 0, (gint)groups->len));
	keep_chance = 100;
	for (;;) {
		g_autoptr(LfItem) item = NULL;

		switch (group) {
		case LF_ITEM_GROUP_MENS_CLOTHING:
		case LF_ITEM_GROUP_WOMENS_CLOTHING:
			item = lf_item_builder_create_random_clothing(templates, gender, random);
			break;
		case LF_ITEM_GROUP_MAGIC_ITEMS:
			item = random_magic_item(session, templates, level, random);
			break;
		case LF_ITEM_GROUP_BOOKS:
			item = lf_item_builder_create_random_book(templates, random);
			if (item != NULL)
				lf_book_catalog_apply_random(lf_book_catalog_for_session(session), item,
				                             random);
			break;
		case LF_ITEM_GROUP_WEAPONS:
			item = lf_item_builder_create_random_weapon(templates, level, gender, random);
			break;
		case LF_ITEM_GROUP_ARMOR:
			item = lf_item_builder_create_random_armor(templates, level, gender, random);
			break;
		default:
			{
				guint count;

				count = lf_item_template_table_get_group_count(templates, group);
				if (count > 0)
					item = lf_item_new(templates, group,
					                   lf_random_range(random, 0, (gint)count), NULL);
			}
			break;
		}
		keep_chance >>= 1;
		if (item != NULL)
			lf_item_collection_add(items, item);
		if (lf_random_range(random, 0, 100) > keep_chance)
			break;
	}
	/* the classic loop has already drawn its rolls; trim only when the option is on */
	if (lf_thief_gear_option_on(session)) {
		LfEntity *player;
		gint quality;
		gint luck;
		gint keep;

		quality = 1;
		if (building_type >= LF_BUILDING_TYPE_HOUSE1 &&
		    building_type <= LF_BUILDING_TYPE_HOUSE6)
			quality = building_type - LF_BUILDING_TYPE_HOUSE1 + 1;
		player = session != NULL ? LF_ENTITY(lf_session_get_player(session)) : NULL;
		luck = player != NULL ? lf_entity_get_attribute(player, LF_ATTRIBUTE_LUCK) : 0;
		keep = lf_crime_house_loot_count(quality, luck);
		while ((gint)lf_item_collection_get_count(items) > keep) {
			LfItem *last;

			last = lf_item_collection_get_item(items, lf_item_collection_get_count(items) - 1);
			if (last == NULL || !lf_item_collection_remove(items, last))
				break;
		}
	}
}

/* the builder keeps its own reference; ours goes */
void
lf_economy_builder_add_owned(
	GVariantBuilder *builder,
	const gchar     *key,
	GVariant        *value
){
	g_variant_builder_add(builder, "{sv}", key, value);
	g_variant_unref(value);
}

/* =========================================================================
 * Text
 * ========================================================================= */

GStrv
lf_economy_text_lines(
	LfSession      *session,
	gint            id,
	LfMacroContext *context
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GStrvBuilder) builder = NULL;
	LfEconomy *economy;
	LfTextRsc *text;
	LfMacros *macros;
	guint variants;
	guint pick;
	guint variant;
	guint i;

	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	text = economy != NULL ? lf_economy_get_text_rsc(economy) : NULL;
	if (text == NULL || id < 0)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, (guint)id, &error);
	if (tokens == NULL)
		return NULL;

	/* --- one variant of a record with subrecords (GetRandomTokens) --- */
	variants = 1;
	for (i = 0; i < tokens->len; i++)
		if (((LfTextToken *)g_ptr_array_index(tokens, i))->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR)
			variants++;
	pick = variants > 1 ? (guint)lf_random_range(lf_economy_get_random(economy), 0, (gint)variants) : 0;

	/* --- every text token of the variant is a line --- */
	builder = g_strv_builder_new();
	macros = lf_session_get_macros(session);
	variant = 0;
	for (i = 0; i < tokens->len; i++) {
		LfTextToken *token;

		token = (LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR) {
			variant++;
			continue;
		}
		if (variant != pick || token->type != LF_TEXT_TOKEN_TEXT || token->text == NULL)
			continue;
		if (macros != NULL) {
			g_autofree gchar *expanded = NULL;

			expanded = lf_macros_expand(macros, token->text, context);
			g_strv_builder_add(builder, expanded != NULL ? expanded : token->text);
		} else {
			g_strv_builder_add(builder, token->text);
		}
	}
	return g_strv_builder_end(builder);
}

gchar *
lf_economy_text(
	LfSession      *session,
	gint            id,
	LfMacroContext *context
){
	g_auto(GStrv) lines = NULL;

	lines = lf_economy_text_lines(session, id, context);
	if (lines == NULL || lines[0] == NULL)
		return NULL;
	return g_strjoinv(" ", lines);
}
