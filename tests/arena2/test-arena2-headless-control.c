/*
 * test-arena2-headless-control.c - a headless game on real data, driven over its socket (M22, U22.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (make test-arena2): `librefall --headless --new-game` on the
 * player's own ARENA2, its control socket in a short temporary runtime
 * directory, every XDG directory and the saves in the test's isolated
 * tree.  A client on the socket plays the opening in Privateer's Hold:
 * status, the foes nearby, a walk towards the nearest one, an attack
 * until it dies (the game is fast-forwarded with time-scale), looting
 * the bodies around, a save, and a quit that the game ends with status
 * 0, with the save written.  Skipped without game data.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>

#include <signal.h>
#include <sys/prctl.h>
#include <string.h>
#include <sys/wait.h>

static gchar *arena2 = NULL;

/* the game dies with the test, also when an assertion aborts it */
static void
die_with_parent(gpointer user_data)
{
	(void)user_data;
	prctl(PR_SET_PDEATHSIG, SIGKILL);
}

static gchar *
program(const gchar *name)
{
	g_autofree gchar *self = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *arena2_dir = g_path_get_dirname(self);
	g_autofree gchar *tests = g_path_get_dirname(arena2_dir);
	g_autofree gchar *out = g_path_get_dirname(tests);

	return g_build_filename(out, name, NULL);
}

/* the result of @method (asserts success) */
static JsonNode *
call(
	LrgControlClient *client,
	const gchar      *method,
	JsonObject       *params
){
	g_autoptr(GError) error = NULL;
	JsonNode *result;

	result = lrg_control_client_call(client, method, params, &error);
	if (error != NULL)
		g_test_message("%s: %s", method, error->message);
	g_assert_no_error(error);
	return result;
}

