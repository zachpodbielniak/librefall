/*
 * lf-estate-market.h - region conditions and the property market model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  The pure numbers of real estate: the conditions of a
 * region in a month (Daggerfall's region flags: war, plague, famine,
 * witch hunts, crime waves, and prosperity), the slow market drift
 * seeded per region per month, the market index they make, and the
 * value of a building.  Everything is a function of the session seed,
 * the region and the month, so two runs of the same game see the same
 * market.  The numbers are in data/tables/estate.yaml; see
 * docs/economy/estate.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ESTATE_MARKET_H
#define LF_ESTATE_MARKET_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-interior-builder.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LfRegionCondition:
 * @LF_REGION_CONDITION_NONE: no condition
 * @LF_REGION_CONDITION_WAR: the region is at war
 * @LF_REGION_CONDITION_PLAGUE: plague
 * @LF_REGION_CONDITION_FAMINE: famine
 * @LF_REGION_CONDITION_WITCH_HUNTS: witch burnings and persecution
 * @LF_REGION_CONDITION_CRIME_WAVE: a crime wave
 * @LF_REGION_CONDITION_PROSPERITY: a prosperous month
 *
 * The conditions of a region in a month (Daggerfall's region flags, the
 * rumour kinds of its rumour mill, plus prosperity).  They move property
 * prices, business demand, tenants and the region's bonds.  Value nicks
 * ("war", "crime-wave") are the names scripts use.
 */
typedef enum { /*< flags >*/
	LF_REGION_CONDITION_NONE = 0,
	LF_REGION_CONDITION_WAR = 1 << 0,
	LF_REGION_CONDITION_PLAGUE = 1 << 1,
	LF_REGION_CONDITION_FAMINE = 1 << 2,
	LF_REGION_CONDITION_WITCH_HUNTS = 1 << 3,
	LF_REGION_CONDITION_CRIME_WAVE = 1 << 4,
	LF_REGION_CONDITION_PROSPERITY = 1 << 5
} LfRegionCondition;

GType lf_region_condition_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REGION_CONDITION (lf_region_condition_get_type())

/**
 * LF_REGION_CONDITION_COUNT:
 * The number of condition bits.
 */
#define LF_REGION_CONDITION_COUNT (6)

/**
 * LF_REGION_CONDITION_ALL:
 * Every condition bit.
 */
#define LF_REGION_CONDITION_ALL (0x3f)

/**
 * LF_ESTATE_MINUTES_PER_DAY:
 * Classic minutes in a day.
 */
#define LF_ESTATE_MINUTES_PER_DAY (1440u)

/**
 * LF_ESTATE_DAYS_PER_WEEK:
 * Days in a week (the estate's rent, upkeep and business week).
 */
#define LF_ESTATE_DAYS_PER_WEEK (7u)

/**
 * LF_ESTATE_DAYS_PER_MONTH:
 * Days in a month (Daggerfall's 30).
 */
#define LF_ESTATE_DAYS_PER_MONTH (30u)

/**
 * lf_estate_market_hash:
 * @seed: the session seed
 * @a: a first key (a region, a business id)
 * @b: a second key (a month, a week)
 * @c: a third key (what is rolled)
 *
 * The estate's deterministic dice: a splitmix64 mix of the keys.
 *
 * Returns: 64 well-mixed bits
 */
guint64
lf_estate_market_hash(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c
);

/**
 * lf_estate_market_roll:
 * @seed: the session seed
 * @a: a first key
 * @b: a second key
 * @c: a third key
 * @lo: the lowest result
 * @hi: the highest result (at least @lo)
 *
 * Returns: a deterministic integer in @lo .. @hi
 */
gint
lf_estate_market_roll(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c,
	gint    lo,
	gint    hi
);

/**
 * lf_estate_market_roll_conditions:
 * @seed: the session seed
 * @region: a region index
 * @month: a month (classic day / 30)
 *
 * The conditions a region rolls for a month, each by its chance of
 * data/tables/estate.yaml (`condition-chance`).  War, plague and famine
 * are less likely in a prosperous month (a prosperous month drops
 * plague and famine).
 *
 * Returns: the conditions
 */
LfRegionCondition
lf_estate_market_roll_conditions(
	guint64 seed,
	gint    region,
	guint   month
);

/**
 * lf_estate_market_get_drift:
 * @seed: the session seed
 * @region: a region index
 * @month: a month
 *
 * The slow drift of the region's market: the mean of the region's
 * monthly draws over the last `drift-months` months, so it changes a
 * little from one month to the next.
 *
 * Returns: per mille, within +/- `drift-noise`
 */
gint
lf_estate_market_get_drift(
	guint64 seed,
	gint    region,
	guint   month
);

/**
 * lf_estate_market_get_condition_effect:
 * @conditions: region conditions
 *
 * Returns: the sum of the conditions' effects on prices, per mille
 */
gint
lf_estate_market_get_condition_effect(LfRegionCondition conditions);

/**
 * lf_estate_market_get_index:
 * @seed: the session seed
 * @region: a region index
 * @month: a month
 * @conditions: the region's conditions this month
 *
 * 1000 plus the drift plus the conditions' effect, clamped to
 * `index-range`: every property value and wholesale cost of the region
 * is scaled by it.
 *
 * Returns: the market index, per mille
 */
gint
lf_estate_market_get_index(
	guint64           seed,
	gint              region,
	guint             month,
	LfRegionCondition conditions
);

/**
 * lf_estate_market_get_base_value:
 * @building_type: a building type
 * @quality: its quality (1 .. 20)
 * @town_type: the type of its town
 *
 * Returns: the building's value at market index 1000, 0 for buildings
 *   that are never on the market (temples, guild halls, palaces, banks)
 */
gint
lf_estate_market_get_base_value(
	LfBuildingType building_type,
	gint           quality,
	LfLocationType town_type
);

/**
 * lf_estate_market_get_town_factor:
 * @town_type: a location type
 *
 * Returns: the town's size factor, per mille (cities 1500, hamlets
 *   1000, villages 700, anything else 600)
 */
gint
lf_estate_market_get_town_factor(LfLocationType town_type);

/**
 * lf_estate_market_get_renown_effect:
 * @reputation: the player's legal reputation in the region
 *
 * Returns: per mille off an asking price and onto a sale price: the
 *   reputation clamped to +/- `renown-cap`, halved
 */
gint
lf_estate_market_get_renown_effect(gint reputation);

/**
 * lf_estate_market_is_residence:
 * @building_type: a building type
 *
 * Returns: %TRUE for the six house types and the house for sale
 */
gboolean
lf_estate_market_is_residence(LfBuildingType building_type);

/**
 * lf_estate_market_table_int:
 * @path: a '/'-separated path below the table's `data`
 * @fallback: the value when it is missing
 *
 * Returns: an integer of data/tables/estate.yaml
 */
gint
lf_estate_market_table_int(
	const gchar *path,
	gint         fallback
);

/**
 * lf_estate_market_table_range:
 * @path: the path of a two-element list
 * @lo: (out): its first element (or @fallback_lo)
 * @hi: (out): its second element (or @fallback_hi, at least @lo)
 * @fallback_lo: the first value when the list is missing
 * @fallback_hi: the second value when the list is missing
 */
void
lf_estate_market_table_range(
	const gchar *path,
	gint        *lo,
	gint        *hi,
	gint         fallback_lo,
	gint         fallback_hi
);

G_END_DECLS

#endif /* LF_ESTATE_MARKET_H */
