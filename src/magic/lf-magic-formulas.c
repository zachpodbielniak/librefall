/*
 * lf-magic-formulas.c - spell costs, caster level, saving throws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's FormulaHelper.cs (CalculateCasterLevel,
 * CalculateTotalEffectCosts, CalculateEffectCosts,
 * ApplyTargetCostMultiplier, GetEffectComponentCosts, SavingThrow,
 * ModifyEffectAmount, GetEffectFlags, GetElementType,
 * GetResistanceModifier), BaseEntityEffect.MakeClassicKey,
 * EntityEffectManager.GetEffectCastingCost / GetCastSoundID and
 * EntityEffectBroker's classic index conversions (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * DFU's Mathf.Floor of positive integer divisions is C's integer division
 * here; trunc() of floats is a (gint) cast.
 */

#include "librefall.h"

#include <string.h>
#include "magic/lf-magic-private.h"

/* --- classic keys and indices --- */

gint
lf_magic_make_classic_key(
	guint group,
	guint subgroup,
	guint family
){
	return (gint)(((family & 0xffu) << 16) + ((group & 0xffu) << 8) + (subgroup & 0xffu));
}

void
lf_magic_reverse_classic_key(
	gint   key,
	guint *group,
	guint *subgroup,
	guint *family
){
	if (family != NULL)
		*family = ((guint)key >> 16) & 0xffu;
	if (group != NULL)
		*group = ((guint)key >> 8) & 0xffu;
	if (subgroup != NULL)
		*subgroup = (guint)key & 0xffu;
}

gboolean
lf_effect_target_from_classic(
	gint            index,
	LfEffectTarget *out_target
){
	static const LfEffectTarget targets[] = {
		LF_EFFECT_TARGET_CASTER, LF_EFFECT_TARGET_TOUCH, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
		LF_EFFECT_TARGET_AREA_AROUND_CASTER, LF_EFFECT_TARGET_AREA_AT_RANGE
	};

	g_return_val_if_fail(out_target != NULL, FALSE);

	if (index < 0 || index >= (gint)G_N_ELEMENTS(targets))
		return FALSE;
	*out_target = targets[index];
	return TRUE;
}

gboolean
lf_effect_element_from_classic(
	gint             index,
	LfEffectElement *out_element
){
	static const LfEffectElement elements[] = {
		LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_ELEMENT_COLD, LF_EFFECT_ELEMENT_POISON,
		LF_EFFECT_ELEMENT_SHOCK, LF_EFFECT_ELEMENT_MAGIC
	};

	g_return_val_if_fail(out_element != NULL, FALSE);

	if (index < 0 || index >= (gint)G_N_ELEMENTS(elements))
		return FALSE;
	*out_element = elements[index];
	return TRUE;
}

/* --- caster level and costs --- */

gint
lf_magic_caster_level(
	LfEntity *caster,
	LfEffect *effect
){
	(void)effect;
	return caster != NULL ? MAX(lf_entity_get_level(caster), 1) : 1;
}

gint
lf_magic_component_cost(
	const LfEffectCosts *costs,
	gint                 starting,
	gint                 increase,
	gint                 per_level
){
	gfloat cost;

	g_return_val_if_fail(costs != NULL, 0);

	cost = costs->offset_gold + costs->cost_a * (gfloat)starting +
	       costs->cost_b * (gfloat)(increase / MAX(per_level, 1));
	return (gint)cost;
}

/* the live skill of the effect's school, 0 without skill or caster */
static gint
school_skill(
	const LfEffectProperties *props,
	LfEntity                 *caster
){
	if (caster == NULL || props->magic_skill < 0 || props->magic_skill >= LF_SKILL_COUNT)
		return 0;
	return lf_entity_get_skill(caster, props->magic_skill);
}

void
lf_magic_effect_costs(
	const LfEffectProperties *props,
	const LfEffectSettings   *settings,
	LfEntity                 *caster,
	gint                     *out_gold,
	gint                     *out_spell_points
){
	gboolean active;
	gint skill;
	gint gold;

	g_return_if_fail(props != NULL);
	g_return_if_fail(settings != NULL);

	skill = school_skill(props, caster);
	active = FALSE;
	gold = 0;

	if (props->support_duration) {
		active = TRUE;
		gold += lf_magic_component_cost(&props->duration_costs, settings->duration_base,
		                                settings->duration_plus, settings->duration_per_level);
	}
	if (props->support_chance) {
		active = TRUE;
		gold += lf_magic_component_cost(&props->chance_costs, settings->chance_base,
		                                settings->chance_plus, settings->chance_per_level);
	}
	if (props->support_magnitude) {
		gint base;
		gint plus;

		active = TRUE;
		base = (settings->magnitude_base_max + settings->magnitude_base_min) / 2;
		plus = (settings->magnitude_plus_max + settings->magnitude_plus_min) / 2;
		gold += lf_magic_component_cost(&props->magnitude_costs, base, plus,
		                                settings->magnitude_per_level);
	}

	/* no active component (Teleport): DFU's fudge cost */
	if (!active) {
		LfEffectCosts fudge;

		lf_effect_costs_make(&fudge, 60.0f, 100.0f, 160.0f);
		gold += lf_magic_component_cost(&fudge, 1, 1, 1);
	}

	if (out_gold != NULL)
		*out_gold = gold;
	if (out_spell_points != NULL)
		*out_spell_points = gold * (110 - skill) / 400;
}

