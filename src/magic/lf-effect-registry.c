/*
 * lf-effect-registry.c - effect templates, classic keys, standard spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's EntityEffectBroker.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): RegisterEffectTemplate,
 * MapClassicKey, IndexEffectRecipes, InstantiateEffect, the group and
 * template queries, RebuildClassicSpellsDict and the classic spell record
 * conversions.  DFU discovers effect classes by reflection; librefall
 * registers them explicitly (lf_effects_register_builtin()).
 *
 * Templates are kept in a hash table by key, each with its owner; the
 * classic map and the recipe index point at keys, and are rebuilt for a
 * key whenever it is registered or removed.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

#include <json-glib/json-glib.h>
#include <stdlib.h>
#include <string.h>

/* one registered template */
typedef struct {
	LfEffect *effect;   /* owned */
	gchar    *owner;    /* owned, nullable */
} Template;

struct _LfEffectRegistry {
	GObject      parent_instance;

	GHashTable  *templates;   /* gchar* key -> Template* */
	GHashTable  *classic;     /* GINT_TO_POINTER(classic key) -> gchar* effect key */
	GHashTable  *recipes;     /* GINT_TO_POINTER(recipe key) -> LfPotionRecipe* */
	LfSpellsStd *spells;      /* owned, nullable */
	GHashTable  *spell_ids;   /* GINT_TO_POINTER(id) -> const LfSpellRecord* (borrowed) */
	GHashTable  *mod_spells;  /* GINT_TO_POINTER(id) -> LfSpellRecord* (owned): mods' records */
};

G_DEFINE_FINAL_TYPE(LfEffectRegistry, lf_effect_registry, G_TYPE_OBJECT)

static void
template_free(gpointer data)
{
	Template *t;

	t = (Template *)data;
	g_object_unref(t->effect);
	g_free(t->owner);
	g_free(t);
}

static void
lf_effect_registry_finalize(GObject *object)
{
	LfEffectRegistry *self;

	self = LF_EFFECT_REGISTRY(object);
	g_hash_table_unref(self->templates);
	g_hash_table_unref(self->classic);
	g_hash_table_unref(self->recipes);
	g_hash_table_unref(self->spell_ids);
	g_hash_table_unref(self->mod_spells);
	g_clear_object(&self->spells);
	G_OBJECT_CLASS(lf_effect_registry_parent_class)->finalize(object);
}

static void
lf_effect_registry_class_init(LfEffectRegistryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_effect_registry_finalize;
}

static void
lf_effect_registry_init(LfEffectRegistry *self)
{
	self->templates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, template_free);
	self->classic = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->recipes = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify)lf_potion_recipe_free);
	self->spell_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->mod_spells = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                         (GDestroyNotify)lf_spell_record_free);
}

LfEffectRegistry *
lf_effect_registry_new(void)
{
	return (LfEffectRegistry *)g_object_new(LF_TYPE_EFFECT_REGISTRY, NULL);
}

LfEffectRegistry *
lf_effect_registry_new_builtin(void)
{
	LfEffectRegistry *self;

	self = lf_effect_registry_new();
	lf_effects_register_builtin(self);
	return self;
}

LfEffectRegistry *
lf_effect_registry_get_default(void)
{
	static LfEffectRegistry *registry = NULL;

	if (g_once_init_enter_pointer(&registry)) {
		LfEffectRegistry *created;

		created = lf_effect_registry_new_builtin();
		g_once_init_leave_pointer(&registry, created);
	}
	return registry;
}

/* --- registration --- */

/* removes the classic mapping and recipes that point at @key */
static void
drop_indices(
	LfEffectRegistry *self,
	const gchar      *key
){
	GHashTableIter iter;
	gpointer k;
	gpointer v;

	g_hash_table_iter_init(&iter, self->classic);
	while (g_hash_table_iter_next(&iter, &k, &v)) {
		if (g_strcmp0((const gchar *)v, key) == 0)
			g_hash_table_iter_remove(&iter);
	}
	g_hash_table_iter_init(&iter, self->recipes);
	while (g_hash_table_iter_next(&iter, &k, &v)) {
		if (g_strcmp0(((const LfPotionRecipe *)v)->effect_key, key) == 0)
			g_hash_table_iter_remove(&iter);
	}
}

