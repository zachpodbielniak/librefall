/*
 * lf-potion.c - potions: drinking, brewing, potion items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 U5.5 (m5-items).  Ports Daggerfall Unity's
 * EntityEffectManager.DrinkPotion, EntityEffectBroker's recipe index
 * (IndexEffectRecipes, GetPotionRecipe, GetPotionRecipeKeys),
 * ItemBuilder.CreatePotion / CreateRandomPotion / CreateRandomRecipe,
 * DaggerfallUnityItem.PotionRecipeKey (value and texture from the
 * recipe), ItemCollection.RemoveOne and DaggerfallPotionMakerWindow's
 * MixCauldron (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  DFU declares its recipes inside the effect classes;
 * data/tables/potion-recipes.yaml transcribes them (with the display
 * names and secondary effects LfPotionRecipe has no field for, kept here
 * per registry).  See docs/items/magic.org.
 */

#include "librefall.h"
#include "items/lf-magic-items-private.h"

#include <string.h>

#define TABLE_NAME     "potion-recipes"
#define INFO_KEY       "lf-potion-info"
#define POTION_ARCHIVE (205)

/* what the recipes table says beyond LfPotionRecipe */
typedef struct {
	gchar  *display_name;
	GStrv   secondary;
} RecipeInfo;

static void
recipe_info_free(gpointer data)
{
	RecipeInfo *info;

	info = (RecipeInfo *)data;
	g_free(info->display_name);
	g_strfreev(info->secondary);
	g_free(info);
}

/* the per-registry side table: recipe key -> RecipeInfo */
static GHashTable *
info_table(
	LfEffectRegistry *registry,
	gboolean          create
){
	GHashTable *table;

	table = (GHashTable *)g_object_get_data(G_OBJECT(registry), INFO_KEY);
	if (table == NULL && create) {
		table = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, recipe_info_free);
		g_object_set_data_full(G_OBJECT(registry), INFO_KEY, table,
		                       (GDestroyNotify)g_hash_table_unref);
	}
	return table;
}

static const RecipeInfo *
info_lookup(
	LfEffectRegistry *registry,
	gint              recipe_key
){
	GHashTable *table;

	table = info_table(registry, FALSE);
	return table != NULL ? (const RecipeInfo *)g_hash_table_lookup(table,
	                                                               GINT_TO_POINTER(recipe_key)) : NULL;
}

/* =========================================================================
 * Reading the table
 * ========================================================================= */

/* the member @name of mapping @row (variant-unboxed), NULL when absent */
static GVariant *
member(
	GVariant    *row,
	const gchar *name
){
	g_autoptr(GVariant) boxed = NULL;

	boxed = g_variant_lookup_value(row, name, NULL);
	if (boxed == NULL)
		return NULL;
	if (g_variant_is_of_type(boxed, G_VARIANT_TYPE_VARIANT))
		return g_variant_get_variant(boxed);
	return g_variant_ref(boxed);
}

/* an integer member, @fallback when absent */
static gint
member_int(
	GVariant    *row,
	const gchar *name,
	gint         fallback
){
	g_autoptr(GVariant) value = NULL;

	value = member(row, name);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return fallback;
	return (gint)g_variant_get_int64(value);
}

/* a string member (owned), NULL when absent */
static gchar *
member_string(
	GVariant    *row,
	const gchar *name
){
	g_autoptr(GVariant) value = NULL;

	value = member(row, name);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		return NULL;
	return g_variant_dup_string(value, NULL);
}

