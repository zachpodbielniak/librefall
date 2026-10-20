/*
 * lf-user-macro.h - the player's macros and the book that keeps them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  A macro, World of Warcraft style: a name, an icon and a
 * body of slash command lines (`/cast [combat] Fireball; Heal`,
 * `/equipset Battle`, `/run lf.log("hi")`) whose `/run` lines are code
 * of a scripting runtime (Lua by default; Python, PyGObject, Gjs or
 * crispy C per macro).  The book keeps the character's macros (saved
 * with the character, section "macros") and the account's (every
 * character's, `macros.yaml` in the configuration directory).  Running
 * them is #LfMacroRunner's; the body's language is #LfMacroProgram's.
 * Not to be confused with the talk's text macros (#LfMacros).  See
 * docs/ui/macros.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_USER_MACRO_H
#define LF_USER_MACRO_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_USER_MACRO_NAME_MAX:
 *
 * Characters a macro's name may have.
 */
#define LF_USER_MACRO_NAME_MAX (24)

/**
 * LF_USER_MACRO_BODY_MAX:
 *
 * Bytes a macro's body may have.
 */
#define LF_USER_MACRO_BODY_MAX (4096)

/**
 * LF_USER_MACRO_MAX:
 *
 * Macros each scope (character, account) may keep.
 */
#define LF_USER_MACRO_MAX (120)

/**
 * LF_USER_MACRO_DEFAULT_RUNTIME:
 *
 * The runtime of `/run` lines unless a macro names another.
 */
#define LF_USER_MACRO_DEFAULT_RUNTIME "lua"

/**
 * LF_USER_MACRO_FILE_NAME:
 *
 * The account macros' file in the account directory.
 */
#define LF_USER_MACRO_FILE_NAME "macros.yaml"

/**
 * lf_user_macro_runtime_is_known:
 * @runtime: a runtime name
 *
 * The runtimes a macro may name: "lua", "python", "pygobject", "js"
 * (Gjs) and "c" (crispy).  Whether this build has one is
 * #LfMacroRunner's question.
 *
 * Returns: %TRUE for one of them
 */
gboolean
lf_user_macro_runtime_is_known(const gchar *runtime);

/**
 * LfUserMacro:
 *
 * A reference-counted, immutable macro: its id (unique in its book,
 * "c<N>" for the character's, "a<N>" for the account's), name, icon name
 * (nullable: "spell:N" for a spell icon), body, runtime and scope.
 */
typedef struct _LfUserMacro LfUserMacro;

GType lf_user_macro_get_type(void) G_GNUC_CONST;
#define LF_TYPE_USER_MACRO (lf_user_macro_get_type())

/**
 * lf_user_macro_ref:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer full): @macro
 */
LfUserMacro *
lf_user_macro_ref(LfUserMacro *macro);

/**
 * lf_user_macro_unref:
 * @macro: (transfer full): an #LfUserMacro
 */
void
lf_user_macro_unref(LfUserMacro *macro);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUserMacro, lf_user_macro_unref)

/**
 * lf_user_macro_get_id:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer none): the id
 */
const gchar *
lf_user_macro_get_id(const LfUserMacro *macro);

/**
 * lf_user_macro_get_name:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_user_macro_get_name(const LfUserMacro *macro);

/**
 * lf_user_macro_get_icon:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer none) (nullable): the icon name
 */
const gchar *
lf_user_macro_get_icon(const LfUserMacro *macro);

/**
 * lf_user_macro_get_body:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer none): the body
 */
const gchar *
lf_user_macro_get_body(const LfUserMacro *macro);

/**
 * lf_user_macro_get_runtime:
 * @macro: an #LfUserMacro
 *
 * Returns: (transfer none): the runtime of its `/run` lines
 */
const gchar *
lf_user_macro_get_runtime(const LfUserMacro *macro);

/**
 * lf_user_macro_get_scope:
 * @macro: an #LfUserMacro
 *
 * Returns: where it is kept
 */
LfUserMacroScope
lf_user_macro_get_scope(const LfUserMacro *macro);

#define LF_TYPE_USER_MACRO_BOOK (lf_user_macro_book_get_type())

G_DECLARE_FINAL_TYPE(LfUserMacroBook, lf_user_macro_book, LF, USER_MACRO_BOOK, GObject)

/**
 * LfUserMacroBook:
 *
 * The character's and the account's macros, each scope in the order
 * the macros were made.  Names are unique per scope (without case).
 * #LfUserMacroBook::changed fires after every change with the macro's
 * id (%NULL when a whole scope was replaced).
 */

/**
 * LfUserMacroBook::changed:
 * @self: the book
 * @id: (nullable): the macro made, edited or deleted
 */

/**
 * lf_user_macro_book_new:
 *
 * Returns: (transfer full): an empty book
 */
LfUserMacroBook *
lf_user_macro_book_new(void);

/**
 * lf_user_macro_book_get_count:
 * @self: an #LfUserMacroBook
 * @scope: a scope
 *
 * Returns: the scope's macros
 */
guint
lf_user_macro_book_get_count(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
);

