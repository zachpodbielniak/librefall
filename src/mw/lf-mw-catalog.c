/*
 * lf-mw-catalog.c - the typed Morrowind records of a load order
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One hash table per record type, keyed by the lower-case id, holding a
 * reference on the decoded boxed record.
 */

#include "librefall.h"

#include <string.h>

struct _LfMwCatalog {
	GObject     parent_instance;

	GHashTable *races;
	GHashTable *bodies;
	GHashTable *armor;
	GHashTable *clothing;
	GHashTable *weapons;
	guint       skipped;
};

G_DEFINE_FINAL_TYPE(LfMwCatalog, lf_mw_catalog, G_TYPE_OBJECT)

static void
lf_mw_catalog_finalize(GObject *object)
{
	LfMwCatalog *self = LF_MW_CATALOG(object);

	g_hash_table_unref(self->races);
	g_hash_table_unref(self->bodies);
	g_hash_table_unref(self->armor);
	g_hash_table_unref(self->clothing);
	g_hash_table_unref(self->weapons);
	G_OBJECT_CLASS(lf_mw_catalog_parent_class)->finalize(object);
}

static void
lf_mw_catalog_class_init(LfMwCatalogClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_catalog_finalize;
}

static void
lf_mw_catalog_init(LfMwCatalog *self)
{
	self->races = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)lf_mw_race_unref);
	self->bodies = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)lf_mw_body_part_unref);
	self->armor = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)lf_mw_armor_unref);
	self->clothing = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)lf_mw_clothing_unref);
	self->weapons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)lf_mw_weapon_unref);
}

LfMwCatalog *
lf_mw_catalog_new(void)
{
	return (LfMwCatalog *)g_object_new(LF_TYPE_MW_CATALOG, NULL);
}

/* decodes one record of @type into @table, or drops a deleted one */
static gboolean
take_record(
	LfMwCatalog *self,
	GHashTable  *table,
	const gchar *type,
	LfMwRecord  *record
){
	g_autoptr(GError) error = NULL;
	const gchar *id;
	gpointer value;

	id = lf_mw_record_get_id(record);
	if (id == NULL || *id == '\0')
		return FALSE;
	if (lf_mw_record_is_deleted(record)) {
		g_autofree gchar *key = g_ascii_strdown(id, -1);

		g_hash_table_remove(table, key);
		return FALSE;
	}
	if (strcmp(type, "RACE") == 0)
		value = lf_mw_race_new_from_record(record, &error);
	else if (strcmp(type, "BODY") == 0)
		value = lf_mw_body_part_new_from_record(record, &error);
	else if (strcmp(type, "ARMO") == 0)
		value = lf_mw_armor_new_from_record(record, &error);
	else if (strcmp(type, "CLOT") == 0)
		value = lf_mw_clothing_new_from_record(record, &error);
	else
		value = lf_mw_weapon_new_from_record(record, &error);
	if (value == NULL) {
		self->skipped++;
		g_debug("Morrowind %s \"%s\" skipped: %s", type, id, error != NULL ? error->message : "?");
		return FALSE;
	}
	g_hash_table_replace(table, g_ascii_strdown(id, -1), value);
	return TRUE;
}

static GHashTable *
table_for(
	LfMwCatalog *self,
	const gchar *type
){
	if (type == NULL)
		return NULL;
	if (strcmp(type, "RACE") == 0)
		return self->races;
	if (strcmp(type, "BODY") == 0)
		return self->bodies;
	if (strcmp(type, "ARMO") == 0)
		return self->armor;
	if (strcmp(type, "CLOT") == 0)
		return self->clothing;
	if (strcmp(type, "WEAP") == 0)
		return self->weapons;
	return NULL;
}

guint
lf_mw_catalog_add_esm(
	LfMwCatalog *self,
	LfMwEsm     *esm
){
	static const gchar *const types[] = { "RACE", "BODY", "ARMO", "CLOT", "WEAP" };
	guint taken;
	guint t;

	g_return_val_if_fail(LF_IS_MW_CATALOG(self), 0);
	g_return_val_if_fail(esm != NULL, 0);

	taken = 0;
	for (t = 0; t < G_N_ELEMENTS(types); t++) {
		g_autoptr(GPtrArray) records = lf_mw_esm_get_records_of_type(esm, types[t]);
		guint i;

		for (i = 0; records != NULL && i < records->len; i++)
			if (take_record(self, table_for(self, types[t]), types[t],
			                (LfMwRecord *)g_ptr_array_index(records, i)))
				taken++;
	}
	return taken;
}

guint
lf_mw_catalog_get_skipped_count(LfMwCatalog *self)
{
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), 0);
	return self->skipped;
}

static gpointer
lookup(
	GHashTable  *table,
	const gchar *id
){
	g_autofree gchar *key = NULL;

	if (id == NULL)
		return NULL;
	key = g_ascii_strdown(id, -1);
	return g_hash_table_lookup(table, key);
}

LfMwRace *
lf_mw_catalog_get_race(
	LfMwCatalog *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);
	return (LfMwRace *)lookup(self->races, id);
}

LfMwBodyPart *
lf_mw_catalog_get_body_part(
	LfMwCatalog *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);
	return (LfMwBodyPart *)lookup(self->bodies, id);
}

static gint
compare_body_parts(
	gconstpointer a,
	gconstpointer b
){
	const LfMwBodyPart *pa = *(LfMwBodyPart *const *)a;
	const LfMwBodyPart *pb = *(LfMwBodyPart *const *)b;

	return g_ascii_strcasecmp(pa->id, pb->id);
}

GPtrArray *
lf_mw_catalog_get_body_parts(LfMwCatalog *self)
{
	GPtrArray *parts;
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);

	parts = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->bodies);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(parts, value);
	g_ptr_array_sort(parts, compare_body_parts);
	return parts;
}

LfMwArmor *
lf_mw_catalog_get_armor(
	LfMwCatalog *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);
	return (LfMwArmor *)lookup(self->armor, id);
}

LfMwClothing *
lf_mw_catalog_get_clothing(
	LfMwCatalog *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);
	return (LfMwClothing *)lookup(self->clothing, id);
}

LfMwWeapon *
lf_mw_catalog_get_weapon(
	LfMwCatalog *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_MW_CATALOG(self), NULL);
	return (LfMwWeapon *)lookup(self->weapons, id);
}

guint
lf_mw_catalog_count(
	LfMwCatalog *self,
	const gchar *type
){
	GHashTable *table;

	g_return_val_if_fail(LF_IS_MW_CATALOG(self), 0);
	table = table_for(self, type);
	return table != NULL ? g_hash_table_size(table) : 0;
}
