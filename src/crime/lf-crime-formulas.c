/*
 * lf-crime-formulas.c - the law's formulas: lock picking, pickpocketing, shoplifting, penalties
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Ports Daggerfall Unity's FormulaHelper lock picking,
 * pickpocketing and shoplifting chances, PlayerActivate's building lock
 * value and lock texts, PlayerEntity.reputationLossPerCrime and
 * DaggerfallCourtWindow's penalty (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop; original author of the court window Allofich).
 * The per-crime numbers come from data/tables/crimes.yaml; the texts are
 * librefall's own wording.
 */

#include "librefall.h"
#include "crime/lf-crime-private.h"

/* the crimes table of the built-in tables */
#define CRIMES_TABLE "crimes"

/* clamps a chance to the formulas' 5 .. 95 */
static gint
clamp_chance(gint chance)
{
	return CLAMP(chance, LF_CRIME_CHANCE_MIN, LF_CRIME_CHANCE_MAX);
}

/*
 * lockpick_hook:
 * U8.7: the chance to pick a lock through LF_HOOK_FORMULA_LOCKPICK
 * (0 .. 100: a mod may make every pick succeed or fail).
 */
static gint
lockpick_hook(
	gint     chance,
	gboolean interior,
	gint     lock_value,
	gint     skill
){
	LfHookEvent *event;

	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_LOCKPICK);
	if (event == NULL)
		return chance;
	lf_hook_event_set_boolean(event, "interior", interior);
	lf_hook_event_set_int(event, "lock-value", lock_value);
	lf_hook_event_set_int(event, "skill", skill);
	/* CLAMP() evaluates twice: the hook runs once, here */
	chance = lf_formula_hooks_finish_int(event, chance);
	return CLAMP(chance, 0, 100);
}

/*
 * table_int:
 * One integer of crimes.yaml below "data"; @fallback when the table or
 * the entry is missing (a broken built-in table is reported by
 * LfTables itself).
 */
static gint
table_int(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), CRIMES_TABLE, path, &value))
		return fallback;
	return (gint)value;
}

/* the same for doubles (distances) */
gdouble
lf_crime_table_double(
	const gchar *path,
	gdouble      fallback
){
	gdouble value;

	if (!lf_tables_lookup_double(lf_tables_get_default(), CRIMES_TABLE, path, &value))
		return fallback;
	return value;
}

gint
lf_crime_table_int(
	const gchar *path,
	gint         fallback
){
	return table_int(path, fallback);
}

gint
lf_crime_get_reputation_loss(LfCrime crime)
{
	g_autofree gchar *path = NULL;
	const gchar *nick;

	if (crime == LF_CRIME_NONE)
		return 0;
	nick = lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime);
	if (nick == NULL)
		return 0;
	path = g_strdup_printf("reputation-loss/%s", nick);
	return table_int(path, 0);
}

const gchar *
lf_crime_get_name(LfCrime crime)
{
	switch (crime) {
	case LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING: return "Attempted Breaking and Entering";
	case LF_CRIME_TRESPASSING:                     return "Trespassing";
	case LF_CRIME_BREAKING_AND_ENTERING:           return "Breaking and Entering";
	case LF_CRIME_ASSAULT:                         return "Assault";
	case LF_CRIME_MURDER:                          return "Murder";
	case LF_CRIME_TAX_EVASION:                     return "Tax Evasion";
	case LF_CRIME_CRIMINAL_CONSPIRACY:             return "Criminal Conspiracy";
	case LF_CRIME_VAGRANCY:                        return "Vagrancy";
	case LF_CRIME_SMUGGLING:                       return "Smuggling";
	case LF_CRIME_PIRACY:                          return "Piracy";
	case LF_CRIME_HIGH_TREASON:                    return "High Treason";
	case LF_CRIME_PICKPOCKETING:                   return "Pickpocketing";
	case LF_CRIME_THEFT:                           return "Theft";
	case LF_CRIME_TREASON:                         return "Treason";
	case LF_CRIME_LOAN_DEFAULT:                    return "Defaulting on a Loan";
	case LF_CRIME_NONE:
	default:
		return "None";
	}
}

