/*
 * lf-effects-destruction.c - the Destruction effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports of Daggerfall Unity's Game/MagicAndEffects/Effects/Destruction
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the 28 files
 * ContinuousDamageFatigue.cs, ContinuousDamageHealth.cs,
 * ContinuousDamageSpellPoints.cs, DamageFatigue.cs, DamageHealth.cs,
 * DamageSpellPoints.cs, Disintegrate.cs, DrainEffect.cs, DrainAgility.cs,
 * DrainEndurance.cs, DrainIntelligence.cs, DrainLuck.cs,
 * DrainPersonality.cs, DrainSpeed.cs, DrainStrength.cs,
 * DrainWillpower.cs, TransferEffect.cs, TransferAgility.cs,
 * TransferEndurance.cs, TransferFatigue.cs, TransferHealth.cs,
 * TransferIntelligence.cs, TransferLuck.cs, TransferPersonality.cs,
 * TransferSpeed.cs, TransferStrength.cs, TransferWillpower.cs and
 * VampiricFortifyEffect.cs; with DFU's EntityEffect.PlayerAggro and
 * DaggerfallEntityBehaviour's DamageFatigueFromSource /
 * HandleAttackFromSource.
 *
 * The M5 contract (U5.0) implemented DamageHealth as the framework's
 * reference effect; U5.2a (m5-effects-a) added the rest of the
 * directory.  The abstract bases DrainEffect, TransferEffect and
 * VampiricFortifyEffect are private abstract types; 25 concrete classes
 * register, in the order of DFU's directory.  See
 * docs/magic/destruction.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-a-private.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* shared helpers                                                      */

/* DFU HandleAttackFromSource (the parts librefall has systems for) */
void
lf_effects_a_handle_attack(
	LfEntity *host,
	LfEntity *caster
){
	LfEnemyAi *ai;

	if (host == NULL || caster == NULL || host == caster)
		return;
	if (!LF_IS_PLAYER(caster) || !LF_IS_ENEMY(host))
		return;

	/* a mobile enemy turns hostile to the player and hunts it */
	lf_enemy_set_hostile(LF_ENEMY(host), TRUE);
	ai = lf_enemy_get_ai(LF_ENEMY(host));
	if (ai != NULL && !lf_entity_is_dead(host))
		lf_enemy_ai_set_target(ai, caster);
}

/* DFU BaseEntityEffect.PlayerAggro: only the player's magic provokes */
void
lf_effects_a_player_aggro(LfEffect *effect)
{
	LfEntity *caster;

	g_return_if_fail(LF_IS_EFFECT(effect));

	caster = lf_effect_get_caster(effect);
	if (caster == NULL || !LF_IS_PLAYER(caster))
		return;
	lf_effects_a_handle_attack(lf_effect_get_entity(effect), caster);
}

/*
 * DFU DamageFatigueFromSource(IEntityEffect, ...): a host that is
 * neither the player nor a hostile enemy is left alone (DFU's guard for
 * the Sleep spell on passive quest people), then fatigue drops.
 */
void
lf_effects_a_damage_fatigue(
	LfEffect *effect,
	gint      amount,
	gboolean  multiplier
){
	LfEntity *host;

	g_return_if_fail(LF_IS_EFFECT(effect));

	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	if (!LF_IS_PLAYER(host) && !(LF_IS_ENEMY(host) && lf_enemy_is_hostile(LF_ENEMY(host))))
		return;
	if (multiplier)
		amount *= LF_FORMULAS_FATIGUE_MULTIPLIER;
	lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) - amount);
	lf_effects_a_handle_attack(host, lf_effect_get_caster(effect));
}

/* DFU SetProperties as data */
void
lf_effects_a_apply_row(
	LfEffect            *effect,
	const LfEffectsARow *row
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, row->key);
	if (row->group != LF_EFFECTS_A_NO_CLASSIC_KEY)
		props->classic_key = lf_magic_make_classic_key(row->group, row->subgroup,
		                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, row->group_name, row->subgroup_name);
	props->spellmaker_text = row->spellmaker_text;
	props->spellbook_text = row->spellbook_text;
	props->show_spell_icon = row->show_spell_icon;
	props->support_duration = row->support_duration;
	props->support_chance = row->support_chance;
	props->support_magnitude = row->support_magnitude;
	props->chance_function = row->chance_function;
	props->allowed_targets = row->allowed_targets;
	props->allowed_elements = row->allowed_elements;
	props->allowed_stations = row->allowed_stations;
	props->magic_skill = row->magic_skill;

	/* DFU MakeEffectCosts(costA, costB, offsetGold); unset costs stay 0 */
	if (row->duration_costs[0] != 0.0f || row->duration_costs[1] != 0.0f)
		lf_effect_costs_make(&props->duration_costs, row->duration_costs[0],
		                     row->duration_costs[1], row->duration_costs[2]);
	if (row->chance_costs[0] != 0.0f || row->chance_costs[1] != 0.0f)
		lf_effect_costs_make(&props->chance_costs, row->chance_costs[0],
		                     row->chance_costs[1], row->chance_costs[2]);
	if (row->magnitude_costs[0] != 0.0f || row->magnitude_costs[1] != 0.0f)
		lf_effect_costs_make(&props->magnitude_costs, row->magnitude_costs[0],
		                     row->magnitude_costs[1], row->magnitude_costs[2]);
}

/* class and instance hooks of LF_EFFECTS_A_LEAF that do nothing extra */
static void
leaf_class_plain(LfEffectClass *klass)
{
	(void)klass;
}

/* ------------------------------------------------------------------ */
/* the property rows (DFU SetProperties)                               */

#define ROW_OTHER_ALL  LF_EFFECT_TARGETS_OTHER, LF_EFFECT_ELEMENTS_ALL, LF_MAGIC_STATION_SPELLMAKER, \
                       LF_SKILL_DESTRUCTION
#define ROW_OTHER_MAGIC LF_EFFECT_TARGETS_OTHER, LF_EFFECT_ELEMENT_MAGIC, LF_MAGIC_STATION_SPELLMAKER, \
                        LF_SKILL_DESTRUCTION
