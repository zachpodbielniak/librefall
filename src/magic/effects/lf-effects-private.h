/*
 * lf-effects-private.h - helpers shared by the effect files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The M5 contract's helpers for
 * src/magic/effects/lf-effects-*.c; each effect unit may add its own
 * private header next to its file.
 */

#ifndef LF_EFFECTS_PRIVATE_H
#define LF_EFFECTS_PRIVATE_H

#include "librefall.h"
#include "magic/lf-magic-private.h"

G_BEGIN_DECLS

/*
 * lf_effects_register_one:
 * Registers @type as a built-in effect; a failure is a programming
 * error of the effect file (g_critical() with the reason).
 */
G_GNUC_INTERNAL void
lf_effects_register_one(
	LfEffectRegistry *registry,
	GType             type
);

/*
 * lf_effects_set_costs:
 * DFU MakeEffectCosts for one component of @props (@costs is
 * &props->duration_costs, &props->chance_costs or &props->magnitude_costs).
 */
G_GNUC_INTERNAL void
lf_effects_set_costs(
	LfEffectCosts *costs,
	gfloat         cost_a,
	gfloat         cost_b
);

G_END_DECLS

#endif /* LF_EFFECTS_PRIVATE_H */
