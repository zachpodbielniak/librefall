/*
 * lf-dev-console.c - the developer console's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The console is libregnum's LrgDebugConsole with an
 * evaluator: code goes to a runtime of the session's LfMacroRunner (the
 * lf.* API installed, owned by the macros), Lua as a coroutine task of
 * the runner's scheduler so waits do not hold the frame.  A Lua line is
 * wrapped so that an expression prints its values through
 * lf.console.print (lf-script-api-console.c); the wrapper embeds the
 * line in a long bracket of a level the line never contains.  See
 * docs/frontend/console.org.
 */

#include "librefall.h"
#include "macro/lf-macro-python-private.h"

#include <libregnum.h>
#include <string.h>

#define CONSOLE_DATA_KEY "lf-dev-console"

/* what is copied from the log: messages and worse */
#define LOG_LEVELS ((GLogLevelFlags)(G_LOG_LEVEL_MESSAGE | G_LOG_LEVEL_WARNING | G_LOG_LEVEL_CRITICAL))

struct _LfDevConsole {
	GObject             parent_instance;

	LfSession          *session;        /* weak pointer */
	LrgDebugConsole    *console;        /* owned */
	gchar              *runtime;
	gchar              *history_path;
	LrgScriptScheduler *scheduler;      /* owned while finished_id is set */
	gulong              finished_id;
	GHashTable         *tasks;          /* task id -> TRUE, the unfinished */
	guint               serial;
	gboolean            open;
	gboolean            history_warned;
};

G_DEFINE_FINAL_TYPE(LfDevConsole, lf_dev_console, G_TYPE_OBJECT)

gboolean
lf_dev_console_is_enabled(LfConfig *config)
{
	gboolean enabled;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	g_object_get(config, "debug-console", &enabled, NULL);
#ifdef LF_DEBUG
	/* debug builds always have it */
	enabled = TRUE;
#endif
	return enabled;
}

static void
lf_dev_console_dispose(GObject *object)
{
	LfDevConsole *self;

	self = LF_DEV_CONSOLE(object);
	if (self->scheduler != NULL && self->finished_id != 0)
		g_signal_handler_disconnect(self->scheduler, self->finished_id);
	self->finished_id = 0;
	g_clear_object(&self->scheduler);
	if (self->console != NULL) {
		/* the log writer must not reach a console that goes */
		lrg_debug_console_set_log_capture(self->console, FALSE, 0);
		lrg_debug_console_set_evaluator(self->console, NULL, NULL, NULL);
		lrg_debug_console_set_completer(self->console, NULL, NULL, NULL);
	}
	g_clear_object(&self->console);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;

	G_OBJECT_CLASS(lf_dev_console_parent_class)->dispose(object);
}

static void
lf_dev_console_finalize(GObject *object)
{
	LfDevConsole *self;

	self = LF_DEV_CONSOLE(object);
	g_free(self->runtime);
	g_free(self->history_path);
	g_hash_table_unref(self->tasks);

	G_OBJECT_CLASS(lf_dev_console_parent_class)->finalize(object);
}

static void
lf_dev_console_class_init(LfDevConsoleClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_dev_console_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_dev_console_finalize;
}

static void
lf_dev_console_init(LfDevConsole *self)
{
	self->session = NULL;
	self->console = NULL;
	self->runtime = g_strdup(LF_USER_MACRO_DEFAULT_RUNTIME);
	self->history_path = NULL;
	self->scheduler = NULL;
	self->finished_id = 0;
	self->tasks = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->serial = 0;
	self->open = FALSE;
	self->history_warned = FALSE;
}

/* the session's macro runner, or NULL */
static LfMacroRunner *
runner_of(LfDevConsole *self)
{
	return self->session != NULL ? lf_macro_runner_get_for_session(self->session) : NULL;
}

/* writes the history; a failure is reported once a session */
static void
save_history(LfDevConsole *self)
{
	g_autoptr(GError) error = NULL;

	if (lrg_debug_console_save_history(self->console, self->history_path, &error) || self->history_warned)
		return;
	self->history_warned = TRUE;
	lrg_debug_console_print_error(self->console, error->message);
}