#define NO_COSTS { 0.0f, 0.0f, 0.0f }

/* continuous damage: duration and magnitude, incumbent */
static const LfEffectsARow row_continuous_fatigue = {
	"ContinuousDamage-Fatigue", 1, 1, "Continuous Damage", "Fatigue", 1505, 1205,
	TRUE, TRUE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	{ 20.0f, 8.0f, 0.0f }, NO_COSTS, { 40.0f, 28.0f, 0.0f }, -1
};
static const LfEffectsARow row_continuous_health = {
	"ContinuousDamage-Health", 1, 0, "Continuous Damage", "Health", 1504, 1204,
	TRUE, TRUE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	{ 28.0f, 8.0f, 0.0f }, NO_COSTS, { 40.0f, 28.0f, 0.0f }, -1
};
static const LfEffectsARow row_continuous_spell_points = {
	"ContinuousDamage-SpellPoints", 1, 2, "Continuous Damage", "Spell Points", 1506, 1206,
	TRUE, TRUE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	{ 40.0f, 8.0f, 0.0f }, NO_COSTS, { 40.0f, 28.0f, 0.0f }, -1
};

/* damage: magnitude only */
static const LfEffectsARow row_damage_fatigue = {
	"Damage-Fatigue", 4, 1, "Damage", "Fatigue", 1513, 1213,
	TRUE, FALSE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	NO_COSTS, NO_COSTS, { 20.0f, 28.0f, 0.0f }, -1
};
static const LfEffectsARow row_damage_spell_points = {
	"Damage-SpellPoints", 4, 2, "Damage", "Spell Points", 1514, 1214,
	TRUE, FALSE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	NO_COSTS, NO_COSTS, { 20.0f, 28.0f, 0.0f }, -1
};

/* disintegrate: chance only */
static const LfEffectsARow row_disintegrate = {
	"Disintegrate", 5, LF_MAGIC_SUBGROUP_NONE, "Disintegrate", NULL, 1515, 1215,
	TRUE, FALSE, TRUE, FALSE, LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL,
	NO_COSTS, { 80.0f, 140.0f, 0.0f }, NO_COSTS, -1
};

/* drains: magnitude, no icon, classic group 7, subgroup = attribute */
#define DRAIN_ROW(KEY, SUB, NAME, MAKER, BOOK, STAT)                                     \
	{ KEY, 7, SUB, "Drain", NAME, MAKER, BOOK, FALSE, FALSE, FALSE, TRUE,                 \
	  LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_ALL, NO_COSTS, NO_COSTS,                     \
	  { 8.0f, 100.0f, 116.0f }, STAT }

static const LfEffectsARow row_drain_agility =
	DRAIN_ROW("Drain-Agility", 3, "Agility", 1522, 1222, LF_ATTRIBUTE_AGILITY);
static const LfEffectsARow row_drain_endurance =
	DRAIN_ROW("Drain-Endurance", 4, "Endurance", 1523, 1223, LF_ATTRIBUTE_ENDURANCE);
static const LfEffectsARow row_drain_intelligence =
	DRAIN_ROW("Drain-Intelligence", 1, "Intelligence", 1520, 1220, LF_ATTRIBUTE_INTELLIGENCE);
static const LfEffectsARow row_drain_luck =
	DRAIN_ROW("Drain-Luck", 7, "Luck", 1526, 1226, LF_ATTRIBUTE_LUCK);
/* DFU's records: Personality uses 1524/1225, Speed 1525/1224 */
static const LfEffectsARow row_drain_personality =
	DRAIN_ROW("Drain-Personality", 5, "Personality", 1524, 1225, LF_ATTRIBUTE_PERSONALITY);
static const LfEffectsARow row_drain_speed =
	DRAIN_ROW("Drain-Speed", 6, "Speed", 1525, 1224, LF_ATTRIBUTE_SPEED);
static const LfEffectsARow row_drain_strength =
	DRAIN_ROW("Drain-Strength", 0, "Strength", 1519, 1219, LF_ATTRIBUTE_STRENGTH);
static const LfEffectsARow row_drain_willpower =
	DRAIN_ROW("Drain-Willpower", 2, "Willpower", 1521, 1221, LF_ATTRIBUTE_WILLPOWER);

/* transfers: magnitude, no icon, magic only, classic group 11 */
#define TRANSFER_ROW(KEY, SUB, NAME, MAKER, BOOK, STAT)                                  \
	{ KEY, 11, SUB, "Transfer", NAME, MAKER, BOOK, FALSE, FALSE, FALSE, TRUE,             \
	  LF_CHANCE_FUNCTION_ON_CAST, ROW_OTHER_MAGIC, NO_COSTS, NO_COSTS,                   \
	  { 60.0f, 100.0f, 40.0f }, STAT }

static const LfEffectsARow row_transfer_agility =
	TRANSFER_ROW("Transfer-Agility", 3, "Agility", 1553, 1253, LF_ATTRIBUTE_AGILITY);
static const LfEffectsARow row_transfer_endurance =
	TRANSFER_ROW("Transfer-Endurance", 4, "Endurance", 1554, 1254, LF_ATTRIBUTE_ENDURANCE);
static const LfEffectsARow row_transfer_fatigue =
	TRANSFER_ROW("Transfer-Fatigue", 9, "Fatigue", 1559, 1259, -1);
static const LfEffectsARow row_transfer_health =
	TRANSFER_ROW("Transfer-Health", 8, "Health", 1558, 1258, -1);
static const LfEffectsARow row_transfer_intelligence =
	TRANSFER_ROW("Transfer-Intelligence", 1, "Intelligence", 1551, 1251,
	             LF_ATTRIBUTE_INTELLIGENCE);
static const LfEffectsARow row_transfer_luck =
	TRANSFER_ROW("Transfer-Luck", 7, "Luck", 1557, 1257, LF_ATTRIBUTE_LUCK);
static const LfEffectsARow row_transfer_personality =
	TRANSFER_ROW("Transfer-Personality", 5, "Personality", 1555, 1255,
	             LF_ATTRIBUTE_PERSONALITY);