gint
lf_magic_apply_target_cost_multiplier(
	gint           cost,
	LfEffectTarget target
){
	switch (target) {
	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
		return (gint)((gfloat)cost * 1.5f);
	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		return (gint)((gfloat)cost * 2.0f);
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
		return (gint)((gfloat)cost * 2.5f);
	case LF_EFFECT_TARGET_NONE:
	case LF_EFFECT_TARGET_CASTER:
	case LF_EFFECT_TARGET_TOUCH:
	default:
		return cost;
	}
}

void
lf_magic_total_costs(
	LfEffectRegistry             *registry,
	const LfEffectBundleSettings *settings,
	LfEntity                     *caster,
	gint                         *out_gold,
	gint                         *out_spell_points
){
	gint school_points[LF_SKILL_COUNT];
	LfHookEvent *event;
	gint school;
	gint gold;
	gint spell_points;
	guint i;

	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
	g_return_if_fail(settings != NULL);

	gold = 0;
	spell_points = 0;
	memset(school_points, 0, sizeof(school_points));
	for (i = 0; i < settings->effects->len; i++) {
		const LfEffectEntry *entry;
		LfEffect *template;
		gint g;
		gint sp;

		entry = (const LfEffectEntry *)g_ptr_array_index(settings->effects, i);
		if (entry->key == NULL || entry->key[0] == '\0')
			continue;
		template = lf_effect_registry_get_template(registry, entry->key);
		if (template == NULL)
			continue;
		lf_magic_effect_costs(lf_effect_get_properties(template), &entry->settings, caster,
		                      &g, &sp);
		gold += g;
		spell_points += sp;
		/* M11 (U11.4): which school the points come from */
		if (lf_effect_get_properties(template)->magic_skill >= 0 &&
		    lf_effect_get_properties(template)->magic_skill < LF_SKILL_COUNT)
			school_points[lf_effect_get_properties(template)->magic_skill] += MAX(sp, 0);
	}

	gold = lf_magic_apply_target_cost_multiplier(gold, settings->target);
	spell_points = lf_magic_apply_target_cost_multiplier(spell_points, settings->target);

	/* M11 (U11.4): specialisations, master perks, signature spells and
	 * mods may change the caster's cost; "school" is the school most of
	 * the points come from and "share" its part of them */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_SPELL_COST);
	if (event != NULL) {
		gint total;

		school = -1;
		total = 0;
		for (i = 0; i < LF_SKILL_COUNT; i++) {
			total += school_points[i];
			if (school_points[i] > 0 && (school < 0 || school_points[i] > school_points[school]))
				school = (gint)i;
		}
		if (caster != NULL)
			lf_hook_event_set_object(event, "caster", G_OBJECT(caster));
		lf_hook_event_set_boolean(event, "player", caster != NULL && LF_IS_PLAYER(caster));
		lf_hook_event_set_string(event, "spell", settings->name != NULL ? settings->name : "");
		lf_hook_event_set_string(event, "school", school >= 0
		                         ? lf_enum_to_nick(LF_TYPE_SKILL, school) : "none");
		lf_hook_event_set_double(event, "share", school >= 0 && total > 0
		                         ? (gdouble)school_points[school] / (gdouble)total : 0.0);
		lf_hook_event_set_int(event, "gold", gold);
		/* finish once: it consumes the event (MAX() would evaluate twice) */
		spell_points = lf_formula_hooks_finish_int(event, spell_points);
		spell_points = MAX(spell_points, 0);
	}
	if (settings->minimum_casting_cost)
		spell_points = LF_EFFECT_MANAGER_MIN_CAST_COST;
	if (spell_points < LF_EFFECT_MANAGER_MIN_CAST_COST)
		spell_points = LF_EFFECT_MANAGER_MIN_CAST_COST;

	if (out_gold != NULL)
		*out_gold = gold;
	if (out_spell_points != NULL)
		*out_spell_points = spell_points;
}

