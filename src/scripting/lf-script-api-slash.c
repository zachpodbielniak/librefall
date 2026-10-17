/*
 * lf-script-api-slash.c - lf.slash.*: slash commands of mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.3).  A mod adds its
 * own slash commands to macros (docs/ui/macros.org):
 *
 *   register(name, function_name[, help]) -> bool
 *                                    `/name argument` calls the script
 *                                    function function_name(argument) in
 *                                    the registering context (any
 *                                    backend); a Lua handler may start a
 *                                    task with lf.spawn(); the command is
 *                                    the mod's and goes when it unloads
 *   unregister(name) -> bool
 *   list() -> string                 every command, comma separated
 *   run(line) -> bool                one command line now (as typed)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>

/* the script handler of a registered command */
typedef struct {
	GWeakRef  scripting;
	gchar    *function;
} ScriptCommand;

static void
script_command_free(gpointer data)
{
	ScriptCommand *command;

	command = (ScriptCommand *)data;
	g_weak_ref_clear(&command->scripting);
	g_free(command->function);
	g_free(command);
}

static gboolean
run_script_command(
	LfMacroRunner  *runner,
	const gchar    *name,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_autoptr(LrgScripting) scripting = NULL;
	ScriptCommand *command;
	GValue arg = G_VALUE_INIT;
	gboolean ok;

	(void)runner;
	command = (ScriptCommand *)user_data;
	scripting = (LrgScripting *)g_weak_ref_get(&command->scripting);
	if (scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/%s: its mod is gone", name);
		return FALSE;
	}
	g_value_init(&arg, G_TYPE_STRING);
	g_value_set_string(&arg, argument);
	ok = lrg_scripting_call_function(scripting, command->function, NULL, 1, &arg, error);
	g_value_unset(&arg);
	return ok;
}

static LfMacroRunner *
require_runner(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfMacroRunner *runner;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	runner = lf_macro_runner_get_for_session(session);
	if (runner == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session runs no macros", name);
	return runner;
}

static gboolean
host_register(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMacroRunner *runner;
	ScriptCommand *command;
	const gchar *name;
	const gchar *function;

	runner = require_runner(user_data, "lf.slash.register", n_args, 2, 3, error);
	if (runner == NULL)
		return FALSE;
	name = lf_script_require_string("lf.slash.register", args, 0, error);
	function = name != NULL ? lf_script_require_string("lf.slash.register", args, 1, error) : NULL;
	if (function == NULL)
		return FALSE;
	if (!lrg_scripting_has_function(scripting, function)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.slash.register: there is no function '%s'",
		            function);
		return FALSE;
	}
	command = g_new0(ScriptCommand, 1);
	g_weak_ref_init(&command->scripting, scripting);
	command->function = g_strdup(function);
	if (!lf_macro_runner_register_command(runner, name,
	                                      n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL,
	                                      lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                                      run_script_command, command, script_command_free, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_unregister(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMacroRunner *runner;
	const gchar *name;

	(void)scripting;
	runner = require_runner(user_data, "lf.slash.unregister", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	name = lf_script_require_string("lf.slash.unregister", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_macro_runner_unregister_command(runner, name));
	return TRUE;
}

static gboolean
host_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	g_autofree gchar *text = NULL;
	LfMacroRunner *runner;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.slash.list", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	names = lf_macro_runner_list_commands(runner);
	text = g_strjoinv(",", names);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_run(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMacroRunner *runner;
	const gchar *line;

	(void)scripting;
	runner = require_runner(user_data, "lf.slash.run", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	line = lf_script_require_string("lf.slash.run", args, 0, error);
	if (line == NULL || !lf_macro_runner_execute(runner, line, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_slash_functions[] = {
	{ "lf_slash_register", host_register },
	{ "lf_slash_unregister", host_unregister },
	{ "lf_slash_list", host_list },
	{ "lf_slash_run", host_run },
	{ NULL, NULL }
};