static const LfEffectsARow row_transfer_speed =
	TRANSFER_ROW("Transfer-Speed", 6, "Speed", 1556, 1256, LF_ATTRIBUTE_SPEED);
static const LfEffectsARow row_transfer_strength =
	TRANSFER_ROW("Transfer-Strength", 0, "Strength", 1550, 1250, LF_ATTRIBUTE_STRENGTH);
static const LfEffectsARow row_transfer_willpower =
	TRANSFER_ROW("Transfer-Willpower", 2, "Willpower", 1552, 1252, LF_ATTRIBUTE_WILLPOWER);

/* ------------------------------------------------------------------ */
/* Continuous Damage - Health / Fatigue / Spell Points                 */
/* (DFU ContinuousDamage*.cs: incumbents that stack their rounds; the  */
/* incumbent defaults - same key, add the rounds - are DFU's IsLikeKind */
/* and AddState for these classes)                                     */

/* DFU DamageMagickaFromSource(effect, amount) */
static void
damage_magicka(
	LfEffect *effect,
	gint      amount
){
	LfEntity *host;

	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	lf_entity_set_magicka(host, lf_entity_get_magicka(host) - amount);
	lf_effects_a_handle_attack(host, lf_effect_get_caster(effect));
}

/* every round: the rolled magnitude off the host's health */
static void
continuous_health_magic_round(LfEffect *effect)
{
	LfEffectClass *base;
	LfEntity *host;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	lf_entity_damage(host, lf_effect_get_magnitude(effect), LF_DAMAGE_SOURCE_SPELL,
	                 lf_effect_get_caster(effect));
}

/* every round: the rolled magnitude (x 64) off the host's fatigue */
static void
continuous_fatigue_magic_round(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->magic_round(effect);
	if (lf_effect_get_entity(effect) == NULL)
		return;
	lf_effects_a_damage_fatigue(effect, lf_effect_get_magnitude(effect), TRUE);
}

/* every round: the rolled magnitude off the host's spell points */
static void
continuous_spell_points_magic_round(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->magic_round(effect);
	if (lf_effect_get_entity(effect) == NULL)
		return;
	damage_magicka(effect, lf_effect_get_magnitude(effect));
}

static void
continuous_health_class(LfEffectClass *klass)
{
	klass->magic_round = continuous_health_magic_round;
}

static void
continuous_fatigue_class(LfEffectClass *klass)
{
	klass->magic_round = continuous_fatigue_magic_round;
}

static void
continuous_spell_points_class(LfEffectClass *klass)
{
	klass->magic_round = continuous_spell_points_magic_round;
}

LF_EFFECTS_A_LEAF(LfContinuousDamageFatigueEffect, lf_continuous_damage_fatigue_effect,
                  CONTINUOUS_DAMAGE_FATIGUE_EFFECT, LF_TYPE_INCUMBENT_EFFECT, LfIncumbentEffect,
                  continuous_fatigue_class, lf_effects_a_apply_row, row_continuous_fatigue)
LF_EFFECTS_A_LEAF(LfContinuousDamageHealthEffect, lf_continuous_damage_health_effect,
                  CONTINUOUS_DAMAGE_HEALTH_EFFECT, LF_TYPE_INCUMBENT_EFFECT, LfIncumbentEffect,
                  continuous_health_class, lf_effects_a_apply_row, row_continuous_health)
LF_EFFECTS_A_LEAF(LfContinuousDamageSpellPointsEffect, lf_continuous_damage_spell_points_effect,
                  CONTINUOUS_DAMAGE_SPELL_POINTS_EFFECT, LF_TYPE_INCUMBENT_EFFECT,
                  LfIncumbentEffect, continuous_spell_points_class, lf_effects_a_apply_row,
                  row_continuous_spell_points)

/* ------------------------------------------------------------------ */
/* Damage - Fatigue / Spell Points (DFU DamageFatigue.cs,              */
/* DamageSpellPoints.cs)                                               */

static void
damage_fatigue_magic_round(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
	if (lf_effect_get_entity(effect) == NULL)
		return;
	lf_effects_a_damage_fatigue(effect, lf_effect_get_magnitude(effect), TRUE);
	lf_effects_a_player_aggro(effect);
}

static void
damage_spell_points_magic_round(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
	if (lf_effect_get_entity(effect) == NULL)
		return;
	damage_magicka(effect, lf_effect_get_magnitude(effect));
	lf_effects_a_player_aggro(effect);
}

static void
damage_fatigue_class(LfEffectClass *klass)
{
	klass->magic_round = damage_fatigue_magic_round;
}

static void
damage_spell_points_class(LfEffectClass *klass)
{
	klass->magic_round = damage_spell_points_magic_round;
}

LF_EFFECTS_A_LEAF(LfDamageFatigueEffect, lf_damage_fatigue_effect, DAMAGE_FATIGUE_EFFECT,
                  LF_TYPE_EFFECT, LfEffect, damage_fatigue_class, lf_effects_a_apply_row,
                  row_damage_fatigue)
LF_EFFECTS_A_LEAF(LfDamageSpellPointsEffect, lf_damage_spell_points_effect,
                  DAMAGE_SPELL_POINTS_EFFECT, LF_TYPE_EFFECT, LfEffect, damage_spell_points_class,
                  lf_effects_a_apply_row, row_damage_spell_points)

/* ------------------------------------------------------------------ */
/* Damage - Health (DFU DamageHealth)                                  */

#define LF_TYPE_DAMAGE_HEALTH_EFFECT (lf_damage_health_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDamageHealthEffect, lf_damage_health_effect, LF, DAMAGE_HEALTH_EFFECT,
                     LfEffect)

struct _LfDamageHealthEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDamageHealthEffect, lf_damage_health_effect, LF_TYPE_EFFECT)

/* every round: the rolled (and resisted) magnitude as spell damage */
static void
damage_health_magic_round(LfEffect *effect)
{
	LfEntity *host;
	gint magnitude;

	LF_EFFECT_CLASS(lf_damage_health_effect_parent_class)->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	magnitude = lf_effect_get_magnitude(effect);
	lf_entity_damage(host, magnitude, LF_DAMAGE_SOURCE_SPELL, lf_effect_get_caster(effect));
}