/*
 * index_template:
 * DFU MapClassicKey and IndexEffectRecipes for a stored template.  A
 * classic key already mapped to another effect keeps that mapping unless
 * @allow_replacement (DFU logs the conflict); powers are not mapped.
 */
static void
index_template(
	LfEffectRegistry *self,
	LfEffect         *effect,
	gboolean          allow_replacement
){
	const LfEffectProperties *props;
	guint family;
	guint i;

	props = lf_effect_get_properties(effect);
	if (props->classic_key != 0) {
		lf_magic_reverse_classic_key(props->classic_key, NULL, NULL, &family);
		if (family == LF_MAGIC_FAMILY_SPELLS) {
			gpointer slot;

			slot = GINT_TO_POINTER(props->classic_key);
			if (!g_hash_table_contains(self->classic, slot) || allow_replacement)
				g_hash_table_replace(self->classic, slot, g_strdup(props->key));
			else
				g_warning("magic: classic effect key 0x%x of '%s' is already '%s'",
				          (guint)props->classic_key, props->key,
				          (const gchar *)g_hash_table_lookup(self->classic, slot));
		}
	}

	for (i = 0; i < lf_effect_get_potion_recipe_count(effect); i++) {
		const LfPotionRecipe *recipe;
		gint recipe_key;

		recipe = lf_effect_get_potion_recipe(effect, i);
		recipe_key = lf_potion_recipe_get_key(recipe);
		if (recipe_key == 0)
			continue;
		if (g_hash_table_contains(self->recipes, GINT_TO_POINTER(recipe_key)) &&
		    !allow_replacement) {
			g_warning("magic: potion recipe %d of '%s' collides with an existing recipe",
			          recipe_key, props->key);
			continue;
		}
		g_hash_table_replace(self->recipes, GINT_TO_POINTER(recipe_key),
		                     lf_potion_recipe_copy(recipe));
	}
}

/* stores one checked template (key free or replaceable) */
static void
store_template(
	LfEffectRegistry *self,
	LfEffect         *effect,
	const gchar      *owner,
	gboolean          allow_replacement
){
	Template *t;
	const gchar *key;

	key = lf_effect_get_key(effect);
	if (g_hash_table_contains(self->templates, key)) {
		drop_indices(self, key);
		g_hash_table_remove(self->templates, key);
	}
	t = g_new0(Template, 1);
	t->effect = (LfEffect *)g_object_ref(effect);
	t->owner = g_strdup(owner);
	g_hash_table_insert(self->templates, g_strdup(key), t);
	index_template(self, effect, allow_replacement);
}

/* the key must be set and, without replacement, free */
static gboolean
check_key(
	LfEffectRegistry  *self,
	LfEffect          *effect,
	gboolean           allow_replacement,
	GError           **error
){
	const gchar *key;

	key = lf_effect_get_key(effect);
	if (key[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "effect type %s has no key",
		            G_OBJECT_TYPE_NAME(effect));
		return FALSE;
	}
	if (!allow_replacement && g_hash_table_contains(self->templates, key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "effect key '%s' already exists (allow replacement to replace it)", key);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_effect_registry_register_type:
 * Every variant template is built and checked before any is stored, so
 * a failure leaves the registry unchanged.
 */
gboolean
lf_effect_registry_register_type(
	LfEffectRegistry  *self,
	GType              type,
	const gchar       *owner,
	gboolean           allow_replacement,
	GError           **error
){
	g_autoptr(GPtrArray) variants = NULL;
	g_autoptr(LfEffect) first = NULL;
	gint count;
	gint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_type_is_a(type, LF_TYPE_EFFECT) || G_TYPE_IS_ABSTRACT(type)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s is not an instantiable LfEffect type", g_type_name(type));
		return FALSE;
	}

	first = (LfEffect *)g_object_new(type, NULL);
	count = lf_effect_get_variant_count(first);
	variants = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < count; i++) {
		LfEffect *variant;

		variant = i == 0 ? (LfEffect *)g_object_ref(first) : (LfEffect *)g_object_new(type, NULL);
		if (count > 1)
			lf_effect_set_current_variant(variant, i);
		g_ptr_array_add(variants, variant);
		if (!check_key(self, variant, allow_replacement, error))
			return FALSE;
	}
	for (i = 0; i < (gint)variants->len; i++)
		store_template(self, LF_EFFECT(g_ptr_array_index(variants, i)), owner, allow_replacement);
	return TRUE;
}

