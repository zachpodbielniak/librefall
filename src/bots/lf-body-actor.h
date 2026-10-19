/*
 * lf-body-actor.h - an actor that drives a companion body
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfBodyActor makes an #LfEnemy (a class body: knight,
 * healer, archer, ...) a player-capable body a brain drives: its
 * #LfEnemyAi is commanded (lf_enemy_ai_set_commanded()), it joins the
 * player's side (%LF_MOBILE_TEAM_PLAYER_ALLY, not hostile), it is kept
 * out of the space records (lf_entity_set_saved()) and walks, fights
 * and aims as the brain says, with the enemy's own motor, attack rolls,
 * bows and spells.  What it takes from piles goes to the player (the
 * local party's leader).  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BODY_ACTOR_H
#define LF_BODY_ACTOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-actor.h"

G_BEGIN_DECLS

#define LF_TYPE_BODY_ACTOR (lf_body_actor_get_type())

G_DECLARE_FINAL_TYPE(LfBodyActor, lf_body_actor, LF, BODY_ACTOR, GObject)

/**
 * lf_body_actor_new:
 * @session: (nullable): the session (loot, messages; weak)
 * @body: the enemy to drive (referenced)
 * @name: (nullable): its name, %NULL keeps the body's
 *
 * Commands @body's AI, puts it on the player's side and out of the
 * space records.
 *
 * Returns: (transfer full): the actor
 */
LfBodyActor *
lf_body_actor_new(
	LfSession   *session,
	LfEnemy     *body,
	const gchar *name
);

/**
 * lf_body_actor_get_body:
 * @self: an #LfBodyActor
 *
 * Returns: (transfer none): the enemy driven
 */
LfEnemy *
lf_body_actor_get_body(LfBodyActor *self);

/**
 * lf_body_actor_set_body:
 * @self: an #LfBodyActor
 * @body: the new body (referenced; commanded and allied as by
 *   lf_body_actor_new())
 *
 * A companion that followed the player into another space gets a new
 * body there (#LfBots copies its health and spell points); the old one
 * is released.
 */
void
lf_body_actor_set_body(
	LfBodyActor *self,
	LfEnemy     *body
);

/**
 * lf_body_actor_release:
 * @self: an #LfBodyActor
 *
 * Hands the body back to its AI (no longer commanded, no walk); it
 * stays on the player's side.
 */
void
lf_body_actor_release(LfBodyActor *self);

/**
 * lf_body_actor_get_upgrades:
 * @self: an #LfBodyActor
 *
 * The gaps unit (G2): a piece the brain loots that beats what the body
 * wears in its slot (more armour points, a weapon of a better material
 * or value; no bow for a melee body, nothing cursed) is put on by the
 * body instead of going to the player.
 *
 * Returns: the pieces it put on so far
 */
guint
lf_body_actor_get_upgrades(LfBodyActor *self);

G_END_DECLS

#endif /* LF_BODY_ACTOR_H */