static void
lf_damage_health_effect_class_init(LfDamageHealthEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = damage_health_magic_round;
}

/* DFU SetProperties */
static void
lf_damage_health_effect_init(LfDamageHealthEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECT_KEY_DAMAGE_HEALTH);
	props->classic_key = lf_magic_make_classic_key(4, 0, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Damage", "Health");
	props->spellmaker_text = 1512;
	props->spellbook_text = 1212;
	props->support_magnitude = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->allowed_elements = LF_EFFECT_ELEMENTS_ALL;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_DESTRUCTION;
	lf_effects_set_costs(&props->magnitude_costs, 20.0f, 28.0f);
}

/* ------------------------------------------------------------------ */
/* Disintegrate (DFU Disintegrate.cs)                                  */

/*
 * the host dies (DFU SetHealth(0)); a god mode player is restored to
 * full health instead, as DFU's PlayerEntity.SetHealth does
 */
static void
disintegrate_magic_round(LfEffect *effect)
{
	LfEffectClass *base;
	LfEntity *host;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || lf_entity_is_dead(host))
		return;
	if (LF_IS_PLAYER(host) && lf_player_get_god_mode(LF_PLAYER(host))) {
		lf_entity_set_health(host, lf_entity_get_max_health(host));
		return;
	}
	lf_entity_die(host, lf_effect_get_caster(effect));
}

static void
disintegrate_class(LfEffectClass *klass)
{
	klass->magic_round = disintegrate_magic_round;
}

LF_EFFECTS_A_LEAF(LfDisintegrateEffect, lf_disintegrate_effect, DISINTEGRATE_EFFECT,
                  LF_TYPE_EFFECT, LfEffect, disintegrate_class, lf_effects_a_apply_row,
                  row_disintegrate)

/* ------------------------------------------------------------------ */
/* DrainEffect (DFU DrainEffect.cs, abstract)                          */

/*
 * A drain is an incumbent: the first of its attribute on a host lowers
 * the attribute by its magnitude; later ones add their magnitude to it.
 * It never runs out of rounds (DFU forcedRoundsRemaining 1) until healed:
 * DFU ends it in its HealAttributeDamage override; librefall's healing
 * (lf_effect_manager_heal_attribute(), the cures) raises the modifier
 * directly, so the drain reads its magnitude back from its modifier every
 * tick and ends once nothing is left.
 */

#define LF_TYPE_DRAIN_EFFECT (lf_drain_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfDrainEffect, lf_drain_effect, LF, DRAIN_EFFECT, LfIncumbentEffect)

struct _LfDrainEffectClass {
	LfIncumbentEffectClass parent_class;
};

typedef struct {
	gint magnitude;
	gint stat;
	gint last_increase;
	gint forced_rounds;
} LfDrainEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfDrainEffect, lf_drain_effect, LF_TYPE_INCUMBENT_EFFECT)

static LfDrainEffectPrivate *
drain_priv(LfDrainEffect *self)
{
	return (LfDrainEffectPrivate *)lf_drain_effect_get_instance_private(self);
}

/* the magnitude the modifier still shows (healing raised it) */
static void
drain_sync(LfDrainEffect *self)
{
	LfDrainEffectPrivate *priv;

	priv = drain_priv(self);
	if (priv->stat < 0)
		return;
	priv->magnitude = MAX(-lf_effect_get_stat_mod(LF_EFFECT(self), (LfAttribute)priv->stat), 0);
}

/*
 * DFU IncreaseMagnitude: never below 1 relative to the permanent value
 * (no hidden "healing debt"; a drain alone never kills)
 */
static void
drain_increase_magnitude(
	LfDrainEffect *self,
	gint           amount
){
	LfDrainEffectPrivate *priv;
	LfEntity *host;
	gint permanent;

	priv = drain_priv(self);
	host = lf_effect_get_entity(LF_EFFECT(self));
	if (host == NULL || priv->stat < 0)
		return;
	drain_sync(self);
	permanent = lf_entity_get_permanent_attribute(host, (LfAttribute)priv->stat);
	if (permanent - (priv->magnitude + amount) < 1)
		priv->magnitude = MAX(permanent - 1, 0);
	else
		priv->magnitude += amount;
	lf_effect_set_stat_mod(LF_EFFECT(self), (LfAttribute)priv->stat, -priv->magnitude);
}

/* DFU ShowPlayerDrained */
static void
drain_show_drained(LfDrainEffect *self)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(LF_EFFECT(self));
	if (manager != NULL && lf_effect_manager_is_player(manager))
		lf_effect_manager_post_message(manager, LF_EFFECTS_A_MSG_DRAINED);
}

/* DFU Start: the incumbency first, then the forced round and aggro */
static void
drain_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_drain_effect_parent_class)->start(effect, manager, caster);
	lf_effect_set_rounds_remaining(effect, drain_priv(LF_DRAIN_EFFECT(effect))->forced_rounds);
	lf_effects_a_player_aggro(effect);
}

/* DFU RemoveRound: the drain manages its own lifetime */
static gint
drain_remove_round(LfEffect *effect)
{
	gint forced;

	forced = drain_priv(LF_DRAIN_EFFECT(effect))->forced_rounds;
	lf_effect_set_rounds_remaining(effect, forced);
	return forced;
}

/* healed to nothing: the drain ends (DFU HealAttributeDamage) */
static void
drain_constant_effect(LfEffect *effect)
{
	LfDrainEffect *self;
	LfDrainEffectPrivate *priv;

	LF_EFFECT_CLASS(lf_drain_effect_parent_class)->constant_effect(effect);
	self = LF_DRAIN_EFFECT(effect);
	priv = drain_priv(self);
	if (!lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)) || priv->forced_rounds == 0)
		return;
	drain_sync(self);
	if (priv->magnitude == 0) {
		priv->forced_rounds = 0;
		lf_effect_set_rounds_remaining(effect, 0);
	}
}

