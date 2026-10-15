/*
 * lf-loot-generator.c - random loot for corpses and treasure piles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfLootGenerator {
	GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(LfLootGenerator, lf_loot_generator, G_TYPE_OBJECT)

static void
lf_loot_generator_class_init(LfLootGeneratorClass *klass)
{
	(void)klass;
}

static void
lf_loot_generator_init(LfLootGenerator *self)
{
	(void)self;
}

/* M3 contract stub: U3.4 implements it */
LfLootGenerator *
lf_loot_generator_new(
	LfItemTemplateTable  *templates,
	LfTables             *tables,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)tables;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_loot_generator_new is not implemented yet (M3 unit U3.4)");
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_loot_generator_generate(
	LfLootGenerator   *self,
	const gchar       *key,
	gint               player_level,
	LfRandom          *random,
	LfItemCollection  *destination,
	GError           **error
){
	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), FALSE);
	(void)key;
	(void)player_level;
	(void)random;
	(void)destination;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_loot_generator_generate is not implemented yet (M3 unit U3.4)");
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
void
lf_loot_generator_generate_for_enemy(
	LfLootGenerator  *self,
	LfEnemy          *enemy,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
){
	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	(void)enemy;
	(void)player_level;
	(void)random;
	(void)destination;
}

/* M3 contract stub: U3.4 implements it */
void
lf_loot_generator_generate_treasure(
	LfLootGenerator  *self,
	gint              dungeon_type,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
){
	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	(void)dungeon_type;
	(void)player_level;
	(void)random;
	(void)destination;
}
