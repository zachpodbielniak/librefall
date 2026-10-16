/*
 * lf-effects-special-private.h - lane additions to the Special effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  M9 lane special (U9.3): accessors
 * the vampirism and lycanthropy gameplay (src/magic/special/lf-curses.c)
 * needs on the curse effects of lf-effects-special.c, beside the U5.2c
 * ones of lf-effects-c-private.h.
 */

#ifndef LF_EFFECTS_SPECIAL_PRIVATE_H
#define LF_EFFECTS_SPECIAL_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_effects_c_set_vampire_clan:
 * Sets the clan (DFU VampireClans, faction ids 150 .. 158) of the host's
 * vampirism; the advantages follow at the next magic round.  FALSE when
 * the host is no vampire.
 */
gboolean
lf_effects_c_set_vampire_clan(
	LfEffectManager *manager,
	gint             clan
);

/*
 * lf_effects_c_vampire_started_quest:
 * DFU hasStartedInitialVampireQuest of the host's vampirism (FALSE
 * without one).
 */
gboolean
lf_effects_c_vampire_started_quest(LfEffectManager *manager);

/* sets it; nothing without vampirism */
void
lf_effects_c_vampire_set_started_quest(
	LfEffectManager *manager,
	gboolean         started
);

/*
 * lf_effects_c_vampire_last_fed:
 * The classic minute the host's vampirism last fed (0 without one).
 */
guint32
lf_effects_c_vampire_last_fed(LfEffectManager *manager);

/*
 * lf_effects_c_lycanthrope_last_kill:
 * The classic minute the host's lycanthropy last killed an innocent (0
 * without one).
 */
guint32
lf_effects_c_lycanthrope_last_kill(LfEffectManager *manager);

G_END_DECLS

#endif /* LF_EFFECTS_SPECIAL_PRIVATE_H */
