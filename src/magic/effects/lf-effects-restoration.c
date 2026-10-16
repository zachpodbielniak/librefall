/*
 * lf-effects-restoration.c - the Restoration effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports of Daggerfall Unity's Game/MagicAndEffects/Effects/Restoration
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the 27 files
 * CureDisease.cs, CureParalyzation.cs, CurePoison.cs, FortifyEffect.cs,
 * FortifyAgility.cs, FortifyEndurance.cs, FortifyIntelligence.cs,
 * FortifyLuck.cs, FortifyPersonality.cs, FortifySpeed.cs,
 * FortifyStrength.cs, FortifyWillpower.cs, FreeAction.cs, HealEffect.cs,
 * HealAgility.cs, HealEndurance.cs, HealFatigue.cs, HealHealth.cs,
 * HealIntelligence.cs, HealLuck.cs, HealPersonality.cs, HealSpeed.cs,
 * HealSpellPoints.cs, HealStrength.cs, HealWillpower.cs, Regenerate.cs
 * and SpellAbsorption.cs.
 *
 * The M5 contract (U5.0) implemented HealHealth as the framework's
 * reference effect; U5.2a (m5-effects-a) added the rest of the
 * directory.  FortifyEffect and HealEffect are private abstract types;
 * 25 concrete classes register, in the order of DFU's directory.  DFU's
 * SetPotionProperties() recipes (cure disease, purification, cure
 * poison, free action, stamina, restore power, healing) are registered
 * from data/tables/potion-recipes.yaml by lf_potion_register_recipes()
 * (U5.5), not here.  See docs/magic/restoration.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-a-private.h"

/* ------------------------------------------------------------------ */
/* the property rows (DFU SetProperties)                               */

#define ROW_ALL_MAGIC  LF_EFFECT_TARGETS_ALL, LF_EFFECT_ELEMENT_MAGIC
#define NO_COSTS { 0.0f, 0.0f, 0.0f }

/* cures: chance only */
static const LfEffectsARow row_cure_disease = {
	"Cure-Disease", 3, 0, "Cure", "Disease", 1509, 1209,
	TRUE, FALSE, TRUE, FALSE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER, LF_SKILL_RESTORATION,
	NO_COSTS, { 8.0f, 100.0f, 0.0f }, NO_COSTS, -1
};
static const LfEffectsARow row_cure_paralyzation = {
	"Cure-Paralyzation", 3, 2, "Cure", "Paralyzation", 1511, 1211,
	TRUE, FALSE, TRUE, FALSE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER, LF_SKILL_RESTORATION,
	NO_COSTS, { 20.0f, 140.0f, 0.0f }, NO_COSTS, -1
};
static const LfEffectsARow row_cure_poison = {
	"Cure-Poison", 3, 1, "Cure", "Poison", 1510, 1210,
	TRUE, FALSE, TRUE, FALSE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER, LF_SKILL_RESTORATION,
	NO_COSTS, { 8.0f, 100.0f, 0.0f }, NO_COSTS, -1
};

/* fortify attribute: duration and magnitude, classic group 9 */
#define FORTIFY_ROW(KEY, SUB, NAME, MAKER, BOOK, STATIONS, STAT)                          \
	{ KEY, 9, SUB, "Fortify Attribute", NAME, MAKER, BOOK, TRUE, TRUE, FALSE, TRUE,        \
	  LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC, STATIONS, LF_SKILL_RESTORATION,          \
	  { 28.0f, 100.0f, 0.0f }, NO_COSTS, { 40.0f, 120.0f, 0.0f }, STAT }

static const LfEffectsARow row_fortify_agility =
	FORTIFY_ROW("Fortify-Agility", 3, "Agility", 1535, 1235, LF_MAGIC_STATION_SPELLMAKER,
	            LF_ATTRIBUTE_AGILITY);
