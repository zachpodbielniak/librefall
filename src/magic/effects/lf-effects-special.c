/*
 * lf-effects-special.c - the special effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.2c (m5-effects-c) ports Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Special (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): AzurasStarEffect, LycanthropyEffect,
 * MaceOfMolagBalEffect, MasqueOfClavicusEffect, MehrunesRazorEffect,
 * OghmaInfiniumEffect, PassiveSpecialsEffect, RacialOverrideEffect,
 * RingOfNamiraEffect, SanguineRoseEffect, SkullOfCorruptionEffect,
 * VampirismEffect, WabbajackEffect, and the lycanthropy and vampirism
 * queries of lf-effects.h.  See docs/design/m5-contract.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

/* M5 contract stub: U5.2c implements it (registers nothing yet) */
void
lf_effects_register_special(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
}

/* M5 contract stub: U5.2c implements it */
LfLycanthropy
lf_effects_get_lycanthropy_type(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_LYCANTHROPY_NONE);

	return LF_LYCANTHROPY_NONE;
}

/* M5 contract stub: U5.2c implements it */
gboolean
lf_effects_is_transformed_lycanthrope(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return FALSE;
}

/* M5 contract stub: U5.2c implements it */
gboolean
lf_effects_end_vampirism(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return FALSE;
}

/* M5 contract stub: U5.2c implements it */
gboolean
lf_effects_end_lycanthropy(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return FALSE;
}