static gboolean
drain_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return LF_IS_DRAIN_EFFECT(other) &&
	       drain_priv(LF_DRAIN_EFFECT(other))->stat == drain_priv(LF_DRAIN_EFFECT(self))->stat;
}

static void
drain_become_incumbent(LfIncumbentEffect *incumbent)
{
	LfDrainEffect *self;
	LfDrainEffectPrivate *priv;

	self = LF_DRAIN_EFFECT(incumbent);
	priv = drain_priv(self);
	priv->last_increase = lf_effect_get_magnitude(LF_EFFECT(self));
	if (priv->last_increase > 0) {
		drain_increase_magnitude(self, priv->last_increase);
		drain_show_drained(self);
	}
}

static void
drain_add_state(
	LfIncumbentEffect *incumbent_self,
	LfIncumbentEffect *incumbent
){
	LfDrainEffect *self;
	LfDrainEffectPrivate *priv;

	self = LF_DRAIN_EFFECT(incumbent_self);
	priv = drain_priv(self);
	if (priv->forced_rounds == 0 || !LF_IS_DRAIN_EFFECT(incumbent))
		return;
	priv->last_increase = lf_effect_get_magnitude(LF_EFFECT(self));
	if (priv->last_increase > 0) {
		drain_increase_magnitude(LF_DRAIN_EFFECT(incumbent), priv->last_increase);
		drain_show_drained(self);
	}
}

/* DFU SaveData_v1: magnitude, drain stat (nick), forced rounds */
static GVariant *
drain_save_data(LfEffect *effect)
{
	LfDrainEffectPrivate *priv;
	GVariantBuilder builder;
	const gchar *nick;

	priv = drain_priv(LF_DRAIN_EFFECT(effect));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "magnitude", g_variant_new_int32(priv->magnitude));
	nick = priv->stat >= 0 ? lf_enum_to_nick(LF_TYPE_ATTRIBUTE, priv->stat) : NULL;
	g_variant_builder_add(&builder, "{sv}", "stat", g_variant_new_string(nick != NULL ? nick : ""));
	g_variant_builder_add(&builder, "{sv}", "forced-rounds",
	                      g_variant_new_int32(priv->forced_rounds));
	return g_variant_builder_end(&builder);
}

static gboolean
drain_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfDrainEffectPrivate *priv;
	const gchar *nick;
	gint32 magnitude;
	gint32 forced;
	gint stat;

	priv = drain_priv(LF_DRAIN_EFFECT(effect));
	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(data, "magnitude", "i", &magnitude) ||
	    !g_variant_lookup(data, "stat", "&s", &nick) ||
	    !g_variant_lookup(data, "forced-rounds", "i", &forced)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "drain data has the wrong shape");
		return FALSE;
	}
	stat = -1;
	if (nick[0] != '\0' && !lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &stat)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "drain data names attribute '%s'",
		            nick);
		return FALSE;
	}
	priv->magnitude = MAX(magnitude, 0);
	priv->stat = stat;
	priv->forced_rounds = CLAMP(forced, 0, 1);
	lf_effect_set_rounds_remaining(effect, priv->forced_rounds);
	return TRUE;
}

static void
lf_drain_effect_class_init(LfDrainEffectClass *klass)
{
	LfEffectClass *effect_class;
	LfIncumbentEffectClass *incumbent_class;

	effect_class = LF_EFFECT_CLASS(klass);
	incumbent_class = LF_INCUMBENT_EFFECT_CLASS(klass);
	effect_class->start = drain_start;
	effect_class->remove_round = drain_remove_round;
	effect_class->constant_effect = drain_constant_effect;
	effect_class->save_data = drain_save_data;
	effect_class->restore_data = drain_restore_data;
	incumbent_class->is_like_kind = drain_is_like_kind;
	incumbent_class->become_incumbent = drain_become_incumbent;
	incumbent_class->add_state = drain_add_state;
}

static void
lf_drain_effect_init(LfDrainEffect *self)
{
	LfDrainEffectPrivate *priv;

	priv = drain_priv(self);
	priv->magnitude = 0;
	priv->stat = -1;
	priv->last_increase = 0;
	priv->forced_rounds = 1;
}

/* instance init of the concrete drains and transfers: row + attribute */
static void
drain_init(
	LfEffect            *effect,
	const LfEffectsARow *row
){
	lf_effects_a_apply_row(effect, row);
	drain_priv(LF_DRAIN_EFFECT(effect))->stat = row->stat;
}

LF_EFFECTS_A_LEAF(LfDrainAgilityEffect, lf_drain_agility_effect, DRAIN_AGILITY_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_agility)
LF_EFFECTS_A_LEAF(LfDrainEnduranceEffect, lf_drain_endurance_effect, DRAIN_ENDURANCE_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_endurance)
LF_EFFECTS_A_LEAF(LfDrainIntelligenceEffect, lf_drain_intelligence_effect,
                  DRAIN_INTELLIGENCE_EFFECT, LF_TYPE_DRAIN_EFFECT, LfDrainEffect,
                  leaf_class_plain, drain_init, row_drain_intelligence)
LF_EFFECTS_A_LEAF(LfDrainLuckEffect, lf_drain_luck_effect, DRAIN_LUCK_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_luck)
LF_EFFECTS_A_LEAF(LfDrainPersonalityEffect, lf_drain_personality_effect,
                  DRAIN_PERSONALITY_EFFECT, LF_TYPE_DRAIN_EFFECT, LfDrainEffect,
                  leaf_class_plain, drain_init, row_drain_personality)
LF_EFFECTS_A_LEAF(LfDrainSpeedEffect, lf_drain_speed_effect, DRAIN_SPEED_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_speed)
LF_EFFECTS_A_LEAF(LfDrainStrengthEffect, lf_drain_strength_effect, DRAIN_STRENGTH_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_strength)
LF_EFFECTS_A_LEAF(LfDrainWillpowerEffect, lf_drain_willpower_effect, DRAIN_WILLPOWER_EFFECT,
                  LF_TYPE_DRAIN_EFFECT, LfDrainEffect, leaf_class_plain, drain_init,
                  row_drain_willpower)

