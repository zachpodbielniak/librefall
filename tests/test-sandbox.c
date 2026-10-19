/*
 * test-sandbox.c - tooling lane: --sandbox, the game's and the server's policy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The policy is checked without applying it (which paths are readable,
 * which writable, the network, the bubblewrap command line); the sandbox
 * itself is applied in child processes, since it cannot be undone: a Lua mod loaded before the lock writes its saved
 * variables but can neither write the configuration nor start a program,
 * the process cannot exec, write outside the saves and saved variables or
 * open IP sockets, and still reads ARENA2.  The server's policy binds only
 * its listen port.  M16: librefall-server --sandbox's policy for a real
 * LfServer (lf_sandbox_new_server_policy_for()), and a real realm server
 * sandboxed in a freshly executed process of this binary serving a guest
 * over TLS while it can neither bind another port, write outside its
 * store's directory nor start a program.  Cases that need Landlock skip on
 * a kernel without it.
 *
 * Every child is a freshly executed process of this binary running one
 * child test ("-p /sandbox/...-child"), never a fork() of the test
 * process: the test process has GLib's threads by then (the worker, the
 * GTask pool, GIO), and a forked copy that runs GLib code can block for
 * ever on a lock one of those threads held at the fork (one such child
 * was found in a futex, its parent gone, an hour later).  A child dies
 * with the test process (PR_SET_PDEATHSIG), ends itself after
 * CHILD_SECONDS (alarm()), and the test process kills a child that runs
 * past its deadline and fails.  The only fork() left is try_exec()'s,
 * whose child calls nothing but execve() and _exit().
 */

#include <librefall.h>
#include <libregnum.h>

#include "fixtures/lf-test-data.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <glib/gstdio.h>

/* --- helpers --- */

static gchar *
write_file(
	const gchar *dir,
	const gchar *name,
	const gchar *contents
){
	gchar *path;

	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, contents, -1, NULL));
	return path;
}

/* open() for writing: 0 or the errno */
static gint
try_create(const gchar *path)
{
	gint fd;

	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return errno;
	close(fd);
	return 0;
}

/*
 * execve() in a forked child: the errno it failed with, -1 if it ran.
 * The caller has threads, so the forked child calls only async-signal
 * safe functions (execve(), _exit()); its arguments are made before the
 * fork.
 */
static gint
try_exec(void)
{
	char *args[] = { (char *)"/bin/true", NULL };
	char *env[] = { NULL };
	pid_t pid;
	gint status = 0;

	pid = fork();
	if (pid == 0) {
		execve("/bin/true", args, env);
		_exit(errno);
	}
	g_assert_cmpint(pid, >, 0);
	g_assert_cmpint(waitpid(pid, &status, 0), ==, pid);
	g_assert_true(WIFEXITED(status));
	return WEXITSTATUS(status) == 0 ? -1 : WEXITSTATUS(status);
}

/* --- child processes --- */

/* the child test a process of this binary runs ("/sandbox/game-child") */
#define CHILD_ENV "LF_TEST_SANDBOX_CHILD"
/* the test process's pid, which the child checks is still its parent */
#define PARENT_ENV "LF_TEST_SANDBOX_PARENT"
/* the longest a child may run, and the parent waits for it */
#define CHILD_SECONDS (120)

/*
 * child_guard:
 * The first thing a child test does: it dies with the test process
 * (an assertion there, a kill), even when that went before the guard
 * was set, and ends itself after CHILD_SECONDS (SIGALRM's default
 * action), so no child can outlive its test or hang for ever.
 */
static void
child_guard(void)
{
	const gchar *parent;
	guint64 pid;

	pid = 0;
	(void)prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0);
	parent = g_getenv(PARENT_ENV);
	if (parent == NULL || !g_ascii_string_to_unsigned(parent, 10, 1, G_MAXINT, &pid, NULL) ||
	    getppid() != (pid_t)pid)
		_exit(3);
	alarm(CHILD_SECONDS);
}

/*
 * child_leave:
 * The last thing a passing child test does.  A sandboxed process cannot
 * be inspected by LeakSanitizer's exit check (it needs /proc and
 * ptrace), and the test's isolated directories are the parent's to
 * remove: leave at once; a failed check has aborted already.
 */
static void
child_leave(void)
{
	fflush(stdout);
	fflush(stderr);
	_exit(0);
}

