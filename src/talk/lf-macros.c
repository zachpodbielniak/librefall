/*
 * lf-macros.c - Daggerfall's text macros, expanded everywhere text is shown
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton.  Real: the object, registered macros and
 * the resolution order (context, registered).  Stubs ("M6 contract
 * stub: U6.4 implements it"): scanning a text for macros (expansion
 * returns the text unchanged) and the global macros.  U6.4 ports
 * Daggerfall Unity's MacroHelper here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

typedef struct {
	LfMacroFunc     func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} Registered;

struct _LfMacros {
	GObject     parent_instance;

	LfSession  *session;     /* weak */
	GHashTable *registered;  /* gchar * macro -> Registered * */
};

G_DEFINE_FINAL_TYPE(LfMacros, lf_macros, G_TYPE_OBJECT)

static void
registered_free(gpointer data)
{
	Registered *entry;

	entry = (Registered *)data;
	if (entry->destroy != NULL)
		entry->destroy(entry->user_data);
	g_free(entry);
}

static void
lf_macros_dispose(GObject *object)
{
	LfMacros *self;

	self = LF_MACROS(object);
	g_clear_weak_pointer(&self->session);
	g_clear_pointer(&self->registered, g_hash_table_unref);
	G_OBJECT_CLASS(lf_macros_parent_class)->dispose(object);
}

static void
lf_macros_class_init(LfMacrosClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_macros_dispose;
}

static void
lf_macros_init(LfMacros *self)
{
	self->registered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, registered_free);
}

LfMacros *
lf_macros_new(LfSession *session)
{
	LfMacros *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfMacros *)g_object_new(LF_TYPE_MACROS, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/*
 * lf_macros_resolve:
 * The context, then the registered functions.  M6 contract stub: U6.4
 * adds the global macros of the session as the last step.
 */
gchar *
lf_macros_resolve(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroContext *context
){
	Registered *entry;
	gchar *value;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(macro != NULL, NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);

	if (context != NULL) {
		value = lf_macro_context_resolve(context, macro);
		if (value != NULL)
			return value;
	}
	entry = (Registered *)g_hash_table_lookup(self->registered, macro);
	if (entry != NULL)
		return entry->func(macro, context, entry->user_data);
	return NULL;
}

/* M6 contract stub: U6.4 implements it (the text unchanged) */
gchar *
lf_macros_expand(
	LfMacros       *self,
	const gchar    *text,
	LfMacroContext *context
){
	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);

	return g_strdup(text);
}

/* every line through lf_macros_expand() */
gchar **
lf_macros_expand_lines(
	LfMacros           *self,
	const gchar *const *lines,
	LfMacroContext     *context
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(lines != NULL, NULL);

	out = g_ptr_array_new();
	for (i = 0; lines[i] != NULL; i++)
		g_ptr_array_add(out, lf_macros_expand(self, lines[i], context));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

void
lf_macros_register(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroFunc     func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	Registered *entry;

	g_return_if_fail(LF_IS_MACROS(self));
	g_return_if_fail(macro != NULL);
	g_return_if_fail(func != NULL);

	entry = g_new0(Registered, 1);
	entry->func = func;
	entry->user_data = user_data;
	entry->destroy = destroy;
	g_hash_table_replace(self->registered, g_strdup(macro), entry);
}

gboolean
lf_macros_unregister(
	LfMacros    *self,
	const gchar *macro
){
	g_return_val_if_fail(LF_IS_MACROS(self), FALSE);
	g_return_val_if_fail(macro != NULL, FALSE);

	return g_hash_table_remove(self->registered, macro);
}
