/*
 * lf-mw-item-map.c - Daggerfall items to Morrowind records
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The table is parsed into hash tables once: template -> pieces or kind
 * or ids, material -> (fallback, piece -> id).  Lookups follow the
 * fallback chain, which the constructor proved acyclic.
 */

#include "librefall.h"

#include <string.h>

typedef struct {
	gint        fallback;    /* a material, -1 for none */
	GHashTable *ids;         /* piece or kind -> id */
} Material;

struct _LfMwItemMap {
	GObject     parent_instance;

	GHashTable *armor;            /* template -> GStrv pieces */
	GHashTable *armor_materials;  /* material -> Material */
	GHashTable *weapons;          /* template -> kind */
	GHashTable *weapon_materials; /* material -> Material */
	GHashTable *clothing;         /* template -> GStrv ids */
};

G_DEFINE_FINAL_TYPE(LfMwItemMap, lf_mw_item_map, G_TYPE_OBJECT)

static void
material_free(gpointer data)
{
	Material *m = (Material *)data;

	g_hash_table_unref(m->ids);
	g_free(m);
}

static void
lf_mw_item_map_finalize(GObject *object)
{
	LfMwItemMap *self = LF_MW_ITEM_MAP(object);

	g_hash_table_unref(self->armor);
	g_hash_table_unref(self->armor_materials);
	g_hash_table_unref(self->weapons);
	g_hash_table_unref(self->weapon_materials);
	g_hash_table_unref(self->clothing);
	G_OBJECT_CLASS(lf_mw_item_map_parent_class)->finalize(object);
}

static void
lf_mw_item_map_class_init(LfMwItemMapClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_item_map_finalize;
}

static void
lf_mw_item_map_init(LfMwItemMap *self)
{
	self->armor = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)g_strfreev);
	self->armor_materials = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, material_free);
	self->weapons = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->weapon_materials = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, material_free);
	self->clothing = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)g_strfreev);
}

/* --- parsing --- */

/* keys are template or material numbers; GINT_TO_POINTER(0) is NULL, so
 * every key is stored shifted by one */
#define KEY(n) GINT_TO_POINTER((n) + 1)

static gboolean
bad(
	GError     **error,
	const gchar *section,
	gsize        index,
	const gchar *what
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: %s entry %" G_GSIZE_FORMAT ": %s", LF_MW_ITEM_MAP_TABLE, section, index, what);
	return FALSE;
}

static gboolean
get_int(
	GVariant    *entry,
	const gchar *key,
	gint        *out
){
	g_autoptr(GVariant) value = g_variant_lookup_value(entry, key, G_VARIANT_TYPE_INT64);

	if (value == NULL)
		return FALSE;
	*out = (gint)g_variant_get_int64(value);
	return TRUE;
}

/* a sequence of strings as a GStrv, NULL when it is not one */
static GStrv
get_strings(
	GVariant    *entry,
	const gchar *key
){
	g_autoptr(GVariant) list = g_variant_lookup_value(entry, key, G_VARIANT_TYPE("av"));
	g_autoptr(GStrvBuilder) builder = NULL;
	gsize n;
	gsize i;

	if (list == NULL)
		return NULL;
	builder = g_strv_builder_new();
	n = g_variant_n_children(list);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = g_variant_get_child_value(list, i);
		g_autoptr(GVariant) value = g_variant_get_variant(boxed);

		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			return NULL;
		g_strv_builder_add(builder, g_variant_get_string(value, NULL));
	}
	return g_strv_builder_end(builder);
}