/* ------------------------------------------------------------------ */
/* TransferEffect (DFU TransferEffect.cs, abstract)                    */

/* a drain on the target that heals the caster's attribute damage */

#define LF_TYPE_TRANSFER_EFFECT (lf_transfer_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfTransferEffect, lf_transfer_effect, LF, TRANSFER_EFFECT,
                         LfDrainEffect)

struct _LfTransferEffectClass {
	LfDrainEffectClass parent_class;
};

G_DEFINE_ABSTRACT_TYPE(LfTransferEffect, lf_transfer_effect, LF_TYPE_DRAIN_EFFECT)

/* DFU HealCaster: the caster's damage of the attribute, by the increase */
static void
transfer_heal_caster(LfTransferEffect *self)
{
	LfDrainEffectPrivate *priv;
	LfEntity *caster;

	priv = drain_priv(LF_DRAIN_EFFECT(self));
	caster = lf_effect_get_caster(LF_EFFECT(self));
	if (caster == NULL || priv->stat < 0)
		return;
	lf_effect_manager_heal_attribute(lf_entity_get_effects(caster), (LfAttribute)priv->stat,
	                                 priv->last_increase);
}

static gboolean
transfer_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return LF_IS_TRANSFER_EFFECT(other) &&
	       drain_priv(LF_DRAIN_EFFECT(other))->stat == drain_priv(LF_DRAIN_EFFECT(self))->stat;
}

static void
transfer_become_incumbent(LfIncumbentEffect *self)
{
	LF_INCUMBENT_EFFECT_CLASS(lf_transfer_effect_parent_class)->become_incumbent(self);
	transfer_heal_caster(LF_TRANSFER_EFFECT(self));
}

static void
transfer_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	LF_INCUMBENT_EFFECT_CLASS(lf_transfer_effect_parent_class)->add_state(self, incumbent);
	transfer_heal_caster(LF_TRANSFER_EFFECT(self));
}

static void
lf_transfer_effect_class_init(LfTransferEffectClass *klass)
{
	LfIncumbentEffectClass *incumbent_class;

	incumbent_class = LF_INCUMBENT_EFFECT_CLASS(klass);
	incumbent_class->is_like_kind = transfer_is_like_kind;
	incumbent_class->become_incumbent = transfer_become_incumbent;
	incumbent_class->add_state = transfer_add_state;
}

static void
lf_transfer_effect_init(LfTransferEffect *self)
{
	(void)self;
}

/* ------------------------------------------------------------------ */
/* Transfer - Fatigue / Health (DFU TransferFatigue.cs,                */
/* TransferHealth.cs: plain effects, not TransferEffects)              */

/* the target loses the magnitude, the caster gains it */
static void
transfer_fatigue_magic_round(LfEffect *effect)
{
	LfEffectClass *base;
	LfEntity *caster;
	gint magnitude;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
	caster = lf_effect_get_caster(effect);
	if (lf_effect_get_entity(effect) == NULL || caster == NULL)
		return;
	magnitude = lf_effect_get_magnitude(effect);
	lf_effects_a_damage_fatigue(effect, magnitude, TRUE);
	lf_entity_set_fatigue(caster, lf_entity_get_fatigue(caster) +
	                      magnitude * LF_FORMULAS_FATIGUE_MULTIPLIER);
	lf_effects_a_player_aggro(effect);
}

static void
transfer_health_magic_round(LfEffect *effect)
{
	LfEffectClass *base;
	LfEntity *host;
	LfEntity *caster;
	gint magnitude;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
	host = lf_effect_get_entity(effect);
	caster = lf_effect_get_caster(effect);
	if (host == NULL || caster == NULL)
		return;
	magnitude = lf_effect_get_magnitude(effect);
	lf_entity_damage(host, magnitude, LF_DAMAGE_SOURCE_SPELL, caster);
	if (!lf_entity_is_dead(caster))
		lf_entity_set_health(caster, lf_entity_get_health(caster) + magnitude);
	lf_effects_a_player_aggro(effect);
}

static void
transfer_fatigue_class(LfEffectClass *klass)
{
	klass->magic_round = transfer_fatigue_magic_round;
}

static void
transfer_health_class(LfEffectClass *klass)
{
	klass->magic_round = transfer_health_magic_round;
}

LF_EFFECTS_A_LEAF(LfTransferAgilityEffect, lf_transfer_agility_effect,
                  TRANSFER_AGILITY_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_agility)
LF_EFFECTS_A_LEAF(LfTransferEnduranceEffect, lf_transfer_endurance_effect,
                  TRANSFER_ENDURANCE_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_endurance)
LF_EFFECTS_A_LEAF(LfTransferFatigueEffect, lf_transfer_fatigue_effect,
                  TRANSFER_FATIGUE_EFFECT, LF_TYPE_EFFECT, LfEffect, transfer_fatigue_class,
                  lf_effects_a_apply_row, row_transfer_fatigue)
LF_EFFECTS_A_LEAF(LfTransferHealthEffect, lf_transfer_health_effect,
                  TRANSFER_HEALTH_EFFECT, LF_TYPE_EFFECT, LfEffect, transfer_health_class,
                  lf_effects_a_apply_row, row_transfer_health)
LF_EFFECTS_A_LEAF(LfTransferIntelligenceEffect, lf_transfer_intelligence_effect,
                  TRANSFER_INTELLIGENCE_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_intelligence)
LF_EFFECTS_A_LEAF(LfTransferLuckEffect, lf_transfer_luck_effect, TRANSFER_LUCK_EFFECT,
                  LF_TYPE_TRANSFER_EFFECT, LfTransferEffect, leaf_class_plain, drain_init,
                  row_transfer_luck)
LF_EFFECTS_A_LEAF(LfTransferPersonalityEffect, lf_transfer_personality_effect,
                  TRANSFER_PERSONALITY_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_personality)
LF_EFFECTS_A_LEAF(LfTransferSpeedEffect, lf_transfer_speed_effect, TRANSFER_SPEED_EFFECT,
                  LF_TYPE_TRANSFER_EFFECT, LfTransferEffect, leaf_class_plain, drain_init,
                  row_transfer_speed)
