/*
 * lf-effects.c - registration of the built-in effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0).  The order follows Daggerfall Unity's effect
 * directories; within a school each file registers in its own order.
 * The school files belong to the effect units (see lf-effects.h).
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

void
lf_effects_register_one(
	LfEffectRegistry *registry,
	GType             type
){
	g_autoptr(GError) error = NULL;

	if (!lf_effect_registry_register_type(registry, type, "builtin", FALSE, &error))
		g_critical("magic: built-in effect %s: %s", g_type_name(type), error->message);
}

void
lf_effects_set_costs(
	LfEffectCosts *costs,
	gfloat         cost_a,
	gfloat         cost_b
){
	lf_effect_costs_make(costs, cost_a, cost_b, 0.0f);
}

void
lf_effects_register_builtin(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_destruction(registry);
	lf_effects_register_restoration(registry);
	lf_effects_register_alteration(registry);
	lf_effects_register_illusion(registry);
	lf_effects_register_mysticism(registry);
	lf_effects_register_thaumaturgy(registry);
	lf_effects_register_enchanting(registry);
	lf_effects_register_special(registry);
	lf_effects_register_diseases(registry);
	lf_effects_register_poisons(registry);
}