static const LfEffectsARow row_fortify_endurance =
	FORTIFY_ROW("Fortify-Endurance", 4, "Endurance", 1536, 1236, LF_MAGIC_STATION_SPELLMAKER,
	            LF_ATTRIBUTE_ENDURANCE);
static const LfEffectsARow row_fortify_intelligence =
	FORTIFY_ROW("Fortify-Intelligence", 1, "Intelligence", 1533, 1233,
	            LF_MAGIC_STATION_SPELLMAKER, LF_ATTRIBUTE_INTELLIGENCE);
static const LfEffectsARow row_fortify_luck =
	FORTIFY_ROW("Fortify-Luck", 7, "Luck", 1539, 1239, LF_MAGIC_STATION_SPELLMAKER,
	            LF_ATTRIBUTE_LUCK);
static const LfEffectsARow row_fortify_personality =
	FORTIFY_ROW("Fortify-Personality", 5, "Personality", 1537, 1237,
	            LF_MAGIC_STATION_SPELLMAKER, LF_ATTRIBUTE_PERSONALITY);
static const LfEffectsARow row_fortify_speed =
	FORTIFY_ROW("Fortify-Speed", 6, "Speed", 1538, 1238, LF_MAGIC_STATION_SPELLMAKER,
	            LF_ATTRIBUTE_SPEED);
/* Fortify Strength is the one fortify the potion maker knows */
static const LfEffectsARow row_fortify_strength =
	FORTIFY_ROW("Fortify-Strength", 0, "Strength", 1532, 1232,
	            LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER,
	            LF_ATTRIBUTE_STRENGTH);
static const LfEffectsARow row_fortify_willpower =
	FORTIFY_ROW("Fortify-Willpower", 2, "Willpower", 1534, 1234, LF_MAGIC_STATION_SPELLMAKER,
	            LF_ATTRIBUTE_WILLPOWER);

/* free action: duration only, an incumbent */
static const LfEffectsARow row_free_action = {
	"FreeAction", 26, LF_MAGIC_SUBGROUP_NONE, "Free Action", NULL, 1576, 1276,
	TRUE, TRUE, FALSE, FALSE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER, LF_SKILL_RESTORATION,
	{ 20.0f, 8.0f, 0.0f }, NO_COSTS, NO_COSTS, -1
};

/* attribute heals: magnitude, classic group 10 */
#define HEAL_ROW(KEY, SUB, NAME, MAKER, BOOK, STAT)                                       \
	{ KEY, 10, SUB, "Heal", NAME, MAKER, BOOK, TRUE, FALSE, FALSE, TRUE,                   \
	  LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC, LF_MAGIC_STATION_SPELLMAKER,              \
	  LF_SKILL_RESTORATION, NO_COSTS, NO_COSTS, { 40.0f, 28.0f, 0.0f }, STAT }

static const LfEffectsARow row_heal_agility =
	HEAL_ROW("Heal-Agility", 3, "Agility", 1543, 1243, LF_ATTRIBUTE_AGILITY);
static const LfEffectsARow row_heal_endurance =
	HEAL_ROW("Heal-Endurance", 4, "Endurance", 1544, 1244, LF_ATTRIBUTE_ENDURANCE);
static const LfEffectsARow row_heal_intelligence =
	HEAL_ROW("Heal-Intelligence", 1, "Intelligence", 1541, 1241, LF_ATTRIBUTE_INTELLIGENCE);
static const LfEffectsARow row_heal_luck =
	HEAL_ROW("Heal-Luck", 7, "Luck", 1547, 1247, LF_ATTRIBUTE_LUCK);
static const LfEffectsARow row_heal_personality =
	HEAL_ROW("Heal-Personality", 5, "Personality", 1545, 1245, LF_ATTRIBUTE_PERSONALITY);
static const LfEffectsARow row_heal_speed =
	HEAL_ROW("Heal-Speed", 6, "Speed", 1546, 1246, LF_ATTRIBUTE_SPEED);