/* the integers of a sequence member, at most @max; returns the count */
static guint
member_ints(
	GVariant    *row,
	const gchar *name,
	gint        *out,
	guint        max
){
	g_autoptr(GVariant) seq = NULL;
	guint n;
	gsize i;

	seq = member(row, name);
	if (seq == NULL || !g_variant_is_of_type(seq, G_VARIANT_TYPE("av")))
		return 0;
	n = 0;
	for (i = 0; i < g_variant_n_children(seq) && n < max; i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(seq, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			out[n++] = (gint)g_variant_get_int64(value);
	}
	return n;
}

/* the strings of a sequence member (NULL-terminated, owned) */
static GStrv
member_strings(
	GVariant    *row,
	const gchar *name
){
	g_autoptr(GVariant) seq = NULL;
	g_autoptr(GStrvBuilder) builder = NULL;
	gsize i;

	seq = member(row, name);
	if (seq == NULL || !g_variant_is_of_type(seq, G_VARIANT_TYPE("av")))
		return NULL;
	builder = g_strv_builder_new();
	for (i = 0; i < g_variant_n_children(seq); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(seq, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			g_strv_builder_add(builder, g_variant_get_string(value, NULL));
	}
	return g_strv_builder_end(builder);
}

/* the row's effect settings: DFU defaults, then the listed components */
static void
row_settings(
	GVariant         *row,
	LfEffectSettings *settings
){
	gint v[5];

	lf_effect_settings_init_default(settings);
	if (member_ints(row, "duration", v, 3) == 3)
		lf_effect_settings_set_duration(settings, v[0], v[1], v[2]);
	if (member_ints(row, "chance", v, 3) == 3)
		lf_effect_settings_set_chance(settings, v[0], v[1], v[2]);
	if (member_ints(row, "magnitude", v, 5) == 5)
		lf_effect_settings_set_magnitude(settings, v[0], v[1], v[2], v[3], v[4]);
}

/*
 * lf_potion_register_recipes:
 * Every row whose effect is registered becomes a recipe of the registry
 * (lf_effect_registry_add_recipe()); a recipe the registry already holds
 * for the same effect (an effect that declared it itself, a second call)
 * counts as indexed.  Display names and secondary effects go to the
 * registry's side table.
 */
guint
lf_potion_register_recipes(
	LfEffectRegistry *registry,
	LfTables         *tables
){
	g_autoptr(GVariant) recipes = NULL;
	GVariant *data;
	gint default_texture;
	guint indexed;
	gsize i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), 0);
	g_return_val_if_fail(LF_IS_TABLES(tables), 0);

	data = lf_tables_get_data(tables, TABLE_NAME);
	if (data == NULL) {
		g_debug("potions: no %s table", TABLE_NAME);
		return 0;
	}
	default_texture = member_int(data, "default-texture", 11);
	recipes = member(data, "recipes");
	if (recipes == NULL || !g_variant_is_of_type(recipes, G_VARIANT_TYPE("av")))
		return 0;

	indexed = 0;
	for (i = 0; i < g_variant_n_children(recipes); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;
		g_autoptr(LfPotionRecipe) recipe = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *effect = NULL;
		g_autofree gchar *name = NULL;
		const LfPotionRecipe *existing;
		LfEffectSettings settings;
		gint ingredients[LF_POTION_RECIPE_MAX_INGREDIENTS];
		RecipeInfo *info;
		guint n;
		gint key;

		boxed = g_variant_get_child_value(recipes, i);
		row = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT))
			continue;
		effect = member_string(row, "effect");
		name = member_string(row, "name");
		n = member_ints(row, "ingredients", ingredients, LF_POTION_RECIPE_MAX_INGREDIENTS);
		if (effect == NULL || name == NULL || n == 0) {
			g_warning("potions: recipe row %" G_GSIZE_FORMAT " lacks effect, name or ingredients", i);
			continue;
		}
		/* recipes of effects this registry lacks are skipped */
		if (!lf_effect_registry_has_key(registry, effect))
			continue;

		row_settings(row, &settings);
		recipe = lf_potion_recipe_new(name, member_int(row, "price", 0), &settings,
		                              ingredients, n);
		recipe->texture_record = member_int(row, "texture", default_texture);
		key = lf_potion_recipe_get_key(recipe);

		existing = lf_effect_registry_get_recipe(registry, key);
		if (existing != NULL) {
			if (g_strcmp0(existing->effect_key, effect) != 0) {
				g_warning("potions: recipe \"%s\" shares its ingredients with one of %s",
				          name, existing->effect_key != NULL ? existing->effect_key : "?");
				continue;
			}
		} else if (!lf_effect_registry_add_recipe(registry, effect, recipe, &error)) {
			g_warning("potions: recipe \"%s\": %s", name, error->message);
			continue;
		}

		info = g_new0(RecipeInfo, 1);
		info->display_name = member_string(row, "display-name");
		info->secondary = member_strings(row, "secondary");
		g_hash_table_replace(info_table(registry, TRUE), GINT_TO_POINTER(key), info);
		indexed++;
	}
	return indexed;
}

