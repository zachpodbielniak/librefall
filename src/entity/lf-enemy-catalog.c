/*
 * lf-enemy-catalog.c - enemy definitions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* --- LfMobileEnemy (boxed) --- */

LfMobileEnemy *
lf_mobile_enemy_copy(const LfMobileEnemy *self)
{
	LfMobileEnemy *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfMobileEnemy *)g_memdup2(self, sizeof(LfMobileEnemy));
	copy->loot_table_key = g_strdup(self->loot_table_key);
	return copy;
}

void
lf_mobile_enemy_free(LfMobileEnemy *self)
{
	if (self == NULL)
		return;
	g_free(self->loot_table_key);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfMobileEnemy, lf_mobile_enemy, lf_mobile_enemy_copy, lf_mobile_enemy_free)

/* --- LfEnemyCatalog --- */

struct _LfEnemyCatalog {
	GObject     parent_instance;

	GHashTable *enemies;   /* GINT_TO_POINTER(id) -> LfMobileEnemy (owned) */
};

G_DEFINE_FINAL_TYPE(LfEnemyCatalog, lf_enemy_catalog, G_TYPE_OBJECT)

static void
lf_enemy_catalog_finalize(GObject *object)
{
	g_hash_table_unref(LF_ENEMY_CATALOG(object)->enemies);
	G_OBJECT_CLASS(lf_enemy_catalog_parent_class)->finalize(object);
}

static void
lf_enemy_catalog_class_init(LfEnemyCatalogClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_enemy_catalog_finalize;
}

static void
lf_enemy_catalog_init(LfEnemyCatalog *self)
{
	self->enemies = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify)lf_mobile_enemy_free);
}

/* M3 contract stub: U3.3 implements it */
LfEnemyCatalog *
lf_enemy_catalog_new(
	LfTables       *tables,
	LfMonsterFile  *monsters,
	GPtrArray      *classes,
	GError        **error
){
	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	(void)monsters;
	(void)classes;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_enemy_catalog_new is not implemented yet (M3 unit U3.3)");
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
guint
lf_enemy_catalog_get_count(LfEnemyCatalog *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), 0);
	return 0;
}

/* M3 contract stub: U3.3 implements it */
const gint *
lf_enemy_catalog_get_ids(
	LfEnemyCatalog *self,
	guint          *out_count
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);
	(void)out_count;
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
const LfMobileEnemy *
lf_enemy_catalog_lookup(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);
	(void)mobile_id;
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
LfCareer *
lf_enemy_catalog_get_career(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);
	(void)mobile_id;
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
const gchar *
lf_enemy_catalog_get_name(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);
	(void)mobile_id;
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
gint
lf_enemy_catalog_pick_random_encounter(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	gboolean        in_water,
	LfRandom       *random
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);
	(void)dungeon_type;
	(void)player_level;
	(void)in_water;
	(void)random;
	return -1;
}