static const LfEffectsARow row_heal_strength =
	HEAL_ROW("Heal-Strength", 0, "Strength", 1540, 1240, LF_ATTRIBUTE_STRENGTH);
static const LfEffectsARow row_heal_willpower =
	HEAL_ROW("Heal-Willpower", 2, "Willpower", 1542, 1242, LF_ATTRIBUTE_WILLPOWER);

static const LfEffectsARow row_heal_fatigue = {
	"Heal-Fatigue", 10, 9, "Heal", "Fatigue", 1549, 1249,
	TRUE, FALSE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER, LF_SKILL_RESTORATION,
	NO_COSTS, NO_COSTS, { 8.0f, 28.0f, 0.0f }, -1
};

/* a potion-only effect: no classic key, no school, no text, no costs */
static const LfEffectsARow row_heal_spell_points = {
	"Heal-SpellPoints", LF_EFFECTS_A_NO_CLASSIC_KEY, 0, "Heal", "Spell Points",
	LF_EFFECT_TEXT_NONE, LF_EFFECT_TEXT_NONE,
	TRUE, FALSE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST,
	LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_MAGIC, LF_MAGIC_STATION_POTION_MAKER,
	LF_SKILL_NONE, NO_COSTS, NO_COSTS, NO_COSTS, -1
};

/* regenerate: duration and magnitude, an incumbent */
static const LfEffectsARow row_regenerate = {
	"Regenerate", 18, LF_MAGIC_SUBGROUP_NONE, "Regenerate", NULL, 1566, 1266,
	TRUE, TRUE, FALSE, TRUE, LF_CHANCE_FUNCTION_ON_CAST, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER, LF_SKILL_RESTORATION,
	{ 100.0f, 20.0f, 0.0f }, NO_COSTS, { 8.0f, 8.0f, 0.0f }, -1
};

/* spell absorption: duration and a custom chance the manager rolls */
static const LfEffectsARow row_spell_absorption = {
	LF_EFFECT_KEY_SPELL_ABSORPTION, 20, LF_MAGIC_SUBGROUP_NONE, "Spell Absorption", NULL,
	1568, 1268, TRUE, TRUE, TRUE, FALSE, LF_CHANCE_FUNCTION_CUSTOM, ROW_ALL_MAGIC,
	LF_MAGIC_STATION_SPELLMAKER, LF_SKILL_RESTORATION,
	{ 28.0f, 140.0f, 0.0f }, { 28.0f, 140.0f, 0.0f }, NO_COSTS, -1
};

/* class hook of LF_EFFECTS_A_LEAF that does nothing extra */
static void
leaf_class_plain(LfEffectClass *klass)
{
	(void)klass;
}

/* the base magic round (removes a round) of a plain effect */
static void
plain_magic_round(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_EFFECT);
	base->magic_round(effect);
}

/* ------------------------------------------------------------------ */
/* Cure - Disease / Paralyzation / Poison (DFU Cure*.cs)               */

static void
cure_disease_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;

	plain_magic_round(effect);
	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	lf_effect_manager_cure_all_diseases(manager);
}

/* DFU EndIncumbentEffect<Paralyze> */
static void
cure_paralyzation_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;

	plain_magic_round(effect);
	manager = lf_effect_get_manager(effect);
	if (manager == NULL)
		return;
	lf_effect_manager_end_incumbent(manager, LF_EFFECT_KEY_PARALYZE);
}

static void
cure_poison_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;

	plain_magic_round(effect);
	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	lf_effect_manager_cure_all_poisons(manager);
}

static void
cure_disease_class(LfEffectClass *klass)
{
	klass->magic_round = cure_disease_magic_round;
}

static void
cure_paralyzation_class(LfEffectClass *klass)
{
	klass->magic_round = cure_paralyzation_magic_round;
}

static void
cure_poison_class(LfEffectClass *klass)
{
	klass->magic_round = cure_poison_magic_round;
}

