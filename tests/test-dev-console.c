/*
 * test-dev-console.c - the developer console's model: enabling, the
 * runtimes, Lua lines as scheduler tasks, commands, history files,
 * completion over lf.* and the log
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  Hermetic: isolated XDG directories, the synthetic
 * world, the history in the case's temporary directory.  The Lua cases
 * skip when the linked libregnum lacks LuaJIT.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"

#include <libregnum.h>
#include <string.h>
#include <glib/gstdio.h>

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LfDevConsole *console;
	gchar        *history;
} Dc;

static void
dc_setup(
	Dc            *t,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&t->world);
	/* the session's own console: lf.console.print reaches it */
	g_object_set(t->world.config, "debug-console", TRUE, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->console = (LfDevConsole *)g_object_ref(lf_dev_console_get_for_session(t->session));
	t->history = g_strdup(lf_dev_console_get_history_path(t->console));
	g_assert_true(g_str_has_prefix(t->history, g_get_user_data_dir()));
}

static void
dc_teardown(
	Dc            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->console);
	g_clear_object(&t->session);
	g_free(t->history);
	lf_ts_world_teardown(&t->world);
}

/* the scrollback joined by newlines */
static gchar *
lines_of(Dc *t)
{
	g_auto(GStrv) lines = NULL;

	lines = lf_dev_console_get_lines(t->console, 0);
	return g_strjoinv("\n", lines);
}

static gchar *
lines_text(Dc *t)
{
	static gchar *kept = NULL;

	g_free(kept);
	kept = lines_of(t);
	return kept;
}

static gboolean
has_line(
	Dc          *t,
	const gchar *line
){
	g_auto(GStrv) lines = NULL;
	guint i;

	lines = lf_dev_console_get_lines(t->console, 0);
	for (i = 0; lines[i] != NULL; i++)
		if (strcmp(lines[i], line) == 0)
			return TRUE;
	return FALSE;
}

/* frames of the session's task scheduler */
static void
tick(
	Dc      *t,
	gdouble  seconds
){
	LfMacroRunner *runner;
	gdouble done;

	runner = lf_macro_runner_get_for_session(t->session);
	for (done = 0.0; done < seconds; done += 0.05)
		lf_macro_runner_update(runner, 0.05);
}

static gboolean
have_lua(Dc *t)
{
	if (lf_macro_runner_runtime_is_available(lf_macro_runner_get_for_session(t->session), "lua"))
		return TRUE;
	g_test_skip("the linked libregnum has no Lua runtime");
	return FALSE;
}

/* debug.console attaches one to the session; off, none (release) */
static void
test_enabled(void)
{
	g_autoptr(LfSession) off = NULL;
	g_autoptr(LfSession) on = NULL;
	LfTsWorld world;

	lf_ts_world_setup(&world);
	off = lf_ts_world_new_session(&world);
#ifdef LF_DEBUG
	/* debug builds always have it */
	g_assert_true(lf_dev_console_is_enabled(world.config));
	g_assert_nonnull(lf_dev_console_get_for_session(off));
#else
	g_assert_false(lf_dev_console_is_enabled(world.config));
	g_assert_null(lf_dev_console_get_for_session(off));
	g_assert_null(lf_dev_console_attach(off));
#endif
	g_object_set(world.config, "debug-console", TRUE, NULL);
	g_assert_true(lf_dev_console_is_enabled(world.config));
	on = lf_ts_world_new_session(&world);
	g_assert_nonnull(lf_dev_console_get_for_session(on));
	g_assert_true(lf_dev_console_attach(on) == lf_dev_console_get_for_session(on));
	g_assert_true(g_str_has_suffix(lf_dev_console_get_history_path(lf_dev_console_get_for_session(on)),
	                               "librefall/console-history"));
	g_clear_object(&off);
	g_clear_object(&on);
	lf_ts_world_teardown(&world);
}

