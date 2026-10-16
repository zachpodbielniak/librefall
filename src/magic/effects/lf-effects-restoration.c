/*
 * lf-effects-restoration.c - the Restoration effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports of Daggerfall Unity's Game/MagicAndEffects/Effects/Restoration
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * The M5 contract (U5.0) implements HealHealth as the framework's
 * reference effect (its potion recipes come from the recipes table,
 * lf_potion_register_recipes()); U5.2a (m5-effects-a) adds the rest of
 * the directory: CureDisease, CureParalyzation, CurePoison, FortifyEffect
 * and the eight fortifies, FreeAction, HealEffect and the eight attribute
 * heals, HealFatigue, HealSpellPoints, Regenerate, SpellAbsorption.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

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

void
lf_effects_register_restoration(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, LF_TYPE_HEAL_HEALTH_EFFECT);
}
