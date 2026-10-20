/*
 * lf-trade.c - prices of buying, selling, repairing and identifying
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/Formulas/FormulaHelper.cs (CalculateCost, CalculateTradePrice,
 * CalculateItemRepairCost, CalculateItemRepairTime,
 * CalculateItemIdentifyCost) and the cost rules of
 * Game/UserInterfaceWindows/DaggerfallTradeWindow.cs (UpdateCostAndGold,
 * GetTradePrice: the half price holidays, the sell price of a stack).
 *
 * A trade window sums the shop costs of its items and bargains once
 * over the sum (lf_trade_get_total_price()); lf_trade_get_price() is the
 * same rule for one item (the whole stack).  The arithmetic is DFU's
 * integer arithmetic, so prices that fit in a gint match Daggerfall
 * Unity's to the coin.  A product or a basket sum past G_MAXINT is
 * G_MAXINT: the old gint multiply wrapped, and a negative price was
 * free.  See docs/economy/trade.org.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"

/* unit * count in 64 bits.  A product past G_MAXINT is the ceiling. */
static gint
scale_stack(
	gint unit,
	gint count
){
	gint64 product;

	if (unit <= 0 || count <= 0)
		return 0;
	product = (gint64)unit * (gint64)count;
	if (product > (gint64)G_MAXINT)
		return G_MAXINT;
	return (gint)product;
}

/*
 * item_cost:
 * UpdateCostAndGold for one item: the shop cost (CalculateCost) times
 * the stack, halved on the half-price holidays when buying (the
 * Merchants Festival at shops, Tales and Tallow at the mages guild's
 * halls, weapons at shops on the Warriors Festival); SellMagic sells
 * one piece at the shop cost.  Repair and identify have their own
 * costs.
 */
static gint
item_cost(
	LfSession   *session,
	LfItem      *item,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction,
	gint         holiday
){
	gint cost;
	gint stack;
	gint value;

	stack = MAX(lf_item_get_stack_count(item), 1);
	value = lf_item_get_value(item);
	/* G9: Roleplay and Realism: Items' condition based prices
	 * (economy.condition-prices): a worn piece is worth a quarter plus
	 * three quarters of its condition's share, bought or sold */
	if ((mode == LF_TRADE_MODE_BUY || mode == LF_TRADE_MODE_SELL || mode == LF_TRADE_MODE_SELL_MAGIC) &&
	    lf_item_get_max_condition(item) > 0 && session != NULL && lf_session_get_config(session) != NULL) {
		gboolean condition_prices;

		condition_prices = FALSE;
		g_object_get(lf_session_get_config(session), "economy-condition-prices", &condition_prices, NULL);
		if (condition_prices)
			value = (gint)((gint64)value * (25 + 75 * (gint64)CLAMP(lf_item_get_condition(item), 0,
			               lf_item_get_max_condition(item)) / lf_item_get_max_condition(item)) / 100);
	}
	switch (mode) {
	case LF_TRADE_MODE_BUY:
		cost = scale_stack(lf_economy_calculate_cost(session, value, quality), stack);
		if ((holiday == lf_economy_holiday_id("merchants-festival") && guild_faction == 0) ||
		    (holiday == lf_economy_holiday_id("tales-and-tallow") && guild_faction != 0 &&
		     guild_faction == lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "mages-guild-faction", 40)) ||
		    (holiday == lf_economy_holiday_id("warriors-festival") && guild_faction == 0 &&
		     lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS))
			cost /= 2;
		return cost;
	case LF_TRADE_MODE_SELL:
		return scale_stack(lf_economy_calculate_cost(session, value, quality), stack);
	case LF_TRADE_MODE_SELL_MAGIC:
		return lf_economy_calculate_cost(session, value, quality);
	case LF_TRADE_MODE_REPAIR:
		return lf_trade_get_repair_cost(session, item, quality, guild_faction);
	case LF_TRADE_MODE_IDENTIFY:
		return lf_trade_get_identify_cost(session, item, quality, guild_faction);
	default:
		return 0;
	}
}

