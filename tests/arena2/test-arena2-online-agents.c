/*
 * test-arena2-online-agents.c - two headless agents in a party on a local realm (M22, U22.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (make test-arena2): a local librefall-server with its own copy
 * of the world (arena2=..., so Privateer's Hold is a realm-run room with
 * server combat), two accounts, and two `librefall --headless` games
 * with the online feature on, each driven over its control socket like
 * an AI agent would: both log in (online.connect), aldric invites
 * brienne and she accepts (party.invite, party.accept; both see the
 * group), aldric says a line on the party channel and brienne's chat
 * event carries it, aldric imports its realm character, attacks the
 * nearest realm foe on its floor until the realm says it died, looks
 * into the realm's body (realm.loot) and takes what it holds
 * (realm.take), then both quit.  Every directory is the test's; the
 * realm is stopped with SIGTERM.  Skipped without game data.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>

#define PASSWORD "agents-test-password"

static gchar *arena2 = NULL;

/* children die with the test, also when an assertion aborts it */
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
	g_autofree gchar *dir = g_path_get_dirname(self);
	g_autofree gchar *tests = g_path_get_dirname(dir);
	g_autofree gchar *out = g_path_get_dirname(tests);

	return g_build_filename(out, name, NULL);
}

/* a free TCP port on the loopback (bound and released) */
static guint
free_port(void)
{
	g_autoptr(GSocket) socket = g_socket_new(G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_STREAM,
	                                         G_SOCKET_PROTOCOL_DEFAULT, NULL);
	g_autoptr(GInetAddress) loopback = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
	g_autoptr(GSocketAddress) any = g_inet_socket_address_new(loopback, 0);
	g_autoptr(GSocketAddress) bound = NULL;

	g_assert_true(g_socket_bind(socket, any, TRUE, NULL));
	bound = g_socket_get_local_address(socket, NULL);
	return g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(bound));
}

