/*
 * lf-tables.c - provenance-tagged numeric tables
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.2's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* data/tables, embedded by rules.mk: lf_embedded_tables[] */
#include "lf-tables-data.h"

struct _LfTables {
	GObject     parent_instance;

	GHashTable *tables;   /* name -> GVariant data (owned) */
	GHashTable *sources;  /* name -> provenance.source (owned) */
};

G_DEFINE_FINAL_TYPE(LfTables, lf_tables, G_TYPE_OBJECT)

static void
lf_tables_finalize(GObject *object)
{
	LfTables *self;

	self = LF_TABLES(object);
	g_hash_table_unref(self->tables);
	g_hash_table_unref(self->sources);
	G_OBJECT_CLASS(lf_tables_parent_class)->finalize(object);
}

static void
lf_tables_class_init(LfTablesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_tables_finalize;
}

static void
lf_tables_init(LfTables *self)
{
	self->tables = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_variant_unref);
	self->sources = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfTables *
lf_tables_new(void)
{
	return (LfTables *)g_object_new(LF_TYPE_TABLES, NULL);
}

/*
 * lf_tables_get_default:
 * Implemented by the contract: the shared built-in set, empty while
 * lf_tables_new_builtin() is a stub (the session degrades gracefully).
 */
LfTables *
lf_tables_get_default(void)
{
	static LfTables *tables = NULL;

	if (g_once_init_enter(&tables)) {
		g_autoptr(GError) error = NULL;
		LfTables *loaded;

		loaded = lf_tables_new_builtin(&error);
		if (loaded == NULL) {
			if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED))
				g_critical("built-in tables: %s", error->message);
			loaded = lf_tables_new();
		}
		g_once_init_leave(&tables, loaded);
	}
	return tables;
}

/* M3 contract stub: U3.2 parses lf_embedded_tables[] here */
LfTables *
lf_tables_new_builtin(GError **error)
{
	guint count;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	for (count = 0; lf_embedded_tables[count].name != NULL; count++)
		;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_tables_new_builtin is not implemented yet (M3 unit U3.2; %u tables embedded)",
	            count);
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_tables_load_data(
	LfTables     *self,
	const gchar  *name,
	const gchar  *yaml,
	GError      **error
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	(void)name;
	(void)yaml;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_tables_load_data is not implemented yet (M3 unit U3.2)");
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_tables_load_directory(
	LfTables     *self,
	const gchar  *path,
	GError      **error
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	(void)path;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_tables_load_directory is not implemented yet (M3 unit U3.2)");
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_tables_has_table(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	(void)name;
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
gchar **
lf_tables_get_names(LfTables *self)
{
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
const gchar *
lf_tables_get_provenance(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);
	(void)name;
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
GVariant *
lf_tables_get_data(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);
	(void)name;
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
GVariant *
lf_tables_lookup(
	LfTables    *self,
	const gchar *name,
	const gchar *path
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);
	(void)name;
	(void)path;
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_tables_lookup_int(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gint64      *out_value
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	(void)name;
	(void)path;
	(void)out_value;
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_tables_lookup_double(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gdouble     *out_value
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	(void)name;
	(void)path;
	(void)out_value;
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
gchar *
lf_tables_lookup_string(
	LfTables    *self,
	const gchar *name,
	const gchar *path
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);
	(void)name;
	(void)path;
	return NULL;
}
