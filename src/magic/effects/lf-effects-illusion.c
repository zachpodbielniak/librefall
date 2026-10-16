/*
 * lf-effects-illusion.c - the Illusion effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.2b (m5-effects-b) ports Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Illusion (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): ChameleonNormal/True, ConcealmentEffect,
 * InvisibilityNormal/True, LightNormal, MageLight, MorphSelf,
 * ShadowNormal/True.
 * See docs/design/m5-contract.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

/* M5 contract stub: U5.2b implements it (registers nothing yet) */
void
lf_effects_register_illusion(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
}