/* MacroHelper.LegalReputation's tiers */
const gchar *
lf_crime_get_legal_term(gint reputation)
{
	if (reputation > 80)
		return "revered";
	if (reputation > 60)
		return "esteemed";
	if (reputation > 40)
		return "honoured";
	if (reputation > 20)
		return "admired";
	if (reputation > 10)
		return "respected";
	if (reputation > 0)
		return "dependable";
	if (reputation == 0)
		return "an ordinary citizen";
	if (reputation < -80)
		return "hated";
	if (reputation < -60)
		return "the lowest of the low";
	if (reputation < -40)
		return "a villain";
	if (reputation < -20)
		return "a criminal";
	if (reputation < -10)
		return "a scoundrel";
	return "undependable";
}

gint
lf_crime_interior_lockpick_chance(
	gint level,
	gint lock_value,
	gint skill
){
	return lockpick_hook(clamp_chance(5 * (level - lock_value) + skill), TRUE, lock_value, skill);
}

gint
lf_crime_exterior_lockpick_chance(
	gint lock_value,
	gint skill
){
	return lockpick_hook(clamp_chance(skill - 5 * lock_value), FALSE, lock_value, skill);
}

gint
lf_crime_building_lock_value(gint quality)
{
	return MAX(quality, 0) / 2;
}

/*
 * lf_crime_lock_tier:
 * LookAtInteriorLock: below 30, 30 .. 34, 35 .. 44, then one text per
 * five points from 45 (the last one from 90 on, 95 included).
 */
gint
lf_crime_lock_tier(
	gint chance,
	gint lock_value
){
	if (lock_value >= LF_ACTION_DOOR_MAGIC_LOCK)
		return 0;
	if (chance < 30)
		return 1;
	if (chance < 35)
		return 2;
	if (chance < 45)
		return 3;
	return MIN((chance - 45) / 5 + 4, LF_CRIME_LOCK_TIER_COUNT - 1);
}

const gchar *
lf_crime_lock_description(gint tier)
{
	static const gchar *const texts[LF_CRIME_LOCK_TIER_COUNT] = {
		"This lock is held shut by magic.",
		"You see no way to pick this lock.",
		"This lock is far beyond your skill.",
		"This lock would be very hard to pick.",
		"This lock would be hard to pick.",
		"This lock looks difficult.",
		"This lock looks rather difficult.",
		"This lock looks tricky.",
		"This lock looks fair.",
		"This lock looks manageable.",
		"This lock looks simple enough.",
		"This lock looks easy.",
		"This lock looks very easy.",
		"This lock is no challenge for you."
	};

	if (tier < 0 || tier >= LF_CRIME_LOCK_TIER_COUNT)
		return texts[1];
	return texts[tier];
}

gint
lf_crime_pickpocket_chance(gint skill)
{
	return clamp_chance(skill);
}

gint
lf_crime_shoplifting_chance(
	gint skill,
	gint quality,
	gint weight_and_count
){
	return clamp_chance(100 - skill + quality + weight_and_count);
}

gint
lf_crime_court_chance(
	gint legal_reputation,
	gint skill,
	gint personality
){
	return clamp_chance(legal_reputation + (skill + personality) / 2);
}

/*
 * lf_crime_get_penalty:
 * HandleCourtLogic's penalty amount: a good reputation adds per-point x
 * reputation to the base, a bad one adds per-point x |reputation| (both
 * are "base + per-point x |rep|" for the sign the court uses), clamped
 * to the crime's range, then counted in units of 40.
 */
gint
lf_crime_get_penalty(
	LfCrime crime,
	gint    legal_reputation
){
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *path = NULL;
	const gchar *nick;
	gint per_point;
	gint base;
	gint minimum;
	gint maximum;
	gint amount;

	if (crime == LF_CRIME_NONE)
		return 0;
	nick = lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime);
	if (nick == NULL)
		return 0;
	prefix = g_strdup_printf("penalties/%s", nick);

	path = g_strdup_printf("%s/per-point", prefix);
	per_point = table_int(path, 0);
	g_free(path);
	path = g_strdup_printf("%s/base", prefix);
	base = table_int(path, 0);
	g_free(path);
	path = g_strdup_printf("%s/minimum", prefix);
	minimum = table_int(path, 0);
	g_free(path);
	path = g_strdup_printf("%s/maximum", prefix);
	maximum = table_int(path, base);

	if (legal_reputation >= 0)
		amount = per_point * legal_reputation + base;
	else
		amount = base - per_point * legal_reputation;
	if (amount > maximum)
		amount = maximum;
	else if (amount < minimum)
		amount = minimum;
	return amount / 40;
}

