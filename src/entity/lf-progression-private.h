/*
 * lf-progression-private.h - helpers shared by progression and rest
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  #LfRest and #LfProgression share
 * the "enemies nearby" test (Daggerfall Unity's GameManager
 * .AreEnemiesNearby), the gated skill check a rest runs when it ends
 * (PlayerEntity.RaiseSkills from the rest window) and the context the
 * recovery formulas need (day or night, inside or outside), which
 * lf_progression_recover() cannot take as arguments.
 */

#ifndef LF_PROGRESSION_PRIVATE_H
#define LF_PROGRESSION_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_progression_enemy_near:
 * Whether a living, hostile enemy of the session's entity manager is
 * within @range metres of the player's feet (3D distance).  FALSE
 * without a player or an entity manager.
 */
G_GNUC_INTERNAL gboolean
lf_progression_enemy_near(
	LfSession *session,
	gdouble    range
);

/*
 * lf_progression_set_session_private:
 * Remembers @session (weak pointer) for the recovery context and the
 * exhaustion rules; lf_progression_step() sets it too.
 */
G_GNUC_INTERNAL void
lf_progression_set_session_private(
	LfProgression *self,
	LfSession     *session
);

/*
 * lf_progression_rest_check_private:
 * The skill check a finished rest runs: Daggerfall Unity's RaiseSkills,
 * which only checks when more than LF_PROGRESSION_SKILL_CHECK_MINUTES
 * passed since the last check; level ups the immediate M3 advancement
 * made are always turned into bonus points.  Returns TRUE when the
 * player gained a level since the last look.
 */
G_GNUC_INTERNAL gboolean
lf_progression_rest_check_private(
	LfProgression *self,
	LfSession     *session
);

G_END_DECLS

#endif /* LF_PROGRESSION_PRIVATE_H */
