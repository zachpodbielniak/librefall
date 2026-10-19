/*
 * test-librefallctl.c - librefallctl against a headless game (M22, U22.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The built programs, end to end, on the synthetic world: librefallctl's
 * own options (--help, --license, --completion, no game running), then
 * `librefall --headless` started in the background with the control
 * socket in a short temporary runtime directory, driven by librefallctl
 * runs: list, status as text and JSON, vitals, a JSON-RPC call, pause
 * and time-scale on every instance (--all), group words joined
 * (autoplay list), a failing command's exit status, and quit with a save
 * that the game writes before it exits 0.  A headless game with
 * --no-control opens no socket and runs its frames.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <signal.h>
#include <sys/prctl.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld  world;
	gchar     *runtime;
	gchar     *saves;
	gchar    **envp;
} Fx;

/* the game dies with the test, also when an assertion aborts it */
static void
die_with_parent(gpointer user_data)
{
	(void)user_data;
	prctl(PR_SET_PDEATHSIG, SIGKILL);
}

/* build/<type>/<name>, next to this test's build/<type>/tests/ */
static gchar *
program(const gchar *name)
{
	g_autofree gchar *self = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *tests = g_path_get_dirname(self);
	g_autofree gchar *out = g_path_get_dirname(tests);

	return g_build_filename(out, name, NULL);
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	f->runtime = g_dir_make_tmp("lfctl-XXXXXX", &error);
	g_assert_no_error(error);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	f->envp = g_get_environ();
	f->envp = g_environ_setenv(f->envp, "XDG_RUNTIME_DIR", f->runtime, TRUE);
	f->envp = g_environ_setenv(f->envp, LF_INSTALL_ENV, f->world.arena2, TRUE);
	f->envp = g_environ_setenv(f->envp, LF_INSTALL_NO_AUTODETECT_ENV, "1", TRUE);
	f->envp = g_environ_unsetenv(f->envp, "LIBREFALL_INSTANCE");
	f->envp = g_environ_unsetenv(f->envp, "LIBREFALL_CONTROL_TOKEN");
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *dir = NULL;

	(void)data;
	dir = g_build_filename(f->runtime, "librefall", NULL);
	g_rmdir(dir);
	g_rmdir(f->runtime);
	g_free(f->runtime);
	g_free(f->saves);
	g_strfreev(f->envp);
	lf_ts_world_teardown(&f->world);
}

/* runs librefallctl with @args; its exit status, stdout and stderr */
static gint
ctl(
	Fx                  *f,
	const gchar * const *args,
	gchar              **out,
	gchar              **err
){
	g_autofree gchar *binary = program("librefallctl");
	g_autoptr(GPtrArray) argv = g_ptr_array_new();
	g_autoptr(GError) error = NULL;
	gint status;
	guint i;

	g_ptr_array_add(argv, binary);
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);
	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, f->envp, G_SPAWN_DEFAULT, NULL, NULL, out, err,
	                           &status, &error));
	g_assert_no_error(error);
	if (out != NULL && *out != NULL)
		g_test_message("librefallctl %s: %s", args[0], *out);
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return -1;
}

static GPid
start_game(
	Fx                  *f,
	const gchar * const *extra
){
	g_autofree gchar *binary = program("librefall");
	g_autoptr(GPtrArray) argv = g_ptr_array_new();
	g_autoptr(GError) error = NULL;
	static const gchar *const base[] = { "--no-c-config", "--no-yaml-config", "--no-mods", "--headless",
	                                     "--new-game", "--quick-start", "--seed", "1", NULL };
	GPid pid;
	guint i;

	g_ptr_array_add(argv, binary);
	for (i = 0; base[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)base[i]);
	g_ptr_array_add(argv, (gpointer)"--saves-dir");
	g_ptr_array_add(argv, f->saves);
	for (i = 0; extra[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)extra[i]);
	g_ptr_array_add(argv, NULL);
	g_assert_true(g_spawn_async(NULL, (gchar **)argv->pdata, f->envp, G_SPAWN_DO_NOT_REAP_CHILD, die_with_parent,
	                            NULL, &pid, &error));
	g_assert_no_error(error);
	return pid;
}

/* the exit status once @pid ended within @seconds, -1 when it did not */
static gint
wait_game(
	GPid    pid,
	gdouble seconds
){
	gint64 deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	gint status;

	while (g_get_monotonic_time() < deadline) {
		pid_t done = waitpid(pid, &status, WNOHANG);

		if (done == pid)
			return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
		g_usleep(20000);
	}
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
	return -1;
}

static void
test_options(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	static const gchar *const help[] = { "--help", NULL };
	static const gchar *const license[] = { "--license", NULL };
	static const gchar *const completion[] = { "--completion", "bash", NULL };
	static const gchar *const fish[] = { "--completion", "fish", NULL };
	static const gchar *const list[] = { "list", NULL };
	static const gchar *const status[] = { "status", NULL };
	static const gchar *const nothing[] = { NULL };

	(void)data;
	g_assert_cmpint(ctl(f, help, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "librefallctl walk-to 12.0 0 4.5"));
	g_clear_pointer(&out, g_free);
	g_assert_cmpint(ctl(f, license, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "GNU Affero General Public License"));
	g_clear_pointer(&out, g_free);
	g_assert_cmpint(ctl(f, completion, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "complete -F _librefallctl librefallctl"));
	g_clear_pointer(&out, g_free);
	g_assert_cmpint(ctl(f, fish, NULL, NULL), ==, 2);
	g_assert_cmpint(ctl(f, nothing, NULL, &err), ==, 2);
	g_clear_pointer(&err, g_free);
	g_assert_cmpint(ctl(f, list, &out, &err), ==, 0);
	g_assert_nonnull(strstr(err, "no game is running"));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);
	g_assert_cmpint(ctl(f, status, NULL, &err), ==, 3);
}

