/*
 * lf-dramatic-death.h - a killing blow that waits until the body stops
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.2). combat.dramatic-deaths. The behaviour is re-derived;
 * no mod code, number or texture is used. See docs/combat/death.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DRAMATIC_DEATH_H
#define LF_DRAMATIC_DEATH_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_dramatic_death_begin:
 * @self: the entity lf_entity_die() is about to kill
 * @killer: (nullable): who struck the blow
 *
 * With =combat.dramatic-deaths= on, an enemy that has an AI does not
 * die on the blow. The caller leaves it alive at 0 health. The killing
 * blow plays that enemy's bark (or the body-fall clip when it has no
 * bark), from the game's own set. A player, an enemy with no AI, and
 * the option off are not deferred.
 *
 * Returns: %TRUE when the caller must return without marking @self dead
 */
gboolean
lf_dramatic_death_begin(
	LfEntity *self,
	LfEntity *killer
);

/**
 * lf_dramatic_death_is_pending:
 * @self: an entity
 *
 * An enemy in the fall: 0 health, not dead, and either this blow
 * deferred it or =combat.dramatic-deaths= is on (a save taken during
 * the fall has no other mark). The in-memory mark is not saved.
 *
 * Returns: %TRUE while the corpse is still waiting
 */
gboolean
lf_dramatic_death_is_pending(LfEntity *self);

/**
 * lf_dramatic_death_ready:
 * @self: an entity
 * @body_stopped: %TRUE when knockback is spent and the body is on the
 *   ground with no vertical speed
 *
 * A pending fall whose option was turned off is ready at once, so a
 * living enemy at 0 health is not immortal. Otherwise it is ready only
 * once @body_stopped.
 *
 * Returns: %TRUE when lf_dramatic_death_commit() should run
 */
gboolean
lf_dramatic_death_ready(
	LfEntity *self,
	gboolean  body_stopped
);

/**
 * lf_dramatic_death_commit:
 * @self: an enemy whose fall has finished
 *
 * Runs the real lf_entity_die(), which builds the lootable corpse
 * through the session's existing death path. The killer stored at the
 * blow is passed on; a loaded fall has none.
 */
void
lf_dramatic_death_commit(LfEntity *self);

G_END_DECLS

#endif /* LF_DRAMATIC_DEATH_H */