LF_EFFECTS_A_LEAF(LfCureDiseaseEffect, lf_cure_disease_effect, CURE_DISEASE_EFFECT,
                  LF_TYPE_EFFECT, LfEffect, cure_disease_class, lf_effects_a_apply_row,
                  row_cure_disease)
LF_EFFECTS_A_LEAF(LfCureParalyzationEffect, lf_cure_paralyzation_effect,
                  CURE_PARALYZATION_EFFECT, LF_TYPE_EFFECT, LfEffect, cure_paralyzation_class,
                  lf_effects_a_apply_row, row_cure_paralyzation)
LF_EFFECTS_A_LEAF(LfCurePoisonEffect, lf_cure_poison_effect, CURE_POISON_EFFECT,
                  LF_TYPE_EFFECT, LfEffect, cure_poison_class, lf_effects_a_apply_row,
                  row_cure_poison)

/* ------------------------------------------------------------------ */
/* FortifyEffect (DFU FortifyEffect.cs, abstract)                      */

/*
 * The first fortify of an attribute with given settings raises the
 * attribute by its magnitude; later casts with the same settings add
 * their rounds to it.  Different settings make a separate incumbent.
 */

#define LF_TYPE_FORTIFY_EFFECT (lf_fortify_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfFortifyEffect, lf_fortify_effect, LF, FORTIFY_EFFECT,
                         LfIncumbentEffect)

struct _LfFortifyEffectClass {
	LfIncumbentEffectClass parent_class;
};

typedef struct {
	gint stat;
} LfFortifyEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfFortifyEffect, lf_fortify_effect, LF_TYPE_INCUMBENT_EFFECT)

static LfFortifyEffectPrivate *
fortify_priv(LfFortifyEffect *self)
{
	return (LfFortifyEffectPrivate *)lf_fortify_effect_get_instance_private(self);
}

/* DFU IsLikeKind: a fortify of the same attribute and settings */
static gboolean
fortify_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return LF_IS_FORTIFY_EFFECT(other) &&
	       lf_effect_settings_equal(lf_effect_get_settings(LF_EFFECT(self)),
	                                lf_effect_get_settings(LF_EFFECT(other))) &&
	       fortify_priv(LF_FORTIFY_EFFECT(other))->stat ==
	       fortify_priv(LF_FORTIFY_EFFECT(self))->stat;
}

/* DFU BecomeIncumbent: the attribute rises by the magnitude */
static void
fortify_become_incumbent(LfIncumbentEffect *incumbent)
{
	LfFortifyEffectPrivate *priv;

	priv = fortify_priv(LF_FORTIFY_EFFECT(incumbent));
	if (priv->stat < 0)
		return;
	lf_effect_change_stat_mod(LF_EFFECT(incumbent), (LfAttribute)priv->stat,
	                          lf_effect_get_magnitude(LF_EFFECT(incumbent)));
}

/* DFU SaveData_v1: the attribute (nick) */
static GVariant *
fortify_save_data(LfEffect *effect)
{
	LfFortifyEffectPrivate *priv;
	GVariantBuilder builder;
	const gchar *nick;

	priv = fortify_priv(LF_FORTIFY_EFFECT(effect));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	nick = priv->stat >= 0 ? lf_enum_to_nick(LF_TYPE_ATTRIBUTE, priv->stat) : NULL;
	g_variant_builder_add(&builder, "{sv}", "stat", g_variant_new_string(nick != NULL ? nick : ""));
	return g_variant_builder_end(&builder);
}

static gboolean
fortify_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	const gchar *nick;
	gint stat;

	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(data, "stat", "&s", &nick)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "fortify data has the wrong shape");
		return FALSE;
	}
	stat = -1;
	if (nick[0] != '\0' && !lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &stat)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "fortify data names attribute '%s'",
		            nick);
		return FALSE;
	}
	fortify_priv(LF_FORTIFY_EFFECT(effect))->stat = stat;
	return TRUE;
}