LF_EFFECTS_A_LEAF(LfTransferStrengthEffect, lf_transfer_strength_effect,
                  TRANSFER_STRENGTH_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_strength)
LF_EFFECTS_A_LEAF(LfTransferWillpowerEffect, lf_transfer_willpower_effect,
                  TRANSFER_WILLPOWER_EFFECT, LF_TYPE_TRANSFER_EFFECT, LfTransferEffect,
                  leaf_class_plain, drain_init, row_transfer_willpower)

/* ------------------------------------------------------------------ */
/* VampiricFortifyEffect (DFU VampiricFortifyEffect.cs, abstract)      */

/*
 * DFU's work in progress: no effect implements it, so nothing registers
 * it; it is ported whole for mods (and tested through a test subclass).
 * The player casting it drains the host by the magnitude and is
 * fortified by it through direct modifiers every magic round, until the
 * caster is gone or farther than LF_EFFECTS_A_VAMPIRIC_LINK_DISTANCE.
 */

typedef struct {
	gint stat;
	gint caster_mods[LF_ATTRIBUTE_COUNT];
	gint forced_rounds;
} LfVampiricFortifyEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfVampiricFortifyEffect, lf_vampiric_fortify_effect,
                                    LF_TYPE_INCUMBENT_EFFECT)

static LfVampiricFortifyEffectPrivate *
vampiric_priv(LfVampiricFortifyEffect *self)
{
	return (LfVampiricFortifyEffectPrivate *)lf_vampiric_fortify_effect_get_instance_private(self);
}

/* the link ends: no more rounds, no longer the incumbent */
static void
vampiric_break(LfVampiricFortifyEffect *self)
{
	vampiric_priv(self)->forced_rounds = 0;
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
	lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(self));
}

/* DFU CheckCasterDistance */
static gboolean
vampiric_caster_in_range(LfVampiricFortifyEffect *self)
{
	LfEntity *host;
	LfEntity *caster;
	gfloat a[3];
	gfloat b[3];
	gfloat dx;
	gfloat dy;
	gfloat dz;

	host = lf_effect_get_entity(LF_EFFECT(self));
	caster = lf_effect_get_caster(LF_EFFECT(self));
	if (host == NULL || caster == NULL)
		return FALSE;
	lf_entity_get_position(host, a);
	lf_entity_get_position(caster, b);
	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz) <= LF_EFFECTS_A_VAMPIRIC_LINK_DISTANCE;
}

static void
vampiric_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfVampiricFortifyEffect *self;

	self = LF_VAMPIRIC_FORTIFY_EFFECT(effect);
	LF_EFFECT_CLASS(lf_vampiric_fortify_effect_parent_class)->start(effect, manager, caster);
	lf_effect_set_rounds_remaining(effect, vampiric_priv(self)->forced_rounds);
	lf_effects_a_player_aggro(effect);
}

static gint
vampiric_remove_round(LfEffect *effect)
{
	gint forced;

	forced = vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(effect))->forced_rounds;
	lf_effect_set_rounds_remaining(effect, forced);
	return forced;
}

/* every round the caster in range receives its modifiers */
static void
vampiric_magic_round(LfEffect *effect)
{
	LfVampiricFortifyEffect *self;
	LfEntity *caster;

	self = LF_VAMPIRIC_FORTIFY_EFFECT(effect);
	LF_EFFECT_CLASS(lf_vampiric_fortify_effect_parent_class)->magic_round(effect);
	if (vampiric_priv(self)->forced_rounds == 0)
		return;
	if (!vampiric_caster_in_range(self)) {
		vampiric_break(self);
		return;
	}
	caster = lf_effect_get_caster(effect);
	lf_effect_manager_merge_direct_stat_mods(lf_entity_get_effects(caster),
	                                         vampiric_priv(self)->caster_mods);
}

static gboolean
vampiric_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return LF_IS_VAMPIRIC_FORTIFY_EFFECT(other) &&
	       vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(other))->stat ==
	       vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(self))->stat;
}

/* only the player's link holds: the host is drained, the caster fortified */
static void
vampiric_become_incumbent(LfIncumbentEffect *incumbent)
{
	LfVampiricFortifyEffect *self;
	LfVampiricFortifyEffectPrivate *priv;
	LfEntity *caster;
	gint magnitude;

	self = LF_VAMPIRIC_FORTIFY_EFFECT(incumbent);
	priv = vampiric_priv(self);
	caster = lf_effect_get_caster(LF_EFFECT(self));
	if (caster == NULL || !LF_IS_PLAYER(caster) || priv->stat < 0) {
		vampiric_break(self);
		return;
	}
	magnitude = lf_effect_get_magnitude(LF_EFFECT(self));
	lf_effect_set_stat_mod(LF_EFFECT(self), (LfAttribute)priv->stat, -magnitude);
	priv->caster_mods[priv->stat] = magnitude;
}

/* DFU AddState: a second link of the attribute adds nothing */
static void
vampiric_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

/* DFU SaveData_v1: stat (nick), caster modifiers, forced rounds */
static GVariant *
vampiric_save_data(LfEffect *effect)
{
	LfVampiricFortifyEffectPrivate *priv;
	GVariantBuilder builder;
	const gchar *nick;

	priv = vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(effect));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	nick = priv->stat >= 0 ? lf_enum_to_nick(LF_TYPE_ATTRIBUTE, priv->stat) : NULL;
	g_variant_builder_add(&builder, "{sv}", "stat", g_variant_new_string(nick != NULL ? nick : ""));
	g_variant_builder_add(&builder, "{sv}", "caster-mods",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, priv->caster_mods,
	                                                LF_ATTRIBUTE_COUNT, sizeof(gint32)));
	g_variant_builder_add(&builder, "{sv}", "forced-rounds",
	                      g_variant_new_int32(priv->forced_rounds));
	return g_variant_builder_end(&builder);
}