/**
 * lf_user_macro_book_get_nth:
 * @self: an #LfUserMacroBook
 * @scope: a scope
 * @index: an index
 *
 * Returns: (transfer none) (nullable): the macro
 */
LfUserMacro *
lf_user_macro_book_get_nth(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope,
	guint             index
);

/**
 * lf_user_macro_book_get:
 * @self: an #LfUserMacroBook
 * @id: a macro id
 *
 * Returns: (transfer none) (nullable): the macro
 */
LfUserMacro *
lf_user_macro_book_get(
	LfUserMacroBook *self,
	const gchar     *id
);

/**
 * lf_user_macro_book_find:
 * @self: an #LfUserMacroBook
 * @name: a macro name (case-insensitive)
 *
 * The character's macro of that name first, then the account's.
 *
 * Returns: (transfer none) (nullable): the macro
 */
LfUserMacro *
lf_user_macro_book_find(
	LfUserMacroBook *self,
	const gchar     *name
);

/**
 * lf_user_macro_book_create:
 * @self: an #LfUserMacroBook
 * @scope: where to keep it
 * @name: its name (trimmed, 1 .. %LF_USER_MACRO_NAME_MAX characters,
 *   unique in @scope)
 * @icon: (nullable): an icon name
 * @body: its body (at most %LF_USER_MACRO_BODY_MAX bytes of UTF-8)
 * @runtime: (nullable): its runtime, %NULL for
 *   %LF_USER_MACRO_DEFAULT_RUNTIME
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): the new macro; %NULL with
 *   %LF_ERROR_INVALID_DATA (name, body, runtime) or %LF_ERROR_NOT_ALLOWED
 *   (%LF_USER_MACRO_MAX reached)
 */
LfUserMacro *
lf_user_macro_book_create(
	LfUserMacroBook   *self,
	LfUserMacroScope   scope,
	const gchar       *name,
	const gchar       *icon,
	const gchar       *body,
	const gchar       *runtime,
	GError           **error
);

/**
 * lf_user_macro_book_update:
 * @self: an #LfUserMacroBook
 * @id: a macro id
 * @name: the new name
 * @icon: (nullable): the new icon name
 * @body: the new body
 * @runtime: (nullable): the new runtime
 * @error: return location for a #GError
 *
 * Replaces a macro (same id, same scope) under the rules of
 * lf_user_macro_book_create().
 *
 * Returns: (transfer none) (nullable): the new version; %NULL with
 *   %LF_ERROR_NOT_FOUND or the errors of lf_user_macro_book_create()
 */
LfUserMacro *
lf_user_macro_book_update(
	LfUserMacroBook  *self,
	const gchar      *id,
	const gchar      *name,
	const gchar      *icon,
	const gchar      *body,
	const gchar      *runtime,
	GError          **error
);

/**
 * lf_user_macro_book_remove:
 * @self: an #LfUserMacroBook
 * @id: a macro id
 *
 * Returns: %TRUE when it existed
 */
gboolean
lf_user_macro_book_remove(
	LfUserMacroBook *self,
	const gchar     *id
);

/**
 * lf_user_macro_book_clear:
 * @self: an #LfUserMacroBook
 * @scope: the scope to empty
 */
void
lf_user_macro_book_clear(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
);

/**
 * lf_user_macro_book_save_state:
 * @self: an #LfUserMacroBook
 * @scope: a scope
 *
 * Returns: (transfer full): `(ua(sssss))`: the next id number and every
 *   macro as (id, name, icon, body, runtime); the character's is the
 *   save section "macros"
 */
GVariant *
lf_user_macro_book_save_state(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
);

/**
 * lf_user_macro_book_restore_state:
 * @self: an #LfUserMacroBook
 * @scope: the scope to replace
 * @state: lf_user_macro_book_save_state()'s value
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (another type, a bad
 *   or duplicate macro) leaves the scope unchanged
 */
gboolean
lf_user_macro_book_restore_state(
	LfUserMacroBook   *self,
	LfUserMacroScope   scope,
	GVariant          *state,
	GError           **error
);

/**
 * lf_user_macro_book_load_file:
 * @self: an #LfUserMacroBook
 * @path: an account macros file
 * @error: return location for a #GError
 *
 * Replaces the account's macros with the file's (a YAML mapping:
 * `version: 1`, `next:` and a `macros:` sequence of mappings with id,
 * name, icon, runtime and body).  A missing file is an empty scope.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a broken file
 *   (the account's macros stay as they were)
 */
gboolean
lf_user_macro_book_load_file(
	LfUserMacroBook  *self,
	const gchar      *path,
	GError          **error
);

/**
 * lf_user_macro_book_save_file:
 * @self: an #LfUserMacroBook
 * @path: where to write the account's macros
 * @error: return location for a #GError
 *
 * Writes the account's macros atomically, creating the directory.  A
 * write that would not change the file is skipped (the file keeps its
 * time), and an account with no macros creates no file.
 *
 * Returns: %TRUE on success (also when nothing needed writing)
 */
gboolean
lf_user_macro_book_save_file(
	LfUserMacroBook  *self,
	const gchar      *path,
	GError          **error
);

G_END_DECLS

#endif /* LF_USER_MACRO_H */