gboolean
lf_effect_registry_register_scripted(
	LfEffectRegistry          *self,
	const LfEffectProperties  *props,
	const gchar               *owner,
	gboolean                   allow_replacement,
	GError                   **error
){
	g_autoptr(LfEffect) effect = NULL;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(props != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (props->key == NULL || props->key[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a scripted effect needs a key");
		return FALSE;
	}
	effect = lf_scripted_effect_new(props);
	if (!check_key(self, effect, allow_replacement, error))
		return FALSE;
	store_template(self, effect, owner, allow_replacement);
	return TRUE;
}

gboolean
lf_effect_registry_unregister(
	LfEffectRegistry *self,
	const gchar      *key
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	if (!g_hash_table_contains(self->templates, key))
		return FALSE;
	drop_indices(self, key);
	g_hash_table_remove(self->templates, key);
	return TRUE;
}

guint
lf_effect_registry_unregister_owner(
	LfEffectRegistry *self,
	const gchar      *owner
){
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer k;
	gpointer v;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	keys = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->templates);
	while (g_hash_table_iter_next(&iter, &k, &v)) {
		if (g_strcmp0(((Template *)v)->owner, owner) == 0)
			g_ptr_array_add(keys, g_strdup((const gchar *)k));
	}
	for (i = 0; i < keys->len; i++)
		lf_effect_registry_unregister(self, (const gchar *)g_ptr_array_index(keys, i));
	return keys->len;
}

/* --- queries --- */

guint
lf_effect_registry_get_count(LfEffectRegistry *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), 0);

	return g_hash_table_size(self->templates);
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GStrv
lf_effect_registry_get_keys(LfEffectRegistry *self)
{
	GStrv keys;
	guint n;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	keys = (GStrv)g_hash_table_get_keys_as_array(self->templates, &n);
	/* the array holds the table's own strings: duplicate them */
	{
		guint i;

		for (i = 0; i < n; i++)
			keys[i] = g_strdup(keys[i]);
	}
	qsort(keys, n, sizeof(gchar *), compare_strings);
	return keys;
}

gboolean
lf_effect_registry_has_key(
	LfEffectRegistry *self,
	const gchar      *key
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);

	return key != NULL && g_hash_table_contains(self->templates, key);
}

LfEffect *
lf_effect_registry_get_template(
	LfEffectRegistry *self,
	const gchar      *key
){
	Template *t;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	if (key == NULL)
		return NULL;
	t = (Template *)g_hash_table_lookup(self->templates, key);
	return t != NULL ? t->effect : NULL;
}

LfEffect *
lf_effect_registry_get_template_by_classic_key(
	LfEffectRegistry *self,
	gint              classic_key
){
	const gchar *key;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	key = (const gchar *)g_hash_table_lookup(self->classic, GINT_TO_POINTER(classic_key));
	return lf_effect_registry_get_template(self, key);
}

const gchar *
lf_effect_registry_get_owner(
	LfEffectRegistry *self,
	const gchar      *key
){
	Template *t;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	if (key == NULL)
		return NULL;
	t = (Template *)g_hash_table_lookup(self->templates, key);
	return t != NULL ? t->owner : NULL;
}

/* DFU InstantiateEffect */
LfEffect *
lf_effect_registry_instantiate(
	LfEffectRegistry       *self,
	const gchar            *key,
	const LfEffectSettings *settings
){
	LfEffect *template;
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	template = lf_effect_registry_get_template(self, key);
	if (template == NULL)
		return NULL;

	if (LF_IS_SCRIPTED_EFFECT(template))
		effect = lf_scripted_effect_new(lf_effect_get_properties(template));
	else
		effect = (LfEffect *)g_object_new(G_OBJECT_TYPE(template), NULL);
	if (lf_effect_get_variant_count(effect) > 1)
		lf_effect_set_current_variant(effect, lf_effect_get_current_variant(template));
	lf_effect_set_settings(effect, settings != NULL ? settings
	                                                : lf_effect_get_settings(template));
	return effect;
}

