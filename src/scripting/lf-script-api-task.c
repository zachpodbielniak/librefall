/*
 * lf-script-api-task.c - lf.wait, lf.spawn and the other task primitives
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.3).  Script tasks
 * run on the session's scheduler (#LfMacroRunner, libregnum's
 * LrgScriptScheduler) a little every frame.  In Lua these names are
 * replaced, right after the prelude, by libregnum's coroutine library
 * (lrg_script_task_lua_install_library(), see lf_script_api_install()):
 *
 *   spawn(fn[, name]) -> id     starts fn as a coroutine task
 *   wait(seconds)               suspends the running task
 *   wait_frames(n), yield()     the same for frames / the next frame
 *   wait_until(fn[, timeout])   yields until fn() is true (or timeout)
 *   cancelled() -> bool         the running task was asked to stop
 *   cancel(id) -> bool, running() -> id | nil, time(), frame()
 *
 * Every other backend (Python, PyGObject, Gjs, crispy C, native) gets
 * the flat functions below: its tasks are step functions called once a
 * frame (libregnum's LrgScriptTaskCallback):
 *
 *   lf_spawn(function_name[, name]) -> id   calls function_name(id,
 *                                           cancelled) every frame; its
 *                                           result is the next wait:
 *                                           seconds (> 0), 0 / true for
 *                                           the next frame, false / none
 *                                           to finish
 *   lf_cancel(id) -> bool, lf_cancelled() -> bool,
 *   lf_running() -> id (0 outside a task), lf_time(), lf_frame()
 *   lf_wait(), lf_wait_frames(), lf_wait_until()
 *                                           raise: only Lua coroutines
 *                                           suspend; a step returns its wait
 *                                           (there is no flat lf_yield:
 *                                           "yield" is a keyword of Python
 *                                           and JavaScript; Lua's lf.yield
 *                                           comes with the library)
 *
 * See docs/mods/scripting-api.org and docs/ui/macros.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>

/* the session's scheduler, or an error */
static LrgScriptScheduler *
require_scheduler(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfMacroRunner *runner;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	runner = lf_macro_runner_get_for_session(session);
	if (runner == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session runs no script tasks", name);
		return NULL;
	}
	return LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(runner));
}

static gboolean
not_a_coroutine(
	const gchar  *name,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "%s: only Lua tasks suspend; a step function started with lf.spawn returns "
	            "its wait (seconds, 0 for the next frame, false to finish)", name);
	return FALSE;
}

static gboolean
host_wait(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)n_args;
	(void)args;
	(void)return_value;
	(void)user_data;
	return not_a_coroutine("lf.wait", error);
}

static gboolean
host_wait_frames(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)n_args;
	(void)args;
	(void)return_value;
	(void)user_data;
	return not_a_coroutine("lf.wait_frames", error);
}

static gboolean
host_wait_until(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)n_args;
	(void)args;
	(void)return_value;
	(void)user_data;
	return not_a_coroutine("lf.wait_until", error);
}

static gboolean
host_cancelled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgScriptTask *task;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.cancelled", n_args, 0, 0, error))
		return FALSE;
	task = lrg_script_task_get_current();
	lf_script_return_boolean(return_value, task != NULL && lrg_script_task_is_cancel_requested(task));
	return TRUE;
}

static gboolean
host_running(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgScriptTask *task;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.running", n_args, 0, 0, error))
		return FALSE;
	task = lrg_script_task_get_current();
	lf_script_return_int(return_value, task != NULL ? (gint64)lrg_script_task_get_id(task) : 0);
	return TRUE;
}

/* lf_spawn(function_name[, name]): a step task of this context's function */
static gboolean
host_spawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LrgScriptTask) task = NULL;
	LrgScriptScheduler *scheduler;
	const gchar *function;
	const gchar *name;

	if (!lf_script_check_arity("lf.spawn", n_args, 1, 2, error))
		return FALSE;
	function = lf_script_require_string("lf.spawn", args, 0, error);
	if (function == NULL)
		return FALSE;
	if (!lrg_scripting_has_function(scripting, function)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.spawn: there is no function '%s'", function);
		return FALSE;
	}
	scheduler = require_scheduler(user_data, "lf.spawn", error);
	if (scheduler == NULL)
		return FALSE;
	name = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	task = lrg_script_task_callback_new_for_function(scripting, function);
	if (name != NULL)
		lrg_script_task_set_name(task, name);
	lrg_script_task_set_owner(task, lf_script_api_get_owner(LF_SCRIPT_API(user_data)));
	lf_script_return_int(return_value, (gint64)lrg_script_scheduler_add(scheduler, task));
	return TRUE;
}

static gboolean
host_cancel(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgScriptScheduler *scheduler;
	gdouble id;

	(void)scripting;
	if (!lf_script_check_arity("lf.cancel", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_require_number("lf.cancel", args, 0, &id, error))
		return FALSE;
	scheduler = require_scheduler(user_data, "lf.cancel", error);
	if (scheduler == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, id >= 1.0 && lrg_script_scheduler_cancel(scheduler, (guint)id));
	return TRUE;
}

static gboolean
host_time(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgScriptScheduler *scheduler;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.time", n_args, 0, 0, error))
		return FALSE;
	scheduler = require_scheduler(user_data, "lf.time", error);
	if (scheduler == NULL)
		return FALSE;
	lf_script_return_double(return_value, lrg_script_scheduler_get_time(scheduler));
	return TRUE;
}

static gboolean
host_frame(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgScriptScheduler *scheduler;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frame", n_args, 0, 0, error))
		return FALSE;
	scheduler = require_scheduler(user_data, "lf.frame", error);
	if (scheduler == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lrg_script_scheduler_get_frame(scheduler));
	return TRUE;
}

const LfHostFunction lf_script_api_task_functions[] = {
	{ "lf_wait", host_wait },
	{ "lf_wait_frames", host_wait_frames },
	{ "lf_wait_until", host_wait_until },
	{ "lf_cancelled", host_cancelled },
	{ "lf_running", host_running },
	{ "lf_spawn", host_spawn },
	{ "lf_cancel", host_cancel },
	{ "lf_time", host_time },
	{ "lf_frame", host_frame },
	{ NULL, NULL }
};
