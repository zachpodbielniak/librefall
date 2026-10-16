/*
 * lf-effect-types.c - value records of the magic system
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Boxed copies of Daggerfall Unity's EffectCosts, EffectSettings,
 * EffectProperties, EnchantmentParam, EnchantmentSettings,
 * PayloadCallbackResults and PotionRecipe (MagicAndEffectsStructs.cs,
 * PotionRecipe.cs; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  Strings in the records are owned by them; the copy
 * functions are deep.
 */

#include "librefall.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* costs                                                               */

G_DEFINE_BOXED_TYPE(LfEffectCosts, lf_effect_costs, lf_effect_costs_copy, lf_effect_costs_free)

LfEffectCosts *
lf_effect_costs_copy(const LfEffectCosts *costs)
{
	g_return_val_if_fail(costs != NULL, NULL);

	return (LfEffectCosts *)g_memdup2(costs, sizeof(LfEffectCosts));
}

void
lf_effect_costs_free(LfEffectCosts *costs)
{
	g_free(costs);
}

/* DFU MakeEffectCosts leaves the factor at 0 */
void
lf_effect_costs_make(
	LfEffectCosts *costs,
	gfloat         cost_a,
	gfloat         cost_b,
	gfloat         offset_gold
){
	g_return_if_fail(costs != NULL);

	costs->offset_gold = offset_gold;
	costs->factor = 0.0f;
	costs->cost_a = cost_a;
	costs->cost_b = cost_b;
}

/* ------------------------------------------------------------------ */
/* settings                                                            */

G_DEFINE_BOXED_TYPE(LfEffectSettings, lf_effect_settings, lf_effect_settings_copy,
                    lf_effect_settings_free)

LfEffectSettings *
lf_effect_settings_copy(const LfEffectSettings *settings)
{
	g_return_val_if_fail(settings != NULL, NULL);

	return (LfEffectSettings *)g_memdup2(settings, sizeof(LfEffectSettings));
}

void
lf_effect_settings_free(LfEffectSettings *settings)
{
	g_free(settings);
}

/* DFU DefaultEffectSettings: every value 1 */
void
lf_effect_settings_init_default(LfEffectSettings *settings)
{
	g_return_if_fail(settings != NULL);

	lf_effect_settings_set_duration(settings, 1, 1, 1);
	lf_effect_settings_set_chance(settings, 1, 1, 1);
	lf_effect_settings_set_magnitude(settings, 1, 1, 1, 1, 1);
}

void
lf_effect_settings_set_duration(
	LfEffectSettings *settings,
	gint              base,
	gint              plus,
	gint              per_level
){
	g_return_if_fail(settings != NULL);

	settings->duration_base = base;
	settings->duration_plus = plus;
	settings->duration_per_level = per_level;
}

void
lf_effect_settings_set_chance(
	LfEffectSettings *settings,
	gint              base,
	gint              plus,
	gint              per_level
){
	g_return_if_fail(settings != NULL);

	settings->chance_base = base;
	settings->chance_plus = plus;
	settings->chance_per_level = per_level;
}

void
lf_effect_settings_set_magnitude(
	LfEffectSettings *settings,
	gint              base_min,
	gint              base_max,
	gint              plus_min,
	gint              plus_max,
	gint              per_level
){
	g_return_if_fail(settings != NULL);

	settings->magnitude_base_min = base_min;
	settings->magnitude_base_max = base_max;
	settings->magnitude_plus_min = plus_min;
	settings->magnitude_plus_max = plus_max;
	settings->magnitude_per_level = per_level;
}

gboolean
lf_effect_settings_equal(
	const LfEffectSettings *a,
	const LfEffectSettings *b
){
	g_return_val_if_fail(a != NULL && b != NULL, FALSE);

	return memcmp(a, b, sizeof(LfEffectSettings)) == 0;
}

/* the eleven fields in declaration order, as plain ints */
static void
settings_to_array(
	const LfEffectSettings *settings,
	gint                   *out
){
	out[0] = settings->duration_base;
	out[1] = settings->duration_plus;
	out[2] = settings->duration_per_level;
	out[3] = settings->chance_base;
	out[4] = settings->chance_plus;
	out[5] = settings->chance_per_level;
	out[6] = settings->magnitude_base_min;
	out[7] = settings->magnitude_base_max;
	out[8] = settings->magnitude_plus_min;
	out[9] = settings->magnitude_plus_max;
	out[10] = settings->magnitude_per_level;
}

