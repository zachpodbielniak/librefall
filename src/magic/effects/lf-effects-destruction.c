/*
 * lf-effects-destruction.c - the Destruction effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports of Daggerfall Unity's Game/MagicAndEffects/Effects/Destruction
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * The M5 contract (U5.0) implements DamageHealth as the framework's
 * reference effect; U5.2a (m5-effects-a) adds the rest of the directory:
 * ContinuousDamageFatigue / Health / SpellPoints, DamageFatigue,
 * DamageSpellPoints, Disintegrate, DrainEffect and the eight drains,
 * TransferEffect and the ten transfers, VampiricFortifyEffect.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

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

void
lf_effects_register_destruction(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, LF_TYPE_DAMAGE_HEALTH_EFFECT);
}