/* a template is offered at @stations (0: everywhere) */
static gboolean
allowed_at(
	LfEffect *effect,
	guint     stations
){
	return stations == 0 || (lf_effect_get_properties(effect)->allowed_stations & stations) != 0;
}

GStrv
lf_effect_registry_get_group_names(
	LfEffectRegistry *self,
	guint             stations
){
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer v;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	seen = g_hash_table_new(g_str_hash, g_str_equal);
	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->templates);
	while (g_hash_table_iter_next(&iter, NULL, &v)) {
		LfEffect *effect;
		const gchar *group;

		effect = ((Template *)v)->effect;
		group = lf_effect_get_properties(effect)->group_name;
		if (group == NULL || group[0] == '\0' || !allowed_at(effect, stations) ||
		    g_hash_table_contains(seen, group))
			continue;
		g_hash_table_add(seen, (gpointer)group);
		g_ptr_array_add(names, g_strdup(group));
	}
	g_ptr_array_sort(names, compare_strings);
	g_ptr_array_add(names, NULL);
	return (GStrv)g_ptr_array_steal(names, NULL);
}

static gint
compare_subgroups(
	gconstpointer a,
	gconstpointer b
){
	LfEffect *x;
	LfEffect *y;
	gint order;

	x = *(LfEffect * const *)a;
	y = *(LfEffect * const *)b;
	order = g_strcmp0(lf_effect_get_properties(x)->subgroup_name,
	                  lf_effect_get_properties(y)->subgroup_name);
	if (order != 0)
		return order;
	return g_strcmp0(lf_effect_get_key(x), lf_effect_get_key(y));
}

GPtrArray *
lf_effect_registry_get_templates_in_group(
	LfEffectRegistry *self,
	const gchar      *group_name,
	guint             stations
){
	GPtrArray *result;
	GHashTableIter iter;
	gpointer v;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);
	g_return_val_if_fail(group_name != NULL, NULL);

	result = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->templates);
	while (g_hash_table_iter_next(&iter, NULL, &v)) {
		LfEffect *effect;

		effect = ((Template *)v)->effect;
		if (g_strcmp0(lf_effect_get_properties(effect)->group_name, group_name) == 0 &&
		    allowed_at(effect, stations))
			g_ptr_array_add(result, effect);
	}
	g_ptr_array_sort(result, compare_subgroups);
	return result;
}

static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(lf_effect_get_key(*(LfEffect * const *)a),
	                 lf_effect_get_key(*(LfEffect * const *)b));
}

GPtrArray *
lf_effect_registry_get_enchantment_templates(LfEffectRegistry *self)
{
	GPtrArray *result;
	GHashTableIter iter;
	gpointer v;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	result = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->templates);
	while (g_hash_table_iter_next(&iter, NULL, &v)) {
		LfEffect *effect;

		effect = ((Template *)v)->effect;
		if ((lf_effect_get_properties(effect)->allowed_stations &
		     LF_MAGIC_STATION_ITEM_MAKER) != 0)
			g_ptr_array_add(result, effect);
	}
	g_ptr_array_sort(result, compare_keys);
	return result;
}

/* --- potion recipes --- */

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

GArray *
lf_effect_registry_get_recipe_keys(LfEffectRegistry *self)
{
	GArray *keys;
	GHashTableIter iter;
	gpointer k;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	keys = g_array_new(FALSE, FALSE, sizeof(gint));
	g_hash_table_iter_init(&iter, self->recipes);
	while (g_hash_table_iter_next(&iter, &k, NULL)) {
		gint key;

		key = GPOINTER_TO_INT(k);
		g_array_append_val(keys, key);
	}
	g_array_sort(keys, compare_ints);
	return keys;
}

