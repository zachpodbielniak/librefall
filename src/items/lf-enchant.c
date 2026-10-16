/*
 * lf-enchant.c - enchanted items: payloads, held effects, the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.5 (m5-items) implements it, following Daggerfall
 * Unity's EntityEffectManager magic item handling and DaggerfallUnityItem
 * enchantment helpers (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org.
 */

#include "librefall.h"

/* M5 contract stub: U5.5 implements it (an empty list) */
GPtrArray *
lf_enchant_get_item_settings(
	LfItem           *item,
	LfEffectRegistry *registry
){
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);

	return g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
}

/* M5 contract stub: U5.5 implements it */
gint
lf_enchant_do_payloads(
	LfEffectManager  *manager,
	LfPayloadFlags    context,
	LfItem           *item,
	LfItemCollection *collection,
	LfEntity         *target,
	gint              source_damage
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	(void)context;
	(void)collection;
	(void)target;
	(void)source_damage;

	return 0;
}

/* M5 contract stub: U5.5 implements it */
void
lf_enchant_attach(LfSession *session)
{
	g_return_if_fail(LF_IS_SESSION(session));
}

/* M5 contract stub: U5.5 implements it */
gboolean
lf_enchant_use_item(
	LfEffectManager   *manager,
	LfItem            *item,
	LfItemCollection  *collection,
	GError           **error
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	(void)collection;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "using magic items is not implemented yet (M5 U5.5)");
	return FALSE;
}

/* M5 contract stub: U5.5 implements it */
gboolean
lf_enchant_is_usable(
	LfItem           *item,
	LfEffectRegistry *registry
){
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), FALSE);

	return FALSE;
}

/* M5 contract stub: U5.5 implements it */
gint
lf_enchant_get_capacity(LfItem *item)
{
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	return 0;
}

/* M5 contract stub: U5.5 implements it */
void
lf_enchant_get_settings_cost(
	LfEffectRegistry *registry,
	GPtrArray        *settings,
	gint             *out_points,
	gint             *out_gold
){
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));
	g_return_if_fail(settings != NULL);

	if (out_points != NULL)
		*out_points = 0;
	if (out_gold != NULL)
		*out_gold = 0;
}

/* M5 contract stub: U5.5 implements it */
gboolean
lf_enchant_apply(
	LfItem            *item,
	LfEffectRegistry  *registry,
	GPtrArray         *settings,
	const gchar       *name,
	LfEntity          *owner,
	GError           **error
){
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), FALSE);
	g_return_val_if_fail(settings != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	(void)name;
	(void)owner;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "the item maker is not implemented yet (M5 U5.5)");
	return FALSE;
}
