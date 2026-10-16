/*
 * lf-trade.c - prices of buying, selling, repairing and identifying
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: every formula is a stub ("M6 contract
 * stub: U6.5 implements it") returning 0.  U6.5 ports Daggerfall
 * Unity's FormulaHelper trade formulas here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

/* M6 contract stub: U6.5 implements it */
gint
lf_trade_get_price(
	LfSession   *session,
	LfItem      *item,
	LfTradeMode  mode,
	gint         quality,
	gint         guild_faction
){
	(void)session;
	(void)item;
	(void)mode;
	(void)quality;
	(void)guild_faction;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_trade_get_repair_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
){
	(void)session;
	(void)item;
	(void)quality;
	(void)guild_faction;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_trade_get_repair_days(
	LfItem *item,
	gint    quality
){
	(void)item;
	(void)quality;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_trade_get_identify_cost(
	LfSession *session,
	LfItem    *item,
	gint       quality,
	gint       guild_faction
){
	(void)session;
	(void)item;
	(void)quality;
	(void)guild_faction;
	return 0;
}
