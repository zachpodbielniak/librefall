/*
 * lf-script-api-macro.c - lf.macro.*: the player's macros
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.3): the session's
 * #LfMacroRunner and its #LfUserMacroBook (docs/ui/macros.org).
 *
 *   create(name, body[, icon[, runtime[, scope]]]) -> id
 *                                   scope "character" (default) or
 *                                   "account"; runtime "lua" (default),
 *                                   "python", "pygobject", "js", "c"
 *   update(id, name, body[, icon[, runtime]]) -> bool
 *   delete(id) -> bool
 *   list([scope]) -> string         ids, comma separated (both scopes,
 *                                   the character's first, without one)
 *   name(id) -> string | nil, body(id) -> string | nil,
 *   runtime(id) -> string | nil, find(name) -> id | nil
 *   run(id_or_name) -> task id      starts a macro (it runs from the next
 *                                   frame)
 *   run_text(body[, runtime]) -> task id
 *   execute(line) -> bool           one command line now
 *   stop([id]) -> int               /stop (every macro, or one)
 *   running([id]) -> int | bool     runs not done (or whether id runs)
 *   parse(body) -> string           the canonical form of a body (raises
 *                                   for a body that does not parse)
 *   test(body, line, state) -> string | nil
 *                                   the argument line (1-based) of body
 *                                   chooses for a state written as
 *                                   "combat,mod:shift,target,harm"
 *   set_modifiers(text) -> bool     the modifiers the conditions see:
 *                                   "shift,ctrl,alt" ("" none)
 *   target() -> string              the macro target's name ("" none)
 *   stats() -> string               the scheduler:
 *                                   "frame=N,tasks=N,instructions=N,max_instructions=N,
 *                                    time_us=N,max_time_us=N,budget_instructions=N,
 *                                    budget_us=N"
 *   reset_stats() -> bool           forgets the maxima
 *   runtimes() -> string            the runtimes this build has
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>
#include <string.h>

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

/* an optional string argument ("" counts as absent) */
static const gchar *
optional_string(
	guint          n_args,
	const GValue  *args,
	guint          index
){
	const gchar *text;

	if (index >= n_args)
		return NULL;
	text = lf_script_value_get_string(&args[index]);
	return text != NULL && *text != '\0' ? text : NULL;
}

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

HOST(host_create)
{
	LfMacroRunner *runner;
	LfUserMacro *macro;
	const gchar *name;
	const gchar *body;
	gint scope;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.create", n_args, 2, 5, error);
	if (runner == NULL)
		return FALSE;
	name = lf_script_require_string("lf.macro.create", args, 0, error);
	body = name != NULL ? lf_script_require_string("lf.macro.create", args, 1, error) : NULL;
	if (body == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.macro.create", LF_TYPE_USER_MACRO_SCOPE, args, n_args, 4,
	                             LF_USER_MACRO_SCOPE_CHARACTER, &scope, error))
		return FALSE;
	macro = lf_user_macro_book_create(lf_macro_runner_get_book(runner), (LfUserMacroScope)scope, name,
	                                  optional_string(n_args, args, 2), body,
	                                  optional_string(n_args, args, 3), error);
	if (macro == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_user_macro_get_id(macro));
	return TRUE;
}

HOST(host_update)
{
	LfMacroRunner *runner;
	const gchar *id;
	const gchar *name;
	const gchar *body;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.update", n_args, 3, 5, error);
	if (runner == NULL)
		return FALSE;
	id = lf_script_require_string("lf.macro.update", args, 0, error);
	name = id != NULL ? lf_script_require_string("lf.macro.update", args, 1, error) : NULL;
	body = name != NULL ? lf_script_require_string("lf.macro.update", args, 2, error) : NULL;
	if (body == NULL)
		return FALSE;
	if (lf_user_macro_book_update(lf_macro_runner_get_book(runner), id, name, optional_string(n_args, args, 3),
	                              body, optional_string(n_args, args, 4), error) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_delete)
{
	LfMacroRunner *runner;
	const gchar *id;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.delete", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	id = lf_script_require_string("lf.macro.delete", args, 0, error);
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_user_macro_book_remove(lf_macro_runner_get_book(runner), id));
	return TRUE;
}