/* =========================================================================
 * Potion items
 * ========================================================================= */

/*
 * restyle:
 * The item's value, inventory image and stack through its saved state
 * (LfItem has no setters for value and image; the state round trip is
 * the item's own validated path).  The uid is kept.
 */
static LfItem *
restyle(
	LfItem  *item,
	gint     value,
	gint     archive,
	gint     record,
	GError **error
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) edited = NULL;
	GVariantDict dict;

	state = lf_item_save_state(item);
	g_variant_dict_init(&dict, state);
	if (value >= 0)
		g_variant_dict_insert(&dict, "value", "i", value);
	if (archive >= 0) {
		g_variant_dict_insert(&dict, "archive", "i", archive);
		g_variant_dict_insert(&dict, "record", "i", record);
	}
	edited = g_variant_ref_sink(g_variant_dict_end(&dict));
	return lf_item_new_from_state(lf_item_get_templates(item), edited, error);
}

/*
 * lf_potion_create_item:
 * DFU CreatePotion: a glass bottle (useless items group index 1) with
 * the recipe key; DFU's PotionRecipeKey setter gives it the recipe's
 * price and image (TEXTURE.205, the recipe's record).
 */
LfItem *
lf_potion_create_item(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	gint                  recipe_key,
	gint                  stack,
	GError              **error
){
	g_autoptr(LfItem) bottle = NULL;
	const LfPotionRecipe *recipe;
	LfItem *potion;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	recipe = lf_effect_registry_get_recipe(registry, recipe_key);
	if (recipe == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no potion recipe %d", recipe_key);
		return NULL;
	}
	bottle = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS1, 1, error);
	if (bottle == NULL)
		return NULL;
	potion = restyle(bottle, recipe->price, POTION_ARCHIVE,
	                 recipe->texture_record >= 0 ? recipe->texture_record : 11, error);
	if (potion == NULL)
		return NULL;
	lf_item_set_potion_recipe(potion, recipe_key);
	lf_item_set_stack_count(potion, MAX(stack, 1));
	return potion;
}

/* DFU CreateRandomPotion: any registered recipe */
LfItem *
lf_potion_create_random(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	LfRandom             *random,
	GError              **error
){
	g_autoptr(GArray) keys = NULL;
	gint key;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	keys = lf_effect_registry_get_recipe_keys(registry);
	if (keys->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no potion recipes are registered");
		return NULL;
	}
	key = g_array_index(keys, gint, lf_random_range(random, 0, (gint)keys->len));
	return lf_potion_create_item(registry, templates, key, 1, error);
}

/* DFU CreateRandomRecipe: misc items group index 4, the recipe's price */
LfItem *
lf_potion_create_recipe_item(
	LfEffectRegistry    *registry,
	LfItemTemplateTable *templates,
	LfRandom            *random
){
	g_autoptr(GArray) keys = NULL;
	g_autoptr(LfItem) paper = NULL;
	g_autoptr(GError) error = NULL;
	const LfPotionRecipe *recipe;
	LfItem *item;
	gint key;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	keys = lf_effect_registry_get_recipe_keys(registry);
	if (keys->len == 0)
		return NULL;
	key = g_array_index(keys, gint, lf_random_range(random, 0, (gint)keys->len));
	recipe = lf_effect_registry_get_recipe(registry, key);
	paper = lf_item_new(templates, LF_ITEM_GROUP_MISC_ITEMS, 4, &error);
	if (paper == NULL) {
		g_debug("potions: no recipe template: %s", error->message);
		return NULL;
	}
	item = restyle(paper, recipe->price, -1, -1, &error);
	if (item == NULL) {
		g_warning("potions: recipe item: %s", error->message);
		return NULL;
	}
	lf_item_set_potion_recipe(item, key);
	return item;
}

gboolean
lf_potion_remove_one(
	LfItemCollection *collection,
	LfItem           *item
){
	gint stack;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(collection), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!lf_item_collection_contains(collection, item))
		return FALSE;
	stack = lf_item_get_stack_count(item);
	if (stack > 1) {
		lf_item_set_stack_count(item, stack - 1);
		return TRUE;
	}
	return lf_item_collection_remove(collection, item);
}

/* =========================================================================
 * Drinking (EntityEffectManager.DrinkPotion)
 * ========================================================================= */