/*
 * spawn_child:
 * Starts this binary on the child test @path in a fresh process, with
 * @name=@value in its environment when @name is not %NULL.  The child's
 * isolated directories (G_TEST_OPTION_ISOLATE_DIRS) are below this
 * process's G_TEST_TMPDIR, which g_test_run() removes.
 */
static GPid
spawn_child(
	const gchar *path,
	const gchar *name,
	const gchar *value
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *parent = NULL;
	g_auto(GStrv) envp = NULL;
	const gchar *argv[4];
	GPid pid;

	exe = g_file_read_link("/proc/self/exe", &error);
	g_assert_no_error(error);
	argv[0] = exe;
	argv[1] = "-p";
	argv[2] = path;
	argv[3] = NULL;
	parent = g_strdup_printf("%d", (gint)getpid());
	envp = g_get_environ();
	envp = g_environ_setenv(envp, CHILD_ENV, path, TRUE);
	envp = g_environ_setenv(envp, PARENT_ENV, parent, TRUE);
	if (name != NULL)
		envp = g_environ_setenv(envp, name, value, TRUE);
	g_assert_true(g_spawn_async(NULL, (gchar **)argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
	                            &pid, &error));
	g_assert_no_error(error);
	return pid;
}

/*
 * wait_child:
 * Waits at most CHILD_SECONDS for @pid and asserts it exited 0; a child
 * still running then is killed and the test fails (never a hang).
 */
static void
wait_child(
	GPid         pid,
	const gchar *what
){
	gint64 deadline;
	gint status;
	pid_t got;

	status = 0;
	deadline = g_get_monotonic_time() + (gint64)CHILD_SECONDS * G_USEC_PER_SEC;
	for (;;) {
		got = waitpid(pid, &status, WNOHANG);
		if (got == pid)
			break;
		if (got < 0 && errno != EINTR)
			g_error("%s: waitpid: %s", what, g_strerror(errno));
		if (g_get_monotonic_time() > deadline) {
			kill(pid, SIGKILL);
			(void)waitpid(pid, &status, 0);
			g_spawn_close_pid(pid);
			g_error("%s ran past %d s: killed", what, CHILD_SECONDS);
		}
		g_usleep(10000);
	}
	g_spawn_close_pid(pid);
	if (WIFSIGNALED(status))
		g_error("%s died of signal %d (an assertion failed: see above)", what, WTERMSIG(status));
	g_assert_true(WIFEXITED(status));
	g_assert_cmpint(WEXITSTATUS(status), ==, 0);
}

/*
 * run_child:
 * Runs the child test @path in a fresh process and asserts it passed.
 * Applying the sandbox cannot be undone, so it only ever happens in the
 * child.
 */