HOST(host_list)
{
	LfUserMacroBook *book;
	LfMacroRunner *runner;
	GString *text;
	gint scope;
	gint s;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.list", n_args, 0, 1, error);
	if (runner == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.macro.list", LF_TYPE_USER_MACRO_SCOPE, args, n_args, 0, -1, &scope, error))
		return FALSE;
	book = lf_macro_runner_get_book(runner);
	text = g_string_new(NULL);
	for (s = LF_USER_MACRO_SCOPE_CHARACTER; s <= LF_USER_MACRO_SCOPE_ACCOUNT; s++) {
		guint i;

		if (scope >= 0 && scope != s)
			continue;
		for (i = 0; i < lf_user_macro_book_get_count(book, (LfUserMacroScope)s); i++) {
			if (text->len > 0)
				g_string_append_c(text, ',');
			g_string_append(text, lf_user_macro_get_id(lf_user_macro_book_get_nth(book, (LfUserMacroScope)s, i)));
		}
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* name(), body(), runtime(): one field of a macro */
static gboolean
macro_field(
	const gchar   *name,
	gint           field,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMacroRunner *runner;
	LfUserMacro *macro;
	const gchar *id;

	runner = require_runner(user_data, name, n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	id = lf_script_require_string(name, args, 0, error);
	if (id == NULL)
		return FALSE;
	macro = lf_user_macro_book_get(lf_macro_runner_get_book(runner), id);
	if (macro == NULL)
		return TRUE;
	lf_script_return_string(return_value, field == 0 ? lf_user_macro_get_name(macro)
	                                      : field == 1 ? lf_user_macro_get_body(macro)
	                                                   : lf_user_macro_get_runtime(macro));
	return TRUE;
}

HOST(host_name)
{
	(void)scripting;
	return macro_field("lf.macro.name", 0, n_args, args, return_value, user_data, error);
}

HOST(host_body)
{
	(void)scripting;
	return macro_field("lf.macro.body", 1, n_args, args, return_value, user_data, error);
}

HOST(host_runtime)
{
	(void)scripting;
	return macro_field("lf.macro.runtime", 2, n_args, args, return_value, user_data, error);
}

HOST(host_find)
{
	LfMacroRunner *runner;
	LfUserMacro *macro;
	const gchar *name;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.find", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	name = lf_script_require_string("lf.macro.find", args, 0, error);
	if (name == NULL)
		return FALSE;
	macro = lf_user_macro_book_find(lf_macro_runner_get_book(runner), name);
	if (macro != NULL)
		lf_script_return_string(return_value, lf_user_macro_get_id(macro));
	return TRUE;
}

HOST(host_run)
{
	LfMacroRunner *runner;
	const gchar *what;
	guint id;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.run", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	what = lf_script_require_string("lf.macro.run", args, 0, error);
	if (what == NULL)
		return FALSE;
	id = lf_macro_runner_run(runner, what, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, (gint64)id);
	return TRUE;
}

HOST(host_run_text)
{
	LfMacroRunner *runner;
	const gchar *body;
	guint id;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.run_text", n_args, 1, 2, error);
	if (runner == NULL)
		return FALSE;
	body = lf_script_require_string("lf.macro.run_text", args, 0, error);
	if (body == NULL)
		return FALSE;
	id = lf_macro_runner_run_text(runner, "script", body, optional_string(n_args, args, 1), error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, (gint64)id);
	return TRUE;
}

HOST(host_execute)
{
	LfMacroRunner *runner;
	const gchar *line;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.execute", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	line = lf_script_require_string("lf.macro.execute", args, 0, error);
	if (line == NULL || !lf_macro_runner_execute(runner, line, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_stop)
{
	LfMacroRunner *runner;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.stop", n_args, 0, 1, error);
	if (runner == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_macro_runner_stop(runner, optional_string(n_args, args, 0)));
	return TRUE;
}

HOST(host_running)
{
	LfMacroRunner *runner;
	const gchar *id;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.running", n_args, 0, 1, error);
	if (runner == NULL)
		return FALSE;
	id = optional_string(n_args, args, 0);
	if (id != NULL)
		lf_script_return_boolean(return_value, lf_macro_runner_is_running(runner, id));
	else
		lf_script_return_int(return_value, (gint64)lf_macro_runner_get_running_count(runner));
	return TRUE;
}

HOST(host_parse)
{
	g_autoptr(LfMacroProgram) program = NULL;
	g_autofree gchar *text = NULL;
	const gchar *body;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.macro.parse", n_args, 1, 1, error))
		return FALSE;
	body = lf_script_require_string("lf.macro.parse", args, 0, error);
	if (body == NULL)
		return FALSE;
	program = lf_macro_program_parse(body, error);
	if (program == NULL)
		return FALSE;
	text = lf_macro_program_describe(program);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* "combat,mod:shift,target,harm" into a state */
static void
state_from_text(
	const gchar  *text,
	LfMacroState *state
){
	g_auto(GStrv) words = NULL;
	guint i;

	memset(state, 0, sizeof(*state));
	words = g_strsplit(text != NULL ? text : "", ",", -1);
	for (i = 0; words[i] != NULL; i++) {
		g_strstrip(words[i]);
		if (strcmp(words[i], "combat") == 0)
			state->combat = TRUE;
		else if (strcmp(words[i], "mod:shift") == 0 || strcmp(words[i], "shift") == 0)
			state->modifiers |= LF_MACRO_MOD_SHIFT;
		else if (strcmp(words[i], "mod:ctrl") == 0 || strcmp(words[i], "ctrl") == 0)
			state->modifiers |= LF_MACRO_MOD_CTRL;
		else if (strcmp(words[i], "mod:alt") == 0 || strcmp(words[i], "alt") == 0)
			state->modifiers |= LF_MACRO_MOD_ALT;
		else if (strcmp(words[i], "indoors") == 0)
			state->indoors = TRUE;
		else if (strcmp(words[i], "dungeon") == 0)
			state->dungeon = state->indoors = TRUE;
		else if (strcmp(words[i], "swimming") == 0)
			state->swimming = TRUE;
		else if (strcmp(words[i], "stealth") == 0)
			state->stealth = TRUE;
		else if (strcmp(words[i], "mounted") == 0)
			state->mounted = TRUE;
		else if (strcmp(words[i], "casting") == 0)
			state->casting = TRUE;
		else if (strcmp(words[i], "target") == 0)
			state->target_exists = TRUE;
		else if (strcmp(words[i], "harm") == 0)
			state->target_hostile = state->target_exists = TRUE;
		else if (strcmp(words[i], "dead") == 0)
			state->target_dead = state->target_exists = TRUE;
		else if (strcmp(words[i], "player-dead") == 0)
			state->player_dead = TRUE;
	}
}

HOST(host_test)
{
	g_autoptr(LfMacroProgram) program = NULL;
	LfMacroState state;
	const gchar *body;
	gdouble line;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.macro.test", n_args, 2, 3, error))
		return FALSE;
	body = lf_script_require_string("lf.macro.test", args, 0, error);
	if (body == NULL || !lf_script_require_number("lf.macro.test", args, 1, &line, error))
		return FALSE;
	program = lf_macro_program_parse(body, error);
	if (program == NULL)
		return FALSE;
	state_from_text(n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL, &state);
	if (line >= 1.0)
		lf_script_return_string(return_value, lf_macro_program_select(program, (guint)line - 1, &state));
	return TRUE;
}

HOST(host_set_modifiers)
{
	LfMacroRunner *runner;
	LfMacroState state;

	(void)scripting;
	runner = require_runner(user_data, "lf.macro.set_modifiers", n_args, 1, 1, error);
	if (runner == NULL)
		return FALSE;
	state_from_text(lf_script_value_get_string(&args[0]), &state);
	lf_macro_runner_set_modifiers(runner, state.modifiers);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_target)
{
	LfMacroRunner *runner;
	LfEntity *target;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.macro.target", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	target = lf_macro_runner_get_target(runner);
	lf_script_return_string(return_value, target != NULL && lf_entity_get_name(target) != NULL
	                                          ? lf_entity_get_name(target) : "");
	return TRUE;
}

HOST(host_stats)
{
	g_autofree gchar *text = NULL;
	LrgScriptScheduler *scheduler;
	LfMacroRunner *runner;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.macro.stats", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	scheduler = LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(runner));
	text = g_strdup_printf("frame=%" G_GUINT64_FORMAT ",tasks=%u,instructions=%" G_GUINT64_FORMAT
	                       ",max_instructions=%" G_GUINT64_FORMAT ",time_us=%" G_GINT64_FORMAT
	                       ",max_time_us=%" G_GINT64_FORMAT ",budget_instructions=%" G_GUINT64_FORMAT
	                       ",budget_us=%" G_GINT64_FORMAT,
	                       lrg_script_scheduler_get_frame(scheduler),
	                       lrg_script_scheduler_get_task_count(scheduler),
	                       lrg_script_scheduler_get_last_frame_instructions(scheduler),
	                       lrg_script_scheduler_get_max_frame_instructions(scheduler),
	                       lrg_script_scheduler_get_last_frame_time_us(scheduler),
	                       lrg_script_scheduler_get_max_frame_time_us(scheduler),
	                       lrg_script_scheduler_get_instruction_budget(scheduler),
	                       lrg_script_scheduler_get_frame_budget_us(scheduler));
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_reset_stats)
{
	LfMacroRunner *runner;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.macro.reset_stats", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	lrg_script_scheduler_reset_stats(LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(runner)));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_runtimes)
{
	static const gchar *const names[] = { "lua", "python", "pygobject", "js", "c" };
	LfMacroRunner *runner;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.macro.runtimes", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		if (!lf_macro_runner_runtime_is_available(runner, names[i]))
			continue;
		if (text->len > 0)
			g_string_append_c(text, ',');
		g_string_append(text, names[i]);
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.macro.should_yield() -> bool: G7, the cooperative interrupt point of code run at once */
HOST(host_should_yield)
{
	LfMacroRunner *runner;

	(void)scripting;
	(void)args;
	runner = require_runner(user_data, "lf.macro.should_yield", n_args, 0, 0, error);
	if (runner == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_macro_runner_should_yield(runner));
	return TRUE;
}

const LfHostFunction lf_script_api_macro_functions[] = {
	{ "lf_macro_create", host_create },
	{ "lf_macro_update", host_update },
	{ "lf_macro_delete", host_delete },
	{ "lf_macro_list", host_list },
	{ "lf_macro_name", host_name },
	{ "lf_macro_body", host_body },
	{ "lf_macro_runtime", host_runtime },
	{ "lf_macro_find", host_find },
	{ "lf_macro_run", host_run },
	{ "lf_macro_run_text", host_run_text },
	{ "lf_macro_execute", host_execute },
	{ "lf_macro_stop", host_stop },
	{ "lf_macro_running", host_running },
	{ "lf_macro_parse", host_parse },
	{ "lf_macro_test", host_test },
	{ "lf_macro_set_modifiers", host_set_modifiers },
	{ "lf_macro_target", host_target },
	{ "lf_macro_stats", host_stats },
	{ "lf_macro_reset_stats", host_reset_stats },
	{ "lf_macro_runtimes", host_runtimes },
	{ "lf_macro_should_yield", host_should_yield },
	{ NULL, NULL }
};