static gint
run_sync(
	gchar       **envp,
	const gchar **argv
){
	g_autoptr(GError) error = NULL;
	gint status = -1;

	g_assert_true(g_spawn_sync(NULL, (gchar **)argv, envp, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
	                           NULL, NULL, NULL, NULL, &status, &error));
	g_assert_no_error(error);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static GPid
spawn(
	gchar       **envp,
	const gchar **argv
){
	g_autoptr(GError) error = NULL;
	GPid pid;

	g_assert_true(g_spawn_async(NULL, (gchar **)argv, envp,
	                            G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
	                            die_with_parent, NULL, &pid, &error));
	g_assert_no_error(error);
	return pid;
}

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

/* one string parameter */
static JsonObject *
one(
	const gchar *name,
	const gchar *value
){
	JsonObject *params = json_object_new();

	json_object_set_string_member(params, name, value);
	return params;
}

static void
wait_exit(GPid pid)
{
	gint status;
	guint i;

	for (i = 0; i < 300; i++) {
		if (waitpid(pid, &status, WNOHANG) == pid)
			return;
		g_usleep(100000);
	}
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
}

static void
test_party_fight_loot(void)
{
	g_autofree gchar *game = NULL;
	g_autofree gchar *server = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *runtime = NULL;
	g_autofree gchar *cert = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *store = NULL;
	g_autofree gchar *address = NULL;
	g_autofree gchar *ca = NULL;
	g_autofree gchar *world = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(GError) error = NULL;
	LrgControlClient *agents[2] = { NULL, NULL };
	static const gchar *const names[] = { "aldric", "brienne" };
	GPid realm;
	GPid pids[2];
	guint port;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	game = program("librefall");
	server = program("librefall-server");
	root = g_dir_make_tmp("lfoa-XXXXXX", &error);
	g_assert_no_error(error);
	runtime = g_build_filename(root, "run", NULL);
	g_mkdir_with_parents(runtime, 0700);
	cert = g_build_filename(root, "cert.pem", NULL);
	key = g_build_filename(root, "key.pem", NULL);
	store = g_build_filename(root, "realm.db", NULL);
	/*
	 * The port probe connects in this process. The gnome proxy resolver
	 * reads GSettings, and an isolated test directory has no schemas.
	 * The dummy resolver is what the other realm tests set.
	 */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	envp = g_get_environ();
	envp = g_environ_setenv(envp, "GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	envp = g_environ_setenv(envp, "XDG_RUNTIME_DIR", runtime, TRUE);
	envp = g_environ_setenv(envp, "LIBREFALL_SERVER_PASSWORD", PASSWORD, TRUE);
	envp = g_environ_setenv(envp, "LIBREFALL_ONLINE_PASSWORD", PASSWORD, TRUE);
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);

	/* --- the realm: a certificate, two accounts, the world's own data --- */
	{
		const gchar *gen[] = { server, "--generate-cert=localhost", "--tls-cert", cert, "--tls-key", key, NULL };

		g_assert_cmpint(run_sync(envp, gen), ==, 0);
	}
	for (i = 0; i < 2; i++) {
		g_autofree gchar *account = g_strdup_printf("--create-account=%s", names[i]);
		const gchar *create[] = { server, "-s", store, account, NULL };

		g_assert_cmpint(run_sync(envp, create), ==, 0);
	}
	port = free_port();
	{
		g_autofree gchar *port_text = g_strdup_printf("%u", port);
		const gchar *argv[16];
		guint n = 0;

		world = g_strdup_printf("arena2=%s", arena2);
		argv[n++] = server;
		argv[n++] = "-p";
		argv[n++] = port_text;
		argv[n++] = "-b";
		argv[n++] = "127.0.0.1";
		argv[n++] = "-s";
		argv[n++] = store;
		argv[n++] = "--tls-cert";
		argv[n++] = cert;
		argv[n++] = "--tls-key";
		argv[n++] = key;
		argv[n++] = "--no-console";
		argv[n++] = "--set";
		argv[n++] = world;
		argv[n] = NULL;
		realm = spawn(envp, argv);
	}

	/* --- the realm listens once its world data is loaded: wait for the
	 * port (the agents start in two seconds, the realm may take longer
	 * on a loaded machine; their log-in would be refused) --- */
	{
		g_autoptr(GSocketClient) probe = g_socket_client_new();
		gboolean listening = FALSE;
		guint tries;

		for (tries = 0; tries < 1200 && !listening; tries++) {
			g_autoptr(GSocketConnection) connection = NULL;

			connection = g_socket_client_connect_to_host(probe, "127.0.0.1", (guint16)port, NULL, NULL);
			listening = connection != NULL;
			if (!listening)
				g_usleep(100000);
		}
		g_assert_true(listening);
	}

	/* --- two headless agents with the online feature --- */
	address = g_strdup_printf("online.server=localhost:%u", port);
	ca = g_strdup_printf("online.ca-file=%s", cert);
	for (i = 0; i < 2; i++) {
		g_autofree gchar *home = g_build_filename(root, names[i], NULL);
		g_autofree gchar *saves = g_build_filename(home, "saves", NULL);
		g_autofree gchar *config = g_build_filename(home, "config", NULL);
		g_autofree gchar *data = g_build_filename(home, "data", NULL);
		g_autofree gchar *instance = g_strdup_printf("control.instance=%s", names[i]);
		g_autofree gchar *account = g_strdup_printf("online.account=%s", names[i]);
		g_auto(GStrv) own = g_strdupv(envp);
		const gchar *argv[] = { game, "--no-c-config", "--no-yaml-config", "--no-mods", "--no-sound", "--headless", "--new-game",
		                        "--seed", "1", "--saves-dir", saves, "-s", instance, "-s", "features.online=true",
		                        "-s", address, "-s", ca, "-s", account, "-s", "debug.god-mode=true", NULL };

		own = g_environ_setenv(own, "XDG_CONFIG_HOME", config, TRUE);
		own = g_environ_setenv(own, "XDG_DATA_HOME", data, TRUE);
		pids[i] = spawn(own, argv);
	}
	for (i = 0; i < 2; i++) {
		g_autofree gchar *file = g_strdup_printf("%s.sock", names[i]);
		g_autofree gchar *path = g_build_filename(runtime, "librefall", file, NULL);
		guint tries;

		for (tries = 0; tries < 1200 && !lrg_control_socket_is_live(path); tries++)
			g_usleep(100000);
		agents[i] = lrg_control_client_new();
		g_assert_true(lrg_control_client_connect(agents[i], path, &error));
		lrg_control_client_set_timeout(agents[i], 300000);
	}

	/* --- both log in: the feature's own log-in, answered once online --- */
	for (i = 0; i < 2; i++) {
		g_autoptr(JsonNode) status = call(agents[i], "online.connect", NULL);

		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(status), "state"), ==, "online");
		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(status), "account"), ==, names[i]);
	}

	/* --- a party: aldric invites, brienne accepts once the invitation is there --- */
	{
		g_autoptr(JsonObject) who = one("name", "brienne");
		g_autoptr(JsonNode) sent = call(agents[0], "party.invite", who);
		g_autoptr(JsonNode) joined = NULL;
		g_autoptr(JsonNode) group = NULL;
		gboolean invited = FALSE;
		guint tries;

		for (tries = 0; tries < 100 && !invited; tries++) {
			g_autoptr(JsonNode) status = call(agents[1], "party.status", NULL);

			invited = json_array_get_length(json_object_get_array_member(json_node_get_object(status),
			                                                             "invites")) > 0;
			if (!invited)
				g_usleep(100000);
		}
		g_assert_true(invited);
		joined = call(agents[1], "party.accept", NULL);
		g_assert_true(json_object_get_boolean_member(json_node_get_object(joined), "in_group"));
		for (tries = 0; tries < 100; tries++) {
			group = call(agents[0], "party.status", NULL);
			if (json_array_get_length(json_object_get_array_member(json_node_get_object(group), "members")) == 2)
				break;
			g_clear_pointer(&group, json_node_unref);
			g_usleep(100000);
		}
		g_assert_nonnull(group);
		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(group), "leader"), ==, "aldric");
	}

	/* --- party chat: brienne's chat event carries aldric's line --- */
	{
		const gchar *topics[] = { "chat", NULL };
		g_autoptr(LrgControlClient) listener = lrg_control_client_new();
		g_autofree gchar *path = g_build_filename(runtime, "librefall", "brienne.sock", NULL);
		g_autoptr(JsonObject) line = one("text", "pulling the rat");
		g_autoptr(JsonNode) said = NULL;
		gboolean heard = FALSE;
		guint tries;

		g_assert_true(lrg_control_client_connect(listener, path, &error));
		g_assert_true(lrg_control_client_subscribe(listener, topics, &error));
		json_object_set_string_member(line, "channel", "party");
		said = call(agents[0], "online.say", line);
		for (tries = 0; tries < 20 && !heard; tries++) {
			g_autoptr(JsonNode) event = lrg_control_client_read_event(listener, 500, NULL);
			JsonObject *data;

			if (event == NULL)
				continue;
			data = json_object_get_object_member(json_node_get_object(event), "data");
			heard = g_strcmp0(json_object_get_string_member(data, "text"), "pulling the rat") == 0;
		}
		g_assert_true(heard);
	}

	/* --- the realm's fight: import, the nearest realm foe on the floor --- */
	{
		g_autoptr(JsonNode) imported = call(agents[0], "realm.import", NULL);
		g_autoptr(JsonNode) status = call(agents[0], "status", NULL);
		g_autoptr(JsonObject) around = json_object_new();
		g_autoptr(JsonNode) nearby = NULL;
		g_autoptr(JsonObject) params = json_object_new();
		g_autoptr(JsonNode) attack = NULL;
		g_autoptr(JsonNode) contents = NULL;
		JsonObject *feet = json_object_get_object_member(json_node_get_object(status), "position");
		JsonArray *units;
		JsonObject *foe = NULL;
		g_autofree gchar *target = NULL;

		g_usleep(3 * G_USEC_PER_SEC);
		json_object_set_double_member(around, "radius", 30.0);
		json_object_set_string_member(around, "filter", "hostile");
		nearby = call(agents[0], "nearby", around);
		units = json_object_get_array_member(json_node_get_object(nearby), "units");
		for (i = 0; i < json_array_get_length(units) && foe == NULL; i++) {
			JsonObject *unit = json_array_get_object_element(units, i);
			JsonObject *at = json_object_get_object_member(unit, "position");

			if (json_object_has_member(unit, "realm_id") &&
			    fabs(json_object_get_double_member(at, "y") - json_object_get_double_member(feet, "y")) < 3.0)
				foe = unit;
		}
		g_assert_nonnull(foe);
		g_test_message("the realm's foe: %s", json_object_get_string_member(foe, "name"));
		target = g_strdup_printf("%" G_GINT64_FORMAT, json_object_get_int_member(foe, "id"));
		json_object_set_string_member(params, "target", target);
		json_object_set_double_member(params, "timeout", 600.0);
		attack = call(agents[0], "attack", params);
		g_assert_true(json_object_get_boolean_member(json_node_get_object(attack), "killed"));

		/* the realm's body: its contents, then the gold or the first item */
		contents = call(agents[0], "realm.loot", NULL);
		g_assert_cmpint(json_object_get_int_member(json_node_get_object(contents), "container"), !=, 0);
		{
			JsonObject *object = json_node_get_object(contents);
			JsonArray *items = json_object_get_array_member(object, "items");
			g_autofree gchar *what = NULL;
			g_autoptr(JsonObject) take = NULL;
			g_autoptr(JsonNode) took = NULL;

			if (json_object_get_int_member(object, "gold") > 0)
				what = g_strdup("gold");
			else if (json_array_get_length(items) > 0)
				what = g_strdup_printf("%" G_GINT64_FORMAT,
				                       json_object_get_int_member(json_array_get_object_element(items, 0), "id"));
			g_test_message("the body: %" G_GINT64_FORMAT " gold, %u items",
			               json_object_get_int_member(object, "gold"), json_array_get_length(items));
			if (what != NULL) {
				take = one("what", what);
				took = call(agents[0], "realm.take", take);
			}
		}
	}

	/* --- both quit; the realm stops --- */
	for (i = 0; i < 2; i++) {
		g_autoptr(JsonNode) bye = call(agents[i], "quit", NULL);

		g_object_unref(agents[i]);
		wait_exit(pids[i]);
	}
	kill(realm, SIGTERM);
	wait_exit(realm);
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-agents/party-fight-loot", test_party_fight_loot);
	return g_test_run();
}
