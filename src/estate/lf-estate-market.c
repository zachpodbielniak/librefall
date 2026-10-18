/*
 * lf-estate-market.c - region conditions and the property market model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  Pure functions of the seed, the region and the month
 * (no state): the dice, the monthly conditions, the drift, the index and
 * the base value of buildings.  Numbers from data/tables/estate.yaml.
 * See docs/economy/estate.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"

#include <string.h>

G_DEFINE_FLAGS_TYPE(LfRegionCondition, lf_region_condition,
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_WAR, "war"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_PLAGUE, "plague"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_FAMINE, "famine"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_WITCH_HUNTS, "witch-hunts"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_CRIME_WAVE, "crime-wave"),
	G_DEFINE_ENUM_VALUE(LF_REGION_CONDITION_PROSPERITY, "prosperity"))

/* what lf_estate_market_hash() rolls (its third key) */
#define ROLL_CONDITION (0x100u)
#define ROLL_DRIFT     (0x200u)

/* --- the table --- */

gint
lf_estate_market_table_int(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	g_return_val_if_fail(path != NULL, fallback);

	if (!lf_tables_lookup_int(lf_tables_get_default(), LF_ESTATE_TABLE, path, &value))
		return fallback;
	return (gint)value;
}

void
lf_estate_market_table_range(
	const gchar *path,
	gint        *lo,
	gint        *hi,
	gint         fallback_lo,
	gint         fallback_hi
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;

	g_return_if_fail(path != NULL && lo != NULL && hi != NULL);

	first = g_strdup_printf("%s/0", path);
	second = g_strdup_printf("%s/1", path);
	*lo = lf_estate_market_table_int(first, fallback_lo);
	*hi = MAX(*lo, lf_estate_market_table_int(second, fallback_hi));
}

/* element @index of the list @path */
gint
lf_estate_table_at(
	const gchar *path,
	guint        index,
	gint         fallback
){
	g_autofree gchar *full = NULL;

	full = g_strdup_printf("%s/%u", path, index);
	return lf_estate_market_table_int(full, fallback);
}

/* --- dice --- */

/* splitmix64's finaliser */
static guint64
mix(guint64 z)
{
	z += G_GUINT64_CONSTANT(0x9e3779b97f4a7c15);
	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT(0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT(0x94d049bb133111eb);
	return z ^ (z >> 31);
}

guint64
lf_estate_market_hash(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c
){
	return mix(mix(mix(mix(seed) ^ a) ^ b) ^ c);
}

gint
lf_estate_market_roll(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c,
	gint    lo,
	gint    hi
){
	guint64 span;

	if (hi <= lo)
		return lo;
	span = (guint64)((gint64)hi - (gint64)lo + 1);
	return (gint)((gint64)lo + (gint64)(lf_estate_market_hash(seed, a, b, c) % span));
}

/* --- conditions --- */

LfRegionCondition
lf_estate_market_roll_conditions(
	guint64 seed,
	gint    region,
	guint   month
){
	LfRegionCondition out;
	guint bit;

	out = LF_REGION_CONDITION_NONE;
	for (bit = 0; bit < LF_REGION_CONDITION_COUNT; bit++) {
		gint chance;

		chance = lf_estate_table_at("condition-chance", bit, 5);
		if (lf_estate_market_roll(seed, (guint64)(guint)region, month, ROLL_CONDITION + bit, 0, 99) < chance)
			out |= (LfRegionCondition)(1u << bit);
	}
	/* a prosperous month has no plague or famine */
	if (out & LF_REGION_CONDITION_PROSPERITY)
		out &= ~(LF_REGION_CONDITION_PLAGUE | LF_REGION_CONDITION_FAMINE);
	return out;
}

gint
lf_estate_market_get_condition_effect(LfRegionCondition conditions)
{
	gint effect;
	guint bit;

	effect = 0;
	for (bit = 0; bit < LF_REGION_CONDITION_COUNT; bit++)
		if (conditions & (1u << bit))
			effect += lf_estate_table_at("condition-price", bit, 0);
	return effect;
}

/* --- drift and index --- */

gint
lf_estate_market_get_drift(
	guint64 seed,
	gint    region,
	guint   month
){
	gint noise;
	gint months;
	gint64 sum;
	gint k;

	noise = MAX(lf_estate_market_table_int("drift-noise", 120), 0);
	months = CLAMP(lf_estate_market_table_int("drift-months", 6), 1, 24);
	sum = 0;
	/* the months before the first are rolled as well: the drift of month
	 * 0 is already a mean, never a jump */
	for (k = 0; k < months; k++)
		sum += lf_estate_market_roll(seed, (guint64)(guint)region,
		                             (guint64)month + G_GUINT64_CONSTANT(1000) - (guint64)k,
		                             ROLL_DRIFT, -noise, noise);
	return (gint)(sum / months);
}

gint
lf_estate_market_get_index(
	guint64           seed,
	gint              region,
	guint             month,
	LfRegionCondition conditions
){
	gint lo;
	gint hi;
	gint index;

	lf_estate_market_table_range("index-range", &lo, &hi, 500, 1700);
	index = 1000 + lf_estate_market_get_drift(seed, region, month) +
	        lf_estate_market_get_condition_effect(conditions);
	return CLAMP(index, lo, hi);
}

/* --- values --- */

gint
lf_estate_market_get_town_factor(LfLocationType town_type)
{
	switch (town_type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
		return lf_estate_table_at("town-factor", 0, 1500);
	case LF_LOCATION_TYPE_TOWN_HAMLET:
		return lf_estate_table_at("town-factor", 1, 1000);
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
		return lf_estate_table_at("town-factor", 2, 700);
	default:
		return lf_estate_table_at("town-factor", 3, 600);
	}
}

gint
lf_estate_market_get_base_value(
	LfBuildingType building_type,
	gint           quality,
	LfLocationType town_type
){
	gint base;
	gint step;
	gint64 value;

	if ((gint)building_type < 0 || (gint)building_type > LF_BUILDING_TYPE_SHIP)
		return 0;
	base = lf_estate_table_at("base-value", (guint)building_type, 0);
	if (base <= 0)
		return 0;
	step = lf_estate_market_table_int("quality-step", 40);
	quality = CLAMP(quality, 1, 20);
	value = (gint64)base * (1000 + (gint64)step * (quality - 10)) / 1000;
	value = value * lf_estate_market_get_town_factor(town_type) / 1000;
	return (gint)MAX(value, 1);
}

gint
lf_estate_market_get_renown_effect(gint reputation)
{
	gint cap;

	cap = MAX(lf_estate_market_table_int("renown-cap", 100), 0);
	return CLAMP(reputation, -cap, cap) / 2;
}

gboolean
lf_estate_market_is_residence(LfBuildingType building_type)
{
	return building_type == LF_BUILDING_TYPE_HOUSE_FOR_SALE ||
	       (building_type >= LF_BUILDING_TYPE_HOUSE1 && building_type <= LF_BUILDING_TYPE_HOUSE6);
}