static void
lf_fortify_effect_class_init(LfFortifyEffectClass *klass)
{
	LfEffectClass *effect_class;
	LfIncumbentEffectClass *incumbent_class;

	effect_class = LF_EFFECT_CLASS(klass);
	incumbent_class = LF_INCUMBENT_EFFECT_CLASS(klass);
	effect_class->save_data = fortify_save_data;
	effect_class->restore_data = fortify_restore_data;
	incumbent_class->is_like_kind = fortify_is_like_kind;
	incumbent_class->become_incumbent = fortify_become_incumbent;
	/* AddState: the default adds the rounds (DFU) */
}

static void
lf_fortify_effect_init(LfFortifyEffect *self)
{
	fortify_priv(self)->stat = -1;
}

static void
fortify_init(
	LfEffect            *effect,
	const LfEffectsARow *row
){
	lf_effects_a_apply_row(effect, row);
	fortify_priv(LF_FORTIFY_EFFECT(effect))->stat = row->stat;
}

LF_EFFECTS_A_LEAF(LfFortifyAgilityEffect, lf_fortify_agility_effect, FORTIFY_AGILITY_EFFECT,
                  LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect, leaf_class_plain, fortify_init,
                  row_fortify_agility)
LF_EFFECTS_A_LEAF(LfFortifyEnduranceEffect, lf_fortify_endurance_effect,
                  FORTIFY_ENDURANCE_EFFECT, LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect,
                  leaf_class_plain, fortify_init, row_fortify_endurance)
LF_EFFECTS_A_LEAF(LfFortifyIntelligenceEffect, lf_fortify_intelligence_effect,
                  FORTIFY_INTELLIGENCE_EFFECT, LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect,
                  leaf_class_plain, fortify_init, row_fortify_intelligence)
LF_EFFECTS_A_LEAF(LfFortifyLuckEffect, lf_fortify_luck_effect, FORTIFY_LUCK_EFFECT,
                  LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect, leaf_class_plain, fortify_init,
                  row_fortify_luck)
LF_EFFECTS_A_LEAF(LfFortifyPersonalityEffect, lf_fortify_personality_effect,
                  FORTIFY_PERSONALITY_EFFECT, LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect,
                  leaf_class_plain, fortify_init, row_fortify_personality)
LF_EFFECTS_A_LEAF(LfFortifySpeedEffect, lf_fortify_speed_effect, FORTIFY_SPEED_EFFECT,
                  LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect, leaf_class_plain, fortify_init,
                  row_fortify_speed)
LF_EFFECTS_A_LEAF(LfFortifyStrengthEffect, lf_fortify_strength_effect,
                  FORTIFY_STRENGTH_EFFECT, LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect,
                  leaf_class_plain, fortify_init, row_fortify_strength)
LF_EFFECTS_A_LEAF(LfFortifyWillpowerEffect, lf_fortify_willpower_effect,
                  FORTIFY_WILLPOWER_EFFECT, LF_TYPE_FORTIFY_EFFECT, LfFortifyEffect,
                  leaf_class_plain, fortify_init, row_fortify_willpower)

/* ------------------------------------------------------------------ */
/* Free Action (DFU FreeAction.cs)                                     */

/*
 * The host is immune to paralysis while it runs: at start and on resume
 * (so the immunity holds before the next tick) and every tick (the
 * manager clears the constant state first); its end lifts the flag.
 */

static void
free_action_set(
	LfEffect *effect,
	gboolean  immune
){
	LfEffectManager *manager;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	lf_effect_manager_set_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS, immune);
}

static void
free_action_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->start(effect, manager, caster);
	free_action_set(effect, TRUE);
}

static void
free_action_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->resume(effect, state, manager, caster);
	free_action_set(effect, TRUE);
}

static void
free_action_constant_effect(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->constant_effect(effect);
	free_action_set(effect, TRUE);
}