/* --- running code --- */

/*
 * lua_wrapper:
 * The line as an expression whose values are printed, else as
 * statements, inside a long bracket whose level the line never holds.
 */
static gchar *
lua_wrapper(const gchar *line)
{
	g_autofree gchar *eq = NULL;
	gint level;

	for (level = 0;; level++) {
		g_autofree gchar *close = NULL;

		g_free(eq);
		eq = g_strnfill((gsize)level, '=');
		close = g_strdup_printf("]%s", eq);
		if (strstr(line, close) == NULL)
			break;
	}
	/*
	 * G7: locals carry from line to line.  Every line runs in one scope table (the
	 * globals behind it), and at the statements' return a debug hook copies the
	 * chunk's locals into it, so "local x = 5" on one line is "x" on the next.
	 */
	return g_strdup_printf(
		"local __load = loadstring or load\n"
		"local __scope = rawget(_G, \"__console_scope\")\n"
		"if __scope == nil then\n"
		"  __scope = setmetatable({}, { __index = _G })\n"
		"  rawset(_G, \"__console_scope\", __scope)\n"
		"end\n"
		"local function __compile(s)\n"
		"  local f, e\n"
		"  if setfenv then\n"
		"    f, e = __load(s, \"=console\")\n"
		"    if f then setfenv(f, __scope) end\n"
		"  else\n"
		"    f, e = __load(s, \"=console\", \"t\", __scope)\n"
		"  end\n"
		"  return f, e\n"
		"end\n"
		"local __src = [%s[\n%s]%s]\n"
		"local __f = __compile(\"return \" .. __src)\n"
		"local __expression = __f ~= nil\n"
		"if __f == nil then\n"
		"  local __e\n"
		"  __f, __e = __compile(__src)\n"
		"  if __f == nil then error(__e, 0) end\n"
		"end\n"
		"local function __show(...)\n"
		"  local n = select(\"#\", ...)\n"
		"  if n == 0 then return end\n"
		"  local t = {}\n"
		"  for i = 1, n do t[i] = tostring((select(i, ...))) end\n"
		"  lf.console.print(table.concat(t, \"\\t\"))\n"
		"end\n"
		"if not __expression and debug and debug.sethook then\n"
		"  local __chunk = __f\n"
		"  debug.sethook(function()\n"
		"    local info = debug.getinfo(2, \"f\")\n"
		"    if info ~= nil and info.func == __chunk then\n"
		"      local i = 1\n"
		"      while true do\n"
		"        local name, value = debug.getlocal(2, i)\n"
		"        if name == nil then break end\n"
		"        if name:sub(1, 1) ~= \"(\" then __scope[name] = value end\n"
		"        i = i + 1\n"
		"      end\n"
		"    end\n"
		"  end, \"r\")\n"
		"end\n"
		"__show(__f())\n"
		"if debug and debug.sethook then debug.sethook() end\n", eq, line, eq);
}

/* LrgScriptScheduler::task-finished: a console task's error is printed */
static void
on_task_finished(
	LrgScriptScheduler *scheduler,
	LrgScriptTask      *task,
	gpointer            user_data
){
	LfDevConsole *self;
	const GError *error;

	(void)scheduler;
	self = LF_DEV_CONSOLE(user_data);
	if (!g_hash_table_remove(self->tasks, GUINT_TO_POINTER(lrg_script_task_get_id(task))))
		return;
	error = lrg_script_task_get_error(task);
	if (error != NULL)
		lrg_debug_console_print_error(self->console, error->message);
	else if (lrg_script_task_get_state(task) == LRG_SCRIPT_TASK_STATE_CANCELLED)
		lrg_debug_console_print(self->console, "(cancelled)");
}