static void
run_child(const gchar *path)
{
	wait_child(spawn_child(path, NULL, NULL), path);
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* --- saved variables --- */

static void
test_saved_variables_dirs(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *addons = NULL;
	gchar *bad;

	root = lf_sandbox_get_saved_variables_dir();
	expected = g_build_filename(g_get_user_data_dir(), "librefall", "saved-variables", NULL);
	g_assert_cmpstr(root, ==, expected);

	dir = lf_sandbox_get_mod_saved_variables_dir("my-mod_1.2", &error);
	g_assert_no_error(error);
	g_assert_true(g_str_has_prefix(dir, root));
	g_assert_true(g_str_has_suffix(dir, G_DIR_SEPARATOR_S "mods" G_DIR_SEPARATOR_S "my-mod_1.2"));
	g_assert_true(g_file_test(dir, G_FILE_TEST_IS_DIR));

	/* ids that are not one plain path component */
	bad = lf_sandbox_get_mod_saved_variables_dir("../escape", &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_sandbox_get_mod_saved_variables_dir("a/b", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_sandbox_get_mod_saved_variables_dir("..", &error));
	g_clear_error(&error);
	g_assert_null(lf_sandbox_get_mod_saved_variables_dir("", &error));
	g_clear_error(&error);

	addons = lf_sandbox_get_addon_variables_dir();
	g_assert_true(g_str_has_suffix(addons, G_DIR_SEPARATOR_S "librefall" G_DIR_SEPARATOR_S "addons"));
	g_assert_false(lf_sandbox_is_active());
}

/* --- the policy, not applied --- */

static void
test_game_policy(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *extra = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *config_dir = NULL;
	g_autofree gchar *saved_variables = NULL;
	g_autofree gchar *addons = NULL;
	g_autofree gchar *mods = NULL;
	const gchar *write_paths[2];
	LrgSandboxAccess access;

	saves = g_build_filename(g_get_user_data_dir(), "game-saves", NULL);
	extra = g_build_filename(g_get_user_data_dir(), "shots", NULL);
	arena2 = g_build_filename(g_get_user_data_dir(), "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	write_paths[0] = extra;
	write_paths[1] = NULL;

	config = lf_config_new();
	g_object_set(config, "saves-dir", saves, "sandbox-write-paths", write_paths, NULL);
	sandbox = lf_sandbox_new_game_policy(config, arena2, LRG_SANDBOX_NETWORK_NONE, 0);

	/* writable: the saves, the saved variables, the addon variables and
	 * the extra paths, created on the way */
	access = lrg_sandbox_get_path_access(sandbox, saves);
	g_assert_true(access & LRG_SANDBOX_ACCESS_WRITE);
	g_assert_true(g_file_test(saves, G_FILE_TEST_IS_DIR));
	saved_variables = lf_sandbox_get_saved_variables_dir();
	g_assert_true(lrg_sandbox_get_path_access(sandbox, saved_variables) & LRG_SANDBOX_ACCESS_WRITE);
	addons = lf_sandbox_get_addon_variables_dir();
	g_assert_true(lrg_sandbox_get_path_access(sandbox, addons) & LRG_SANDBOX_ACCESS_WRITE);
	g_assert_true(lrg_sandbox_get_path_access(sandbox, extra) & LRG_SANDBOX_ACCESS_WRITE);
	g_assert_true(g_file_test(extra, G_FILE_TEST_IS_DIR));

	/* read-only: ARENA2, the configuration (config.c), the mods, /usr */
	access = lrg_sandbox_get_path_access(sandbox, arena2);
	g_assert_cmpuint(access, ==, LRG_SANDBOX_ACCESS_READ);
	config_dir = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	g_assert_cmpuint(lrg_sandbox_get_path_access(sandbox, config_dir), ==, LRG_SANDBOX_ACCESS_READ);
	mods = g_build_filename(g_get_user_data_dir(), "librefall", NULL);
	g_assert_cmpuint(lrg_sandbox_get_path_access(sandbox, mods), ==, LRG_SANDBOX_ACCESS_READ);
	g_assert_cmpuint(lrg_sandbox_get_path_access(sandbox, "/usr"), ==, LRG_SANDBOX_ACCESS_READ);

	/* devices: the GPU and sound, never all of /dev */
	g_assert_true(lrg_sandbox_get_path_access(sandbox, "/dev/dri") & LRG_SANDBOX_ACCESS_DEVICE);
	g_assert_true(lrg_sandbox_get_path_access(sandbox, "/dev/snd") & LRG_SANDBOX_ACCESS_DEVICE);
	g_assert_cmpuint(lrg_sandbox_get_path_access(sandbox, "/dev"), ==, LRG_SANDBOX_ACCESS_NONE);

	/* offline: no network, no programs, Landlock required by default */
	g_assert_cmpint(lrg_sandbox_get_network(sandbox), ==, LRG_SANDBOX_NETWORK_NONE);
	g_assert_false(lrg_sandbox_get_allow_exec(sandbox));
	g_assert_true(lrg_sandbox_get_require_landlock(sandbox));
}

static void
test_game_policy_options(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	gint mode;

	/* the options from YAML keys and nicks */
	config = lf_config_new();
	g_assert_true(lf_config_set_from_string(config, "sandbox.enabled", "true", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "sandbox.bubblewrap", "auto", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "sandbox.require-landlock", "false", &error));
	g_assert_no_error(error);
	g_assert_false(lf_config_set_from_string(config, "sandbox.bubblewrap", "sometimes", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_object_get(config, "sandbox-bubblewrap", &mode, NULL);
	g_assert_cmpint(mode, ==, LF_SANDBOX_BUBBLEWRAP_AUTO);

	/* online play keeps its server's port and DNS */
	sandbox = lf_sandbox_new_game_policy(config, NULL, LRG_SANDBOX_NETWORK_CLIENT, 7710);
	g_assert_false(lrg_sandbox_get_require_landlock(sandbox));
	g_assert_cmpint(lrg_sandbox_get_network(sandbox), ==, LRG_SANDBOX_NETWORK_CLIENT);
	text = lrg_sandbox_describe(sandbox);
	g_assert_nonnull(strstr(text, "network: client (ports 7710, 53)"));
	g_assert_nonnull(strstr(text, "exec: denied"));
}

static void
test_bwrap_argv(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_auto(GStrv) argv = NULL;
	g_autofree gchar *joined = NULL;
	const gchar *command[] = { "/usr/bin/librefall", "--sandbox", "--", "x", NULL };

	config = lf_config_new();
	sandbox = lf_sandbox_new_game_policy(config, NULL, LRG_SANDBOX_NETWORK_NONE, 0);
	argv = lf_sandbox_build_bwrap_argv(sandbox, "/usr/bin/bwrap", command);
	joined = g_strjoinv(" ", argv);
	g_assert_cmpstr(argv[0], ==, "/usr/bin/bwrap");
	/* the marker once, right before the command */
	g_assert_nonnull(strstr(joined, "--setenv " LF_SANDBOX_OUTER_ENV " bwrap -- /usr/bin/librefall --sandbox -- x"));
	g_assert_null(strstr(strstr(joined, "--setenv") + 1, "--setenv"));
	g_assert_nonnull(strstr(joined, "--unshare-all"));
	g_assert_null(strstr(joined, "--share-net"));
}

/* --- applied (child processes) --- */

static void
game_child(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *data_file = NULL;
	g_autofree gchar *config_dir = NULL;
	g_autofree gchar *config_c = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *slot = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *mod_dir = NULL;
	g_autofree gchar *contents = NULL;
	g_autofree gchar *addon_file = NULL;
	g_autofree gchar *addons = NULL;
	gboolean with_lua;

	/* --- before the lock: data, a config.c, a Lua mod --- */
	arena2 = g_build_filename(g_get_user_data_dir(), "DAGGER", "ARENA2", NULL);
	data_file = write_file(arena2, "TEXT.RSC", "not really\n");
	config_dir = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	config_c = write_file(config_dir, "config.c", "/* the user's */\n");
	saves = g_build_filename(g_get_user_data_dir(), "librefall", "saves", NULL);
	mods = g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL);

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	with_lua = lua_available();
	if (with_lua) {
		g_autofree gchar *dir = g_build_filename(mods, "keeper", NULL);
		g_autofree gchar *manifest = NULL;
		g_autofree gchar *script = NULL;

		manifest = write_file(dir, "mod.yaml",
			"id: keeper\nname: keeper\nversion: \"1\"\ntype: script\nentry_point: main.lua\n");
		script = write_file(dir, "main.lua",
			"function after_lock(config_c)\n"
			"  sandboxed = lf.mod.sandboxed()\n"
			"  dir = lf.mod.saved_variables_dir()\n"
			"  local f = io.open(dir .. '/state.txt', 'w')\n"
			"  wrote = f ~= nil\n"
			"  if f then f:write('kept'); f:close() end\n"
			"  local g = io.open(config_c, 'a')\n"
			"  config_open = g ~= nil\n"
			"  if g then g:close() end\n"
			"  local ok, how, code = os.execute('touch ' .. dir .. '/escaped')\n"
			"  shelled = (ok == true or ok == 0)\n"
			"  local p = io.popen('id')\n"
			"  popened = p ~= nil and p:read('*a') ~= ''\n"
			"  return true\n"
			"end\n");
		host = lf_mod_host_new(config, hooks, NULL);
		g_assert_cmpuint(lf_mod_host_discover(host, &error), >=, 1);
		g_assert_no_error(error);
		g_assert_true(lf_mod_host_load_all(host, &error));
		g_assert_no_error(error);
	}

	/* --- the lock --- */
	g_object_set(config, "saves-dir", saves, NULL);
	sandbox = lf_sandbox_new_game_policy(config, arena2, LRG_SANDBOX_NETWORK_NONE, 0);
	{
		gboolean ok = lf_sandbox_apply(sandbox, &error);

		g_assert_no_error(error);
		g_assert_true(ok);
	}
	g_assert_true(lf_sandbox_is_active());

	/* --- no programs, no IP sockets --- */
	g_assert_cmpint(try_exec(), ==, EPERM);
	g_assert_cmpint(socket(AF_INET, SOCK_STREAM, 0), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);

	/* --- reads: ARENA2 and the configuration still work --- */
	g_assert_true(g_file_get_contents(data_file, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, "not really\n");
	g_clear_pointer(&contents, g_free);
	g_assert_true(g_file_get_contents(config_c, &contents, NULL, NULL));

	/* --- writes: ARENA2, config.c, the mods are read-only --- */
	g_assert_cmpint(open(data_file, O_WRONLY | O_CLOEXEC), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);
	g_assert_cmpint(open(config_c, O_WRONLY | O_APPEND | O_CLOEXEC), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);
	{
		g_autofree gchar *planted = g_build_filename(config_dir, "config.yaml", NULL);
		g_autofree gchar *mod_file = g_build_filename(mods, "planted.lua", NULL);

		g_assert_cmpint(try_create(planted), ==, EACCES);
		g_assert_cmpint(try_create(mod_file), ==, EACCES);
	}
	{
		/* beside the saves, in the data directory itself */
		g_autofree gchar *beside = g_build_filename(g_get_user_data_dir(), "escape.sh", NULL);
		g_autofree gchar *profile_file = g_build_filename(g_get_user_data_dir(), "librefall",
		                                                  "achievements.yaml", NULL);

		g_assert_cmpint(try_create(beside), ==, EACCES);
		g_assert_cmpint(try_create(profile_file), ==, EACCES);
	}

	/* --- writes: the saves and the saved variables work --- */
	slot = g_build_filename(saves, "slot.yaml", NULL);
	g_assert_true(g_file_set_contents(slot, "level: 2\n", -1, &error));
	g_assert_no_error(error);
	mod_dir = lf_sandbox_get_mod_saved_variables_dir("late-mod", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod_dir);
	addons = lf_sandbox_get_addon_variables_dir();
	addon_file = g_build_filename(addons, "my-addon.yaml", NULL);
	g_assert_true(g_file_set_contents(addon_file, "version: 1\n", -1, &error));
	g_assert_no_error(error);

	/* --- the mod's script: its own directory only, no shell --- */
	if (with_lua) {
		LrgScripting *scripting;
		GValue arg = G_VALUE_INIT;
		GValue value = G_VALUE_INIT;
		g_autofree gchar *state = NULL;
		g_autofree gchar *expected = NULL;

		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, "keeper"));
		g_assert_nonnull(scripting);
		g_value_init(&arg, G_TYPE_STRING);
		g_value_set_string(&arg, config_c);
		g_assert_true(lrg_scripting_call_function(scripting, "after_lock", NULL, 1, &arg, &error));
		g_assert_no_error(error);
		g_value_unset(&arg);

		g_assert_true(lrg_scripting_get_global(scripting, "sandboxed", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "wrote", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "config_open", &value, &error));
		g_assert_false(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "shelled", &value, &error));
		g_assert_false(g_value_get_boolean(&value));
		g_value_unset(&value);
		g_assert_true(lrg_scripting_get_global(scripting, "popened", &value, &error));
		g_assert_false(g_value_get_boolean(&value));
		g_value_unset(&value);

		expected = g_build_filename(lf_sandbox_get_saved_variables_dir(), "mods", "keeper", "state.txt", NULL);
		g_assert_true(g_file_get_contents(expected, &state, NULL, NULL));
		g_assert_cmpstr(state, ==, "kept");
		g_clear_pointer(&expected, g_free);
		expected = g_build_filename(lf_sandbox_get_saved_variables_dir(), "mods", "keeper", "escaped", NULL);
		g_assert_false(g_file_test(expected, G_FILE_TEST_EXISTS));
	} else {
		g_test_message("no Lua backend: the mod part was not run");
	}
}

static void
test_apply_game(void)
{
	if (lrg_sandbox_get_landlock_abi() == 0) {
		g_test_skip("the kernel has no Landlock");
		return;
	}
	run_child("/sandbox/game-child");
}

/* a loopback TCP socket bound to @port: its fd, or -errno */
static gint
bind_loopback(guint16 port)
{
	struct sockaddr_in addr;
	gint fd;

	fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		gint saved = errno;

		close(fd);
		return -saved;
	}
	return fd;
}

static guint16
free_port(void)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	gint fd;

	fd = bind_loopback(0);
	g_assert_cmpint(fd, >=, 0);
	g_assert_cmpint(getsockname(fd, (struct sockaddr *)&addr, &len), ==, 0);
	close(fd);
	return ntohs(addr.sin_port);
}