/* debug.console-runtime and the runtime commands */
static void
test_runtime(
	Dc            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDevConsole) other = NULL;
	g_autofree gchar *shown = NULL;
	g_autofree gchar *path = NULL;
	g_auto(GStrv) runtimes = NULL;
	LfMacroRunner *runner;

	(void)data;
	runner = lf_macro_runner_get_for_session(t->session);
	g_assert_cmpstr(lf_dev_console_get_runtime(t->console), ==, "lua");
	g_assert_false(lf_dev_console_set_runtime(t->console, "cobol", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpstr(lf_dev_console_get_runtime(t->console), ==, "lua");

	runtimes = lf_dev_console_list_runtimes(t->console);
	if (lf_macro_runner_runtime_is_available(runner, "python")) {
		g_assert_true(g_strv_contains((const gchar * const *)runtimes, "python"));
		g_assert_true(lf_dev_console_set_runtime(t->console, "python", &error));
		g_assert_no_error(error);
		/* G7: Python lines are tasks of the scheduler (a thread handed a budget a frame) */
		g_free(lf_dev_console_run(t->console, "lf.console.print('from python')", &error));
		g_assert_no_error(error);
		tick(t, 0.2);
		g_assert_true(has_line(t, "from python"));
		/* a loop that never ends does not hold the frame, and a failing line prints its error */
		g_free(lf_dev_console_run(t->console, "exec('while True:\\n    pass')", &error));
		tick(t, 0.2);
		g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 1);
		g_free(lf_dev_console_run(t->console, "raise ValueError('console boom')", &error));
		tick(t, 0.2);
		g_assert_nonnull(strstr(lines_text(t), "console boom"));
		g_assert_true(lf_dev_console_set_runtime(t->console, "lua", &error));
	} else {
		g_assert_false(lf_dev_console_set_runtime(t->console, "python", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_clear_error(&error);
	}

	/* the commands */
	shown = lf_dev_console_run(t->console, "/runtime", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(shown, ==, "runtime: lua");
	g_free(shown);
	shown = lf_dev_console_run(t->console, "/runtime nope", &error);
	g_assert_nonnull(strstr(shown, "unknown console runtime"));
	g_free(shown);
	shown = lf_dev_console_run(t->console, "/runtimes", &error);
	g_assert_nonnull(shown);

	/* the option picks the runtime; a bad one stays Lua and says so */
	g_object_set(t->world.config, "debug-console-runtime", "nope", NULL);
	path = g_build_filename(t->world.root, "other-history", NULL);
	other = lf_dev_console_new(t->session, path);
	g_assert_cmpstr(lf_dev_console_get_runtime(other), ==, "lua");
	{
		g_auto(GStrv) lines = lf_dev_console_get_lines(other, 0);

		g_assert_nonnull(lines[0]);
		g_assert_true(g_str_has_prefix(lines[0], "! unknown console runtime"));
	}
}

/* Lua lines run as tasks: expressions print, globals persist, waits wait */
static void
test_lua_tasks(
	Dc            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gchar *result;

	(void)data;
	if (!have_lua(t))
		return;
	result = lf_dev_console_run(t->console, "1 + 2", &error);
	g_assert_no_error(error);
	g_assert_null(result);
	g_assert_true(has_line(t, "> 1 + 2"));
	g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 1);
	tick(t, 0.1);
	g_assert_true(has_line(t, "3"));
	g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 0);

	/* statements print nothing; globals carry to the next line */
	g_free(lf_dev_console_run(t->console, "console_x = 21", &error));
	tick(t, 0.1);
	g_free(lf_dev_console_run(t->console, "console_x * 2, 'and', nil", &error));
	tick(t, 0.1);
	g_assert_true(has_line(t, "42\tand\tnil"));

	/* G7: locals carry too (a statement's locals, a local function), and a global
	 * assigned after them still works */
	g_free(lf_dev_console_run(t->console, "local carried = 20; local function twice(n) return n * 2 end", &error));
	tick(t, 0.1);
	g_free(lf_dev_console_run(t->console, "twice(carried) + 2", &error));
	tick(t, 0.1);
	g_assert_true(has_line(t, "42"));
	g_free(lf_dev_console_run(t->console, "carried = carried + 1", &error));
	tick(t, 0.1);
	g_free(lf_dev_console_run(t->console, "carried", &error));
	tick(t, 0.1);
	g_assert_true(has_line(t, "21"));

	/* a wait is the scheduler's: the frame goes on */
	g_free(lf_dev_console_run(t->console, "lf.wait(0.5) lf.console.print('waited')", &error));
	g_assert_no_error(error);
	tick(t, 0.2);
	g_assert_false(has_line(t, "waited"));
	g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 1);
	tick(t, 0.6);
	g_assert_true(has_line(t, "waited"));
	g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 0);
}