static gboolean
vampiric_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfVampiricFortifyEffectPrivate *priv;
	g_autoptr(GVariant) mods = NULL;
	const gint32 *values;
	const gchar *nick;
	gint32 forced;
	gsize n;
	gint stat;
	guint i;

	priv = vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(effect));
	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(data, "stat", "&s", &nick) ||
	    !g_variant_lookup(data, "forced-rounds", "i", &forced) ||
	    (mods = g_variant_lookup_value(data, "caster-mods", G_VARIANT_TYPE("ai"))) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "vampiric fortify data has the wrong shape");
		return FALSE;
	}
	values = (const gint32 *)g_variant_get_fixed_array(mods, &n, sizeof(gint32));
	stat = -1;
	if (n != LF_ATTRIBUTE_COUNT ||
	    (nick[0] != '\0' && !lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &stat))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "vampiric fortify data has a bad attribute");
		return FALSE;
	}
	priv->stat = stat;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		priv->caster_mods[i] = values[i];
	priv->forced_rounds = CLAMP(forced, 0, 1);
	lf_effect_set_rounds_remaining(effect, priv->forced_rounds);
	return TRUE;
}

static void
lf_vampiric_fortify_effect_class_init(LfVampiricFortifyEffectClass *klass)
{
	LfEffectClass *effect_class;
	LfIncumbentEffectClass *incumbent_class;

	effect_class = LF_EFFECT_CLASS(klass);
	incumbent_class = LF_INCUMBENT_EFFECT_CLASS(klass);
	effect_class->start = vampiric_start;
	effect_class->remove_round = vampiric_remove_round;
	effect_class->magic_round = vampiric_magic_round;
	effect_class->save_data = vampiric_save_data;
	effect_class->restore_data = vampiric_restore_data;
	incumbent_class->is_like_kind = vampiric_is_like_kind;
	incumbent_class->become_incumbent = vampiric_become_incumbent;
	incumbent_class->add_state = vampiric_add_state;
}

static void
lf_vampiric_fortify_effect_init(LfVampiricFortifyEffect *self)
{
	LfVampiricFortifyEffectPrivate *priv;

	priv = vampiric_priv(self);
	priv->stat = -1;
	memset(priv->caster_mods, 0, sizeof(priv->caster_mods));
	priv->forced_rounds = 1;
}

void
lf_vampiric_fortify_effect_set_stat(
	LfVampiricFortifyEffect *self,
	LfAttribute              stat
){
	g_return_if_fail(LF_IS_VAMPIRIC_FORTIFY_EFFECT(self));
	g_return_if_fail((guint)stat < LF_ATTRIBUTE_COUNT);

	vampiric_priv(self)->stat = (gint)stat;
}

gint
lf_vampiric_fortify_effect_get_stat(LfVampiricFortifyEffect *self)
{
	g_return_val_if_fail(LF_IS_VAMPIRIC_FORTIFY_EFFECT(self), -1);

	return vampiric_priv(self)->stat;
}

gint
lf_vampiric_fortify_effect_get_caster_mod(
	LfVampiricFortifyEffect *self,
	LfAttribute              stat
){
	g_return_val_if_fail(LF_IS_VAMPIRIC_FORTIFY_EFFECT(self), 0);

	if ((guint)stat >= LF_ATTRIBUTE_COUNT)
		return 0;
	return vampiric_priv(self)->caster_mods[stat];
}

gboolean
lf_vampiric_fortify_effect_is_linked(LfVampiricFortifyEffect *self)
{
	g_return_val_if_fail(LF_IS_VAMPIRIC_FORTIFY_EFFECT(self), FALSE);

	return vampiric_priv(self)->forced_rounds > 0;
}

/* ------------------------------------------------------------------ */
/* queries                                                             */

gint
lf_effects_a_drain_get_magnitude(LfEffect *effect)
{
	g_return_val_if_fail(LF_IS_EFFECT(effect), 0);

	if (!LF_IS_DRAIN_EFFECT(effect))
		return 0;
	if (lf_effect_get_manager(effect) != NULL &&
	    lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)))
		drain_sync(LF_DRAIN_EFFECT(effect));
	return drain_priv(LF_DRAIN_EFFECT(effect))->magnitude;
}

gint
lf_effects_a_get_stat(LfEffect *effect)
{
	g_return_val_if_fail(LF_IS_EFFECT(effect), -1);

	if (LF_IS_DRAIN_EFFECT(effect))
		return drain_priv(LF_DRAIN_EFFECT(effect))->stat;
	if (LF_IS_VAMPIRIC_FORTIFY_EFFECT(effect))
		return vampiric_priv(LF_VAMPIRIC_FORTIFY_EFFECT(effect))->stat;
	return lf_effects_a_restoration_get_stat(effect);
}

/* ------------------------------------------------------------------ */

/* DFU's directory order (25 concrete classes) */
void
lf_effects_register_destruction(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, lf_continuous_damage_fatigue_effect_get_type());
	lf_effects_register_one(registry, lf_continuous_damage_health_effect_get_type());
	lf_effects_register_one(registry, lf_continuous_damage_spell_points_effect_get_type());
	lf_effects_register_one(registry, lf_damage_fatigue_effect_get_type());
	lf_effects_register_one(registry, LF_TYPE_DAMAGE_HEALTH_EFFECT);
	lf_effects_register_one(registry, lf_damage_spell_points_effect_get_type());
	lf_effects_register_one(registry, lf_disintegrate_effect_get_type());
	lf_effects_register_one(registry, lf_drain_agility_effect_get_type());
	lf_effects_register_one(registry, lf_drain_endurance_effect_get_type());
	lf_effects_register_one(registry, lf_drain_intelligence_effect_get_type());
	lf_effects_register_one(registry, lf_drain_luck_effect_get_type());
	lf_effects_register_one(registry, lf_drain_personality_effect_get_type());
	lf_effects_register_one(registry, lf_drain_speed_effect_get_type());
	lf_effects_register_one(registry, lf_drain_strength_effect_get_type());
	lf_effects_register_one(registry, lf_drain_willpower_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_agility_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_endurance_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_fatigue_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_health_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_intelligence_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_luck_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_personality_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_speed_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_strength_effect_get_type());
	lf_effects_register_one(registry, lf_transfer_willpower_effect_get_type());
}
