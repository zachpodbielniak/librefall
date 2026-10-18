/*
 * lf-day-plan.c - what a townsperson does at each hour of the day
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6.  The pure laws of lf-day-plan.h; the shape (the job
 * sets the day, the temper the rest, a seed per person so the same
 * person keeps the same habits) follows Daggerfall Online's
 * systems/livingWorld/dayPlan.js (MIT License, Copyright (c) 2026
 * Lattymoy); the hours and shares are ours.  See
 * docs/living/day-plans.org.
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfLivingRole, lf_living_role,
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_COMMONER, "commoner"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_SHOPKEEPER, "shopkeeper"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_INNKEEPER, "innkeeper"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_GUILD_MEMBER, "guild-member"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_PRIEST, "priest"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_NOBLE, "noble"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ROLE_WATCH, "watch"))

G_DEFINE_ENUM_TYPE(LfLivingActivity, lf_living_activity,
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_SLEEP, "sleep"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_HOME, "home"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_WORK, "work"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_ERRAND, "errand"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_TAVERN, "tavern"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_TEMPLE, "temple"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_ACTIVITY_PATROL, "patrol"))

G_DEFINE_ENUM_TYPE(LfLivingPresence, lf_living_presence,
	G_DEFINE_ENUM_VALUE(LF_LIVING_PRESENCE_AWAY, "away"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_PRESENCE_PRESENT, "present"),
	G_DEFINE_ENUM_VALUE(LF_LIVING_PRESENCE_ASLEEP, "asleep"))

/* the share of walkers out at each hour (index = hour) */
static const gdouble STREET_SHARE[24] = {
	0.00, 0.00, 0.00, 0.00, 0.00, 0.05,   /* 00 .. 05 */
	0.20, 0.50, 0.80, 1.00, 1.00, 1.00,   /* 06 .. 11 */
	1.00, 1.00, 1.00, 1.00, 1.00, 1.00,   /* 12 .. 17 */
	0.70, 0.50, 0.30, 0.15, 0.05, 0.00    /* 18 .. 23 */
};

/* the hour folded into 0 .. 23 */
static gint
wrap_hour(gint hour)
{
	hour %= 24;
	return hour < 0 ? hour + 24 : hour;
}

/* a small mix of the seed so neighbouring load ids differ in temper */
static guint32
mix(guint32 seed)
{
	seed ^= seed >> 16;
	seed *= 0x7feb352du;
	seed ^= seed >> 15;
	seed *= 0x846ca68bu;
	seed ^= seed >> 16;
	return seed;
}

/* whether @hour lies in [from, to) on a 24-hour clock that may wrap */
static gboolean
in_span(
	gint hour,
	gint from,
	gint to
){
	from = wrap_hour(from);
	to = wrap_hour(to);
	if (from == to)
		return FALSE;
	if (from < to)
		return hour >= from && hour < to;
	return hour >= from || hour < to;
}

LfLivingRole
lf_day_plan_role_for(
	LfNpcService service,
	gint         building_type
){
	switch (service) {
	case LF_NPC_SERVICE_MERCHANT:
	case LF_NPC_SERVICE_BANK:
		return LF_LIVING_ROLE_SHOPKEEPER;
	case LF_NPC_SERVICE_TAVERN:
		return LF_LIVING_ROLE_INNKEEPER;
	case LF_NPC_SERVICE_GUILD:
		return building_type == LF_BUILDING_TYPE_TEMPLE ? LF_LIVING_ROLE_PRIEST : LF_LIVING_ROLE_GUILD_MEMBER;
	default:
		break;
	}
	if (building_type == LF_BUILDING_TYPE_TEMPLE)
		return LF_LIVING_ROLE_PRIEST;
	if (building_type == LF_BUILDING_TYPE_PALACE)
		return LF_LIVING_ROLE_NOBLE;
	return LF_LIVING_ROLE_COMMONER;
}

gint
lf_day_plan_get_wake_hour(
	LfLivingRole role,
	guint32      seed
){
	if (role == LF_LIVING_ROLE_INNKEEPER)
		return 9;
	if (role == LF_LIVING_ROLE_NOBLE)
		return 8;
	return 5 + (gint)(mix(seed) % 3u);
}

gint
lf_day_plan_get_bed_hour(
	LfLivingRole role,
	guint32      seed
){
	if (role == LF_LIVING_ROLE_INNKEEPER)
		return 2;
	return 21 + (gint)((mix(seed) >> 8) % 3u);
}

gboolean
lf_day_plan_goes_to_tavern(guint32 seed)
{
	return ((mix(seed) >> 16) % 5u) < 2u;
}

/* the watch's shift start: 6, 14 or 22 */
static gint
watch_shift(guint32 seed)
{
	return 6 + 8 * (gint)((mix(seed) >> 4) % 3u);
}

gboolean
lf_day_plan_is_awake(
	LfLivingRole role,
	gint         hour,
	guint32      seed
){
	hour = wrap_hour(hour);
	if (role == LF_LIVING_ROLE_WATCH) {
		gint shift;

		/* the eight hours after the shift are its sleep */
		shift = watch_shift(seed);
		return !in_span(hour, shift + 8, shift + 16);
	}
	return in_span(hour, lf_day_plan_get_wake_hour(role, seed), lf_day_plan_get_bed_hour(role, seed));
}