/* an integer of skulduggery.yaml, or @fallback when the table is missing */
static gint
sk_int(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), "skulduggery", path, &value))
		return fallback;
	return (gint)value;
}

/* a divisor; 0 in the table would divide by zero, so the fallback stands */
static gint
sk_div(
	const gchar *path,
	gint         fallback
){
	gint value;

	value = sk_int(path, fallback);
	return value == 0 ? fallback : value;
}

static gint
lock_attr(const LfCrimeSkillContext *ctx)
{
	return (ctx->agility * sk_int("lockpick/agility", 40) +
	        ctx->intelligence * sk_int("lockpick/intelligence", 30) +
	        ctx->luck * sk_int("lockpick/luck", 30)) / 100;
}

static gint
pocket_attr(const LfCrimeSkillContext *ctx)
{
	return (ctx->agility * sk_int("pickpocket/agility", 50) +
	        ctx->luck * sk_int("pickpocket/luck", 20) +
	        ctx->personality * sk_int("pickpocket/personality", 10)) / 100;
}

static gint
stealth_attr(const LfCrimeSkillContext *ctx)
{
	return (ctx->agility * sk_int("stealth/agility", 40) +
	        ctx->speed * sk_int("stealth/speed", 30) +
	        ctx->luck * sk_int("stealth/luck", 20)) / 100;
}

gint
lf_crime_stealth_chance(
	gint distance_df,
	gint skill
){
	if (distance_df < 0)
		distance_df = 0;
	return 2 * ((distance_df * skill) >> 10);
}

gint
lf_crime_interior_lockpick_resolved(
	gint                       level,
	gint                       lock_value,
	gint                       skill,
	const LfCrimeSkillContext *ctx
){
	gint chance;

	if (ctx == NULL || !ctx->on)
		return lf_crime_interior_lockpick_chance(level, lock_value, skill);
	(void)level;
	chance = skill + lock_attr(ctx) + ctx->lockpick_bonus - 5 * lock_value;
	return lockpick_hook(clamp_chance(chance), TRUE, lock_value, skill);
}

gint
lf_crime_exterior_lockpick_resolved(
	gint                       lock_value,
	gint                       skill,
	const LfCrimeSkillContext *ctx
){
	gint chance;

	if (ctx == NULL || !ctx->on)
		return lf_crime_exterior_lockpick_chance(lock_value, skill);
	chance = skill + lock_attr(ctx) + ctx->lockpick_bonus - 5 * lock_value;
	return lockpick_hook(clamp_chance(chance), FALSE, lock_value, skill);
}

gint
lf_crime_pickpocket_resolved(
	gint                       skill,
	const LfCrimeSkillContext *ctx
){
	gint chance;
	gint weight;

	if (ctx == NULL || !ctx->on)
		return lf_crime_pickpocket_chance(skill);
	weight = ctx->item_weight / sk_div("pickpocket/weight-divisor", 10);
	chance = skill + pocket_attr(ctx) - weight + ctx->pickpocket_bonus;
	return clamp_chance(chance);
}

gint
lf_crime_stealth_resolved(
	gint                       distance_df,
	gint                       skill,
	const LfCrimeSkillContext *ctx
){
	gint penalty;
	gint adjusted;

	if (ctx == NULL || !ctx->on)
		return lf_crime_stealth_chance(distance_df, skill);
	penalty = ctx->armor_pieces * sk_int("stealth/armor", 4);
	if (ctx->mastered)
		penalty /= 2;
	adjusted = skill + stealth_attr(ctx) + ctx->stealth_bonus - penalty;
	if (ctx->crouched)
		adjusted += sk_int("stealth/crouch", 10);
	if (adjusted < 0)
		adjusted = 0;
	return lf_crime_stealth_chance(distance_df, adjusted);
}

gint
lf_crime_house_loot_count(
	gint quality,
	gint luck
){
	gint count;

	if (quality < 0)
		quality = 0;
	if (luck < 0)
		luck = 0;
	count = sk_int("house/base", 0) + quality / sk_div("house/quality-divisor", 4) +
	        luck / sk_div("house/luck-divisor", 25);
	return CLAMP(count, 0, sk_int("house/maximum", 8));
}

gint
lf_crime_night_shop_distance(void)
{
	return sk_int("night-shop-distance", 512);
}
