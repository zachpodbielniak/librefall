/*
 * lf-macros.h - Daggerfall's text macros, expanded everywhere text is shown
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.4 (m6-talk), porting Daggerfall
 * Unity's MacroHelper (the macro table, ExpandMacros, the global macros
 * of the player, time, place and weather; MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/talk/macros.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MACROS_H
#define LF_MACROS_H

#include <glib-object.h>

#include "lf-types.h"
#include "talk/lf-macro-context.h"

G_BEGIN_DECLS

/**
 * LfMacroFunc:
 * @macro: the macro as written ("%pcn")
 * @context: (nullable): the text's context
 * @user_data: the registration's data
 *
 * A macro added by a script or another subsystem
 * (lf_macros_register()).
 *
 * Returns: (transfer full) (nullable): the value, %NULL when unknown
 */
typedef gchar *(*LfMacroFunc)(const gchar    *macro,
                              LfMacroContext *context,
                              gpointer        user_data);

#define LF_TYPE_MACROS (lf_macros_get_type())

G_DECLARE_FINAL_TYPE(LfMacros, lf_macros, LF, MACROS, GObject)

/**
 * LfMacros:
 *
 * The macro expander shared by every text the game shows: talk
 * answers, quest messages and letters, books, the HUD's TEXT.RSC
 * messages, shop quality and guild texts.  Daggerfall's macros are
 * '%' followed by letters ("%pcn" the player's name, "%cn" the current
 * town, "%reg" the region, "%t" the time); quest symbols are written
 * "_name_", "=name_" (a person's or place's name), "__name_" (a place's
 * town), "___name_" (its region).  A macro is resolved by the text's
 * #LfMacroContext first, then by registered functions, then by the
 * global macros the session answers; an unknown macro stays as written.
 *
 * The session owns one (lf_session_get_macros()).
 */

/**
 * lf_macros_new:
 * @session: (nullable): the session answering the global macros (weak)
 *
 * Returns: (transfer full): the expander
 */
LfMacros *
lf_macros_new(LfSession *session);

/**
 * lf_macros_resolve:
 * @self: an #LfMacros
 * @macro: a macro as written ("%pcn")
 * @context: (nullable): the text's context
 *
 * Returns: (transfer full) (nullable): the value, %NULL when no one
 *   knows @macro
 */
gchar *
lf_macros_resolve(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroContext *context
);

/**
 * lf_macros_expand:
 * @self: an #LfMacros
 * @text: (nullable): a text with macros
 * @context: (nullable): the text's context
 *
 * Every macro of @text replaced by its value (unknown macros kept as
 * written).  Never fails.
 *
 * Returns: (transfer full) (nullable): the expanded text, %NULL for a
 *   %NULL @text
 */
gchar *
lf_macros_expand(
	LfMacros       *self,
	const gchar    *text,
	LfMacroContext *context
);

/**
 * lf_macros_expand_lines:
 * @self: an #LfMacros
 * @lines: (array zero-terminated=1): lines with macros
 * @context: (nullable): the text's context
 *
 * Returns: (transfer full) (array zero-terminated=1): the expanded lines
 */
gchar **
lf_macros_expand_lines(
	LfMacros           *self,
	const gchar *const *lines,
	LfMacroContext     *context
);

/**
 * lf_macros_register:
 * @self: an #LfMacros
 * @macro: a macro as written ("%myk")
 * @func: (scope notified) (closure user_data) (destroy destroy): what
 *   answers it
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Adds (or replaces) a macro; it is asked after the context and before
 * the global macros, so it can also override a global one.
 */
void
lf_macros_register(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroFunc     func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_macros_unregister:
 * @self: an #LfMacros
 * @macro: a registered macro
 *
 * Returns: %TRUE when @macro was registered
 */
gboolean
lf_macros_unregister(
	LfMacros    *self,
	const gchar *macro
);

G_END_DECLS

#endif /* LF_MACROS_H */