gboolean
lf_effect_registry_add_recipe(
	LfEffectRegistry      *self,
	const gchar           *effect_key,
	const LfPotionRecipe  *recipe,
	GError               **error
){
	LfPotionRecipe *copy;
	gint recipe_key;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(effect_key != NULL, FALSE);
	g_return_val_if_fail(recipe != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_effect_registry_has_key(self, effect_key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no effect '%s' for a potion recipe",
		            effect_key);
		return FALSE;
	}
	recipe_key = lf_potion_recipe_get_key(recipe);
	if (recipe_key == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a potion recipe of '%s' has no ingredients",
		            effect_key);
		return FALSE;
	}
	if (g_hash_table_contains(self->recipes, GINT_TO_POINTER(recipe_key))) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the ingredients of a '%s' recipe are already a recipe", effect_key);
		return FALSE;
	}
	copy = lf_potion_recipe_copy(recipe);
	g_free(copy->effect_key);
	copy->effect_key = g_strdup(effect_key);
	g_hash_table_insert(self->recipes, GINT_TO_POINTER(recipe_key), copy);
	return TRUE;
}

const LfPotionRecipe *
lf_effect_registry_get_recipe(
	LfEffectRegistry *self,
	gint              recipe_key
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	return (const LfPotionRecipe *)g_hash_table_lookup(self->recipes,
	                                                   GINT_TO_POINTER(recipe_key));
}

LfEffect *
lf_effect_registry_get_recipe_effect(
	LfEffectRegistry *self,
	gint              recipe_key
){
	const LfPotionRecipe *recipe;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	recipe = lf_effect_registry_get_recipe(self, recipe_key);
	return recipe != NULL ? lf_effect_registry_get_template(self, recipe->effect_key) : NULL;
}

/* --- standard spells --- */

void
lf_effect_registry_set_standard_spells(
	LfEffectRegistry *self,
	LfSpellsStd      *spells
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_if_fail(LF_IS_EFFECT_REGISTRY(self));
	g_return_if_fail(spells == NULL || LF_IS_SPELLS_STD(spells));

	g_hash_table_remove_all(self->spell_ids);
	g_set_object(&self->spells, spells);
	for (i = 0; spells != NULL && i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record;
		gpointer id;

		record = lf_spells_std_get_record(spells, i);
		id = GINT_TO_POINTER((gint)record->index);
		/* "Holy Touch" and "Holy Word" share an id: the first wins */
		if (!g_hash_table_contains(self->spell_ids, id))
			g_hash_table_insert(self->spell_ids, id, (gpointer)record);
	}
	/* the mods' records stay on top of a new SPELLS.STD */
	g_hash_table_iter_init(&iter, self->mod_spells);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_hash_table_replace(self->spell_ids, key, value);
}

void
lf_effect_registry_add_spell_record(
	LfEffectRegistry    *self,
	const LfSpellRecord *record
){
	LfSpellRecord *copy;
	gpointer id;

	g_return_if_fail(LF_IS_EFFECT_REGISTRY(self));
	g_return_if_fail(record != NULL);

	copy = lf_spell_record_copy(record);
	id = GINT_TO_POINTER((gint)copy->index);
	/* the borrowed pointer first: replacing may free the old record */
	g_hash_table_replace(self->spell_ids, id, copy);
	g_hash_table_replace(self->mod_spells, id, copy);
}

guint
lf_effect_registry_get_mod_spell_count(LfEffectRegistry *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), 0);

	return g_hash_table_size(self->mod_spells);
}

/* integer member @name of @object into @out (clamped to @min ..); FALSE when absent */
static gboolean
json_int(
	JsonObject  *object,
	const gchar *name,
	gint64       min,
	gint64      *out
){
	JsonNode *node;
	GType type;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node))
		return FALSE;
	type = json_node_get_value_type(node);
	if (type == G_TYPE_INT64)
		*out = json_node_get_int(node);
	else if (type == G_TYPE_DOUBLE)
		*out = (gint64)json_node_get_double(node);
	else if (type == G_TYPE_BOOLEAN)
		*out = json_node_get_boolean(node) ? 1 : 0;
	else
		return FALSE;
	if (*out < min)
		*out = min;
	return TRUE;
}