static void
server_child(void)
{
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *state = NULL;
	g_autofree gchar *conf = NULL;
	g_autofree gchar *conf_file = NULL;
	g_autofree gchar *store = NULL;
	const gchar *read_paths[2];
	guint16 port;
	guint16 other;
	gint fd;

	state = g_build_filename(g_get_user_data_dir(), "librefall-server", NULL);
	conf = g_build_filename(g_get_user_config_dir(), "librefall-server", NULL);
	conf_file = write_file(conf, "server.yaml", "port: 7710\n");
	read_paths[0] = conf;
	read_paths[1] = NULL;
	port = free_port();
	other = free_port();
	if (other == port)
		other = (guint16)(port + 1);

	sandbox = lf_sandbox_new_server_policy(port, state, read_paths, TRUE);
	{
		gboolean ok = lf_sandbox_apply(sandbox, &error);

		g_assert_no_error(error);
		g_assert_true(ok);
	}

	/* the listen port binds; no other port, no connects, no programs */
	fd = bind_loopback(port);
	g_assert_cmpint(fd, >=, 0);
	g_assert_cmpint(listen(fd, 4), ==, 0);
	g_assert_cmpint(bind_loopback(other), ==, -EACCES);
	close(fd);
	g_assert_cmpint(try_exec(), ==, EPERM);

	/* the state is writable, the configuration only readable */
	store = g_build_filename(state, "realm.db", NULL);
	g_assert_true(g_file_set_contents(store, "state", -1, &error));
	g_assert_no_error(error);
	g_assert_true(g_file_test(conf_file, G_FILE_TEST_IS_REGULAR));
	g_assert_cmpint(open(conf_file, O_WRONLY | O_CLOEXEC), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);
}

