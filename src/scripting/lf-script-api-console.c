/*
 * lf-script-api-console.c - lf.console.*: the developer console
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8, U8.6), bound as the nested
 * table lf.console and as the flat names lf_console_*.  Everything acts
 * on the session's LfDevConsole (lf_dev_console_get_for_session());
 * without one (debug.console off in a release build) every function but
 * enabled() raises a script error.  The drop-down's functions (open,
 * is_open, key, input) need the window.
 *
 *   enabled() -> bool             the session has a console
 *   print(text [, error]) -> true a line in the scrollback (what the
 *                                 console's Lua wrapper prints values with)
 *   run(line) -> string|nil       runs a line as typed (lf_dev_console_run())
 *   lines([n]) -> string          the last n scrollback lines, "\n" joined
 *   history() -> string           the history, "\n" joined
 *   complete(line) -> string      the candidates, "," joined
 *   complete_line(line) -> string the line Tab makes
 *   runtime() -> string           the runtime lines run in
 *   set_runtime(name) -> true
 *   runtimes() -> string          "," joined
 *   running() -> int              unfinished console tasks
 *   open([bool]) -> bool          shows or hides the drop-down
 *   is_open() -> bool
 *   key(key) -> bool              a key into the open drop-down
 *   input() -> string             the line typed in the drop-down
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's console, or an error */
static LfDevConsole *
require_console(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfDevConsole *console;
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	console = lf_dev_console_get_for_session(session);
	if (console == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the developer console is off (debug.console)", name);
	return console;
}

/* the game's UI manager, or an error */
static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the window has no UI", name);
	return ui;
}

static void
return_joined(
	GValue      *out,
	gchar      **items,
	const gchar *separator
){
	g_autofree gchar *text = NULL;

	text = g_strjoinv(separator, items);
	lf_script_return_string(out, text);
}

/* lf.console.enabled() -> bool */
static gboolean
host_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.console.enabled", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.console.enabled", NULL);
	lf_script_return_boolean(return_value, session != NULL && lf_dev_console_get_for_session(session) != NULL);
	return TRUE;
}

/* lf.console.print(text [, error]) -> true */
static gboolean
host_print(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDevConsole *console;
	const gchar *text;

	(void)scripting;
	console = require_console(user_data, "lf.console.print", n_args, 1, 2, error);
	if (console == NULL)
		return FALSE;
	text = lf_script_value_get_string(&args[0]);
	if (text == NULL) {
		g_autofree gchar *shown = lf_script_value_to_text(&args[0]);

		lf_dev_console_print(console, shown, n_args > 1 && lf_script_value_is_truthy(&args[1]));
	} else {
		lf_dev_console_print(console, text, n_args > 1 && lf_script_value_is_truthy(&args[1]));
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.console.run(line) -> string|nil */
static gboolean
host_run(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *result = NULL;
	LfDevConsole *console;
	const gchar *line;

	(void)scripting;
	console = require_console(user_data, "lf.console.run", n_args, 1, 1, error);
	if (console == NULL)
		return FALSE;
	line = lf_script_require_string("lf.console.run", args, 0, error);
	if (line == NULL)
		return FALSE;
	result = lf_dev_console_run(console, line, error);
	if (result == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_string(return_value, result);
	return TRUE;
}

/* lf.console.lines([n]) -> string */
static gboolean
host_lines(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) lines = NULL;
	LfDevConsole *console;
	gdouble count;

	(void)scripting;
	console = require_console(user_data, "lf.console.lines", n_args, 0, 1, error);
	if (console == NULL)
		return FALSE;
	count = 0.0;
	if (n_args > 0 && !lf_script_require_number("lf.console.lines", args, 0, &count, error))
		return FALSE;
	lines = lf_dev_console_get_lines(console, count > 0.0 ? (guint)count : 0);
	return_joined(return_value, lines, "\n");
	return TRUE;
}

/* lf.console.history() -> string */
static gboolean
host_history(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) history = NULL;
	LfDevConsole *console;

	(void)scripting;
	(void)args;
	console = require_console(user_data, "lf.console.history", n_args, 0, 0, error);
	if (console == NULL)
		return FALSE;
	history = lf_dev_console_get_history(console);
	return_joined(return_value, history, "\n");
	return TRUE;
}

/* lf.console.complete(line) -> string */
static gboolean
host_complete(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) found = NULL;
	LfDevConsole *console;
	const gchar *line;

	(void)scripting;
	console = require_console(user_data, "lf.console.complete", n_args, 1, 1, error);
	line = console != NULL ? lf_script_require_string("lf.console.complete", args, 0, error) : NULL;
	if (line == NULL)
		return FALSE;
	found = lf_dev_console_complete(console, line);
	return_joined(return_value, found, ",");
	return TRUE;
}

