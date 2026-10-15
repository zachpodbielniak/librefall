/*
 * lf-enemy-ai.c - enemy senses, movement and attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfEnemyAi {
	GObject         parent_instance;

	LfEnemy        *enemy;    /* weak: the enemy owns the AI */
	LfEntity       *target;   /* weak */
	LfEnemyAiState  state;
};

G_DEFINE_FINAL_TYPE(LfEnemyAi, lf_enemy_ai, G_TYPE_OBJECT)

enum {
	SIGNAL_STATE_CHANGED,
	SIGNAL_ATTACKED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_enemy_ai_dispose(GObject *object)
{
	LfEnemyAi *self;

	self = LF_ENEMY_AI(object);
	g_clear_weak_pointer(&self->enemy);
	g_clear_weak_pointer(&self->target);
	G_OBJECT_CLASS(lf_enemy_ai_parent_class)->dispose(object);
}

static void
lf_enemy_ai_class_init(LfEnemyAiClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_ai_dispose;

	/**
	 * LfEnemyAi::state-changed:
	 * @ai: the AI
	 * @state: the new #LfEnemyAiState
	 * @previous: the previous #LfEnemyAiState
	 */
	signals[SIGNAL_STATE_CHANGED] = g_signal_new("state-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		LF_TYPE_ENEMY_AI_STATE, LF_TYPE_ENEMY_AI_STATE);

	/**
	 * LfEnemyAi::attacked:
	 * @ai: the AI
	 * @target: the #LfEntity attacked
	 * @damage: damage applied
	 * @hit: whether the attack connected
	 */
	signals[SIGNAL_ATTACKED] = g_signal_new("attacked", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		LF_TYPE_ENTITY, G_TYPE_INT, G_TYPE_BOOLEAN);
}

static void
lf_enemy_ai_init(LfEnemyAi *self)
{
	self->state = LF_ENEMY_AI_STATE_IDLE;
}

/* implemented by the contract: the enemy's constructor needs one */
LfEnemyAi *
lf_enemy_ai_new(LfEnemy *enemy)
{
	LfEnemyAi *self;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	self = (LfEnemyAi *)g_object_new(LF_TYPE_ENEMY_AI, NULL);
	g_set_weak_pointer(&self->enemy, enemy);
	return self;
}

LfEnemyAiState
lf_enemy_ai_get_state(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), LF_ENEMY_AI_STATE_IDLE);

	return self->state;
}

LfEntity *
lf_enemy_ai_get_target(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), NULL);

	return self->target;
}

void
lf_enemy_ai_set_target(
	LfEnemyAi *self,
	LfEntity  *target
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	g_set_weak_pointer(&self->target, target);
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_enemy_ai_can_see(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	(void)manager;
	(void)other;
	return FALSE;
}

/* M3 contract stub: U3.3 implements it */
void
lf_enemy_ai_update(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	(void)manager;
	(void)delta;
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_enemy_ai_is_moving(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	return FALSE;
}
