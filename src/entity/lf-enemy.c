/*
 * lf-enemy.c - a monster or humanoid enemy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfEnemy {
	LfEntity           parent_instance;

	gint               mobile_id;
	LfMobileEnemy     *definition;   /* owned */
	LfEnemyAi         *ai;           /* owned */
	LfMobileBillboard *billboard;    /* owned */
	LfContainer       *corpse;       /* owned, nullable */
	gboolean           hostile;
};

G_DEFINE_FINAL_TYPE(LfEnemy, lf_enemy, LF_TYPE_ENTITY)

static void
lf_enemy_dispose(GObject *object)
{
	LfEnemy *self;

	self = LF_ENEMY(object);
	g_clear_object(&self->ai);
	g_clear_object(&self->billboard);
	g_clear_object(&self->corpse);
	G_OBJECT_CLASS(lf_enemy_parent_class)->dispose(object);
}

static void
lf_enemy_finalize(GObject *object)
{
	g_clear_pointer(&LF_ENEMY(object)->definition, lf_mobile_enemy_free);
	G_OBJECT_CLASS(lf_enemy_parent_class)->finalize(object);
}

static void
lf_enemy_class_init(LfEnemyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_enemy_finalize;
}

static void
lf_enemy_init(LfEnemy *self)
{
	self->mobile_id = -1;
	self->hostile = TRUE;
}

gint
lf_enemy_get_mobile_id(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), -1);

	return self->mobile_id;
}

const LfMobileEnemy *
lf_enemy_get_definition(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->definition;
}

LfEnemyAi *
lf_enemy_get_ai(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->ai;
}

LfMobileBillboard *
lf_enemy_get_billboard(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->billboard;
}

gboolean
lf_enemy_is_hostile(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->hostile;
}

void
lf_enemy_set_hostile(
	LfEnemy  *self,
	gboolean  hostile
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->hostile = hostile;
}

LfContainer *
lf_enemy_get_corpse(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->corpse;
}

void
lf_enemy_set_corpse(
	LfEnemy     *self,
	LfContainer *corpse
){
	g_return_if_fail(LF_IS_ENEMY(self));

	if (corpse != NULL)
		g_object_ref(corpse);
	g_clear_object(&self->corpse);
	self->corpse = corpse;
}

/* M3 contract stub: U3.3 implements it */
LfEnemy *
lf_enemy_new(
	LfEnemyCatalog  *catalog,
	gint             mobile_id,
	LfMobileGender   gender,
	gint             player_level,
	LfRandom        *random,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), NULL);
	(void)mobile_id;
	(void)gender;
	(void)player_level;
	(void)random;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_enemy_new is not implemented yet (M3 unit U3.3)");
	return NULL;
}