static void
test_apply_server(void)
{
	if (lrg_sandbox_get_landlock_abi() < 4) {
		g_test_skip("Landlock TCP port rules need ABI 4 (Linux 6.7)");
		return;
	}
	run_child("/sandbox/server-child");
}

/* --- librefall-server --sandbox (M16): a real realm server --- */

typedef struct {
	gchar *dir;
	gchar *state;
	gchar *store;
	gchar *conf_file;
	gchar *mods;
	gchar *cert;
	gchar *key;
} ServerPaths;

static void
server_paths_clear(ServerPaths *paths)
{
	g_free(paths->dir);
	g_free(paths->state);
	g_free(paths->store);
	g_free(paths->conf_file);
	g_free(paths->mods);
	g_free(paths->cert);
	g_free(paths->key);
}

static LfServerConfig *
realm_config(ServerPaths *paths)
{
	LfServerConfig *config;

	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "port", 0u, "store", paths->store,
	             "tls-certificate", paths->cert, "tls-key", paths->key, "realm-name", "Sandboxed",
	             "mods-dir", paths->mods, NULL);
	return config;
}

/* the policy derived from a started server, without applying it */
static void
test_server_policy_for(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(LfServer) server = NULL;
	g_autoptr(LrgSandbox) policy = NULL;
	g_autofree gchar *state = NULL;
	ServerPaths paths;

	memset(&paths, 0, sizeof(paths));
	paths.dir = g_dir_make_tmp("lf-sandbox-realm-XXXXXX", &error);
	g_assert_no_error(error);
	paths.state = g_build_filename(paths.dir, "state", NULL);
	paths.store = g_build_filename(paths.state, "realm.db", NULL);
	paths.mods = g_build_filename(paths.dir, "mods", NULL);
	g_assert_cmpint(g_mkdir_with_parents(paths.mods, 0700), ==, 0);
	paths.conf_file = write_file(paths.dir, "server.yaml", "realm-name: Sandboxed\n");
	paths.cert = g_build_filename(paths.dir, "cert.pem", NULL);
	paths.key = g_build_filename(paths.dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, paths.cert, paths.key, &error)) {
		g_test_skip("built without GnuTLS: no test certificate");
		server_paths_clear(&paths);
		return;
	}
	config = realm_config(&paths);
	server = lf_server_new(config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(server, &error));
	g_assert_no_error(error);

	/* the store's directory, never anything else */
	state = lf_sandbox_get_server_state_dir(server);
	g_assert_cmpstr(state, ==, paths.state);
	policy = lf_sandbox_new_server_policy_for(server, paths.conf_file, TRUE);
	g_assert_cmpint(lrg_sandbox_get_network(policy), ==, LRG_SANDBOX_NETWORK_SERVER);
	g_assert_true(lrg_sandbox_get_require_landlock(policy));
	g_assert_false(lrg_sandbox_get_allow_exec(policy));
	lf_server_stop(server);
	g_clear_object(&server);

	/* a PostgreSQL or in-memory store writes nothing local */
	g_object_set(config, "store", ":memory:", NULL);
	server = lf_server_new(config, &error);
	g_assert_no_error(error);
	g_clear_pointer(&state, g_free);
	state = lf_sandbox_get_server_state_dir(server);
	g_assert_true(g_str_has_suffix(state, "librefall-server"));
	g_assert_true(g_str_has_prefix(state, g_get_user_state_dir()));
	g_clear_object(&server);
	server_paths_clear(&paths);
}

