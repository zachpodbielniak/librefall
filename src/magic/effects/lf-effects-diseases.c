/*
 * lf-effects-diseases.c - the Diseases effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.2c (m5-effects-c) ports Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Diseases (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): DiseaseEffect and the 17 classic diseases,
 * LycanthropyInfection, VampirismInfection, WereboarInfection,
 * WerewolfInfection.
 * See docs/design/m5-contract.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

/* M5 contract stub: U5.2c implements it (registers nothing yet) */
void
lf_effects_register_diseases(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
}

/* M5 contract stub: U5.2c implements it */
void
lf_effects_attach(LfSession *session)
{
	g_return_if_fail(LF_IS_SESSION(session));
}
