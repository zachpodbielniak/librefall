/*
 * lf-sea-trade.h - trade goods and the harbours' markets: port prices
 * that drift with the days and answer to supply and demand
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Trade goods").  Eight goods
 * carried by the unit in a ship's hold.  Every harbour produces some
 * (cheap there), wants others (dear there) and is indifferent to the
 * rest, from a hash of its id; every price drifts on a slow wave of its
 * own through the days; what the player sells floods a market (the
 * price falls), what the player buys empties it (the price rises), and
 * the market forgets a fifth of that pressure each day.  Everything is
 * a pure function of the seed, the harbour, the good, the day and the
 * trades recorded, so a voyage is the same every time.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEA_TRADE_H
#define LF_SEA_TRADE_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfSeaGood:
 * @LF_SEA_GOOD_FISH: salted fish
 * @LF_SEA_GOOD_GRAIN: grain
 * @LF_SEA_GOOD_WINE: wine
 * @LF_SEA_GOOD_TIMBER: timber
 * @LF_SEA_GOOD_CLOTH: cloth
 * @LF_SEA_GOOD_SPICES: spices
 * @LF_SEA_GOOD_IRON: iron
 * @LF_SEA_GOOD_SALT: salt
 *
 * The trade goods.  Values are append-only; nicks ("fish", "grain", ...)
 * are the names scripts and saves use.
 */
typedef enum {
	LF_SEA_GOOD_FISH,
	LF_SEA_GOOD_GRAIN,
	LF_SEA_GOOD_WINE,
	LF_SEA_GOOD_TIMBER,
	LF_SEA_GOOD_CLOTH,
	LF_SEA_GOOD_SPICES,
	LF_SEA_GOOD_IRON,
	LF_SEA_GOOD_SALT
} LfSeaGood;

GType lf_sea_good_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_GOOD (lf_sea_good_get_type())

/**
 * LF_SEA_GOOD_COUNT:
 *
 * The number of #LfSeaGood values.
 */
#define LF_SEA_GOOD_COUNT (8)

/**
 * LfSeaStance:
 * @LF_SEA_STANCE_PRODUCES: the harbour makes the good (cheap)
 * @LF_SEA_STANCE_NEUTRAL: neither
 * @LF_SEA_STANCE_DEMANDS: the harbour wants it (dear)
 *
 * A harbour's place in a good's trade.
 */
typedef enum {
	LF_SEA_STANCE_PRODUCES,
	LF_SEA_STANCE_NEUTRAL,
	LF_SEA_STANCE_DEMANDS
} LfSeaStance;

GType lf_sea_stance_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_STANCE (lf_sea_stance_get_type())

/**
 * lf_sea_good_get_name:
 * @good: a good
 *
 * Returns: (transfer none): its name for the windows ("salted fish")
 */
const gchar *
lf_sea_good_get_name(LfSeaGood good);

/**
 * lf_sea_good_get_mass:
 * @good: a good
 *
 * Returns: kilograms of one unit (a barrel, a bale, a crate)
 */
gdouble
lf_sea_good_get_mass(LfSeaGood good);

/**
 * lf_sea_good_get_base_price:
 * @good: a good
 *
 * Returns: the gold one unit is worth before a harbour's stance, the
 *   drift and the pressure
 */
gint
lf_sea_good_get_base_price(LfSeaGood good);

#define LF_TYPE_SEA_MARKET (lf_sea_market_get_type())

G_DECLARE_FINAL_TYPE(LfSeaMarket, lf_sea_market, LF, SEA_MARKET, GObject)

/**
 * LfSeaMarket:
 *
 * The prices of every harbour (see the file comment) and the pressure
 * the player's trades left on them.
 */

/**
 * lf_sea_market_new:
 * @seed: the world's seed (the session's)
 *
 * Returns: (transfer full): a market no one has traded at
 */
LfSeaMarket *
lf_sea_market_new(guint32 seed);