static void
free_action_end(LfEffect *effect)
{
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->end(effect);
	free_action_set(effect, FALSE);
}

static void
free_action_class(LfEffectClass *klass)
{
	klass->start = free_action_start;
	klass->resume = free_action_resume;
	klass->constant_effect = free_action_constant_effect;
	klass->end = free_action_end;
	/* IsLikeKind (same key) and AddState (add the rounds): the defaults */
}

LF_EFFECTS_A_LEAF(LfFreeActionEffect, lf_free_action_effect, FREE_ACTION_EFFECT,
                  LF_TYPE_INCUMBENT_EFFECT, LfIncumbentEffect, free_action_class,
                  lf_effects_a_apply_row, row_free_action)

/* ------------------------------------------------------------------ */
/* HealEffect (DFU HealEffect.cs, abstract)                            */

/*
 * Every round heals the host's damage of one attribute by the magnitude
 * across its live effects (drains first among them); like DFU it does
 * not touch attribute loss from diseases.
 */

#define LF_TYPE_HEAL_EFFECT (lf_heal_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfHealEffect, lf_heal_effect, LF, HEAL_EFFECT, LfEffect)

struct _LfHealEffectClass {
	LfEffectClass parent_class;
};

typedef struct {
	gint stat;
} LfHealEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfHealEffect, lf_heal_effect, LF_TYPE_EFFECT)

static LfHealEffectPrivate *
heal_priv(LfHealEffect *self)
{
	return (LfHealEffectPrivate *)lf_heal_effect_get_instance_private(self);
}

static void
heal_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	gint stat;

	LF_EFFECT_CLASS(lf_heal_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	stat = heal_priv(LF_HEAL_EFFECT(effect))->stat;
	if (manager == NULL || stat < 0)
		return;
	lf_effect_manager_heal_attribute(manager, (LfAttribute)stat,
	                                 lf_effect_get_magnitude(effect));
}

static void
lf_heal_effect_class_init(LfHealEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = heal_magic_round;
}

static void
lf_heal_effect_init(LfHealEffect *self)
{
	heal_priv(self)->stat = -1;
}

static void
heal_init(
	LfEffect            *effect,
	const LfEffectsARow *row
){
	lf_effects_a_apply_row(effect, row);
	heal_priv(LF_HEAL_EFFECT(effect))->stat = row->stat;
}

LF_EFFECTS_A_LEAF(LfHealAgilityEffect, lf_heal_agility_effect, HEAL_AGILITY_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_agility)
LF_EFFECTS_A_LEAF(LfHealEnduranceEffect, lf_heal_endurance_effect, HEAL_ENDURANCE_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_endurance)
LF_EFFECTS_A_LEAF(LfHealIntelligenceEffect, lf_heal_intelligence_effect,
                  HEAL_INTELLIGENCE_EFFECT, LF_TYPE_HEAL_EFFECT, LfHealEffect,
                  leaf_class_plain, heal_init, row_heal_intelligence)
LF_EFFECTS_A_LEAF(LfHealLuckEffect, lf_heal_luck_effect, HEAL_LUCK_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_luck)
LF_EFFECTS_A_LEAF(LfHealPersonalityEffect, lf_heal_personality_effect,
                  HEAL_PERSONALITY_EFFECT, LF_TYPE_HEAL_EFFECT, LfHealEffect,
                  leaf_class_plain, heal_init, row_heal_personality)
LF_EFFECTS_A_LEAF(LfHealSpeedEffect, lf_heal_speed_effect, HEAL_SPEED_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_speed)
LF_EFFECTS_A_LEAF(LfHealStrengthEffect, lf_heal_strength_effect, HEAL_STRENGTH_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_strength)
LF_EFFECTS_A_LEAF(LfHealWillpowerEffect, lf_heal_willpower_effect, HEAL_WILLPOWER_EFFECT,
                  LF_TYPE_HEAL_EFFECT, LfHealEffect, leaf_class_plain, heal_init,
                  row_heal_willpower)