/* follows the runner's scheduler once there is one */
static void
follow_scheduler(LfDevConsole *self)
{
	LfMacroRunner *runner;
	LrgScriptScheduler *scheduler;

	runner = runner_of(self);
	if (runner == NULL || self->scheduler != NULL)
		return;
	scheduler = (LrgScriptScheduler *)lf_macro_runner_get_scheduler(runner);
	if (scheduler == NULL)
		return;
	self->scheduler = (LrgScriptScheduler *)g_object_ref(scheduler);
	self->finished_id = g_signal_connect(scheduler, "task-finished", G_CALLBACK(on_task_finished), self);
}

/*
 * eval_line:
 * The LrgDebugEvalFunc: the line in the console's runtime.  Lua becomes
 * a task (it prints its own values when it runs); the others run now.
 */
static gchar *
eval_line(
	LrgDebugConsole  *console,
	const gchar      *line,
	gpointer          user_data,
	GError          **error
){
	LfDevConsole *self;
	LfMacroRunner *runner;
	LrgScripting *context;

	(void)console;
	self = LF_DEV_CONSOLE(user_data);
	runner = runner_of(self);
	if (runner == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the console has no session to run code in");
		return NULL;
	}
	context = (LrgScripting *)lf_macro_runner_get_runtime(runner, self->runtime, error);
	if (context == NULL)
		return NULL;

#ifdef LRG_HAS_LUAJIT
	if (LRG_IS_SCRIPTING_LUA(context)) {
		g_autoptr(LrgScriptTask) task = NULL;
		g_autofree gchar *code = NULL;
		g_autofree gchar *name = NULL;
		guint id;

		follow_scheduler(self);
		code = lua_wrapper(line);
		task = lrg_script_task_lua_new_from_string(LRG_SCRIPTING_LUA(context), "=console", code, error);
		if (task == NULL)
			return NULL;
		name = g_strdup_printf("console:%u", ++self->serial);
		lrg_script_task_set_name(task, name);
		lrg_script_task_set_owner(task, LF_DEV_CONSOLE_OWNER);
		if (self->scheduler == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the session has no task scheduler");
			return NULL;
		}
		id = lrg_script_scheduler_add(self->scheduler, task);
		g_hash_table_add(self->tasks, GUINT_TO_POINTER(id));
		return NULL;
	}
#endif
	/* G7: Python and PyGObject lines are tasks too (a thread the scheduler hands one budget a
	 * frame at a time, src/macro/lf-macro-python.c): a loop does not hold the frame */
	if (lf_macro_python_is_runtime(context)) {
		g_autoptr(LrgScriptTask) task = NULL;
		g_autofree gchar *name = NULL;
		guint id;

		follow_scheduler(self);
		if (self->scheduler == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the session has no task scheduler");
			return NULL;
		}
		task = lf_macro_python_task_new(context, self->scheduler, (gint64)(1000000 + ++self->serial),
		                                "console", line, error);
		if (task == NULL)
			return NULL;
		name = g_strdup_printf("console:%u", self->serial);
		lrg_script_task_set_name(task, name);
		lrg_script_task_set_owner(task, LF_DEV_CONSOLE_OWNER);
		id = lrg_script_scheduler_add(self->scheduler, task);
		g_hash_table_add(self->tasks, GUINT_TO_POINTER(id));
		return NULL;
	}
	/* js, c: once, to the end */
	if (!lrg_scripting_load_string(context, "console", line, error))
		return NULL;
	return NULL;
}

/* --- completion --- */

static gchar **
complete_names(
	LrgDebugConsole *console,
	const gchar     *word,
	gpointer         user_data
){
	(void)console;
	(void)word;
	(void)user_data;
	return lf_script_api_list_function_names();
}

/* --- the console's own commands --- */

static gchar *
cmd_runtime(
	LrgDebugConsole  *console,
	guint             argc,
	const gchar     **argv,
	gpointer          user_data
){
	LfDevConsole *self;
	g_autoptr(GError) error = NULL;

	(void)console;
	self = LF_DEV_CONSOLE(user_data);
	if (argc < 2)
		return g_strdup_printf("runtime: %s", self->runtime);
	if (!lf_dev_console_set_runtime(self, argv[1], &error))
		return g_strdup_printf("runtime: %s", error->message);
	return g_strdup_printf("runtime: %s", self->runtime);
}