gint
lf_magic_effect_casting_cost(
	LfEffect       *effect,
	LfEffectTarget  target,
	LfEntity       *caster
){
	gint spell_points;

	g_return_val_if_fail(LF_IS_EFFECT(effect), LF_EFFECT_MANAGER_MIN_CAST_COST);

	lf_magic_effect_costs(lf_effect_get_properties(effect), lf_effect_get_settings(effect),
	                      caster, NULL, &spell_points);
	spell_points = lf_magic_apply_target_cost_multiplier(spell_points, target);
	return MAX(spell_points, LF_EFFECT_MANAGER_MIN_CAST_COST);
}

/* --- effect flags and elements --- */

guint
lf_magic_effect_flags(LfEffect *effect)
{
	LfLiveBundle *bundle;
	guint flags;

	g_return_val_if_fail(LF_IS_EFFECT(effect), 0);

	bundle = lf_effect_get_bundle(effect);
	if (bundle == NULL)
		return 0;
	flags = 0;
	if (g_strcmp0(lf_effect_get_key(effect), LF_EFFECT_KEY_PARALYZE) == 0)
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_PARALYSIS);
	if (lf_live_bundle_get_bundle_type(bundle) == LF_BUNDLE_TYPE_DISEASE)
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE);
	switch (lf_live_bundle_get_element(bundle)) {
	case LF_EFFECT_ELEMENT_FIRE:
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FIRE);
		break;
	case LF_EFFECT_ELEMENT_COLD:
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FROST);
		break;
	case LF_EFFECT_ELEMENT_POISON:
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON);
		break;
	case LF_EFFECT_ELEMENT_SHOCK:
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_SHOCK);
		break;
	case LF_EFFECT_ELEMENT_MAGIC:
		flags |= LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC);
		break;
	case LF_EFFECT_ELEMENT_NONE:
	default:
		break;
	}
	return flags;
}

gint
lf_magic_effect_resist_element(LfEffect *effect)
{
	LfLiveBundle *bundle;

	g_return_val_if_fail(LF_IS_EFFECT(effect), -1);

	if (lf_effect_get_properties(effect)->allowed_elements == LF_EFFECT_ELEMENT_MAGIC)
		return LF_RESIST_ELEMENT_MAGIC;
	bundle = lf_effect_get_bundle(effect);
	if (bundle == NULL)
		return -1;
	switch (lf_live_bundle_get_element(bundle)) {
	case LF_EFFECT_ELEMENT_FIRE:
		return LF_RESIST_ELEMENT_FIRE;
	case LF_EFFECT_ELEMENT_COLD:
		return LF_RESIST_ELEMENT_FROST;
	case LF_EFFECT_ELEMENT_POISON:
		return LF_RESIST_ELEMENT_DISEASE_OR_POISON;
	case LF_EFFECT_ELEMENT_SHOCK:
		return LF_RESIST_ELEMENT_SHOCK;
	case LF_EFFECT_ELEMENT_MAGIC:
		return LF_RESIST_ELEMENT_MAGIC;
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return -1;
	}
}

/* the entity's live resistance of @element (its effect manager's sum) */
static gint
live_resistance(
	LfEntity        *target,
	LfResistElement  element
){
	return lf_effect_manager_get_resistance_mod(lf_entity_get_effects(target), element);
}

gint
lf_magic_resistance_modifier(
	guint     effect_flags,
	LfEntity *target
){
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	if ((effect_flags & (LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE) |
	                     LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON))) != 0)
		return live_resistance(target, LF_RESIST_ELEMENT_DISEASE_OR_POISON);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FIRE)) != 0)
		return live_resistance(target, LF_RESIST_ELEMENT_FIRE);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FROST)) != 0)
		return live_resistance(target, LF_RESIST_ELEMENT_FROST);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_SHOCK)) != 0)
		return live_resistance(target, LF_RESIST_ELEMENT_SHOCK);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC)) != 0)
		return live_resistance(target, LF_RESIST_ELEMENT_MAGIC);
	return 0;
}

/*
 * spell_has_flags:
 * DFU SpellHasFlags: a race flag set applies to the element (or, for
 * disease and poison, to the matching effect flag); paralysis applies
 * whenever the effect paralyzes.
 */
static gboolean
spell_has_flags(
	gint  element,
	guint check_flags,
	guint effect_flags
){
	guint disease_poison;

	disease_poison = LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE) |
	                 LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON);
	if (element == LF_RESIST_ELEMENT_FIRE &&
	    (check_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FIRE)) != 0)
		return TRUE;
	if (element == LF_RESIST_ELEMENT_FROST &&
	    (check_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FROST)) != 0)
		return TRUE;
	if (element == LF_RESIST_ELEMENT_DISEASE_OR_POISON &&
	    (check_flags & effect_flags & disease_poison) != 0)
		return TRUE;
	if (element == LF_RESIST_ELEMENT_SHOCK &&
	    (check_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_SHOCK)) != 0)
		return TRUE;
	if (element == LF_RESIST_ELEMENT_MAGIC &&
	    (check_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC)) != 0)
		return TRUE;
	return (effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_PARALYSIS)) != 0 &&
	       (check_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_PARALYSIS)) != 0;
}