/* each element of the av sequence @name, unboxed, to @func */
static gboolean
for_each_entry(
	GVariant    *data,
	const gchar *name,
	gboolean   (*func)(LfMwItemMap *, GVariant *, gsize, GError **),
	LfMwItemMap *self,
	GError     **error
){
	g_autoptr(GVariant) list = g_variant_lookup_value(data, name, G_VARIANT_TYPE("av"));
	gsize n;
	gsize i;

	if (list == NULL)
		return bad(error, name, 0, "missing or not a list");
	n = g_variant_n_children(list);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = g_variant_get_child_value(list, i);
		g_autoptr(GVariant) entry = g_variant_get_variant(boxed);

		if (!g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return bad(error, name, i, "not a mapping");
		if (!func(self, entry, i, error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
parse_armor(
	LfMwItemMap *self,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	gint template_index;
	GStrv pieces;

	if (!get_int(entry, "template", &template_index))
		return bad(error, "armor", index, "no template");
	pieces = get_strings(entry, "pieces");
	if (pieces == NULL)
		return bad(error, "armor", index, "no piece list");
	g_hash_table_replace(self->armor, KEY(template_index), pieces);
	return TRUE;
}

static gboolean
parse_material(
	GHashTable  *materials,
	const gchar *section,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	g_autoptr(GVariant) ids = NULL;
	Material *material;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	gint code;
	gint fallback;

	if (!get_int(entry, "material", &code))
		return bad(error, section, index, "no material");
	if (!get_int(entry, "fallback", &fallback))
		fallback = -1;
	ids = g_variant_lookup_value(entry, "ids", G_VARIANT_TYPE_VARDICT);
	if (ids == NULL)
		return bad(error, section, index, "no ids mapping");
	material = g_new0(Material, 1);
	material->fallback = fallback;
	material->ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_variant_iter_init(&iter, ids);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
			g_variant_unref(value);
			material_free(material);
			return bad(error, section, index, "an id is not a string");
		}
		g_hash_table_replace(material->ids, g_strdup(key), g_variant_dup_string(value, NULL));
		g_variant_unref(value);
	}
	g_hash_table_replace(materials, KEY(code), material);
	return TRUE;
}

static gboolean
parse_armor_material(
	LfMwItemMap *self,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	return parse_material(self->armor_materials, "armor-materials", entry, index, error);
}

static gboolean
parse_weapon_material(
	LfMwItemMap *self,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	return parse_material(self->weapon_materials, "weapon-materials", entry, index, error);
}

static gboolean
parse_weapon(
	LfMwItemMap *self,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	g_autoptr(GVariant) kind = NULL;
	gint template_index;

	if (!get_int(entry, "template", &template_index))
		return bad(error, "weapons", index, "no template");
	kind = g_variant_lookup_value(entry, "kind", G_VARIANT_TYPE_STRING);
	if (kind == NULL)
		return bad(error, "weapons", index, "no kind");
	g_hash_table_replace(self->weapons, KEY(template_index), g_variant_dup_string(kind, NULL));
	return TRUE;
}

static gboolean
parse_clothing(
	LfMwItemMap *self,
	GVariant    *entry,
	gsize        index,
	GError     **error
){
	gint template_index;
	GStrv ids;

	if (!get_int(entry, "template", &template_index))
		return bad(error, "clothing", index, "no template");
	ids = get_strings(entry, "ids");
	if (ids == NULL)
		return bad(error, "clothing", index, "no id list");
	g_hash_table_replace(self->clothing, KEY(template_index), ids);
	return TRUE;
}

/* every fallback names a material and no chain loops */
static gboolean
check_fallbacks(
	GHashTable  *materials,
	const gchar *section,
	GError     **error
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, materials);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const Material *m = (const Material *)value;
		guint steps;

		for (steps = 0; m->fallback >= 0; steps++) {
			if (steps > g_hash_table_size(materials))
				return bad(error, section, (gsize)(GPOINTER_TO_INT(key) - 1), "fallback cycle");
			m = (const Material *)g_hash_table_lookup(materials, KEY(m->fallback));
			if (m == NULL)
				return bad(error, section, (gsize)(GPOINTER_TO_INT(key) - 1),
				           "fallback names a missing material");
		}
	}
	return TRUE;
}

LfMwItemMap *
lf_mw_item_map_new(
	LfTables  *tables,
	GError   **error
){
	g_autoptr(LfMwItemMap) self = NULL;
	GVariant *data;

	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = lf_tables_get_data(tables, LF_MW_ITEM_MAP_TABLE);
	if (data == NULL || !g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no \"%s\" table", LF_MW_ITEM_MAP_TABLE);
		return NULL;
	}
	self = (LfMwItemMap *)g_object_new(LF_TYPE_MW_ITEM_MAP, NULL);
	if (!for_each_entry(data, "armor", parse_armor, self, error) ||
	    !for_each_entry(data, "armor-materials", parse_armor_material, self, error) ||
	    !for_each_entry(data, "weapons", parse_weapon, self, error) ||
	    !for_each_entry(data, "weapon-materials", parse_weapon_material, self, error) ||
	    !for_each_entry(data, "clothing", parse_clothing, self, error) ||
	    !check_fallbacks(self->armor_materials, "armor-materials", error) ||
	    !check_fallbacks(self->weapon_materials, "weapon-materials", error))
		return NULL;
	return g_steal_pointer(&self);
}

