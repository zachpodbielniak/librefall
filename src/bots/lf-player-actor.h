/*
 * lf-player-actor.h - an actor that drives the session's own player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfPlayerActor is the same action layer for the
 * local player: walking through #LfAgent's walker (walk grid paths,
 * doors, stuck handling), fights with the player's own melee (ready,
 * face, swing), loot through the loot system, lines on the message
 * line.  A brain on it automates a single-player character: lf.bots
 * attach_player().  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_ACTOR_H
#define LF_PLAYER_ACTOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-actor.h"

G_BEGIN_DECLS

#define LF_TYPE_PLAYER_ACTOR (lf_player_actor_get_type())

G_DECLARE_FINAL_TYPE(LfPlayerActor, lf_player_actor, LF, PLAYER_ACTOR, GObject)

/**
 * lf_player_actor_new:
 * @session: the session whose player is driven (weak)
 *
 * Returns: (transfer full): the actor
 */
LfPlayerActor *
lf_player_actor_new(LfSession *session);

/**
 * lf_player_actor_get_swings:
 * @self: an #LfPlayerActor
 *
 * Returns: the melee swings started since the actor was made
 */
guint
lf_player_actor_get_swings(LfPlayerActor *self);

/**
 * lf_player_actor_get_rests:
 * @self: an #LfPlayerActor
 *
 * The gaps unit (G2): a brain resting the player starts the session's
 * rest until healed (lf_rest_start(), Daggerfall's rules deciding).
 *
 * Returns: the rests started since the actor was made
 */
guint
lf_player_actor_get_rests(LfPlayerActor *self);

/**
 * lf_player_actor_get_range:
 * @self: an #LfPlayerActor
 *
 * The gaps unit (G2): how far the driven player fights from: a bow's
 * range with a bow in hand, a spell's with an offensive spell at range
 * it may cast, 0 in melee.  Beyond the swing the actor shoots or casts
 * at the engaged foe it sees.
 *
 * Returns: the range in metres, 0 for melee only
 */
gfloat
lf_player_actor_get_range(LfPlayerActor *self);

/**
 * lf_player_actor_get_shots:
 * @self: an #LfPlayerActor
 *
 * Returns: the arrows loosed since the actor was made
 */
guint
lf_player_actor_get_shots(LfPlayerActor *self);

/**
 * lf_player_actor_get_casts:
 * @self: an #LfPlayerActor
 *
 * Returns: the spells cast at foes since the actor was made
 */
guint
lf_player_actor_get_casts(LfPlayerActor *self);

G_END_DECLS

#endif /* LF_PLAYER_ACTOR_H */