/* GetTradePrice: buying and repairing bargain as a buyer, selling as a
 * seller, identifying costs what it costs */
static gint
bargain(
	LfSession   *session,
	gint         cost,
	LfTradeMode  mode,
	gint         quality
){
	switch (mode) {
	case LF_TRADE_MODE_BUY:
	case LF_TRADE_MODE_REPAIR:
		return lf_economy_trade_price(session, cost, quality, FALSE);
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
		return lf_economy_trade_price(session, cost, quality, TRUE);
	case LF_TRADE_MODE_IDENTIFY:
	default:
		return cost;
	}
}

gint
lf_trade_get_price(
	LfSession   *session,
	LfItem      *item,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction
){
	gint holiday;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	holiday = lf_economy_holiday(lf_economy_now(session), lf_economy_player_region(session));
	return bargain(session, item_cost(session, item, mode, quality, guild_faction, holiday), mode,
	               quality);
}

gint
lf_trade_get_total_price(
	LfSession   *session,
	GPtrArray   *items,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction
){
	gint holiday;
	gint64 sum;
	guint i;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);
	g_return_val_if_fail(items != NULL, 0);

	holiday = lf_economy_holiday(lf_economy_now(session), lf_economy_player_region(session));
	sum = 0;
	for (i = 0; i < items->len; i++) {
		gint piece;

		piece = item_cost(session, LF_ITEM(g_ptr_array_index(items, i)), mode, quality,
		                  guild_faction, holiday);
		if (piece > 0 && sum > (gint64)G_MAXINT - (gint64)piece)
			sum = (gint64)G_MAXINT;
		else
			sum += piece;
	}
	return bargain(session, (gint)sum, mode, quality);
}

/*
 * lf_trade_get_repair_cost:
 * CalculateItemRepairCost: nothing for an intact item; 10 % of the value
 * (at least 1) at the shop's cost; a guild may reduce it.  The stack
 * multiplies, as the trade window counts it.
 */
gint
lf_trade_get_repair_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
){
	LfGuild *guild;
	gint cost;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	if (lf_item_get_condition(item) >= lf_item_get_max_condition(item))
		return 0;
	cost = MAX(10 * lf_item_get_value(item) / 100, 1);
	cost = lf_economy_calculate_cost(session, cost, quality);
	guild = lf_economy_guild(session, guild_faction);
	if (guild != NULL)
		cost = lf_guild_reduced_repair_cost(guild, cost);
	return scale_stack(cost, MAX(lf_item_get_stack_count(item), 1));
}

/* CalculateItemRepairTime in whole days (a day at least) */
gint
lf_trade_get_repair_days(
	LfItem *item,
	gint    quality
){
	gint seconds;

	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	(void)quality;
	if (lf_item_get_condition(item) >= lf_item_get_max_condition(item))
		return 0;
	seconds = lf_economy_repair_seconds(lf_item_get_condition(item), lf_item_get_max_condition(item));
	return (seconds + 86399) / 86400;
}

/*
 * lf_trade_get_identify_cost:
 * CalculateItemIdentifyCost: free on the Witches Festival in the
 * player's region, else 25 / 256 of the value; a guild may reduce it.
 * The shop's quality does not enter (DFU).
 */
gint
lf_trade_get_identify_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
){
	LfGuild *guild;
	gint region;
	gint cost;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	(void)quality;
	region = lf_economy_player_region(session);
	if (region >= 0 &&
	    lf_economy_holiday(lf_economy_now(session), region) == lf_economy_holiday_id("witches-festival"))
		return 0;
	cost = (25 * lf_item_get_value(item)) >> 8;
	guild = lf_economy_guild(session, guild_faction);
	if (guild != NULL)
		cost = lf_guild_reduced_identify_cost(guild, cost);
	return cost;
}