/* ------------------------------------------------------------------ */
/* Heal - Fatigue / Spell Points (DFU HealFatigue.cs,                  */
/* HealSpellPoints.cs)                                                 */

/* fatigue up by the magnitude in classic units (x 64) */
static void
heal_fatigue_magic_round(LfEffect *effect)
{
	LfEntity *host;

	plain_magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || lf_entity_is_dead(host))
		return;
	lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) +
	                      lf_effect_get_magnitude(effect) * LF_FORMULAS_FATIGUE_MULTIPLIER);
}

static void
heal_spell_points_magic_round(LfEffect *effect)
{
	LfEntity *host;

	plain_magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || lf_entity_is_dead(host))
		return;
	lf_entity_set_magicka(host, lf_entity_get_magicka(host) + lf_effect_get_magnitude(effect));
}

static void
heal_fatigue_class(LfEffectClass *klass)
{
	klass->magic_round = heal_fatigue_magic_round;
}

static void
heal_spell_points_class(LfEffectClass *klass)
{
	klass->magic_round = heal_spell_points_magic_round;
}

LF_EFFECTS_A_LEAF(LfHealFatigueEffect, lf_heal_fatigue_effect, HEAL_FATIGUE_EFFECT,
                  LF_TYPE_EFFECT, LfEffect, heal_fatigue_class, lf_effects_a_apply_row,
                  row_heal_fatigue)
LF_EFFECTS_A_LEAF(LfHealSpellPointsEffect, lf_heal_spell_points_effect,
                  HEAL_SPELL_POINTS_EFFECT, LF_TYPE_EFFECT, LfEffect, heal_spell_points_class,
                  lf_effects_a_apply_row, row_heal_spell_points)

/* ------------------------------------------------------------------ */
/* Heal - Health (DFU HealHealth)                                      */

#define LF_TYPE_HEAL_HEALTH_EFFECT (lf_heal_health_effect_get_type())
G_DECLARE_FINAL_TYPE(LfHealHealthEffect, lf_heal_health_effect, LF, HEAL_HEALTH_EFFECT, LfEffect)

struct _LfHealHealthEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfHealHealthEffect, lf_heal_health_effect, LF_TYPE_EFFECT)

/* every round: health up by the rolled magnitude, at most the maximum */
static void
heal_health_magic_round(LfEffect *effect)
{
	LfEntity *host;
	gint magnitude;

	LF_EFFECT_CLASS(lf_heal_health_effect_parent_class)->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || lf_entity_is_dead(host))
		return;
	magnitude = lf_effect_get_magnitude(effect);
	lf_entity_set_health(host, lf_entity_get_health(host) + magnitude);
}

static void
lf_heal_health_effect_class_init(LfHealHealthEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = heal_health_magic_round;
}

/* DFU SetProperties */
static void
lf_heal_health_effect_init(LfHealHealthEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECT_KEY_HEAL_HEALTH);
	props->classic_key = lf_magic_make_classic_key(10, 8, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Heal", "Health");
	props->spellmaker_text = 1548;
	props->spellbook_text = 1248;
	props->support_magnitude = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_RESTORATION;
	lf_effects_set_costs(&props->magnitude_costs, 20.0f, 28.0f);
}

/* ------------------------------------------------------------------ */
/* Regenerate (DFU Regenerate.cs)                                      */

/* the player hears "You are regenerating." when it lands */
static void
regenerate_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfEffectClass *base;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->start(effect, manager, caster);
	if (lf_effect_manager_is_player(manager))
		lf_effect_manager_post_message(manager, LF_EFFECTS_A_MSG_REGENERATING);
}

