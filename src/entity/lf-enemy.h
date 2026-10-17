/*
 * lf-enemy.h - a monster or humanoid enemy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports Daggerfall
 * Unity's EnemyEntity setup (MIT): health from the definition or the
 * class formula, level scaling of humanoids, skills, armor.  See
 * docs/entity/enemies.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_H
#define LF_ENEMY_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"
#include "entity/lf-enemy-catalog.h"

G_BEGIN_DECLS

#define LF_TYPE_ENEMY (lf_enemy_get_type())

G_DECLARE_FINAL_TYPE(LfEnemy, lf_enemy, LF, ENEMY, LfEntity)

/**
 * LfEnemy:
 *
 * An enemy #LfEntity (kind %LF_ENTITY_KIND_MONSTER or
 * %LF_ENTITY_KIND_CLASS) built from an #LfMobileEnemy definition.  It
 * owns its #LfEnemyAi (senses, motor, attacks) and its
 * #LfMobileBillboard (animation state).  After death it stays in the
 * #LfEntityManager as a corpse: the billboard shows the corpse texture
 * and #LfLootSystem holds its loot container.
 */

/**
 * lf_enemy_new:
 * @catalog: the enemy definitions
 * @mobile_id: which enemy
 * @gender: a gender; unspecified picks one for humanoids
 * @player_level: the player's level (humanoids scale with it, as DFU's
 *   `EnemyEntity.SetEnemyCareer`)
 * @random: the random source (health, gender, level variance)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the enemy, or %NULL with
 *   %LF_ERROR_NOT_FOUND for an unknown mobile id
 */
LfEnemy *
lf_enemy_new(
	LfEnemyCatalog  *catalog,
	gint             mobile_id,
	LfMobileGender   gender,
	gint             player_level,
	LfRandom        *random,
	GError         **error
);

/**
 * lf_enemy_get_mobile_id:
 * @self: an #LfEnemy
 *
 * Returns: the mobile id
 */
gint
lf_enemy_get_mobile_id(LfEnemy *self);

/**
 * lf_enemy_get_definition:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its definition
 */
const LfMobileEnemy *
lf_enemy_get_definition(LfEnemy *self);

/**
 * lf_enemy_get_ai:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its AI
 */
LfEnemyAi *
lf_enemy_get_ai(LfEnemy *self);

/**
 * lf_enemy_get_billboard:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its animation state
 */
LfMobileBillboard *
lf_enemy_get_billboard(LfEnemy *self);

/**
 * lf_enemy_is_hostile:
 * @self: an #LfEnemy
 *
 * Returns: %TRUE when it attacks the player on sight
 */
gboolean
lf_enemy_is_hostile(LfEnemy *self);

/**
 * lf_enemy_set_hostile:
 * @self: an #LfEnemy
 * @hostile: hostility (a passive enemy turns hostile when hit)
 */
void
lf_enemy_set_hostile(
	LfEnemy  *self,
	gboolean  hostile
);

/**
 * lf_enemy_is_defender:
 * @self: an #LfEnemy
 *
 * A town watch defender (#LfTownWatch, ai.town-watch): a city watch
 * guard friendly to the player who fights the monsters in town.
 *
 * Returns: %TRUE for a defender
 */
gboolean
lf_enemy_is_defender(LfEnemy *self);

/**
 * lf_enemy_set_defender:
 * @self: an #LfEnemy
 * @defender: whether it defends the town (saved with the enemy)
 */
void
lf_enemy_set_defender(
	LfEnemy  *self,
	gboolean  defender
);

/**
 * lf_enemy_is_watch_foe:
 * @self: an #LfEnemy
 * @other: another #LfEnemy
 *
 * The town watch's rule, both ways: one of the two is a defender and
 * the other a living hostile monster (neither of the city watch's team
 * nor of the player's allies).  The enemy AI lets such pairs target
 * each other whatever enhancements.enemy-infighting says.
 *
 * Returns: %TRUE when they fight
 */
gboolean
lf_enemy_is_watch_foe(
	LfEnemy *self,
	LfEnemy *other
);

/**
 * lf_enemy_get_corpse:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none) (nullable): its loot container once dead
 */
LfContainer *
lf_enemy_get_corpse(LfEnemy *self);

/**
 * lf_enemy_set_corpse:
 * @self: an #LfEnemy
 * @corpse: (nullable): the loot container (#LfLootSystem sets it)
 */
void
lf_enemy_set_corpse(
	LfEnemy     *self,
	LfContainer *corpse
);

G_END_DECLS

#endif /* LF_ENEMY_H */