/* the unsigned field of a slot, kept when absent (fsSerializer's merge) */
static void
json_slot_field(
	JsonObject  *object,
	const gchar *name,
	guint       *field
){
	gint64 value;

	if (json_int(object, name, 0, &value))
		*field = (guint)MIN(value, (gint64)G_MAXUINT);
}

/*
 * merge_effect:
 * One EffectRecordData object into @slot: DFU's field names (type,
 * subType, durationBase ...); members not given keep the slot's value.
 */
static void
merge_effect(
	JsonObject    *object,
	LfSpellEffect *slot
){
	gint64 value;

	if (json_int(object, "type", -1, &value))
		slot->type = (gint)MIN(value, (gint64)G_MAXINT);
	if (json_int(object, "subType", -1, &value))
		slot->subtype = (gint)MIN(value, (gint64)G_MAXINT);
	json_slot_field(object, "durationBase", &slot->duration_base);
	json_slot_field(object, "durationMod", &slot->duration_mod);
	json_slot_field(object, "durationPerLevel", &slot->duration_per_level);
	json_slot_field(object, "chanceBase", &slot->chance_base);
	json_slot_field(object, "chanceMod", &slot->chance_mod);
	json_slot_field(object, "chancePerLevel", &slot->chance_per_level);
	json_slot_field(object, "magnitudeBaseLow", &slot->magnitude_base_low);
	json_slot_field(object, "magnitudeBaseHigh", &slot->magnitude_base_high);
	json_slot_field(object, "magnitudeLevelBase", &slot->magnitude_level_base);
	json_slot_field(object, "magnitudeLevelHigh", &slot->magnitude_level_high);
	json_slot_field(object, "magnitudePerLevel", &slot->magnitude_per_level);
}

/*
 * merge_record:
 * One SpellRecordData object over @record (a copy of the record of its
 * index, or a fresh one): the members given replace, the rest stay, as
 * fsSerializer deserializes into an existing object.  An `effects` array
 * replaces the slots; slots past its end are unused (type -1).
 */
static void
merge_record(
	JsonObject    *object,
	LfSpellRecord *record
){
	JsonArray *effects;
	gint64 value;
	guint n;
	guint i;

	if (json_object_has_member(object, "spellName") &&
	    JSON_NODE_HOLDS_VALUE(json_object_get_member(object, "spellName")) &&
	    json_node_get_value_type(json_object_get_member(object, "spellName")) == G_TYPE_STRING) {
		g_free(record->name);
		record->name = g_strdup(json_object_get_string_member(object, "spellName"));
	}
	if (json_int(object, "element", 0, &value))
		record->element = (guint)MIN(value, (gint64)G_MAXUINT);
	if (json_int(object, "rangeType", 0, &value))
		record->range_type = (guint)MIN(value, (gint64)G_MAXUINT);
	if (json_int(object, "cost", 0, &value))
		record->cost = (guint)MIN(value, (gint64)G_MAXUINT);
	if (json_int(object, "icon", 0, &value))
		record->icon = (guint)MIN(value, (gint64)G_MAXUINT);
	if (!json_object_has_member(object, "effects") ||
	    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(object, "effects")))
		return;
	effects = json_object_get_array_member(object, "effects");
	n = json_array_get_length(effects);
	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		JsonNode *node;

		memset(&record->effects[i], 0, sizeof(LfSpellEffect));
		record->effects[i].type = -1;
		record->effects[i].subtype = -1;
		if (i >= n)
			continue;
		node = json_array_get_element(effects, i);
		if (!JSON_NODE_HOLDS_OBJECT(node))
			continue;
		/* an EffectRecordData given is a struct: its absent members are 0 */
		record->effects[i].type = 0;
		record->effects[i].subtype = 0;
		merge_effect(json_node_get_object(node), &record->effects[i]);
	}
	if (n > LF_SPELL_EFFECT_COUNT)
		g_message("magic: spell %u (%s) has %u effects; the first %u are kept", record->index,
		          record->name != NULL ? record->name : "", n, (guint)LF_SPELL_EFFECT_COUNT);
}