/*
 * player_modifier:
 * What the player's race and biography add to the saving throw, as a
 * change of DFU's starting 50: resistance +30, immunity sets 100, low
 * tolerance -25, critical weakness -50 (in that order), then the
 * biography's magic, poison and disease modifiers of the effect's kinds.
 */
static gint
player_modifier(
	LfPlayer *player,
	gint      element,
	guint     effect_flags
){
	g_autoptr(LfRaceTemplate) race = NULL;
	gint saving_throw;
	gint biography;

	saving_throw = 50;
	race = lf_race_template_lookup(lf_tables_get_default(), lf_player_get_race(player), NULL);
	if (race != NULL) {
		if (spell_has_flags(element, race->resistance_flags, effect_flags))
			saving_throw += 30;
		if (spell_has_flags(element, race->immunity_flags, effect_flags))
			saving_throw = 100;
		if (spell_has_flags(element, race->low_tolerance_flags, effect_flags))
			saving_throw -= 25;
		if (spell_has_flags(element, race->critical_weakness_flags, effect_flags))
			saving_throw -= 50;
	}

	biography = 0;
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC)) != 0)
		biography += lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON)) != 0)
		biography += lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_POISON);
	if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE)) != 0)
		biography += lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE);
	return saving_throw - 50 + biography;
}

/*
 * lf_magic_saving_throw:
 * DFU SavingThrow.  The career part is lf_formulas_saving_throw_chance()
 * (tolerances, Willpower, the 5 .. 95 clamp, 100 for perfect immunity);
 * race and biography arrive through its modifier, which reproduces DFU's
 * order exactly because every step is a sum before the >= 100 test.
 */
gint
lf_magic_saving_throw(
	gint      element,
	guint     effect_flags,
	LfEntity *target,
	gint      modifier,
	LfRandom *random
){
	gint saving_throw;
	gint percent;
	gint roll;

	g_return_val_if_fail(LF_IS_ENTITY(target), 100);
	g_return_val_if_fail(LF_IS_RANDOM(random), 100);

	/* resistances granted by magical effects first */
	if (element >= 0 && element < LF_RESIST_ELEMENT_COUNT) {
		LfEffectManager *manager;

		manager = lf_entity_get_effects(target);
		if (lf_effect_manager_is_resisting(manager, (LfResistElement)element) &&
		    lf_random_success_roll(random,
		                           lf_effect_manager_get_resistance_chance(manager,
		                                                                   (LfResistElement)element)))
			return 0;
	}

	if (LF_IS_PLAYER(target))
		modifier += player_modifier(LF_PLAYER(target), element, effect_flags);

	saving_throw = lf_formulas_saving_throw_chance(target, effect_flags, modifier);
	if (saving_throw >= 100)
		return 0;

	percent = 100;
	roll = lf_random_dice100(random);
	if (roll <= saving_throw) {
		if (saving_throw - 20 <= roll)
			percent = 100 - 5 * (saving_throw - roll);
		else
			percent = 0;
	}
	return CLAMP(percent, 0, 100);
}

gint
lf_magic_effect_saving_throw(
	LfEffect *effect,
	LfEntity *target,
	LfRandom *random
){
	guint flags;

	g_return_val_if_fail(LF_IS_EFFECT(effect), 100);
	g_return_val_if_fail(LF_IS_ENTITY(target), 100);
	g_return_val_if_fail(LF_IS_RANDOM(random), 100);

	if (lf_effect_get_bundle(effect) == NULL)
		return 100;
	flags = lf_magic_effect_flags(effect);
	return lf_magic_saving_throw(lf_magic_effect_resist_element(effect), flags, target,
	                             lf_magic_resistance_modifier(flags, target), random);
}

gint
lf_magic_modify_effect_amount(
	LfEffect *effect,
	LfEntity *target,
	gint      amount,
	LfRandom *random
){
	gfloat percent;

	g_return_val_if_fail(LF_IS_EFFECT(effect), amount);

	if (lf_effect_get_bundle(effect) == NULL)
		return amount;
	percent = (gfloat)lf_magic_effect_saving_throw(effect, target, random) / 100.0f;
	return (gint)((gfloat)amount * percent);
}

gint
lf_magic_cast_sound(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_COLD:
		return 353;
	case LF_EFFECT_ELEMENT_FIRE:
		return 352;
	case LF_EFFECT_ELEMENT_POISON:
		return 350;
	case LF_EFFECT_ELEMENT_SHOCK:
		return 351;
	case LF_EFFECT_ELEMENT_MAGIC:
		return LF_MAGIC_CAST_SOUND_MAGIC;
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return -1;
	}
}