/* waits for the instance's socket */
static gboolean
wait_socket(
	Fx          *f,
	const gchar *instance
){
	g_autofree gchar *file = g_strdup_printf("%s.sock", instance);
	g_autofree gchar *path = g_build_filename(f->runtime, "librefall", file, NULL);
	guint i;

	for (i = 0; i < 600; i++) {
		if (lrg_control_socket_is_live(path))
			return TRUE;
		g_usleep(50000);
	}
	return FALSE;
}

static void
test_drive(
	Fx            *f,
	gconstpointer  data
){
	static const gchar *const extra[] = { "-s", "control.instance=ctl-test", NULL };
	static const gchar *const list[] = { "list", NULL };
	static const gchar *const status[] = { "-j", "status", NULL };
	static const gchar *const vitals[] = { "-i", "ctl-test", "vitals", NULL };
	static const gchar *const call[] = { "call", "time-scale", "{\"scale\":2}", NULL };
	static const gchar *const pause_all[] = { "-a", "-j", "pause", NULL };
	static const gchar *const resume[] = { "resume", NULL };
	static const gchar *const autoplay[] = { "-j", "autoplay", "list", NULL };
	static const gchar *const bad[] = { "attack", "999999", NULL };
	static const gchar *const unknown[] = { "dance", NULL };
	static const gchar *const turn[] = { "turn", "-45", NULL };
	static const gchar *const quit[] = { "quit", "save=ctl-save", NULL };
	g_autoptr(JsonParser) parser = json_parser_new();
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *slot = NULL;
	GPid pid;

	(void)data;
	pid = start_game(f, extra);
	if (!wait_socket(f, "ctl-test")) {
		wait_game(pid, 0.1);
		g_assert_not_reached();
	}

	g_assert_cmpint(ctl(f, list, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "ctl-test"));
	g_assert_nonnull(strstr(out, "headless"));
	g_clear_pointer(&out, g_free);

	/* the only game: no -i needed */
	g_assert_cmpint(ctl(f, status, &out, NULL), ==, 0);
	g_assert_true(json_parser_load_from_data(parser, out, -1, NULL));
	g_assert_true(json_object_has_member(json_node_get_object(json_parser_get_root(parser)), "character"));
	g_clear_pointer(&out, g_free);

	g_assert_cmpint(ctl(f, vitals, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "max_health:"));
	g_clear_pointer(&out, g_free);

	g_assert_cmpint(ctl(f, call, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "time_scale: 2.00"));
	g_clear_pointer(&out, g_free);

	g_assert_cmpint(ctl(f, pause_all, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "{\"instance\":\"ctl-test\",\"result\":{\"paused\":true"));
	g_clear_pointer(&out, g_free);
	g_assert_cmpint(ctl(f, resume, NULL, NULL), ==, 0);

	g_assert_cmpint(ctl(f, autoplay, &out, NULL), ==, 0);
	g_assert_nonnull(strstr(out, "\"name\":\"grind\""));
	g_clear_pointer(&out, g_free);

	/* a negative number is the command's, not an option */
	g_assert_cmpint(ctl(f, turn, &out, NULL), ==, 0);
	g_clear_pointer(&out, g_free);

	g_assert_cmpint(ctl(f, bad, NULL, &err), ==, 1);
	g_assert_nonnull(strstr(err, "999999"));
	g_clear_pointer(&err, g_free);
	g_assert_cmpint(ctl(f, unknown, NULL, &err), ==, 1);
	g_assert_nonnull(strstr(err, "unknown command 'dance'"));
	g_clear_pointer(&err, g_free);

	/* quit with a save: the game writes it and exits 0, the socket goes */
	g_assert_cmpint(ctl(f, quit, &out, NULL), ==, 0);
	g_assert_cmpint(wait_game(pid, 30.0), ==, 0);
	{
		g_autoptr(GDir) dir = g_dir_open(f->saves, 0, NULL);
		const gchar *name;

		g_assert_nonnull(dir);
		while ((name = g_dir_read_name(dir)) != NULL)
			if (g_str_has_prefix(name, "ctl-save"))
				slot = g_strdup(name);
		g_assert_nonnull(slot);
	}
	g_clear_pointer(&out, g_free);
	g_assert_cmpint(ctl(f, list, &out, &err), ==, 0);
	g_assert_null(strstr(out, "ctl-test"));
}

static void
test_no_control(
	Fx            *f,
	gconstpointer  data
){
	static const gchar *const extra[] = { "--no-control", "--frames", "30", NULL };
	g_autofree gchar *dir = NULL;
	GPid pid;

	(void)data;
	pid = start_game(f, extra);
	g_assert_cmpint(wait_game(pid, 60.0), ==, 0);
	dir = g_build_filename(f->runtime, "librefall", NULL);
	g_assert_false(g_file_test(dir, G_FILE_TEST_EXISTS));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/librefallctl/options", Fx, NULL, fx_setup, test_options, fx_teardown);
	g_test_add("/librefallctl/drive", Fx, NULL, fx_setup, test_drive, fx_teardown);
	g_test_add("/librefallctl/no-control", Fx, NULL, fx_setup, test_no_control, fx_teardown);
	return g_test_run();
}