GVariant *
lf_effect_settings_to_variant(const LfEffectSettings *settings)
{
	gint values[11];

	g_return_val_if_fail(settings != NULL, NULL);

	settings_to_array(settings, values);
	return g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, values, 11, sizeof(gint32));
}

/*
 * lf_effect_settings_from_variant:
 * Accepts `ai` (the save form) and `av` of integers (YAML and script
 * tables); anything else, or another length, leaves @settings alone.
 */
gboolean
lf_effect_settings_from_variant(
	LfEffectSettings *settings,
	GVariant         *value
){
	gint values[11];
	gsize n;
	gsize i;

	g_return_val_if_fail(settings != NULL, FALSE);

	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;

		inner = g_variant_get_variant(value);
		return lf_effect_settings_from_variant(settings, inner);
	}
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE("ai")) &&
	    !g_variant_is_of_type(value, G_VARIANT_TYPE("av")))
		return FALSE;
	n = g_variant_n_children(value);
	if (n != 11)
		return FALSE;
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) child = NULL;

		child = g_variant_get_child_value(value, i);
		if (g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner;

			inner = g_variant_get_variant(child);
			g_variant_unref(child);
			child = inner;
		}
		if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT32))
			values[i] = g_variant_get_int32(child);
		else if (g_variant_is_of_type(child, G_VARIANT_TYPE_INT64))
			values[i] = (gint)g_variant_get_int64(child);
		else
			return FALSE;
	}
	settings->duration_base = values[0];
	settings->duration_plus = values[1];
	settings->duration_per_level = values[2];
	settings->chance_base = values[3];
	settings->chance_plus = values[4];
	settings->chance_per_level = values[5];
	settings->magnitude_base_min = values[6];
	settings->magnitude_base_max = values[7];
	settings->magnitude_plus_min = values[8];
	settings->magnitude_plus_max = values[9];
	settings->magnitude_per_level = values[10];
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* properties                                                          */

G_DEFINE_BOXED_TYPE(LfEffectProperties, lf_effect_properties, lf_effect_properties_copy,
                    lf_effect_properties_free)

/* DFU BaseEntityEffect constructor defaults */
void
lf_effect_properties_init(
	LfEffectProperties *props,
	const gchar        *key
){
	g_return_if_fail(props != NULL);

	memset(props, 0, sizeof(LfEffectProperties));
	props->key = g_strdup(key != NULL ? key : "");
	props->spellmaker_text = LF_EFFECT_TEXT_NONE;
	props->spellbook_text = LF_EFFECT_TEXT_NONE;
	props->show_spell_icon = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_ON_CAST;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_NONE;
	props->magic_skill = LF_SKILL_NONE;
}

LfEffectProperties *
lf_effect_properties_new(const gchar *key)
{
	LfEffectProperties *props;

	props = g_new0(LfEffectProperties, 1);
	lf_effect_properties_init(props, key);
	return props;
}

void
lf_effect_properties_clear(LfEffectProperties *props)
{
	g_return_if_fail(props != NULL);

	g_clear_pointer(&props->key, g_free);
	g_clear_pointer(&props->group_name, g_free);
	g_clear_pointer(&props->subgroup_name, g_free);
	g_clear_pointer(&props->display_name, g_free);
}

/* plain fields by value, strings duplicated */
void
lf_effect_properties_copy_into(
	LfEffectProperties       *dest,
	const LfEffectProperties *src
){
	g_return_if_fail(dest != NULL);
	g_return_if_fail(src != NULL);

	if (dest == src)
		return;
	lf_effect_properties_clear(dest);
	*dest = *src;
	dest->key = g_strdup(src->key);
	dest->group_name = g_strdup(src->group_name);
	dest->subgroup_name = g_strdup(src->subgroup_name);
	dest->display_name = g_strdup(src->display_name);
}

LfEffectProperties *
lf_effect_properties_copy(const LfEffectProperties *props)
{
	LfEffectProperties *copy;

	g_return_val_if_fail(props != NULL, NULL);

	copy = g_new0(LfEffectProperties, 1);
	lf_effect_properties_copy_into(copy, props);
	return copy;
}