static gchar *
cmd_runtimes(
	LrgDebugConsole  *console,
	guint             argc,
	const gchar     **argv,
	gpointer          user_data
){
	g_auto(GStrv) names = NULL;

	(void)console;
	(void)argc;
	(void)argv;
	names = lf_dev_console_list_runtimes(LF_DEV_CONSOLE(user_data));
	return g_strjoinv(" ", names);
}

static gchar *
cmd_log(
	LrgDebugConsole  *console,
	guint             argc,
	const gchar     **argv,
	gpointer          user_data
){
	gboolean on;

	(void)user_data;
	on = !lrg_debug_console_get_log_capture(console);
	if (argc >= 2)
		on = g_strcmp0(argv[1], "off") != 0;
	lrg_debug_console_set_log_capture(console, on, LOG_LEVELS);
	return g_strdup(on ? "log: shown" : "log: hidden");
}

LfDevConsole *
lf_dev_console_new(
	LfSession   *session,
	const gchar *history_path
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *runtime = NULL;
	LfDevConsole *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfDevConsole *)g_object_new(LF_TYPE_DEV_CONSOLE, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->console = lrg_debug_console_new();
	lrg_debug_console_set_evaluator(self->console, eval_line, self, NULL);
	lrg_debug_console_set_completer(self->console, complete_names, NULL, NULL);
	lrg_debug_console_register_command(self->console, "runtime",
	                                   "Show or change the runtime lines run in", cmd_runtime, self, NULL);
	lrg_debug_console_register_command(self->console, "runtimes",
	                                   "List the runtimes of this build", cmd_runtimes, self, NULL);
	lrg_debug_console_register_command(self->console, "log", "Show or hide the log (on, off)", cmd_log,
	                                   self, NULL);

	/* --- the profile's history --- */
	self->history_path = history_path != NULL ? g_strdup(history_path) :
	                     lf_profile_build_data_path(lf_profile_get_active(), LF_DEV_CONSOLE_HISTORY_FILE);
	if (!lrg_debug_console_load_history(self->console, self->history_path, &error)) {
		lrg_debug_console_print_error(self->console, error->message);
		/* never overwrite what could not be read */
		self->history_warned = TRUE;
		g_clear_error(&error);
	}

	/* --- debug.console-runtime; an unusable one stays Lua --- */
	g_object_get(lf_session_get_config(session), "debug-console-runtime", &runtime, NULL);
	if (runtime != NULL && !lf_dev_console_set_runtime(self, runtime, &error))
		lrg_debug_console_print_error(self->console, error->message);

	lrg_debug_console_set_log_capture(self->console, TRUE, LOG_LEVELS);
	follow_scheduler(self);
	return self;
}

LfDevConsole *
lf_dev_console_attach(LfSession *session)
{
	LfDevConsole *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_dev_console_get_for_session(session);
	if (self != NULL || !lf_dev_console_is_enabled(lf_session_get_config(session)))
		return self;
	self = lf_dev_console_new(session, NULL);
	g_object_set_data_full(G_OBJECT(session), CONSOLE_DATA_KEY, self, g_object_unref);
	return self;
}

LfDevConsole *
lf_dev_console_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfDevConsole *)g_object_get_data(G_OBJECT(session), CONSOLE_DATA_KEY);
}

gpointer
lf_dev_console_get_console(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return self->console;
}

const gchar *
lf_dev_console_get_runtime(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return self->runtime;
}

gboolean
lf_dev_console_set_runtime(
	LfDevConsole  *self,
	const gchar   *runtime,
	GError       **error
){
	LfMacroRunner *runner;

	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (runtime == NULL || !lf_user_macro_runtime_is_known(runtime)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "unknown console runtime '%s' (lua, python, pygobject, js, c)",
		            runtime != NULL ? runtime : "(null)");
		return FALSE;
	}
	runner = runner_of(self);
	if (runner != NULL && !lf_macro_runner_runtime_is_available(runner, runtime)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "the console runtime '%s' is not available in this build", runtime);
		return FALSE;
	}
	g_free(self->runtime);
	self->runtime = g_strdup(runtime);
	return TRUE;
}

