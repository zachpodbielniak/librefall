/*
 * lf-enemy-spells.c - enemies that cast spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.3 (m5-casting) implements it, following Daggerfall
 * Unity's EnemyEntity.SetEnemySpells, EnemyAttack and EnemySenses (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

/* M5 contract stub: U5.3 implements it */
gboolean
lf_enemy_spells_assign(
	LfEnemy  *enemy,
	LfMagic  *magic,
	GError  **error
){
	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);
	g_return_val_if_fail(LF_IS_MAGIC(magic), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "enemy spells are not implemented yet (M5 U5.3)");
	return FALSE;
}

/* M5 contract stub: U5.3 implements it */
LfEffectBundleSettings *
lf_enemy_spells_choose(
	LfEnemy  *enemy,
	LfEntity *target,
	gfloat    distance,
	LfRandom *random
){
	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(target), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	(void)distance;

	return NULL;
}

/* M5 contract stub: U5.3 implements it */
gboolean
lf_enemy_spells_try_cast(
	LfEnemy    *enemy,
	LfSession  *session,
	LfEntity   *target,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return FALSE;
}
