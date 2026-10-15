/*
 * lf-enemy-ai.h - enemy senses, movement and attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports Daggerfall
 * Unity's EnemySenses, EnemyMotor and EnemyAttack (MIT): sight and
 * hearing with line of sight through the collision world, pursuit with
 * capsule move-and-slide, flying and swimming, melee attacks timed by
 * the billboard's hit frame, the enhanced combat AI option (strafing,
 * backing off, fleeing) and enemy infighting.  See docs/entity/ai.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_AI_H
#define LF_ENEMY_AI_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_ENEMY_AI_SIGHT_RANGE:
 *
 * Base sight range in metres (DFU EnemySenses `SightRadius`, 4096 DF
 * units); #LfMobileEnemy.sight_modifier adjusts it.
 */
#define LF_ENEMY_AI_SIGHT_RANGE (102.4f)

/**
 * LF_ENEMY_AI_HEARING_RANGE:
 *
 * Base hearing range in metres (DFU `HearingRadius`, 25 m).
 */
#define LF_ENEMY_AI_HEARING_RANGE (25.0f)

/**
 * LF_ENEMY_AI_MELEE_RANGE:
 *
 * Distance in metres at which a melee attack can start (DFU
 * EnemyAttack's `MeleeDistance`, 2.25).
 */
#define LF_ENEMY_AI_MELEE_RANGE (2.25f)

/**
 * LF_ENEMY_AI_RADIUS:
 *
 * Capsule radius of an enemy (collision with the world and the player).
 */
#define LF_ENEMY_AI_RADIUS (0.35f)

#define LF_TYPE_ENEMY_AI (lf_enemy_ai_get_type())

G_DECLARE_FINAL_TYPE(LfEnemyAi, lf_enemy_ai, LF, ENEMY_AI, GObject)

/**
 * LfEnemyAi:
 *
 * The brain of one #LfEnemy, run by #LfEntityManager each tick:
 *
 * 1. senses: the nearest hostile target (the player, or another team's
 *    enemy with `enhancements.enemy-infighting`) within sight with a
 *    clear ray through the #LfCollisionWorld, or within hearing range;
 * 2. motor: turn towards and move to the target (or its last known
 *    position), grounded with gravity, or flying/swimming by
 *    #LfMobileBehaviour; enhanced combat AI (`enhancements.enhanced-combat-ai`)
 *    adds strafing, backing up and fleeing at low health;
 * 3. attack: within %LF_ENEMY_AI_MELEE_RANGE start the primary attack
 *    animation; at its hit frame roll lf_formulas_calculate_attack() and
 *    apply lf_entity_damage() (source %LF_DAMAGE_SOURCE_HAND_TO_HAND for
 *    monsters, melee for armed humanoids) and request the attack sound.
 *
 * GPU-free and deterministic for a given #LfRandom.
 *
 * Signals: #LfEnemyAi::state-changed (new #LfEnemyAiState, previous);
 * #LfEnemyAi::attacked (target #LfEntity, damage int, hit gboolean).
 */

/**
 * lf_enemy_ai_new:
 * @enemy: the enemy it drives (weak reference: the enemy owns the AI)
 *
 * Returns: (transfer full): an idle AI
 */
LfEnemyAi *
lf_enemy_ai_new(LfEnemy *enemy);

/**
 * lf_enemy_ai_get_state:
 * @self: an #LfEnemyAi
 *
 * Returns: what it is doing
 */
LfEnemyAiState
lf_enemy_ai_get_state(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_target:
 * @self: an #LfEnemyAi
 *
 * Returns: (transfer none) (nullable): the current target
 */
LfEntity *
lf_enemy_ai_get_target(LfEnemyAi *self);

/**
 * lf_enemy_ai_set_target:
 * @self: an #LfEnemyAi
 * @target: (nullable): force a target (scripts, being hit)
 */
void
lf_enemy_ai_set_target(
	LfEnemyAi *self,
	LfEntity  *target
);

/**
 * lf_enemy_ai_can_see:
 * @self: an #LfEnemyAi
 * @manager: the entity manager (collision world, options)
 * @other: an entity
 *
 * DFU EnemySenses.CanSeeTarget: within sight range, inside the field of
 * view (180 degrees, 190 with `enhancements.enhanced-combat-ai`) and a
 * clear ray between the two eyes through the manager's collision world
 * (no ray test without one).
 *
 * Returns: %TRUE when @other is within sight range with a clear ray
 */
gboolean
lf_enemy_ai_can_see(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
);

/**
 * lf_enemy_ai_update:
 * @self: an #LfEnemyAi
 * @manager: the entity manager of the active space
 * @delta: seconds
 *
 * One think-move-attack step.
 */
void
lf_enemy_ai_update(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
);

/**
 * lf_enemy_ai_is_moving:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the last update moved the enemy
 */
gboolean
lf_enemy_ai_is_moving(LfEnemyAi *self);

G_END_DECLS

#endif /* LF_ENEMY_AI_H */
