/*
 * lf-potion.c - potions: drinking, brewing, potion items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.5 (m5-items) implements it, following Daggerfall
 * Unity's EntityEffectManager.DrinkPotion, ItemBuilder.CreatePotion and
 * DaggerfallPotionMakerWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/design/m5-contract.org.
 */

#include "librefall.h"

/* M5 contract stub: U5.5 implements it (no recipes) */
guint
lf_potion_register_recipes(
	LfEffectRegistry *registry,
	LfTables         *tables
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), 0);
	g_return_val_if_fail(LF_IS_TABLES(tables), 0);

	return 0;
}

/* M5 contract stub: U5.5 implements it */
LfItem *
lf_potion_create_item(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	gint                  recipe_key,
	gint                  stack,
	GError              **error
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	(void)recipe_key;
	(void)stack;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "potion items are not implemented yet (M5 U5.5)");
	return NULL;
}

/* M5 contract stub: U5.5 implements it */
LfItem *
lf_potion_create_random(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	LfRandom             *random,
	GError              **error
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "potion items are not implemented yet (M5 U5.5)");
	return NULL;
}

/* M5 contract stub: U5.5 implements it */
gboolean
lf_potion_drink(
	LfEffectManager   *manager,
	LfItem            *potion,
	LfItemCollection  *collection,
	GError           **error
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(potion), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	(void)collection;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "drinking potions is not implemented yet (M5 U5.5)");
	return FALSE;
}

/* M5 contract stub: U5.5 implements it */
gint
lf_potion_find_recipe(
	LfEffectRegistry *registry,
	GPtrArray        *ingredients
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), 0);
	g_return_val_if_fail(ingredients != NULL, 0);

	return 0;
}

/* M5 contract stub: U5.5 implements it */
LfItem *
lf_potion_brew(
	LfSession  *session,
	GPtrArray  *ingredients,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(ingredients != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "the potion maker is not implemented yet (M5 U5.5)");
	return NULL;
}