gboolean
lf_potion_drink(
	LfEffectManager   *manager,
	LfItem            *potion,
	LfItemCollection  *collection,
	GError           **error
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(LfItem) hold = NULL;
	const LfPotionRecipe *recipe;
	const RecipeInfo *info;
	LfEffectRegistry *registry;
	LfEffect *effect;
	LfEntity *entity;
	gint key;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(potion), FALSE);
	g_return_val_if_fail(collection == NULL || LF_IS_ITEM_COLLECTION(collection), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- the recipe and its main effect --- */
	registry = lf_effect_manager_get_registry(manager);
	key = lf_item_get_potion_recipe(potion);
	recipe = key != 0 ? lf_effect_registry_get_recipe(registry, key) : NULL;
	effect = key != 0 ? lf_effect_registry_get_recipe_effect(registry, key) : NULL;
	if (recipe == NULL || effect == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "the potion's recipe %d is unknown", key);
		return FALSE;
	}

	/* --- a caster-only potion bundle: main and secondary effects share
	 * the recipe's settings --- */
	info = info_lookup(registry, key);
	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_POTION, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_NONE);
	lf_effect_bundle_settings_set_name(settings,
	                                   info != NULL && info->display_name != NULL ?
	                                   info->display_name : recipe->name);
	lf_effect_bundle_settings_add_effect(settings, lf_effect_get_key(effect), &recipe->settings);
	for (i = 0; info != NULL && info->secondary != NULL && info->secondary[i] != NULL; i++) {
		if (lf_effect_registry_has_key(registry, info->secondary[i]))
			lf_effect_bundle_settings_add_effect(settings, info->secondary[i],
			                                     &recipe->settings);
	}

	/* --- assign (saving throws and chance bypassed), one bottle less --- */
	hold = (LfItem *)g_object_ref(potion);
	entity = lf_effect_manager_get_entity(manager);
	bundle = lf_effect_bundle_new(settings, entity);
	lf_effect_manager_assign_bundle(manager, bundle,
	                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS | LF_ASSIGN_FLAGS_BYPASS_CHANCE);
	if (collection != NULL)
		lf_potion_remove_one(collection, potion);

	/* the cast sound, for the player only (DFU PlayCastSound) */
	if (lf_effect_manager_is_player(manager) && lf_effect_manager_get_session(manager) != NULL) {
		gfloat feet[3];

		lf_entity_get_position(entity, feet);
		lf_session_play_sound(lf_effect_manager_get_session(manager),
		                      lf_magic_cast_sound(LF_EFFECT_ELEMENT_MAGIC), feet, 1.0f);
	}
	return TRUE;
}

/* =========================================================================
 * The potion maker (DaggerfallPotionMakerWindow)
 * ========================================================================= */

gint
lf_potion_find_recipe(
	LfEffectRegistry *registry,
	GPtrArray        *ingredients
){
	g_autofree gint *indices = NULL;
	gint key;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), 0);
	g_return_val_if_fail(ingredients != NULL, 0);

	if (ingredients->len == 0)
		return 0;
	indices = g_new(gint, ingredients->len);
	for (i = 0; i < ingredients->len; i++) {
		LfItem *item;

		/* pack-close: a mod's ingredient brews as its base, the classic
		 * ingredient it is registered as */
		item = LF_ITEM(g_ptr_array_index(ingredients, i));
		indices[i] = lf_item_template_table_get_base(lf_item_get_templates(item),
		                                             lf_item_get_template_index(item));
		if (indices[i] < 0)
			indices[i] = lf_item_get_template_index(item);
	}
	key = lf_potion_recipe_key_for_ingredients(indices, ingredients->len);
	return lf_effect_registry_get_recipe(registry, key) != NULL ? key : 0;
}

/*
 * is_ingredient:
 * DFU IsIngredient is the template's FALL.EXE flag; the ingredient groups
 * (plant, creature, miscellaneous and metal ingredients) count too, so a
 * template table without the flag (synthetic data) still brews.
 */
static gboolean
is_ingredient(
	LfItem               *item,
	const LfItemTemplate *template
){
	LfItemGroup group;

	if (template->is_ingredient)
		return TRUE;
	group = lf_item_get_group(item);
	return group >= LF_ITEM_GROUP_PLANT_INGREDIENTS1 &&
	       group <= LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2;
}

