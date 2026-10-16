/*
 * lf-macro-context.c - where the context macros of a text get their values
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0), real: the interface dispatch and the fixed-value
 * table (a hash table of macro -> value, then the parent context).
 */

#include "librefall.h"

G_DEFINE_INTERFACE(LfMacroContext, lf_macro_context, G_TYPE_OBJECT)

static void
lf_macro_context_default_init(LfMacroContextInterface *iface)
{
	(void)iface;
}

gchar *
lf_macro_context_resolve(
	LfMacroContext *self,
	const gchar    *macro
){
	LfMacroContextInterface *iface;

	g_return_val_if_fail(LF_IS_MACRO_CONTEXT(self), NULL);
	g_return_val_if_fail(macro != NULL, NULL);

	iface = LF_MACRO_CONTEXT_GET_IFACE(self);
	return iface->resolve != NULL ? iface->resolve(self, macro) : NULL;
}

/* --- LfMacroTable --- */

struct _LfMacroTable {
	GObject         parent_instance;

	GHashTable     *values;   /* gchar * macro -> gchar * value */
	LfMacroContext *parent;   /* owned, nullable */
};

static void lf_macro_table_context_init(LfMacroContextInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfMacroTable, lf_macro_table, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_MACRO_CONTEXT, lf_macro_table_context_init))

static void
lf_macro_table_dispose(GObject *object)
{
	LfMacroTable *self;

	self = LF_MACRO_TABLE(object);
	g_clear_object(&self->parent);
	G_OBJECT_CLASS(lf_macro_table_parent_class)->dispose(object);
}

static void
lf_macro_table_finalize(GObject *object)
{
	g_hash_table_unref(LF_MACRO_TABLE(object)->values);
	G_OBJECT_CLASS(lf_macro_table_parent_class)->finalize(object);
}

static void
lf_macro_table_class_init(LfMacroTableClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_macro_table_dispose;
	object_class->finalize = lf_macro_table_finalize;
}

static void
lf_macro_table_init(LfMacroTable *self)
{
	self->values = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

/* the table's own value, else the parent's */
static gchar *
table_resolve(
	LfMacroContext *context,
	const gchar    *macro
){
	LfMacroTable *self;
	const gchar *value;

	self = LF_MACRO_TABLE(context);
	value = (const gchar *)g_hash_table_lookup(self->values, macro);
	if (value != NULL)
		return g_strdup(value);
	return self->parent != NULL ? lf_macro_context_resolve(self->parent, macro) : NULL;
}

static void
lf_macro_table_context_init(LfMacroContextInterface *iface)
{
	iface->resolve = table_resolve;
}

LfMacroTable *
lf_macro_table_new(LfMacroContext *parent)
{
	LfMacroTable *self;

	g_return_val_if_fail(parent == NULL || LF_IS_MACRO_CONTEXT(parent), NULL);

	self = (LfMacroTable *)g_object_new(LF_TYPE_MACRO_TABLE, NULL);
	if (parent != NULL)
		self->parent = (LfMacroContext *)g_object_ref(parent);
	return self;
}

void
lf_macro_table_set(
	LfMacroTable *self,
	const gchar  *macro,
	const gchar  *value
){
	g_return_if_fail(LF_IS_MACRO_TABLE(self));
	g_return_if_fail(macro != NULL);

	if (value == NULL)
		g_hash_table_remove(self->values, macro);
	else
		g_hash_table_replace(self->values, g_strdup(macro), g_strdup(value));
}

guint
lf_macro_table_get_count(LfMacroTable *self)
{
	g_return_val_if_fail(LF_IS_MACRO_TABLE(self), 0);

	return g_hash_table_size(self->values);
}
