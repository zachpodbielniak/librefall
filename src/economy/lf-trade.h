/*
 * lf-trade.h - prices of buying, selling, repairing and identifying
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.5 (m6-economy), porting Daggerfall
 * Unity's FormulaHelper.CalculateTradePrice, CalculateItemRepairCost,
 * CalculateItemRepairTime, CalculateItemIdentifyCost and the trade
 * window's cost rules (DaggerfallTradeWindow; MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/economy/trade.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRADE_H
#define LF_TRADE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * lf_trade_get_price:
 * @session: the session (the player's Mercantile and Personality, the
 *   region's legal reputation, guild discounts)
 * @item: the item
 * @mode: %LF_TRADE_MODE_BUY or %LF_TRADE_MODE_SELL (or _SELL_MAGIC)
 * @quality: the shop's quality (1 .. 20)
 * @guild_faction: the guild whose hall trades (its discounts), 0 none
 *
 * CalculateTradePrice for one item (the whole stack).  A shop cost
 * past %G_MAXINT is %G_MAXINT before bargaining.
 *
 * Returns: the price in gold
 */
gint
lf_trade_get_price(
	LfSession   *session,
	LfItem      *item,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction
);

/**
 * lf_trade_get_total_price:
 * @session: (nullable): the session
 * @items: (element-type LfItem): the items of one trade
 * @mode: what the trade does
 * @quality: the shop's quality (1 .. 20)
 * @guild_faction: the guild whose hall trades, 0 none
 *
 * The trade window's price of a whole basket (DFU UpdateCostAndGold and
 * GetTradePrice): the shop costs of the items are summed (stacks count,
 * the half price holidays apply when buying), the sum is capped at
 * %G_MAXINT, and that total is bargained over once; repairs and
 * identification add their own costs.
 *
 * Returns: the price in gold
 */
gint
lf_trade_get_total_price(
	LfSession   *session,
	GPtrArray   *items,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction
);

/**
 * lf_trade_get_repair_cost:
 * @session: the session
 * @item: a damaged item
 * @quality: the shop's quality
 * @guild_faction: the guild whose hall repairs, 0 none
 *
 * The stack multiplies the cost.  A product past %G_MAXINT is
 * %G_MAXINT.
 *
 * Returns: the price in gold, 0 for an item that needs no repair
 */
gint
lf_trade_get_repair_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
);

/**
 * lf_trade_get_repair_days:
 * @item: a damaged item
 * @quality: the shop's quality
 *
 * Returns: the days the repair takes (0 with `controls.instant-repairs`
 *   is the caller's choice)
 */
gint
lf_trade_get_repair_days(
	LfItem *item,
	gint    quality
);

/**
 * lf_trade_get_identify_cost:
 * @session: the session
 * @item: an unidentified item
 * @quality: the shop's quality
 * @guild_faction: the guild whose hall identifies, 0 none
 *
 * Returns: the price in gold
 */
gint
lf_trade_get_identify_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
);

G_END_DECLS

#endif /* LF_TRADE_H */