/**
 * lf_sea_market_get_seed:
 * @self: an #LfSeaMarket
 *
 * Returns: its seed
 */
guint32
lf_sea_market_get_seed(LfSeaMarket *self);

/**
 * lf_sea_market_set_seed:
 * @self: an #LfSeaMarket
 * @seed: the new seed
 *
 * A new world: new stances and waves (the pressure is kept).
 */
void
lf_sea_market_set_seed(
	LfSeaMarket *self,
	guint32      seed
);

/**
 * lf_sea_market_get_stance:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 *
 * Returns: the harbour's stance on @good (a pure hash; every harbour
 *   produces and wants at least one good)
 */
LfSeaStance
lf_sea_market_get_stance(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good
);

/**
 * lf_sea_market_get_drift:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @day: the absolute day (game seconds / 86400)
 *
 * Returns: the drift factor on @day, 0.82 .. 1.18 (a slow wave of a
 *   period between 23 and 39 days, its phase from the hash)
 */
gdouble
lf_sea_market_get_drift(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
);

/**
 * lf_sea_market_get_pressure:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @day: the absolute day
 *
 * Returns: the units the player's trades left on the market by @day
 *   (positive: sold to it, a glut; negative: bought, a want), a fifth
 *   forgotten each day since the last trade
 */
gdouble
lf_sea_market_get_pressure(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
);

/**
 * lf_sea_market_get_price:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @day: the absolute day
 *
 * The market price of one unit: base x stance (0.7, 1, 1.35) x drift x
 * the pressure's factor (3% per unit, 0.6 .. 1.6).
 *
 * Returns: gold, unrounded
 */
gdouble
lf_sea_market_get_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
);

/**
 * lf_sea_market_get_buy_price:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @day: the absolute day
 *
 * Returns: what the player pays for one unit (a tenth over the price,
 *   at least 1)
 */
gint
lf_sea_market_get_buy_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
);

/**
 * lf_sea_market_get_sell_price:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @day: the absolute day
 *
 * Returns: what the player is paid for one unit (a tenth under the
 *   price, at least 1)
 */
gint
lf_sea_market_get_sell_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
);

/**
 * lf_sea_market_quote:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @units: units to trade, positive to sell to the market, negative to
 *   buy from it
 * @day: the absolute day
 *
 * The whole trade's gold, unit by unit as the pressure moves (so a big
 * sale earns less than its units at the first price).
 *
 * Returns: the gold paid (buying) or earned (selling), 0 for no units
 */
gint
lf_sea_market_quote(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	gint         units,
	guint64      day
);

/**
 * lf_sea_market_record:
 * @self: an #LfSeaMarket
 * @harbour: a harbour id
 * @good: a good
 * @units: units sold (positive) or bought (negative)
 * @day: the absolute day of the trade
 *
 * Adds the trade to the market's pressure (after decaying it to @day).
 */
void
lf_sea_market_record(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	gint         units,
	guint64      day
);

/**
 * lf_sea_market_reset:
 * @self: an #LfSeaMarket
 *
 * Forgets every trade.
 */
void
lf_sea_market_reset(LfSeaMarket *self);

/**
 * lf_sea_market_save_state:
 * @self: an #LfSeaMarket
 *
 * Returns: (transfer floating): `a(ssdt)`: harbour, good nick,
 *   pressure, the day it was last decayed to
 */
GVariant *
lf_sea_market_save_state(LfSeaMarket *self);

/**
 * lf_sea_market_restore_state:
 * @self: an #LfSeaMarket
 * @state: a lf_sea_market_save_state() value
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; nothing changes on %LF_ERROR_INVALID_DATA
 */
gboolean
lf_sea_market_restore_state(
	LfSeaMarket  *self,
	GVariant     *state,
	GError      **error
);

G_END_DECLS

#endif /* LF_SEA_TRADE_H */
