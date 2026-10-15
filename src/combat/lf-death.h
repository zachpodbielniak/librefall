/*
 * lf-death.h - what happens when an entity dies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.5 (combat).  Ports Daggerfall
 * Unity's EnemyDeath and PlayerDeath (MIT).  See docs/combat/death.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DEATH_H
#define LF_DEATH_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_DEATH_PLAYER_FADE_SECONDS:
 *
 * How long the player's view falls and fades before the death screen
 * (DFU PlayerDeath `FallTime` + fade).
 */
#define LF_DEATH_PLAYER_FADE_SECONDS (2.0)

/**
 * lf_death_handle:
 * @session: the session
 * @entity: an entity that just died
 * @killer: (nullable): who killed it
 *
 * Called by the session for every #LfEntity::died (the wiring is the
 * session's):
 *
 * - an enemy: the billboard switches to the corpse
 *   (lf_mobile_billboard_set_corpse()), its corpse container is created
 *   (lf_loot_system_add_corpse()), the death sound plays; a corpse
 *   blocks nothing;
 * - the player: %LF_HOOK_PLAYER_DIED ("killer-load-id", "killer-name",
 *   "x", "y", "z"; subject: the player).  After this function returns
 *   the session marks the player dead and emits #LfSession::player-died,
 *   which the presentation answers with the death fade and screen
 *   (headless runs: scripts read lf_session_is_player_dead()).
 */
void
lf_death_handle(
	LfSession *session,
	LfEntity  *entity,
	LfEntity  *killer
);

G_END_DECLS

#endif /* LF_DEATH_H */