/* errors of a running line and lines that do not parse */
static void
test_errors(
	Dc            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *all = NULL;

	(void)data;
	if (!have_lua(t))
		return;
	g_free(lf_dev_console_run(t->console, "error('boom')", &error));
	g_assert_no_error(error);
	tick(t, 0.1);
	g_free(lf_dev_console_run(t->console, "1 +", &error));
	tick(t, 0.1);
	/* a line with the long bracket's own closing still parses */
	g_free(lf_dev_console_run(t->console, "s = ']]' .. ']=]'", &error));
	tick(t, 0.1);
	g_free(lf_dev_console_run(t->console, "s", &error));
	tick(t, 0.1);
	all = lines_of(t);
	g_assert_nonnull(strstr(all, "! "));
	g_assert_nonnull(strstr(all, "boom"));
	g_assert_true(has_line(t, "]]]=]"));
	g_assert_cmpuint(lf_dev_console_get_running(t->console), ==, 0);
}

/* the profile's history: written after every line, read back */
static void
test_history(
	Dc            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDevConsole) again = NULL;
	g_autoptr(LfDevConsole) broken = NULL;
	g_autofree gchar *contents = NULL;
	g_autofree gchar *dir_path = NULL;
	g_auto(GStrv) history = NULL;

	(void)data;
	g_free(lf_dev_console_run(t->console, "/echo one", &error));
	g_free(lf_dev_console_run(t->console, "/echo two", &error));
	g_free(lf_dev_console_run(t->console, "/echo two", &error));
	g_assert_true(g_file_get_contents(t->history, &contents, NULL, &error));
	g_assert_cmpstr(contents, ==, "/echo one\n/echo two\n");

	again = lf_dev_console_new(t->session, t->history);
	history = lf_dev_console_get_history(again);
	g_assert_cmpuint(g_strv_length(history), ==, 2);
	g_assert_cmpstr(lf_dev_console_history_previous(again), ==, "/echo two");
	g_assert_cmpstr(lf_dev_console_history_previous(again), ==, "/echo one");
	g_assert_cmpstr(lf_dev_console_history_next(again), ==, "/echo two");
	g_assert_null(lf_dev_console_history_next(again));

	/* a history that cannot be read is reported and left alone */
	dir_path = g_build_filename(t->world.root, "a-directory", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir_path, 0700), ==, 0);
	broken = lf_dev_console_new(t->session, dir_path);
	{
		g_auto(GStrv) lines = lf_dev_console_get_lines(broken, 0);

		g_assert_nonnull(lines[0]);
		g_assert_true(g_str_has_prefix(lines[0], "! "));
	}
	g_free(lf_dev_console_run(broken, "/echo x", &error));
	g_assert_true(g_file_test(dir_path, G_FILE_TEST_IS_DIR));
}

/* Tab: lf.* names from the API tables and the slash commands */
static void
test_completion(
	Dc            *t,
	gconstpointer  data
){
	g_auto(GStrv) names = NULL;
	g_auto(GStrv) found = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *command = NULL;

	(void)data;
	names = lf_script_api_list_function_names();
	g_assert_true(g_strv_contains((const gchar * const *)names, "lf.console.print"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "lf.console_print"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "lf.player.yaw"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "lf.config_get"));
	g_assert_false(g_strv_contains((const gchar * const *)names, "lf.config.get"));

	found = lf_dev_console_complete(t->console, "x = lf.console.pri");
	g_assert_cmpuint(g_strv_length(found), ==, 1);
	g_assert_cmpstr(found[0], ==, "lf.console.print");
	line = lf_dev_console_complete_line(t->console, "x = lf.console.ru");
	/* run, runtime, runtimes, running share "lf.console.run" */
	g_assert_cmpstr(line, ==, "x = lf.console.run");
	command = lf_dev_console_complete_line(t->console, "/runtim");
	g_assert_cmpstr(command, ==, "/runtime");
}