/* lf.console.complete_line(line) -> string */
static gboolean
host_complete_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *completed = NULL;
	LfDevConsole *console;
	const gchar *line;

	(void)scripting;
	console = require_console(user_data, "lf.console.complete_line", n_args, 1, 1, error);
	line = console != NULL ? lf_script_require_string("lf.console.complete_line", args, 0, error) : NULL;
	if (line == NULL)
		return FALSE;
	completed = lf_dev_console_complete_line(console, line);
	lf_script_return_string(return_value, completed);
	return TRUE;
}

/* lf.console.runtime() -> string */
static gboolean
host_runtime(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDevConsole *console;

	(void)scripting;
	(void)args;
	console = require_console(user_data, "lf.console.runtime", n_args, 0, 0, error);
	if (console == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_dev_console_get_runtime(console));
	return TRUE;
}

/* lf.console.set_runtime(name) -> true */
static gboolean
host_set_runtime(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDevConsole *console;
	const gchar *name;

	(void)scripting;
	console = require_console(user_data, "lf.console.set_runtime", n_args, 1, 1, error);
	name = console != NULL ? lf_script_require_string("lf.console.set_runtime", args, 0, error) : NULL;
	if (name == NULL || !lf_dev_console_set_runtime(console, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.console.runtimes() -> string */
static gboolean
host_runtimes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	LfDevConsole *console;

	(void)scripting;
	(void)args;
	console = require_console(user_data, "lf.console.runtimes", n_args, 0, 0, error);
	if (console == NULL)
		return FALSE;
	names = lf_dev_console_list_runtimes(console);
	return_joined(return_value, names, ",");
	return TRUE;
}

/* lf.console.running() -> int */
static gboolean
host_running(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDevConsole *console;

	(void)scripting;
	(void)args;
	console = require_console(user_data, "lf.console.running", n_args, 0, 0, error);
	if (console == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_dev_console_get_running(console));
	return TRUE;
}

/* lf.console.open([bool]) -> bool (open now) */
static gboolean
host_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDevConsole *console;
	LfUiManager *ui;
	gboolean open;

	(void)scripting;
	console = require_console(user_data, "lf.console.open", n_args, 0, 1, error);
	ui = console != NULL ? require_ui(user_data, "lf.console.open", error) : NULL;
	if (ui == NULL)
		return FALSE;
	open = n_args == 0 || lf_script_value_is_truthy(&args[0]);
	lf_ui_console_set_open(ui, open);
	lf_script_return_boolean(return_value, lf_ui_console_is_open(ui));
	return TRUE;
}

/* lf.console.is_open() -> bool */
static gboolean
host_is_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.console.is_open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.console.is_open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_console_is_open(ui));
	return TRUE;
}

/* lf.console.key(key) -> bool */
static gboolean
host_key(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *key;

	(void)scripting;
	if (!lf_script_check_arity("lf.console.key", n_args, 1, 1, error))
		return FALSE;
	key = lf_script_require_string("lf.console.key", args, 0, error);
	ui = key != NULL ? require_ui(user_data, "lf.console.key", error) : NULL;
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_console_key(ui, key));
	return TRUE;
}

/* lf.console.input() -> string */
static gboolean
host_input(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.console.input", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.console.input", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_ui_console_get_input(ui));
	return TRUE;
}

const LfHostFunction lf_script_api_console_functions[] = {
	{ "lf_console_enabled", host_enabled },
	{ "lf_console_print", host_print },
	{ "lf_console_run", host_run },
	{ "lf_console_lines", host_lines },
	{ "lf_console_history", host_history },
	{ "lf_console_complete", host_complete },
	{ "lf_console_complete_line", host_complete_line },
	{ "lf_console_runtime", host_runtime },
	{ "lf_console_set_runtime", host_set_runtime },
	{ "lf_console_runtimes", host_runtimes },
	{ "lf_console_running", host_running },
	{ "lf_console_open", host_open },
	{ "lf_console_is_open", host_is_open },
	{ "lf_console_key", host_key },
	{ "lf_console_input", host_input },
	{ NULL, NULL }
};