void
lf_effect_properties_free(LfEffectProperties *props)
{
	if (props == NULL)
		return;
	lf_effect_properties_clear(props);
	g_free(props);
}

void
lf_effect_properties_set_key(
	LfEffectProperties *props,
	const gchar        *key
){
	g_return_if_fail(props != NULL);

	g_free(props->key);
	props->key = g_strdup(key != NULL ? key : "");
}

void
lf_effect_properties_set_names(
	LfEffectProperties *props,
	const gchar        *group_name,
	const gchar        *subgroup_name
){
	g_return_if_fail(props != NULL);

	g_free(props->group_name);
	g_free(props->subgroup_name);
	props->group_name = g_strdup(group_name);
	props->subgroup_name = g_strdup(subgroup_name);
}

/* ------------------------------------------------------------------ */
/* enchantments                                                        */

G_DEFINE_BOXED_TYPE(LfEnchantmentParam, lf_enchantment_param, lf_enchantment_param_copy,
                    lf_enchantment_param_free)

LfEnchantmentParam *
lf_enchantment_param_new(
	gint         classic_param,
	const gchar *custom_param
){
	LfEnchantmentParam *param;

	param = g_new0(LfEnchantmentParam, 1);
	param->classic_param = classic_param;
	param->custom_param = g_strdup(custom_param);
	return param;
}

LfEnchantmentParam *
lf_enchantment_param_copy(const LfEnchantmentParam *param)
{
	g_return_val_if_fail(param != NULL, NULL);

	return lf_enchantment_param_new(param->classic_param, param->custom_param);
}

void
lf_enchantment_param_free(LfEnchantmentParam *param)
{
	if (param == NULL)
		return;
	g_free(param->custom_param);
	g_free(param);
}

/* DFU GetEnchantmentSettings(param): custom wins over classic */
gboolean
lf_enchantment_param_equal(
	const LfEnchantmentParam *a,
	const LfEnchantmentParam *b
){
	gboolean custom_a;
	gboolean custom_b;

	if (a == NULL || b == NULL)
		return a == b;
	custom_a = a->custom_param != NULL && a->custom_param[0] != '\0';
	custom_b = b->custom_param != NULL && b->custom_param[0] != '\0';
	if (custom_a || custom_b)
		return custom_a && custom_b && strcmp(a->custom_param, b->custom_param) == 0;
	return a->classic_param == b->classic_param;
}

G_DEFINE_BOXED_TYPE(LfEnchantmentSettings, lf_enchantment_settings,
                    lf_enchantment_settings_copy, lf_enchantment_settings_free)

LfEnchantmentSettings *
lf_enchantment_settings_new(
	const gchar       *effect_key,
	LfEnchantmentType  classic_type,
	gint               classic_param
){
	LfEnchantmentSettings *settings;

	settings = g_new0(LfEnchantmentSettings, 1);
	settings->version = 1;
	settings->effect_key = g_strdup(effect_key);
	settings->classic_type = classic_type;
	settings->classic_param = classic_param;
	return settings;
}

LfEnchantmentSettings *
lf_enchantment_settings_copy(const LfEnchantmentSettings *settings)
{
	LfEnchantmentSettings *copy;

	g_return_val_if_fail(settings != NULL, NULL);

	copy = (LfEnchantmentSettings *)g_memdup2(settings, sizeof(LfEnchantmentSettings));
	copy->effect_key = g_strdup(settings->effect_key);
	copy->custom_param = g_strdup(settings->custom_param);
	copy->primary_display_name = g_strdup(settings->primary_display_name);
	copy->secondary_display_name = g_strdup(settings->secondary_display_name);
	return copy;
}

void
lf_enchantment_settings_free(LfEnchantmentSettings *settings)
{
	if (settings == NULL)
		return;
	g_free(settings->effect_key);
	g_free(settings->custom_param);
	g_free(settings->primary_display_name);
	g_free(settings->secondary_display_name);
	g_free(settings);
}

/* DFU EnchantmentSettings.Equals: everything but the parent index */
gboolean
lf_enchantment_settings_equal(
	const LfEnchantmentSettings *a,
	const LfEnchantmentSettings *b
){
	g_return_val_if_fail(a != NULL && b != NULL, FALSE);

	return a->version == b->version &&
	       g_strcmp0(a->effect_key, b->effect_key) == 0 &&
	       a->classic_type == b->classic_type &&
	       a->classic_param == b->classic_param &&
	       g_strcmp0(a->custom_param, b->custom_param) == 0 &&
	       g_strcmp0(a->primary_display_name, b->primary_display_name) == 0 &&
	       g_strcmp0(a->secondary_display_name, b->secondary_display_name) == 0 &&
	       a->enchant_cost == b->enchant_cost;
}