static void
test_play_over_socket(void)
{
	g_autofree gchar *binary = NULL;
	g_autofree gchar *runtime = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *socket = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(LrgControlClient) client = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) status = NULL;
	g_autoptr(JsonNode) nearby = NULL;
	g_autoptr(JsonNode) attack = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(JsonObject) params = NULL;
	JsonArray *units;
	GPid pid;
	gint wait_status;
	gint64 foe = 0;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	binary = program("librefall");
	runtime = g_dir_make_tmp("lfa2-XXXXXX", &error);
	g_assert_no_error(error);
	saves = g_build_filename(g_get_user_data_dir(), "saves", NULL);
	socket = g_build_filename(runtime, "librefall", "arena2.sock", NULL);
	envp = g_get_environ();
	envp = g_environ_setenv(envp, "XDG_RUNTIME_DIR", runtime, TRUE);
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);
	envp = g_environ_setenv(envp, "GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	{
		const gchar *argv[] = { binary, "--no-c-config", "--no-yaml-config", "--no-mods", "--no-sound", "--headless",
		                        "--new-game", "--seed", "1", "--saves-dir", saves,
		                        "-s", "control.instance=arena2", "-s", "debug.god-mode=true", NULL };

		g_assert_true(g_spawn_async(NULL, (gchar **)argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, die_with_parent, NULL,
		                            &pid, &error));
		g_assert_no_error(error);
	}

	/* --- the socket comes up once the data is read --- */
	for (i = 0; i < 1200 && !lrg_control_socket_is_live(socket); i++)
		g_usleep(100000);
	g_assert_true(lrg_control_socket_is_live(socket));
	client = lrg_control_client_new();
	g_assert_true(lrg_control_client_connect(client, socket, &error));
	lrg_control_client_set_timeout(client, 300000);

	status = call(client, "status", NULL);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(json_node_get_object(status),
	                                                                            "place"), "space"), ==, "dungeon");

	/* --- faster than real time from here --- */
	params = json_object_new();
	json_object_set_double_member(params, "scale", 8.0);
	result = call(client, "time-scale", params);
	g_clear_pointer(&result, json_node_unref);
	g_clear_pointer(&params, json_object_unref);

	/* --- the nearest foe: walk towards it, then attack it to death --- */
	params = json_object_new();
	json_object_set_double_member(params, "radius", 60.0);
	json_object_set_string_member(params, "filter", "hostile");
	nearby = call(client, "nearby", params);
	g_clear_pointer(&params, json_object_unref);
	units = json_object_get_array_member(json_node_get_object(nearby), "units");
	g_assert_cmpuint(json_array_get_length(units), >=, 1);
	{
		JsonObject *feet = json_object_get_object_member(json_node_get_object(status), "position");
		JsonObject *chosen = NULL;

		/* the nearest on the player's floor (a foe right below is a level away) */
		for (i = 0; i < json_array_get_length(units) && chosen == NULL; i++) {
			JsonObject *unit = json_array_get_object_element(units, i);
			JsonObject *at = json_object_get_object_member(unit, "position");

			if (fabs(json_object_get_double_member(at, "y") - json_object_get_double_member(feet, "y")) < 3.0)
				chosen = unit;
		}
		g_assert_nonnull(chosen);
		foe = json_object_get_int_member(chosen, "id");
		g_test_message("the foe: %s at %.1f m", json_object_get_string_member(chosen, "name"),
		               json_object_get_double_member(chosen, "distance"));
	}
	params = json_object_new();
	{
		g_autofree gchar *what = g_strdup_printf("%" G_GINT64_FORMAT, foe);

		json_object_set_string_member(params, "what", what);
		json_object_set_double_member(params, "timeout", 120.0);
		/* a walk that gives up (a closed door between) is fine: the attack walks on */
		result = lrg_control_client_call(client, "approach", params, NULL);
		g_clear_pointer(&result, json_node_unref);
		json_object_remove_member(params, "what");
		json_object_set_string_member(params, "target", what);
		json_object_set_double_member(params, "timeout", 600.0);
	}
	attack = call(client, "attack", params);
	g_clear_pointer(&params, json_object_unref);
	g_assert_true(json_object_get_boolean_member(json_node_get_object(attack), "killed"));

	/* --- loot what lies around; the result counts the stacks --- */
	params = json_object_new();
	json_object_set_double_member(params, "radius", 20.0);
	result = call(client, "loot-all", params);
	g_test_message("looted %" G_GINT64_FORMAT " stacks",
	               json_object_get_int_member(json_node_get_object(result), "looted"));
	g_clear_pointer(&result, json_node_unref);
	g_clear_pointer(&params, json_object_unref);

	/* --- save, then quit: the game ends well and the slot is there --- */
	params = json_object_new();
	json_object_set_string_member(params, "slot", "arena2-control");
	result = call(client, "save", params);
	g_clear_pointer(&result, json_node_unref);
	g_clear_pointer(&params, json_object_unref);
	result = call(client, "quit", NULL);
	g_clear_pointer(&result, json_node_unref);
	for (i = 0; i < 600; i++) {
		if (waitpid(pid, &wait_status, WNOHANG) == pid)
			break;
		g_usleep(100000);
	}
	g_assert_cmpuint(i, <, 600);
	g_assert_true(WIFEXITED(wait_status));
	g_assert_cmpint(WEXITSTATUS(wait_status), ==, 0);
	{
		g_autoptr(GDir) dir = g_dir_open(saves, 0, NULL);
		const gchar *name;
		gboolean found = FALSE;

		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL)
			found = found || g_str_has_prefix(name, "arena2-control");
		g_assert_true(found);
	}
	g_assert_false(g_file_test(socket, G_FILE_TEST_EXISTS));
	{
		g_autofree gchar *dir = g_build_filename(runtime, "librefall", NULL);

		g_rmdir(dir);
		g_rmdir(runtime);
	}
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* find the install ($LIBREFALL_ARENA2 first) before the isolation hides the home */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/headless-control/play-over-socket", test_play_over_socket);
	return g_test_run();
}
