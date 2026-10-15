/*
 * lf-script-api-private.h - internals shared by the lf.* script API modules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 *
 * The script API is split into area modules, one file each:
 *
 *   lf-script-api.c          the LfScriptApi object, script hook dispatch,
 *                            backend detection, preludes, shared helpers
 *   lf-script-api-<area>.c   host functions of one area, exported as a
 *                            NULL-terminated LfHostFunction table named
 *                            lf_script_api_<area>_functions
 *
 * Adding an area (M2: player, world, test; later ui, quest, ...) means
 * one new file and one X(<area>) line in LF_SCRIPT_API_MODULES below;
 * nothing else changes.  Registration and the `lf` namespace prelude
 * follow the order of the list, then the order of each table.
 *
 * Namespacing inside `lf`: a flat name "lf_player_position" becomes
 * `lf.player_position` in every prelude.  Nested tables
 * (`lf.player.position`, `lf.test.quit`) are added by U2.8 in
 * build_prelude() (lf-script-api.c) from the same tables, splitting the
 * member at the area name; the flat names stay registered for crispy C
 * and native modules.
 */

#ifndef LF_SCRIPT_API_PRIVATE_H
#define LF_SCRIPT_API_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * The module table.  Keep "core", "event" and "game" first and in this
 * order: their registration order is part of the M1 behaviour.
 */
#define LF_SCRIPT_API_MODULES(X) \
	X(core) \
	X(event) \
	X(game)

/* how events are handed to script functions; see lf-script-api.c */
typedef enum {
	LF_SCRIPT_FLAVOR_SCALAR,
	LF_SCRIPT_FLAVOR_SCRIPTABLE,
	LF_SCRIPT_FLAVOR_NATIVE
} LfScriptFlavor;

/* which `lf` namespace prelude a backend understands */
typedef enum {
	LF_SCRIPT_PRELUDE_NONE,
	LF_SCRIPT_PRELUDE_LUA,
	LF_SCRIPT_PRELUDE_PYTHON,
	LF_SCRIPT_PRELUDE_JS
} LfScriptPrelude;

struct _LfScriptApi {
	GObject          parent_instance;

	LfHookBus       *hooks;          /* owned */
	LfConfig        *config;         /* owned */
	gchar           *owner;
	LrgScripting    *scripting;      /* weak pointer: the context owns us */
	LfScriptFlavor   flavor;
	LfHookEvent     *last_location;  /* last location/dungeon-enter (owned) */
	LfGame          *game;           /* weak pointer, from world-ready */
	GHashTable      *handler_ids;    /* ids lf.on() returned; lf.off() scope */
	gboolean         installed;
};

/* one host function: flat name ("lf_" + namespace member) and callback */
typedef struct {
	const gchar           *name;
	LrgScriptingCFunction  func;
} LfHostFunction;

/* every module exports its NULL-terminated table */
#define LF_SCRIPT_API_DECLARE_MODULE(area) \
	G_GNUC_INTERNAL extern const LfHostFunction lf_script_api_##area##_functions[];

LF_SCRIPT_API_MODULES(LF_SCRIPT_API_DECLARE_MODULE)

/* --- GValue helpers --- */

/* the string in @value, or NULL when it holds anything else */
G_GNUC_INTERNAL const gchar *
lf_script_value_get_string(const GValue *value);

/* reads any integer-like or floating value as gint64 */
G_GNUC_INTERNAL gboolean
lf_script_value_get_int64(
	const GValue *value,
	gint64       *out
);

/* Lua/Python/JavaScript common truthiness */
G_GNUC_INTERNAL gboolean
lf_script_value_is_truthy(const GValue *value);

/* a scalar spelled as YAML would, or NULL for non-scalars */
G_GNUC_INTERNAL gchar *
lf_script_value_to_text(const GValue *value);

/* --- argument helpers --- */

/* checks the argument count of a host function or method */
G_GNUC_INTERNAL gboolean
lf_script_check_arity(
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
);

/* fetches a required string argument */
G_GNUC_INTERNAL const gchar *
lf_script_require_string(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
);

/* reads a numeric argument as a double */
G_GNUC_INTERNAL gboolean
lf_script_require_number(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gdouble       *out,
	GError       **error
);

/* reads arguments [first, first + 3) as an engine position */
G_GNUC_INTERNAL gboolean
lf_script_require_position(
	const gchar   *name,
	const GValue  *args,
	guint          first,
	gfloat        *position,
	GError       **error
);

/* --- event helpers --- */

/* copies field @key of @event into the uninitialized @out (unset if absent) */
G_GNUC_INTERNAL void
lf_script_field_get(
	LfHookEvent *event,
	const gchar *key,
	GValue      *out
);

/* stores a script value as an event field; nil removes it */
G_GNUC_INTERNAL gboolean
lf_script_field_set(
	LfHookEvent   *event,
	const gchar   *key,
	const GValue  *value,
	GError       **error
);

/* "a,b,c" from the sorted field names */
G_GNUC_INTERNAL gchar *
lf_script_fields_join(LfHookEvent *event);

/* casts @text ("allow", "deny", "no-opinion") as the handler's vote */
G_GNUC_INTERNAL gboolean
lf_script_vote_nick(
	LfHookEvent  *event,
	const gchar  *text,
	GError      **error
);

/* the event of the running script handler, or an error outside handlers */
G_GNUC_INTERNAL LfHookEvent *
lf_script_require_current_event(
	const gchar  *name,
	GError      **error
);

/* --- API state --- */

/*
 * the running game (learnt from world-ready), or LF_ERROR_UNSUPPORTED
 * before it
 */
G_GNUC_INTERNAL LfGame *
lf_script_api_require_game(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
);

/*
 * connects script function @function to the hook named @hook_name,
 * owned by the API's owner and remembered for lf.off(); returns the
 * handler id or 0 with @error set
 */
G_GNUC_INTERNAL guint
lf_script_api_connect_script_handler(
	LfScriptApi  *self,
	const gchar  *hook_name,
	const gchar  *function,
	gint          priority,
	GError      **error
);

G_END_DECLS

#endif /* LF_SCRIPT_API_PRIVATE_H */
