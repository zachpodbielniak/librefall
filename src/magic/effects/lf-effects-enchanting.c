/*
 * lf-effects-enchanting.c - the Enchanting effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.2c (m5-effects-c) ports Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Enchanting (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): AbsorbsSpells, BadReactionsFrom,
 * BadRepWith, CastWhenHeld, CastWhenStrikes, CastWhenUsed, EnhancesSkill,
 * ExtraSpellPts, ExtraWeight, FeatherWeight, GoodRepWith, HealthLeech,
 * ImprovesTalents, IncreasedWeightAllowance, ItemDeteriorates, LowDamageVs,
 * PotentVs, RegensHealth, RepairsObjects, SoulBound, StrengthensArmor,
 * UserTakesDamage, VampiricEffect, WeakensArmor.
 * See docs/design/m5-contract.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

/* M5 contract stub: U5.2c implements it (registers nothing yet) */
void
lf_effects_register_enchanting(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
}