gchar **
lf_dev_console_list_runtimes(LfDevConsole *self)
{
	static const gchar *const all[] = { "lua", "python", "pygobject", "js", "c", NULL };
	LfMacroRunner *runner;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);

	runner = runner_of(self);
	out = g_ptr_array_new();
	for (i = 0; all[i] != NULL; i++)
		if (runner != NULL && lf_macro_runner_runtime_is_available(runner, all[i]))
			g_ptr_array_add(out, g_strdup(all[i]));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar *
lf_dev_console_run(
	LfDevConsole  *self,
	const gchar   *line,
	GError       **error
){
	g_autoptr(GError) local = NULL;
	gchar *result;

	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	g_return_val_if_fail(line != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	result = lrg_debug_console_execute(self->console, line, &local);
	if (line[0] != '\0')
		save_history(self);
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		g_free(result);
		return NULL;
	}
	return result;
}

void
lf_dev_console_print(
	LfDevConsole *self,
	const gchar  *text,
	gboolean      is_error
){
	g_return_if_fail(LF_IS_DEV_CONSOLE(self));
	g_return_if_fail(text != NULL);

	if (is_error)
		lrg_debug_console_print_error(self->console, text);
	else
		lrg_debug_console_print(self->console, text);
}

gchar **
lf_dev_console_get_lines(
	LfDevConsole *self,
	guint         count
){
	GQueue *output;
	GPtrArray *out;
	GList *l;
	guint skip;

	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);

	output = lrg_debug_console_get_output(self->console);
	skip = count > 0 && g_queue_get_length(output) > count ? g_queue_get_length(output) - count : 0;
	out = g_ptr_array_new();
	for (l = output->head; l != NULL; l = l->next) {
		const LrgConsoleOutput *line = (const LrgConsoleOutput *)l->data;

		if (skip > 0) {
			skip--;
			continue;
		}
		if (lrg_console_output_is_command(line))
			g_ptr_array_add(out, g_strdup_printf("> %s", lrg_console_output_get_text(line)));
		else if (lrg_console_output_is_error(line))
			g_ptr_array_add(out, g_strdup_printf("! %s", lrg_console_output_get_text(line)));
		else
			g_ptr_array_add(out, g_strdup(lrg_console_output_get_text(line)));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar **
lf_dev_console_complete(
	LfDevConsole *self,
	const gchar  *line
){
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return lrg_debug_console_complete(self->console, line);
}

gchar *
lf_dev_console_complete_line(
	LfDevConsole *self,
	const gchar  *line
){
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return lrg_debug_console_complete_line(self->console, line);
}

const gchar *
lf_dev_console_history_previous(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return lrg_debug_console_history_previous(self->console);
}

const gchar *
lf_dev_console_history_next(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return lrg_debug_console_history_next(self->console);
}

gchar **
lf_dev_console_get_history(LfDevConsole *self)
{
	GQueue *history;
	GPtrArray *out;
	GList *l;

	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);

	history = lrg_debug_console_get_history(self->console);
	out = g_ptr_array_new();
	for (l = history->head; l != NULL; l = l->next)
		g_ptr_array_add(out, g_strdup((const gchar *)l->data));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

const gchar *
lf_dev_console_get_history_path(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), NULL);
	return self->history_path;
}

guint
lf_dev_console_get_running(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), 0);
	return g_hash_table_size(self->tasks);
}

gboolean
lf_dev_console_is_open(LfDevConsole *self)
{
	g_return_val_if_fail(LF_IS_DEV_CONSOLE(self), FALSE);
	return self->open;
}

void
lf_dev_console_set_open(
	LfDevConsole *self,
	gboolean      open
){
	g_return_if_fail(LF_IS_DEV_CONSOLE(self));

	self->open = open;
	lrg_debug_console_set_visible(self->console, open);
	if (open)
		lrg_debug_console_history_reset(self->console);
}