/* every round: health up by the magnitude */
static void
regenerate_magic_round(LfEffect *effect)
{
	LfEffectClass *base;
	LfEntity *host;

	base = (LfEffectClass *)g_type_class_peek(LF_TYPE_INCUMBENT_EFFECT);
	base->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || lf_entity_is_dead(host))
		return;
	lf_entity_set_health(host, lf_entity_get_health(host) + lf_effect_get_magnitude(effect));
}

/* DFU IsLikeKind: another Regenerate with the same settings */
static gboolean
regenerate_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return g_strcmp0(lf_effect_get_key(LF_EFFECT(self)), lf_effect_get_key(LF_EFFECT(other))) == 0 &&
	       lf_effect_settings_equal(lf_effect_get_settings(LF_EFFECT(self)),
	                                lf_effect_get_settings(LF_EFFECT(other)));
}

static void
regenerate_class(LfEffectClass *klass)
{
	klass->start = regenerate_start;
	klass->magic_round = regenerate_magic_round;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = regenerate_is_like_kind;
}

LF_EFFECTS_A_LEAF(LfRegenerateEffect, lf_regenerate_effect, REGENERATE_EFFECT,
                  LF_TYPE_INCUMBENT_EFFECT, LfIncumbentEffect, regenerate_class,
                  lf_effects_a_apply_row, row_regenerate)

/* ------------------------------------------------------------------ */
/* Spell Absorption (DFU SpellAbsorption.cs)                           */

/*
 * A marker incumbent: lf_effect_manager_assign_bundle() rolls its chance
 * (the custom chance function) against every Destruction effect the
 * host receives.  Same key and added rounds are the incumbent defaults.
 */
LF_EFFECTS_A_LEAF(LfSpellAbsorptionEffect, lf_spell_absorption_effect,
                  SPELL_ABSORPTION_EFFECT, LF_TYPE_INCUMBENT_EFFECT, LfIncumbentEffect,
                  leaf_class_plain, lf_effects_a_apply_row, row_spell_absorption)

/* ------------------------------------------------------------------ */
/* queries                                                             */

gint
lf_effects_a_restoration_get_stat(LfEffect *effect)
{
	if (LF_IS_FORTIFY_EFFECT(effect))
		return fortify_priv(LF_FORTIFY_EFFECT(effect))->stat;
	if (LF_IS_HEAL_EFFECT(effect))
		return heal_priv(LF_HEAL_EFFECT(effect))->stat;
	return -1;
}

/* ------------------------------------------------------------------ */

/* DFU's directory order (25 concrete classes) */
void
lf_effects_register_restoration(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, lf_cure_disease_effect_get_type());
	lf_effects_register_one(registry, lf_cure_paralyzation_effect_get_type());
	lf_effects_register_one(registry, lf_cure_poison_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_agility_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_endurance_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_intelligence_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_luck_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_personality_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_speed_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_strength_effect_get_type());
	lf_effects_register_one(registry, lf_fortify_willpower_effect_get_type());
	lf_effects_register_one(registry, lf_free_action_effect_get_type());
	lf_effects_register_one(registry, lf_heal_agility_effect_get_type());
	lf_effects_register_one(registry, lf_heal_endurance_effect_get_type());
	lf_effects_register_one(registry, lf_heal_fatigue_effect_get_type());
	lf_effects_register_one(registry, LF_TYPE_HEAL_HEALTH_EFFECT);
	lf_effects_register_one(registry, lf_heal_intelligence_effect_get_type());
	lf_effects_register_one(registry, lf_heal_luck_effect_get_type());
	lf_effects_register_one(registry, lf_heal_personality_effect_get_type());
	lf_effects_register_one(registry, lf_heal_speed_effect_get_type());
	lf_effects_register_one(registry, lf_heal_spell_points_effect_get_type());
	lf_effects_register_one(registry, lf_heal_strength_effect_get_type());
	lf_effects_register_one(registry, lf_heal_willpower_effect_get_type());
	lf_effects_register_one(registry, lf_regenerate_effect_get_type());
	lf_effects_register_one(registry, lf_spell_absorption_effect_get_type());
}