static gboolean
client_settled(LfOnlineClient *client)
{
	LfOnlineState state;

	state = lf_online_client_get_state(client);
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

#define REALM_CHILD_ENV "LF_TEST_SANDBOX_REALM_DIR"

/* the paths of a realm below @dir (made by the parent, used by both) */
static void
server_paths_init(
	ServerPaths *paths,
	const gchar *dir
){
	memset(paths, 0, sizeof(*paths));
	paths->dir = g_strdup(dir);
	paths->state = g_build_filename(dir, "state", NULL);
	paths->store = g_build_filename(paths->state, "realm.db", NULL);
	paths->mods = g_build_filename(dir, "mods", NULL);
	paths->conf_file = g_build_filename(dir, "server.yaml", NULL);
	paths->cert = g_build_filename(dir, "cert.pem", NULL);
	paths->key = g_build_filename(dir, "key.pem", NULL);
}

/*
 * The server's side, in its own freshly executed process (this binary
 * with REALM_CHILD_ENV set): a real LfServer, sandboxed once it listens;
 * it serves the guest the parent connects, keeps its store, and can
 * neither bind another port, write outside the store's directory nor
 * start a program.  A forked child of the test process would inherit
 * GLib's thread pool state without its threads (the TLS handshake hangs).
 * Run by test_realm_child(), the child test.
 */
static void
realm_child(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(LfServer) server = NULL;
	g_autoptr(LrgSandbox) policy = NULL;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autofree gchar *outside = NULL;
	g_autofree gchar *port_text = NULL;
	g_autofree gchar *port_tmp = NULL;
	ServerPaths paths;
	const gchar *dir;
	guint16 port;
	guint16 other;
	gboolean joined;
	guint64 logins;
	gint64 deadline;

	dir = g_getenv(REALM_CHILD_ENV);
	g_assert_nonnull(dir);
	server_paths_init(&paths, dir);
	config = realm_config(&paths);
	server = lf_server_new(config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(server, &error));
	g_assert_no_error(error);
	port = (guint16)lf_server_get_port(server);
	other = free_port();
	if (other == port)
		other = (guint16)(port + 1);

	/* the port goes to the parent once the lock is on (below) */
	port_tmp = g_build_filename(dir, "port.tmp", NULL);
	port_text = g_strdup_printf("%u", (guint)port);
	policy = lf_sandbox_new_server_policy_for(server, paths.conf_file, TRUE);
	g_assert_true(lf_sandbox_apply(policy, &error));
	g_assert_no_error(error);

	/* nothing but the listen port, the store's directory and no programs */
	g_assert_cmpint(bind_loopback(other), ==, -EACCES);
	g_assert_cmpint(try_exec(), ==, EPERM);
	outside = g_build_filename(paths.dir, "outside.txt", NULL);
	g_assert_cmpint(open(outside, O_WRONLY | O_CREAT | O_CLOEXEC, 0600), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);
	g_assert_cmpint(open(paths.conf_file, O_WRONLY | O_CLOEXEC), ==, -1);
	g_assert_cmpint(errno, ==, EACCES);
	g_assert_false(g_file_set_contents(port_tmp, port_text, -1, NULL));

	/* tell the parent through the one writable place */
	{
		g_autofree gchar *in_state = g_build_filename(paths.state, "port", NULL);

		g_assert_true(g_file_set_contents(in_state, port_text, -1, &error));
		g_assert_no_error(error);
	}

	/* the parent's guest comes and goes */
	joined = FALSE;
	deadline = g_get_monotonic_time() + 60 * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		lf_server_iterate(server);
		if (lf_server_get_player_count(server) > 0)
			joined = TRUE;
		else if (joined)
			break;
		g_usleep(1000);
	}
	g_assert_true(joined);
	g_assert_cmpuint(lf_server_get_player_count(server), ==, 0);

	/* the store still writes: the visit's login is kept */
	lf_server_stop(server);
	g_clear_object(&server);
	store = lf_server_store_new(paths.store, &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Sandboxed", &error);
	g_assert_no_error(error);
	stats = lf_server_store_load_stats(store, &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, >=, 1);
	server_paths_clear(&paths);
}

static void
test_apply_realm_server(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfOnlineClient) client = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *port_file = NULL;
	ServerPaths paths;
	guint64 port;
	GPid pid;
	gint64 deadline;

	if (lrg_sandbox_get_landlock_abi() < 4) {
		g_test_skip("Landlock TCP port rules need ABI 4 (Linux 6.7)");
		return;
	}
	dir = g_dir_make_tmp("lf-sandbox-realm-XXXXXX", &error);
	g_assert_no_error(error);
	server_paths_init(&paths, dir);
	g_assert_cmpint(g_mkdir_with_parents(paths.mods, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(paths.state, 0700), ==, 0);
	g_assert_true(g_file_set_contents(paths.conf_file, "realm-name: Sandboxed\n", -1, &error));
	g_assert_no_error(error);
	if (!lf_online_tls_generate_self_signed("localhost", 2, paths.cert, paths.key, &error)) {
		g_test_skip("built without GnuTLS: no test certificate");
		server_paths_clear(&paths);
		return;
	}

	/* the server in a fresh process of this binary (it dies with this
	 * one if a check below fails) */
	pid = spawn_child("/sandbox/realm-child", REALM_CHILD_ENV, dir);

	/* its port, written once it is sandboxed */
	port_file = g_build_filename(paths.state, "port", NULL);
	port = 0;
	deadline = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	while (port == 0 && g_get_monotonic_time() < deadline) {
		g_autofree gchar *text = NULL;

		if (g_file_get_contents(port_file, &text, NULL, NULL))
			g_ascii_string_to_unsigned(text, 10, 1, 65535, &port, NULL);
		if (port == 0)
			g_usleep(10000);
	}
	g_assert_cmpuint(port, !=, 0);

	/* a guest over TLS reaches the sandboxed server, then leaves */
	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, paths.cert, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_connect(client, "localhost", (guint16)port, LF_ONLINE_MODE_GUEST,
	                                       "", "", "Warden", NULL));
	deadline = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	while (!client_settled(client) && g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		lf_online_client_iterate(client);
		g_usleep(1000);
	}
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	lf_online_client_disconnect(client);
	deadline = g_get_monotonic_time() + G_USEC_PER_SEC / 2;
	while (g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		lf_online_client_iterate(client);
		g_usleep(1000);
	}

	wait_child(pid, "/sandbox/realm-child");
	server_paths_clear(&paths);
	lf_td_rm_rf(dir);
}