/* --- lookups --- */

static const gchar *
resolve(
	GHashTable  *materials,
	gint         code,
	const gchar *piece
){
	const Material *m;
	guint steps;

	m = (const Material *)g_hash_table_lookup(materials, KEY(code));
	for (steps = 0; m != NULL && steps <= g_hash_table_size(materials); steps++) {
		const gchar *id = (const gchar *)g_hash_table_lookup(m->ids, piece);

		if (id != NULL)
			return id;
		if (m->fallback < 0)
			break;
		m = (const Material *)g_hash_table_lookup(materials, KEY(m->fallback));
	}
	return NULL;
}

GStrv
lf_mw_item_map_get_armor(
	LfMwItemMap *self,
	gint         template_index,
	gint         material
){
	g_autoptr(GStrvBuilder) builder = NULL;
	const gchar *const *pieces;
	guint i;

	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(self), NULL);

	builder = g_strv_builder_new();
	pieces = (const gchar *const *)g_hash_table_lookup(self->armor, KEY(template_index));
	/* an unknown material dresses as iron */
	if (!g_hash_table_contains(self->armor_materials, KEY(material)))
		material = 512;
	for (i = 0; pieces != NULL && pieces[i] != NULL; i++) {
		const gchar *id = resolve(self->armor_materials, material, pieces[i]);

		if (id != NULL)
			g_strv_builder_add(builder, id);
	}
	return g_strv_builder_end(builder);
}

const gchar *
lf_mw_item_map_get_weapon_kind(
	LfMwItemMap *self,
	gint         template_index
){
	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(self), NULL);
	return (const gchar *)g_hash_table_lookup(self->weapons, KEY(template_index));
}

const gchar *
lf_mw_item_map_get_weapon(
	LfMwItemMap *self,
	gint         template_index,
	gint         material
){
	const gchar *kind;

	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(self), NULL);

	kind = lf_mw_item_map_get_weapon_kind(self, template_index);
	if (kind == NULL)
		return NULL;
	if (!g_hash_table_contains(self->weapon_materials, KEY(material)))
		material = 0;
	return resolve(self->weapon_materials, material, kind);
}

GStrv
lf_mw_item_map_get_clothing(
	LfMwItemMap *self,
	gint         template_index
){
	const gchar *const *ids;

	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(self), NULL);

	ids = (const gchar *const *)g_hash_table_lookup(self->clothing, KEY(template_index));
	if (ids == NULL) {
		gchar **empty = g_new0(gchar *, 1);

		return empty;
	}
	return g_strdupv((gchar **)ids);
}

GStrv
lf_mw_item_map_get_worn(
	LfMwItemMap   *self,
	LfItem *const *items,
	guint          n_items
){
	g_autoptr(GStrvBuilder) builder = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(self), NULL);
	g_return_val_if_fail(items != NULL || n_items == 0, NULL);

	builder = g_strv_builder_new();
	for (i = 0; i < n_items; i++) {
		g_auto(GStrv) ids = NULL;
		LfItemGroup group;

		if (items[i] == NULL)
			continue;
		group = lf_item_get_group(items[i]);
		if (group == LF_ITEM_GROUP_ARMOR)
			ids = lf_mw_item_map_get_armor(self, lf_item_get_template_index(items[i]),
			                               lf_item_get_material(items[i]));
		else if (group == LF_ITEM_GROUP_MENS_CLOTHING || group == LF_ITEM_GROUP_WOMENS_CLOTHING)
			ids = lf_mw_item_map_get_clothing(self, lf_item_get_template_index(items[i]));
		if (ids != NULL)
			g_strv_builder_addv(builder, (const gchar **)ids);
	}
	return g_strv_builder_end(builder);
}