LfLivingActivity
lf_day_plan_get_activity(
	LfLivingRole role,
	gint         hour,
	gint         open_hour,
	gint         close_hour,
	guint32      seed
){
	hour = wrap_hour(hour);

	/* --- the shop's hours come first: an open shop has its keeper,
	 * whatever their temper (open_hour == close_hour: closed today) --- */
	if (role == LF_LIVING_ROLE_SHOPKEEPER || role == LF_LIVING_ROLE_GUILD_MEMBER ||
	    role == LF_LIVING_ROLE_INNKEEPER) {
		gboolean working;

		/* a tavern never closes: someone always keeps it */
		if (open_hour < 0)
			working = role == LF_LIVING_ROLE_INNKEEPER || (hour >= 8 && hour < 18);
		else
			working = close_hour > open_hour && hour >= open_hour && hour < close_hour;
		if (working)
			return LF_LIVING_ACTIVITY_WORK;
	}
	if (!lf_day_plan_is_awake(role, hour, seed))
		return LF_LIVING_ACTIVITY_SLEEP;

	/* --- the job --- */
	switch (role) {
	case LF_LIVING_ROLE_INNKEEPER:
		return LF_LIVING_ACTIVITY_WORK;
	case LF_LIVING_ROLE_PRIEST:
		if (hour >= 6 && hour < 20)
			return LF_LIVING_ACTIVITY_TEMPLE;
		break;
	case LF_LIVING_ROLE_NOBLE:
		return LF_LIVING_ACTIVITY_HOME;
	case LF_LIVING_ROLE_WATCH:
		if (in_span(hour, watch_shift(seed), watch_shift(seed) + 8))
			return LF_LIVING_ACTIVITY_PATROL;
		return LF_LIVING_ACTIVITY_HOME;
	case LF_LIVING_ROLE_COMMONER:
		/* two in three are out on errands by day, the rest keep the house */
		if (hour >= 8 && hour < 17 && ((mix(seed) >> 20) % 3u) != 0u)
			return LF_LIVING_ACTIVITY_ERRAND;
		break;
	default:
		break;
	}

	/* --- the temper: the evening at a tavern or at home --- */
	if (hour >= 18 && role != LF_LIVING_ROLE_PRIEST && lf_day_plan_goes_to_tavern(seed))
		return LF_LIVING_ACTIVITY_TAVERN;
	return LF_LIVING_ACTIVITY_HOME;
}

gboolean
lf_day_plan_is_residence(gint building_type)
{
	return building_type == LF_BUILDING_TYPE_HOUSE_FOR_SALE || building_type == LF_BUILDING_TYPE_PALACE ||
	       (building_type >= LF_BUILDING_TYPE_HOUSE1 && building_type <= LF_BUILDING_TYPE_HOUSE6);
}

LfLivingPresence
lf_day_plan_get_presence(
	LfLivingActivity activity,
	LfLivingRole     role,
	gint             building_type
){
	gboolean residence;

	residence = lf_day_plan_is_residence(building_type);
	switch (activity) {
	case LF_LIVING_ACTIVITY_SLEEP:
		/* people sleep at home; the innkeeper above the tavern */
		if (residence || (building_type == LF_BUILDING_TYPE_TAVERN && role == LF_LIVING_ROLE_INNKEEPER))
			return LF_LIVING_PRESENCE_ASLEEP;
		return LF_LIVING_PRESENCE_AWAY;
	case LF_LIVING_ACTIVITY_WORK:
		return LF_LIVING_PRESENCE_PRESENT;
	case LF_LIVING_ACTIVITY_HOME:
		/* a shop or a hall is nobody's home but the innkeeper's */
		return residence || building_type == LF_BUILDING_TYPE_TAVERN ? LF_LIVING_PRESENCE_PRESENT
		                                                              : LF_LIVING_PRESENCE_AWAY;
	case LF_LIVING_ACTIVITY_TEMPLE:
		return building_type == LF_BUILDING_TYPE_TEMPLE ? LF_LIVING_PRESENCE_PRESENT : LF_LIVING_PRESENCE_AWAY;
	case LF_LIVING_ACTIVITY_TAVERN:
		return building_type == LF_BUILDING_TYPE_TAVERN ? LF_LIVING_PRESENCE_PRESENT : LF_LIVING_PRESENCE_AWAY;
	case LF_LIVING_ACTIVITY_ERRAND:
	case LF_LIVING_ACTIVITY_PATROL:
	default:
		return LF_LIVING_PRESENCE_AWAY;
	}
}

gdouble
lf_day_plan_street_share(gint hour)
{
	return STREET_SHARE[wrap_hour(hour)];
}

guint
lf_day_plan_tavern_patrons(
	gint    hour,
	guint32 seed
){
	guint32 roll;

	hour = wrap_hour(hour);
	/* a different roll each hour of the same tavern */
	roll = mix(seed ^ ((guint32)hour * 0x9e3779b9u));
	if (hour >= 18)
		return 3u + roll % 4u;
	if (hour >= 11 && hour < 15)
		return 1u + roll % 2u;
	if (hour >= 6 && hour < 11)
		return roll % 2u;
	if (hour < 2)
		return 1u;
	return 0u;
}

gboolean
lf_day_plan_is_bed_model(guint32 model_id)
{
	return model_id >= LF_DAY_PLAN_BED_MODEL_FIRST && model_id <= LF_DAY_PLAN_BED_MODEL_LAST;
}