/* the child tests: only in the processes run_child() and
 * test_apply_realm_server() start */
static void
test_game_child(void)
{
	child_guard();
	game_child();
	child_leave();
}

static void
test_server_child(void)
{
	child_guard();
	server_child();
	child_leave();
}

static void
test_realm_child(void)
{
	child_guard();
	realm_child();
	child_leave();
}

gint
main(
	gint    argc,
	gchar **argv
){
	/* the isolated data dirs hold no GSettings schemas: no proxy lookup */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/sandbox/saved-variables", test_saved_variables_dirs);
	g_test_add_func("/sandbox/game-policy", test_game_policy);
	g_test_add_func("/sandbox/game-policy-options", test_game_policy_options);
	g_test_add_func("/sandbox/bwrap-argv", test_bwrap_argv);
	g_test_add_func("/sandbox/apply/game", test_apply_game);
	g_test_add_func("/sandbox/apply/server", test_apply_server);
	g_test_add_func("/sandbox/server-policy-for", test_server_policy_for);
	g_test_add_func("/sandbox/apply/realm-server", test_apply_realm_server);
	/* the children's sides, only in the processes the tests start */
	if (g_getenv(CHILD_ENV) != NULL) {
		g_test_add_func("/sandbox/game-child", test_game_child);
		g_test_add_func("/sandbox/server-child", test_server_child);
		g_test_add_func("/sandbox/realm-child", test_realm_child);
	}
	return g_test_run();
}