/* the log's messages come into the scrollback */
static void
test_log(
	Dc            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *shown = NULL;

	(void)data;
	g_log("lf-test", G_LOG_LEVEL_MESSAGE, "hello %s", "log");
	g_assert_true(has_line(t, "[lf-test] hello log"));
	/* info is not copied */
	g_log("lf-test", G_LOG_LEVEL_INFO, "quiet");
	g_assert_false(has_line(t, "[lf-test] quiet"));

	shown = lf_dev_console_run(t->console, "/log off", &error);
	g_assert_cmpstr(shown, ==, "log: hidden");
	g_log("lf-test", G_LOG_LEVEL_MESSAGE, "after");
	g_assert_false(has_line(t, "[lf-test] after"));
}

/* lf.console.* and the new lf.frontend.* from the console's own Lua */
static void
test_script_api(
	Dc            *t,
	gconstpointer  data
){
	static const struct {
		const gchar *line;
		const gchar *printed;
	} cases[] = {
		{ "lf.console.enabled()", "true" },
		{ "lf.console.runtime()", "lua" },
		{ "lf.console.runtimes():find('lua') ~= nil", "true" },
		{ "lf.frontend.profile()", "default" },
		{ "lf.frontend.profile_valid('bad name')", "false" },
		{ "lf.frontend.profile_create('alt')", "true" },
		{ "lf.frontend.profiles()", "default,alt" },
		{ "lf.frontend.profile_dir('saves'):find('librefall/saves', 1, true) ~= nil", "true" },
		{ "(pcall(lf.frontend.profile_dir, 'nope'))", "false" },
		{ "lf.frontend.set_graphics_preset('low')", "true" },
		{ "lf.frontend.graphics_preset()", "low" },
		{ "(pcall(lf.frontend.set_graphics_preset, 'custom'))", "false" },
		{ "lf.frontend.tutorials():sub(1, 9)", "inventory" },
		{ "lf.frontend.tutorial_show('rest')", "true" },
		{ "lf.frontend.tutorial_pending()", "rest" },
		{ "lf.frontend.tutorial_close()", "true" },
		{ "lf.frontend.tutorial_seen('rest')", "true" },
		{ "lf.frontend.feature('ui-quick-loot')", "false" },
		{ "lf.frontend.set_feature('ui-quick-loot', true)", "true" },
		{ "lf.frontend.feature('ui-quick-loot')", "true" },
		{ "lf.frontend.features():find('ui-quick-loot', 1, true) ~= nil", "true" },
		{ "lf.frontend.screenshots()", "" },
		{ "(pcall(lf.frontend.stage))", "false" },
		{ "(pcall(lf.console.open))", "false" },
		{ "#lf.console.complete('lf.console.pri')", "16" }
	};
	g_autoptr(GError) error = NULL;
	guint i;

	(void)data;
	if (!have_lua(t))
		return;
	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_auto(GStrv) lines = NULL;
		guint n;

		g_free(lf_dev_console_run(t->console, cases[i].line, &error));
		g_assert_no_error(error);
		tick(t, 0.05);
		lines = lf_dev_console_get_lines(t->console, 0);
		n = g_strv_length(lines);
		g_assert_cmpuint(n, >=, 1);
		if (g_strcmp0(lines[n - 1], cases[i].printed) != 0)
			g_error("%s printed '%s', not '%s'", cases[i].line, lines[n - 1], cases[i].printed);
	}
	lf_profile_set_active(NULL);
}

#define ADD(path, func) g_test_add(path, Dc, NULL, dc_setup, func, dc_teardown)

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dev-console/enabled", test_enabled);
	ADD("/dev-console/runtime", test_runtime);
	ADD("/dev-console/lua-tasks", test_lua_tasks);
	ADD("/dev-console/errors", test_errors);
	ADD("/dev-console/history", test_history);
	ADD("/dev-console/completion", test_completion);
	ADD("/dev-console/log", test_log);
	ADD("/dev-console/script-api", test_script_api);

	return g_test_run();
}
