/*
 * lf-macro-context.h - where the context macros of a text get their values
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); the interface and #LfMacroTable are real (the
 * contract implements them).  They stand for Daggerfall Unity's
 * IMacroContextProvider / MacroDataSource (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): a quest, an NPC, an item, a book or a
 * building answers the macros of the texts it shows.  See
 * docs/talk/macros.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MACRO_CONTEXT_H
#define LF_MACRO_CONTEXT_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_MACRO_CONTEXT (lf_macro_context_get_type())

G_DECLARE_INTERFACE(LfMacroContext, lf_macro_context, LF, MACRO_CONTEXT, GObject)

/**
 * LfMacroContextInterface:
 * @g_iface: the parent interface
 * @resolve: the value of @macro (with its '%' or '_' delimiters as
 *   written: "%pcn", "%qdt", "_symbol_"), newly allocated, or %NULL when
 *   this context does not know it
 *
 * A source of macro values (Daggerfall Unity's MacroDataSource).
 * #LfMacros asks the context first and falls back to its global macros
 * (the player, the time, the place).
 */
struct _LfMacroContextInterface {
	GTypeInterface g_iface;

	gchar * (*resolve) (LfMacroContext *self,
	                    const gchar    *macro);
};

/**
 * lf_macro_context_resolve:
 * @self: an #LfMacroContext
 * @macro: a macro as written ("%pcn")
 *
 * Returns: (transfer full) (nullable): the value, %NULL when unknown
 */
gchar *
lf_macro_context_resolve(
	LfMacroContext *self,
	const gchar    *macro
);

#define LF_TYPE_MACRO_TABLE (lf_macro_table_get_type())

G_DECLARE_FINAL_TYPE(LfMacroTable, lf_macro_table, LF, MACRO_TABLE, GObject)

/**
 * LfMacroTable:
 *
 * An #LfMacroContext with fixed values (scripts, tests, a window that
 * knows its few macros), optionally chained to a parent context asked
 * for every macro the table lacks.
 */

/**
 * lf_macro_table_new:
 * @parent: (nullable): the context asked for unknown macros
 *
 * Returns: (transfer full): an empty table
 */
LfMacroTable *
lf_macro_table_new(LfMacroContext *parent);

/**
 * lf_macro_table_set:
 * @self: an #LfMacroTable
 * @macro: a macro as written ("%pcn")
 * @value: (nullable): its value, %NULL removes it
 */
void
lf_macro_table_set(
	LfMacroTable *self,
	const gchar  *macro,
	const gchar  *value
);

/**
 * lf_macro_table_get_count:
 * @self: an #LfMacroTable
 *
 * Returns: the number of values (the parent's not counted)
 */
guint
lf_macro_table_get_count(LfMacroTable *self);

G_END_DECLS

#endif /* LF_MACRO_CONTEXT_H */