gboolean
lf_effect_registry_merge_spell_records(
	LfEffectRegistry  *self,
	const gchar       *json,
	gssize             length,
	const gchar       *origin,
	guint             *out_loaded,
	guint             *out_skipped,
	GError           **error
){
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	JsonArray *entries;
	JsonNode *root;
	guint loaded;
	guint skipped;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(json != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	loaded = 0;
	skipped = 0;
	if (origin == NULL)
		origin = "SpellRecords.json";
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, json, length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", origin, local->message);
		return FALSE;
	}
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_ARRAY(root)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: not a JSON array of spell records",
		            origin);
		return FALSE;
	}

	/* --- every entry, merged over the record of its index --- */
	entries = json_node_get_array(root);
	for (i = 0; i < json_array_get_length(entries); i++) {
		g_autoptr(LfSpellRecord) record = NULL;
		g_autoptr(LfEffectBundleSettings) settings = NULL;
		g_autoptr(GError) convert = NULL;
		const LfSpellRecord *existing;
		JsonNode *node;
		JsonObject *object;
		gint64 index;
		guint e;

		node = json_array_get_element(entries, i);
		if (!JSON_NODE_HOLDS_OBJECT(node)) {
			g_message("magic: %s: entry %u is not an object; it is skipped", origin, i);
			skipped++;
			continue;
		}
		object = json_node_get_object(node);
		if (!json_int(object, "index", G_MININT64, &index) || index < 0 || index > G_MAXINT) {
			g_message("magic: %s: entry %u has no spell index; it is skipped", origin, i);
			skipped++;
			continue;
		}
		existing = lf_effect_registry_get_classic_spell(self, (gint)index);
		if (existing != NULL) {
			record = lf_spell_record_copy(existing);
		} else {
			record = g_new0(LfSpellRecord, 1);
			record->name = g_strdup("");
			for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++) {
				record->effects[e].type = -1;
				record->effects[e].subtype = -1;
			}
		}
		record->index = (guint)index;
		merge_record(object, record);
		lf_effect_registry_add_spell_record(self, record);

		/* --- an effect no template implements is named and skipped;
		 * a record nothing of which can be cast is counted skipped --- */
		for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++) {
			if (record->effects[e].type < 0 ||
			    lf_effect_registry_get_template_for_record(self, &record->effects[e]) != NULL)
				continue;
			g_message("magic: %s: spell %u (%s): effect %d/%d is not implemented; that effect "
			          "is skipped", origin, record->index, record->name, record->effects[e].type,
			          record->effects[e].subtype);
		}
		settings = lf_effect_registry_spell_to_bundle_settings(self, record, LF_BUNDLE_TYPE_SPELL,
		                                                       &convert);
		if (settings == NULL) {
			g_message("magic: %s: spell %u (%s) cannot be cast: %s", origin, record->index,
			          record->name, convert->message);
			skipped++;
			continue;
		}
		loaded++;
	}
	if (out_loaded != NULL)
		*out_loaded = loaded;
	if (out_skipped != NULL)
		*out_skipped = skipped;
	return TRUE;
}

LfSpellsStd *
lf_effect_registry_get_standard_spells(LfEffectRegistry *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	return self->spells;
}

const LfSpellRecord *
lf_effect_registry_get_classic_spell(
	LfEffectRegistry *self,
	gint              spell_id
){
	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);

	return (const LfSpellRecord *)g_hash_table_lookup(self->spell_ids,
	                                                  GINT_TO_POINTER(spell_id));
}

LfEffect *
lf_effect_registry_get_template_for_record(
	LfEffectRegistry    *self,
	const LfSpellEffect *effect
){
	guint subtype;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);
	g_return_val_if_fail(effect != NULL, NULL);

	if (effect->type < 0)
		return NULL;
	subtype = effect->subtype < 0 ? LF_MAGIC_SUBGROUP_NONE : (guint)effect->subtype;
	return lf_effect_registry_get_template_by_classic_key(
		self, lf_magic_make_classic_key((guint)effect->type, subtype, LF_MAGIC_FAMILY_SPELLS));
}