/*
 * lf_potion_brew:
 * MixCauldron: every ingredient must be an unenchanted ingredient
 * (is_ingredient()) of the player's inventory; the match is checked, a match costs its price
 * (refused without the gold before anything is used), then one of each
 * ingredient goes and the potion joins the inventory.  A failed mix uses
 * the ingredients up and gives nothing (%LF_ERROR_NOT_FOUND).
 */
LfItem *
lf_potion_brew(
	LfSession  *session,
	GPtrArray  *ingredients,
	GError    **error
){
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(GPtrArray) held = NULL;
	const LfPotionRecipe *recipe;
	LfItemTemplateTable *templates;
	LfEffectRegistry *registry;
	LfItemCollection *items;
	LfPlayer *player;
	LfItem *stack;
	gint key;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(ingredients != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* --- what there is to brew with --- */
	player = lf_session_get_player(session);
	templates = lf_session_get_item_templates(session);
	if (player == NULL || templates == NULL || lf_session_get_magic(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "there is no one to brew for, or no item data");
		return NULL;
	}
	if (ingredients->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the cauldron is empty");
		return NULL;
	}
	registry = lf_magic_get_registry(lf_session_get_magic(session));
	items = lf_entity_get_items(LF_ENTITY(player));
	held = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < ingredients->len; i++) {
		LfItem *item;
		const LfItemTemplate *template;

		item = LF_ITEM(g_ptr_array_index(ingredients, i));
		template = lf_item_template_table_get_template(templates,
		                                               lf_item_get_template_index(item));
		if (!lf_item_collection_contains(items, item) || lf_item_is_enchanted(item) ||
		    template == NULL || !is_ingredient(item, template)) {
			g_autofree gchar *name = NULL;

			name = lf_item_get_name(item);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "%s is not an ingredient the player carries", name);
			return NULL;
		}
		g_ptr_array_add(held, g_object_ref(item));
	}
	/* M8 (U8.8): the potion maker's ingredient checks: a stack given n
	 * times must hold n units (the cauldron takes one per entry), so a
	 * mix never spends ingredients the player does not have */
	for (i = 0; i < held->len; i++) {
		LfItem *item;
		gint uses;
		guint j;

		item = LF_ITEM(g_ptr_array_index(held, i));
		uses = 0;
		for (j = 0; j < held->len; j++)
			uses += g_ptr_array_index(held, j) == (gpointer)item ? 1 : 0;
		if (uses > MAX(lf_item_get_stack_count(item), 1)) {
			g_autofree gchar *name = NULL;

			name = lf_item_get_name(item);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "you have %d %s, not the %d the cauldron holds",
			            MAX(lf_item_get_stack_count(item), 1), name, uses);
			return NULL;
		}
	}

	/* --- the match and its price --- */
	key = lf_potion_find_recipe(registry, held);
	recipe = key != 0 ? lf_effect_registry_get_recipe(registry, key) : NULL;
	if (recipe != NULL && lf_entity_get_gold(LF_ENTITY(player)) < recipe->price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "you do not have the %d gold this mixture costs", recipe->price);
		return NULL;
	}
	if (recipe != NULL) {
		potion = lf_potion_create_item(registry, templates, key, 1, error);
		if (potion == NULL)
			return NULL;
	}

	/* --- the cauldron takes one of each --- */
	for (i = 0; i < held->len; i++)
		lf_potion_remove_one(items, LF_ITEM(g_ptr_array_index(held, i)));

	if (potion == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the mixture failed");
		return NULL;
	}
	lf_entity_set_gold(LF_ENTITY(player), lf_entity_get_gold(LF_ENTITY(player)) - recipe->price);
	stack = lf_item_collection_add(items, potion);
	return stack;
}

/* =========================================================================
 * Names
 * ========================================================================= */

const gchar *
lf_potion_get_recipe_name(
	LfEffectRegistry *registry,
	gint              recipe_key
){
	const LfPotionRecipe *recipe;
	const RecipeInfo *info;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(registry), NULL);

	recipe = lf_effect_registry_get_recipe(registry, recipe_key);
	if (recipe == NULL)
		return NULL;
	info = info_lookup(registry, recipe_key);
	if (info != NULL && info->display_name != NULL)
		return info->display_name;
	return recipe->name;
}