G_DEFINE_BOXED_TYPE(LfPayloadResult, lf_payload_result, lf_payload_result_copy,
                    lf_payload_result_free)

LfPayloadResult *
lf_payload_result_copy(const LfPayloadResult *result)
{
	g_return_val_if_fail(result != NULL, NULL);

	return (LfPayloadResult *)g_memdup2(result, sizeof(LfPayloadResult));
}

void
lf_payload_result_free(LfPayloadResult *result)
{
	g_free(result);
}

/* ------------------------------------------------------------------ */
/* potion recipes                                                      */

G_DEFINE_BOXED_TYPE(LfPotionRecipe, lf_potion_recipe, lf_potion_recipe_copy,
                    lf_potion_recipe_free)

static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	gint x;
	gint y;

	x = *(const gint *)a;
	y = *(const gint *)b;
	return (x > y) - (x < y);
}

LfPotionRecipe *
lf_potion_recipe_new(
	const gchar            *name,
	gint                    price,
	const LfEffectSettings *settings,
	const gint             *ingredients,
	guint                   n_ingredients
){
	LfPotionRecipe *recipe;
	guint i;

	g_return_val_if_fail(settings != NULL, NULL);
	g_return_val_if_fail(ingredients != NULL || n_ingredients == 0, NULL);

	recipe = g_new0(LfPotionRecipe, 1);
	recipe->name = g_strdup(name);
	recipe->price = price;
	recipe->settings = *settings;
	recipe->texture_record = -1;
	recipe->ingredient_count = MIN(n_ingredients, (guint)LF_POTION_RECIPE_MAX_INGREDIENTS);
	for (i = 0; i < recipe->ingredient_count; i++)
		recipe->ingredients[i] = ingredients[i];
	qsort(recipe->ingredients, recipe->ingredient_count, sizeof(gint), compare_ints);
	return recipe;
}

LfPotionRecipe *
lf_potion_recipe_copy(const LfPotionRecipe *recipe)
{
	LfPotionRecipe *copy;

	g_return_val_if_fail(recipe != NULL, NULL);

	copy = (LfPotionRecipe *)g_memdup2(recipe, sizeof(LfPotionRecipe));
	copy->name = g_strdup(recipe->name);
	copy->effect_key = g_strdup(recipe->effect_key);
	return copy;
}

void
lf_potion_recipe_free(LfPotionRecipe *recipe)
{
	if (recipe == NULL)
		return;
	g_free(recipe->name);
	g_free(recipe->effect_key);
	g_free(recipe);
}

/*
 * lf_potion_recipe_key_for_ingredients:
 * FNV-1a (32 bit) over the sorted, de-duplicated indices as little-endian
 * 32-bit words, masked to 31 bits; a 0 result becomes 1 so 0 can mean
 * "no recipe".
 */
gint
lf_potion_recipe_key_for_ingredients(
	const gint *ingredients,
	guint       n_ingredients
){
	g_autofree gint *sorted = NULL;
	guint32 hash;
	guint i;
	guint b;

	if (ingredients == NULL || n_ingredients == 0)
		return 0;

	sorted = (gint *)g_memdup2(ingredients, sizeof(gint) * n_ingredients);
	qsort(sorted, n_ingredients, sizeof(gint), compare_ints);

	hash = 2166136261u;
	for (i = 0; i < n_ingredients; i++) {
		guint32 word;

		if (i > 0 && sorted[i] == sorted[i - 1])
			continue;
		word = (guint32)sorted[i];
		for (b = 0; b < 4; b++) {
			hash ^= (word >> (8 * b)) & 0xffu;
			hash *= 16777619u;
		}
	}
	hash &= 0x7fffffffu;
	return hash == 0 ? 1 : (gint)hash;
}

gint
lf_potion_recipe_get_key(const LfPotionRecipe *recipe)
{
	g_return_val_if_fail(recipe != NULL, 0);

	return lf_potion_recipe_key_for_ingredients(recipe->ingredients, recipe->ingredient_count);
}