void
lf_effect_registry_record_to_settings(
	const LfSpellEffect *effect,
	gboolean             support_duration,
	gboolean             support_chance,
	gboolean             support_magnitude,
	LfEffectSettings    *settings
){
	g_return_if_fail(effect != NULL);
	g_return_if_fail(settings != NULL);

	lf_effect_settings_init_default(settings);
	if (support_duration)
		lf_effect_settings_set_duration(settings, (gint)effect->duration_base,
		                                (gint)effect->duration_mod,
		                                MAX((gint)effect->duration_per_level, 1));
	if (support_chance)
		lf_effect_settings_set_chance(settings, (gint)effect->chance_base,
		                              (gint)effect->chance_mod,
		                              MAX((gint)effect->chance_per_level, 1));
	if (support_magnitude)
		lf_effect_settings_set_magnitude(settings, (gint)effect->magnitude_base_low,
		                                 (gint)effect->magnitude_base_high,
		                                 (gint)effect->magnitude_level_base,
		                                 (gint)effect->magnitude_level_high,
		                                 MAX((gint)effect->magnitude_per_level, 1));
}

LfEffectEntry *
lf_effect_registry_record_to_entry(
	LfEffectRegistry    *self,
	const LfSpellEffect *effect
){
	LfEffect *template;
	const LfEffectProperties *props;
	LfEffectSettings settings;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);
	g_return_val_if_fail(effect != NULL, NULL);

	template = lf_effect_registry_get_template_for_record(self, effect);
	if (template == NULL)
		return NULL;
	props = lf_effect_get_properties(template);
	lf_effect_registry_record_to_settings(effect, props->support_duration, props->support_chance,
	                                      props->support_magnitude, &settings);
	return lf_effect_entry_new(props->key, &settings);
}

/* DFU ClassicSpellRecordDataToEffectBundleSettings */
LfEffectBundleSettings *
lf_effect_registry_spell_to_bundle_settings(
	LfEffectRegistry     *self,
	const LfSpellRecord  *record,
	LfBundleType          bundle_type,
	GError              **error
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	LfEffectTarget target;
	LfEffectElement element;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);
	g_return_val_if_fail(record != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_effect_target_from_classic((gint)record->range_type, &target) ||
	    !lf_effect_element_from_classic((gint)record->element, &element)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "spell %u: unknown range type %u or element %u", record->index,
		            record->range_type, record->element);
		return NULL;
	}

	settings = lf_effect_bundle_settings_new(bundle_type, target, element);
	lf_effect_bundle_settings_set_name(settings, record->name);
	settings->icon_index = (gint)record->icon;
	settings->standard_spell_index = (gint)record->index;

	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		LfSpellEffect slot;
		LfEffectEntry *entry;

		slot = record->effects[i];
		if (slot.type < 0)
			continue;
		/* SPELLS.STD's Free Action (spell 10) names Cure Paralysis 3/2 */
		if (record->index == 10 && i == 0 && slot.type == 3 && slot.subtype == 2) {
			slot.type = 26;
			slot.subtype = -1;
		}
		entry = lf_effect_registry_record_to_entry(self, &slot);
		if (entry != NULL)
			g_ptr_array_add(settings->effects, entry);
	}
	if (settings->effects->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "spell %u: none of its effects is implemented", record->index);
		return NULL;
	}
	return (LfEffectBundleSettings *)g_steal_pointer(&settings);
}

LfEffectBundleSettings *
lf_effect_registry_classic_spell_settings(
	LfEffectRegistry  *self,
	gint               spell_id,
	GError           **error
){
	const LfSpellRecord *record;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	record = lf_effect_registry_get_classic_spell(self, spell_id);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no standard spell %d (SPELLS.STD %s)", spell_id,
		            self->spells != NULL ? "lacks it" : "is not loaded");
		return NULL;
	}
	return lf_effect_registry_spell_to_bundle_settings(self, record, LF_BUNDLE_TYPE_SPELL, error);
}

gboolean
lf_effect_registry_all_effects_implemented(
	LfEffectRegistry    *self,
	const LfSpellRecord *record
){
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_REGISTRY(self), FALSE);
	g_return_val_if_fail(record != NULL, FALSE);

	for (i = 0; i < LF_SPELL_EFFECT_COUNT; i++) {
		if (lf_effect_registry_get_template_for_record(self, &record->effects[i]) != NULL)
			return TRUE;
	}
	return FALSE;
}
