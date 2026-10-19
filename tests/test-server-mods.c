/*
 * test-server-mods.c - server-side mods on a local test realm (M16, U16.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, like test-online-server.c: a self-signed certificate in a
 * temporary directory, LfServer on 127.0.0.1 with a free port, a store
 * and a mods directory of Lua mods written by the test, LfOnlineClients
 * in the same process.  The rule test runs the server on a thread of
 * its own (a rule's client waits for the answer reading only its
 * connection, as the game does).
 *
 * What is checked:
 *   - the manifest: allowed mods only, delivered before the welcome,
 *     shown by the online window's text; a client without (or with an
 *     older) required client mod refuses the server and lists them; a
 *     game's mod host never runs a server mod;
 *   - a rule: a server mod's formula-gold seen by a client's formula;
 *     a formula the server does not decide stays local;
 *   - a chat filter (rewrite and block), a player slash command (and a
 *     failing one, an unknown one, a server-command fallback), console
 *     commands (built-in and a mod's);
 *   - budgets and errors: a busy tick is suspended after its strikes, a
 *     failing tick and a broken entry point too; the server and the
 *     other mods go on;
 *   - state: kept across restarts, converted by the mod's step (from a
 *     planted hand-written v1 record, the old one kept), a newer stored
 *     version refused and never overwritten.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *mods;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;   /* LfOnlineClient* */

	/* the threaded realm (rule test) */
	GThread        *thread;
	GMainContext   *context;
	gint            stop;
	gint            ready;
} Realm;

typedef gboolean (*Condition) (gpointer data);

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* writes a mod: mod.yaml (with @server_yaml under server:) and main.lua */
static void
write_mod(
	Realm       *realm,
	const gchar *id,
	const gchar *version,
	const gchar *server_yaml,
	const gchar *lua
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *main_lua = NULL;
	g_autofree gchar *yaml = NULL;

	dir = g_build_filename(realm->mods, id, NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	yaml = g_strdup_printf("id: %s\nname: \"%s\"\nversion: \"%s\"\ndescription: \"The %s test mod.\"\n"
	                       "type: script\nentry_point: main.lua\n%s%s\n",
	                       id, id, version, id, server_yaml != NULL ? "server:\n" : "",
	                       server_yaml != NULL ? server_yaml : "");
	manifest = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(manifest, yaml, -1, &error));
	main_lua = g_build_filename(dir, "main.lua", NULL);
	g_assert_true(g_file_set_contents(main_lua, lua, -1, &error));
	g_assert_no_error(error);
}

/* the realm's directories and certificate; FALSE (skipped) without GnuTLS or Lua */
static gboolean
realm_prepare(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	if (!lua_available()) {
		g_test_skip("the linked libregnum has no Lua");
		return FALSE;
	}
	realm->dir = g_dir_make_tmp("lf-server-mods-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	realm->mods = g_build_filename(realm->dir, "mods", NULL);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	g_assert_cmpint(g_mkdir_with_parents(realm->mods, 0700), ==, 0);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	return TRUE;
}

static LfServerConfig *
realm_config(
	Realm              *realm,
	const gchar        *allow,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;
	LfServerConfig *config;
	guint i;

	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key, "realm-name", "Mod Realm",
	             "auth-burst", 50u, "auth-rate", 50.0, "mods-dir", realm->mods, "mods-allow", allow,
	             NULL);
	for (i = 0; settings != NULL && settings[i] != NULL; i += 2) {
		lf_server_config_set_from_string(config, settings[i], settings[i + 1], &error);
		g_assert_no_error(error);
	}
	return config;
}

/* starts the server on the test's thread */
static void
realm_start(
	Realm              *realm,
	const gchar        *allow,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;

	g_clear_object(&realm->config);
	realm->config = realm_config(realm, allow, settings);
	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static void
realm_stop(Realm *realm)
{
	if (realm->clients != NULL) {
		guint i;

		for (i = 0; i < realm->clients->len; i++)
			lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
		g_ptr_array_set_size(realm->clients, 0);
	}
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_clear_object(&realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		if (g_file_test(child, G_FILE_TEST_IS_DIR))
			remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

static void
realm_teardown(Realm *realm)
{
	realm_stop(realm);
	g_clear_pointer(&realm->clients, g_ptr_array_unref);
	g_clear_object(&realm->config);
	if (realm->dir != NULL)
		remove_tree(realm->dir);
	g_free(realm->dir);
	g_free(realm->cert);
	g_free(realm->key);
	g_free(realm->mods);
	g_free(realm->store);
}

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL && realm->thread == NULL)
		lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		realm_iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Realm   *realm,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		realm_iterate(realm);
		g_usleep(1000);
	}
}

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static LfOnlineClient *
realm_client(Realm *realm)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	return client;
}

static LfOnlineState
realm_connect(
	Realm          *realm,
	LfOnlineClient *client,
	guint           port
){
	g_assert_true(lf_online_client_connect(client, "localhost", port, LF_ONLINE_MODE_GUEST, "", "",
	                                       "Mod Tester", NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	return lf_online_client_get_state(client);
}

/* the mods of the realm (a test helper on the server's own thread) */
static LfServerMods *
realm_mods(Realm *realm)
{
	return lf_server_get_mods(realm->server);
}

/* --- the manifest --- */

static const gchar plain_lua[] =
	"function hello(account, argument) return 'hello ' .. account end\n"
	"lf.server.command('hello', 'hello', 'says hello')\n";

static void
test_manifest(void)
{
	static const gchar *const required_ids[] = { "client-helper", NULL };
	static const gchar *const new_versions[] = { "1.3", NULL };
	static const gchar *const old_versions[] = { "1.0", NULL };
	static const gchar *const none[] = { NULL };
	Realm realm;
	LfOnlineClient *client;
	g_auto(GStrv) listed = NULL;
	g_auto(GStrv) mods = NULL;
	g_auto(GStrv) commands = NULL;
	g_autofree gchar *shown = NULL;
	const gchar *message;
	guint port;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "chat-guard", "0.2.0",
	          "  required-client-mods:\n    - \"client-helper >= 1.2\"\n", plain_lua);
	write_mod(&realm, "plain", "1.0.0", "  {}\n", "x = 1\n");
	write_mod(&realm, "not-allowed", "1.0.0", "  {}\n", "error('must never run')\n");
	realm_start(&realm, "chat-guard, plain", NULL);
	port = lf_server_get_port(realm.server);

	/* the allow list: what is not named never runs */
	mods = lf_server_mods_list(realm_mods(&realm));
	g_assert_cmpuint(g_strv_length(mods), ==, 2);
	g_assert_true(g_strv_contains((const gchar * const *)mods, "chat-guard"));
	g_assert_true(g_strv_contains((const gchar * const *)mods, "plain"));
	g_assert_false(lf_mod_host_is_loaded(lf_server_mods_get_host(realm_mods(&realm)), "not-allowed"));
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "plain", NULL), ==,
	                LF_SERVER_MOD_STATE_LOADED);

	/* a client with the required mod: online, the manifest kept */
	client = realm_client(&realm);
	lf_online_client_set_local_mods(client, required_ids, new_versions);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_ONLINE);
	listed = lf_online_client_list_server_mods(client);
	g_assert_cmpuint(g_strv_length(listed), ==, 2);
	g_assert_cmpstr(listed[0], ==, "chat-guard");
	commands = lf_online_client_list_commands(client);
	g_assert_true(g_strv_contains((const gchar * const *)commands, "hello"));
	shown = lf_ui_online_window_describe_mods(client);
	g_assert_nonnull(strstr(shown, "chat-guard 0.2.0"));
	g_assert_nonnull(strstr(shown, "needs client-helper >= 1.2"));
	g_assert_nonnull(strstr(shown, "plain 1.0.0"));

	/* without it: a clear refusal of the client's own, listing it */
	client = realm_client(&realm);
	lf_online_client_set_local_mods(client, none, none);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, &message), ==, LF_ONLINE_REFUSAL_CLIENT_MODS);
	g_assert_nonnull(strstr(message, "client-helper 1.2 or newer"));
	g_free(shown);
	shown = lf_ui_online_window_describe(client, NULL);
	g_assert_nonnull(strstr(shown, "client-helper"));
	/* the window still lists the server's mods after the refusal */
	g_free(shown);
	shown = lf_ui_online_window_describe_mods(client);
	g_assert_nonnull(strstr(shown, "chat-guard"));

	/* an older one: the versions are named */
	client = realm_client(&realm);
	lf_online_client_set_local_mods(client, required_ids, old_versions);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_REFUSED);
	lf_online_client_get_refusal(client, &message);
	g_assert_nonnull(strstr(message, "(you have 1.0)"));

	/* a client that does not check (a tool) is let in */
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_ONLINE);
	realm_teardown(&realm);
}

/* a game's mod host never runs server mods, the example's included */
static void
test_client_side(void)
{
	static const gchar *const enabled[] = { "example-server-lua", NULL };
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) builtin = NULL;
	g_autofree gchar *tree = NULL;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = lf_mod_host_new(config, hooks, NULL);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	lf_mod_host_add_bundled_search_path(host, tree);
	g_object_set(config, "mods-builtin-enabled", enabled, NULL);
	lf_mod_host_discover(host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_is_server_mod(host, "example-server-lua"));
	g_assert_false(lf_mod_host_is_server_mod(host, "example-lua"));
	g_assert_false(lf_mod_host_is_enabled(host, "example-server-lua"));
	g_assert_false(lf_mod_host_is_builtin(host, "example-server-lua"));
	builtin = lf_mod_host_list_builtin(host);
	g_assert_false(g_strv_contains((const gchar * const *)builtin, "example-server-lua"));
	g_assert_false(lf_mod_host_set_builtin_enabled(host, "example-server-lua", TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_false(lf_mod_host_is_loaded(host, "example-server-lua"));
}

/* the example server mod loads on a realm and works */
static void
test_example_mod(void)
{
	Realm realm;
	g_autofree gchar *output = NULL;
	g_autofree gchar *filtered = NULL;
	g_autofree gchar *reason = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *tree = NULL;
	g_auto(GStrv) rules = NULL;
	g_auto(GStrv) listed = NULL;
	LfServerConfig *config;

	if (!realm_prepare(&realm))
		return;
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	realm.config = realm_config(&realm, "example-server-lua", NULL);
	config = realm.config;
	g_object_set(config, "mods-dir", tree, NULL);
	realm.server = lf_server_new(config, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "example-server-lua", NULL), ==,
	                LF_SERVER_MOD_STATE_LOADED);
	/* only the example: the built-in client mods beside it are not allowed */
	listed = lf_server_mods_list(realm_mods(&realm));
	g_assert_cmpuint(g_strv_length(listed), ==, 1);
	rules = lf_server_mods_list_rules(realm_mods(&realm));
	g_assert_true(g_strv_contains((const gchar * const *)rules, "formula-gold"));
	filtered = lf_server_mods_filter_chat(realm_mods(&realm), "wren", "say", "what the frack", &reason);
	g_assert_cmpstr(filtered, ==, "what the ****");
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), NULL, "visits", &output, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(output, ==, "visits since the realm began: 0");
	g_clear_pointer(&output, g_free);
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), "wren", "roll 20", &output, &error));
	g_assert_true(g_str_has_prefix(output, "wren rolls "));
	g_assert_nonnull(strstr(output, "(d20)"));
	g_clear_object(&realm.server);
	realm.config = NULL;
	g_object_unref(config);
	realm_teardown(&realm);
}

/* --- a rule: the server's formula-gold seen by a client --- */

static const gchar gold_lua[] =
	"function double_gold(ev) ev:set('value', ev:get('value') * 2 + ev:get('level')) end\n"
	"lf.on('formula-gold', 'double_gold')\n";

/* the realm on a thread of its own, as a separate server process would be */
static gpointer
realm_thread(gpointer data)
{
	g_autoptr(GError) error = NULL;
	Realm *realm;

	realm = (Realm *)data;
	g_main_context_push_thread_default(realm->context);
	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_atomic_int_set(&realm->ready, 1);
	while (!g_atomic_int_get(&realm->stop))
		g_main_context_iteration(realm->context, FALSE), g_usleep(500);
	lf_server_stop(realm->server);
	g_clear_object(&realm->server);
	/* the listener's cancelled accept finishes in this context: run it,
	 * or its task and the context keep each other alive */
	while (g_main_context_iteration(realm->context, FALSE))
		;
	g_main_context_pop_thread_default(realm->context);
	return NULL;
}

static void
test_rule(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autoptr(LfHookBus) game_bus = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) rules = NULL;
	LfHookEvent *event;
	guint port;
	gint gold;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "gold-rule", "1.0.0", "  {}\n", gold_lua);
	realm.config = realm_config(&realm, "gold-rule", NULL);
	realm.context = g_main_context_new();
	realm.thread = g_thread_new("test-realm", realm_thread, &realm);
	while (!g_atomic_int_get(&realm.ready))
		g_usleep(1000);
	port = lf_server_get_port(realm.server);

	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_ONLINE);
	rules = lf_online_client_list_rules(client);
	g_assert_true(g_strv_contains((const gchar * const *)rules, "formula-gold"));

	/* the game's formula, through the game's bus, decided by the realm */
	game_bus = lf_hook_bus_new();
	lf_formula_hooks_install(game_bus);
	g_assert_cmpuint(lf_online_client_bind_rules(client, game_bus), ==, 1);
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD);
	g_assert_nonnull(event);
	lf_hook_event_set_int(event, "level", 3);
	gold = lf_formula_hooks_finish_int(event, 10);
	g_assert_cmpint(gold, ==, 23);
	/* a formula the realm does not decide is not asked at all */
	g_assert_null(lf_formula_hooks_begin(LF_HOOK_FORMULA_PRICE));
	g_assert_false(lf_online_client_evaluate_rule(client, "formula-price",
	                                              g_variant_new_parsed("{'value': <int64 5>}"),
	                                              &value, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_online_client_get_rule_timeouts(client), ==, 0);

	/* offline, the game's own formula again */
	lf_online_client_disconnect(client);
	g_assert_null(lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD));
	lf_formula_hooks_uninstall(game_bus);

	g_atomic_int_set(&realm.stop, 1);
	g_thread_join(realm.thread);
	realm.thread = NULL;
	g_main_context_unref(realm.context);
	realm_teardown(&realm);
}

static gchar *console(Realm *realm, const gchar *line);

/* --- chat filter, commands, console --- */

static const gchar social_lua[] =
	"function filter(ev)\n"
	"  local t = ev:get('text')\n"
	"  if string.find(t, 'buy gold') then ev:set('blocked', true); ev:set('reason', 'no adverts'); return end\n"
	"  ev:set('text', (string.gsub(t, 'darn', 'd**n')))\n"
	"end\n"
	"lf.on('server-chat', 'filter')\n"
	"function roll(account, arg) return account .. ' rolls ' .. (tonumber(arg) or 6) end\n"
	"lf.server.command('roll', 'roll', 'roll a die')\n"
	"function broken(account, arg) error('broken on purpose') end\n"
	"lf.server.command('broken', 'broken')\n"
	"function count(account, arg) return 'players: ' .. lf.server.players() end\n"
	"lf.server.console('count', 'count', 'who is online')\n"
	"function fallback(ev)\n"
	"  if ev:get('command') == 'ping' then ev:set('output', 'pong ' .. ev:get('argument')); return true end\n"
	"  return false\n"
	"end\n"
	"lf.on('server-command', 'fallback')\n"
	"joins = 0\n"
	"function joined(ev) joins = joins + 1; lf.server.notify(ev:get('account'), 'hello ' .. ev:get('display-name')) end\n"
	"lf.on('server-player-joined', 'joined')\n"
	"rooms = ''\n"
	"function opened(ev) rooms = rooms .. ev:get('room') .. '/' .. ev:get('kind') .. ';' end\n"
	"lf.on('server-room-opened', 'opened')\n"
	"function place(a, b) return tostring(lf.server.publish('exterior:10,10', 7, 'object', 'Banner', 1, 2, 3, 90, 0)) end\n"
	"lf.server.console('place', 'place')\n"
	"function events(a, b) return joins .. ' ' .. rooms end\n"
	"lf.server.console('events', 'events')\n";

static void
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)kind;
	if (g_strcmp0(text, "hello Mod Tester") == 0)
		*(gboolean *)user_data = TRUE;
}

static gboolean
flag_set(gpointer data)
{
	return *(gboolean *)data;
}

typedef struct {
	guint64  id;
	gboolean ok;
	gchar   *text;
	gboolean seen;
} CommandAnswer;

static void
on_command_result(
	LfOnlineClient *client,
	guint64         request,
	gboolean        ok,
	const gchar    *text,
	gpointer        user_data
){
	CommandAnswer *answer;

	(void)client;
	answer = (CommandAnswer *)user_data;
	if (request != answer->id)
		return;
	answer->ok = ok;
	g_free(answer->text);
	answer->text = g_strdup(text);
	answer->seen = TRUE;
}

static gboolean
answered(gpointer data)
{
	return ((CommandAnswer *)data)->seen;
}

static void
send_command(
	Realm          *realm,
	LfOnlineClient *client,
	CommandAnswer  *answer,
	const gchar    *line
){
	answer->seen = FALSE;
	answer->id = lf_online_client_send_command(client, line);
	g_assert_cmpuint(answer->id, >, 0);
	g_assert_true(run_until(realm, answered, answer, 10.0));
}

static void
test_chat_and_commands(void)
{
	Realm realm;
	LfOnlineClient *client;
	CommandAnswer answer;
	gboolean greeted;
	g_autofree gchar *line = NULL;
	g_autofree gchar *reason = NULL;
	g_autofree gchar *output = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *account;
	guint i;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "social", "1.0.0", "  {}\n", social_lua);
	realm_start(&realm, "social", NULL);
	client = realm_client(&realm);
	greeted = FALSE;
	g_signal_connect(client, "notice", G_CALLBACK(on_notice), &greeted);
	g_assert_cmpint(realm_connect(&realm, client, lf_server_get_port(realm.server)), ==,
	                LF_ONLINE_STATE_ONLINE);
	account = lf_online_client_get_account(client);

	/* server-player-joined: the greeting reaches the player */
	g_assert_true(run_until(&realm, flag_set, &greeted, 10.0));
	/* a mod's room object: the room opens for it (server-room-opened) */
	output = console(&realm, "place");
	g_assert_cmpuint(g_ascii_strtoull(output, NULL, 10), >, 0);
	g_clear_pointer(&output, g_free);
	g_assert_nonnull(lf_server_get_room(realm.server, "exterior:10,10"));
	g_assert_cmpuint(lf_server_room_get_object_count(lf_server_get_room(realm.server, "exterior:10,10")),
	                 ==, 1);
	output = console(&realm, "events");
	g_assert_cmpstr(output, ==, "1 exterior:10,10/exterior;");
	g_clear_pointer(&output, g_free);

	/* the chat filter: rewritten, blocked, untouched */
	line = lf_server_mods_filter_chat(realm_mods(&realm), account, "say", "darn it", &reason);
	g_assert_cmpstr(line, ==, "d**n it");
	g_assert_null(reason);
	g_clear_pointer(&line, g_free);
	line = lf_server_mods_filter_chat(realm_mods(&realm), account, "world", "buy gold here", &reason);
	g_assert_null(line);
	g_assert_cmpstr(reason, ==, "no adverts");

	/* a player's slash command, over the wire */
	memset(&answer, 0, sizeof(answer));
	g_signal_connect(client, "command-result", G_CALLBACK(on_command_result), &answer);
	send_command(&realm, client, &answer, "/roll 20");
	g_assert_true(answer.ok);
	g_assert_cmpstr(answer.text + strlen(account), ==, " rolls 20");
	/* the server-command fallback */
	send_command(&realm, client, &answer, "ping now");
	g_assert_true(answer.ok);
	g_assert_cmpstr(answer.text, ==, "pong now");
	/* unknown, and console-only commands are not a player's */
	send_command(&realm, client, &answer, "nonesuch");
	g_assert_false(answer.ok);
	g_assert_nonnull(strstr(answer.text, "unknown command"));
	send_command(&realm, client, &answer, "count");
	g_assert_false(answer.ok);
	/* a failing command reports its error; five in a row suspend the mod */
	for (i = 0; i < LF_SERVER_MODS_COMMAND_FAILURES - 1; i++) {
		send_command(&realm, client, &answer, "broken");
		g_assert_false(answer.ok);
		g_assert_nonnull(strstr(answer.text, "broken on purpose"));
	}
	send_command(&realm, client, &answer, "roll");
	g_assert_true(answer.ok);   /* a success resets the count */

	/* the console: built-ins and the mod's */
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), NULL, "count", &output, &error));
	g_assert_no_error(error);
	g_assert_true(g_str_has_prefix(output, "players: guest-"));
	g_clear_pointer(&output, g_free);
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), NULL, "mods", &output, &error));
	g_assert_nonnull(strstr(output, "social 1.0.0: loaded"));
	g_clear_pointer(&output, g_free);
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), NULL, "help", &output, &error));
	g_assert_nonnull(strstr(output, "count: who is online (social)"));
	g_clear_pointer(&output, g_free);
	g_assert_false(lf_server_mods_run_command(realm_mods(&realm), NULL, "roll", &output, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	for (i = 0; i < LF_SERVER_MODS_COMMAND_FAILURES; i++) {
		send_command(&realm, client, &answer, "broken");
		g_assert_false(answer.ok);
	}
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "social", NULL), ==,
	                LF_SERVER_MOD_STATE_SUSPENDED);
	send_command(&realm, client, &answer, "roll");
	g_assert_false(answer.ok);
	/* the filter went with it; the server goes on */
	line = lf_server_mods_filter_chat(realm_mods(&realm), account, "say", "darn", NULL);
	g_assert_cmpstr(line, ==, "darn");
	g_assert_true(lf_server_is_running(realm.server));
	g_free(answer.text);
	realm_teardown(&realm);
}

/* --- budgets and errors --- */

static const gchar busy_lua[] =
	"function busy() local n = 0 while true do n = n + 1 end end\n"
	"lf.server.tick('busy')\n"
	"function hi(a, b) return 'hi' end\n"
	"lf.server.command('busyhi', 'hi')\n";

static const gchar healthy_lua[] =
	"ticks = 0\n"
	"function step() ticks = ticks + 1 end\n"
	"lf.server.tick('step')\n"
	"function count(a, b) return tostring(ticks) end\n"
	"lf.server.console('ticks', 'count')\n";

static const gchar failing_lua[] =
	"function step() error('the tick broke') end\n"
	"lf.server.tick('step')\n";

static const gchar broken_lua[] = "this is not lua (\n";

typedef struct {
	GPtrArray *ids;
} Suspensions;

static void
on_suspended(
	LfServerMods *mods,
	const gchar  *id,
	const gchar  *reason,
	gpointer      user_data
){
	(void)mods;
	(void)reason;
	g_ptr_array_add(((Suspensions *)user_data)->ids, g_strdup(id));
}

static void
test_budget(void)
{
	static const gchar *const settings[] = {
		"mod-tick-budget", "1000", "mod-budget-strikes", "3", NULL
	};
	Realm realm;
	Suspensions suspensions;
	g_autofree gchar *output = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *reason;
	gint64 before;
	guint64 ticks;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "busy", "1.0.0", "  {}\n", busy_lua);
	write_mod(&realm, "healthy", "1.0.0", "  {}\n", healthy_lua);
	write_mod(&realm, "failing", "1.0.0", "  {}\n", failing_lua);
	write_mod(&realm, "broken", "1.0.0", "  {}\n", broken_lua);
	/* the broken entry point is reported, never fatal */
	realm_start(&realm, "busy,healthy,failing,broken", settings);
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "broken", &reason), ==,
	                LF_SERVER_MOD_STATE_FAILED);
	g_assert_nonnull(reason);
	suspensions.ids = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(realm_mods(&realm), "mod-suspended", G_CALLBACK(on_suspended), &suspensions);

	/* a second of ticks: the busy one is cut short every tick */
	before = g_get_monotonic_time();
	run_for(&realm, 1.0);
	/* the budget held: the busy loop never took a tick for itself */
	g_assert_cmpint(g_get_monotonic_time() - before, <, 5 * G_USEC_PER_SEC);
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "busy", &reason), ==,
	                LF_SERVER_MOD_STATE_SUSPENDED);
	g_assert_nonnull(strstr(reason, "over its budget"));
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "failing", &reason), ==,
	                LF_SERVER_MOD_STATE_SUSPENDED);
	g_assert_nonnull(strstr(reason, "the tick broke"));
	g_assert_cmpuint(suspensions.ids->len, ==, 2);
	/* the busy mod's command went with it */
	g_assert_false(lf_server_mods_run_command(realm_mods(&realm), "someone", "busyhi", NULL, &error));
	g_clear_error(&error);

	/* the server and the healthy mod go on */
	g_assert_true(lf_server_is_running(realm.server));
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "healthy", NULL), ==,
	                LF_SERVER_MOD_STATE_LOADED);
	g_assert_true(lf_server_mods_run_command(realm_mods(&realm), NULL, "ticks", &output, &error));
	g_assert_no_error(error);
	ticks = g_ascii_strtoull(output, NULL, 10);
	g_assert_cmpuint(ticks, >=, 10);
	g_assert_cmpuint(lf_server_mods_get_strikes(realm_mods(&realm), "healthy"), ==, 0);
	g_ptr_array_unref(suspensions.ids);
	realm_teardown(&realm);
}

/* --- state across restarts --- */

static const gchar counter_v1_lua[] =
	"local n = tonumber(lf.server.state_get() or '0')\n"
	"lf.server.state_set(tostring(n + 3))\n"
	"function show(a, b) return lf.server.state_get() end\n"
	"lf.server.console('show', 'show')\n";

static const gchar counter_v2_lua[] =
	"lf.server.state_version(2)\n"
	"function up(text) return 'count=' .. text end\n"
	"lf.server.state_step(1, 'up')\n"
	"function show(a, b) return lf.server.state_get() end\n"
	"lf.server.console('show', 'show')\n";

/* a mod that knows only version 1: the newer stored state is refused */
static const gchar counter_old_lua[] =
	"ok, err = pcall(lf.server.state_get)\n"
	"function show(a, b) return tostring(ok) .. ' ' .. tostring(err) end\n"
	"lf.server.console('show', 'show')\n"
	"function write(a, b) lf.server.state_set('clobbered') return 'written' end\n"
	"lf.server.console('write', 'write')\n";

static gchar *
console(
	Realm       *realm,
	const gchar *line
){
	g_autoptr(GError) error = NULL;
	gchar *output;

	output = NULL;
	if (!lf_server_mods_run_command(realm_mods(realm), NULL, line, &output, &error))
		return g_strdup_printf("error: %s", error->message);
	return output;
}

static void
test_state(void)
{
	Realm realm;
	g_autofree gchar *shown = NULL;
	g_autofree gchar *fixture = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) planted = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GBytes) backup = NULL;
	g_autoptr(GError) error = NULL;
	LfServerStore *store;

	if (!realm_prepare(&realm))
		return;

	/* --- version 1, twice: the state is kept across a restart --- */
	write_mod(&realm, "counter", "1.0.0", "  {}\n", counter_v1_lua);
	realm_start(&realm, "counter", NULL);
	shown = console(&realm, "show");
	g_assert_cmpstr(shown, ==, "3");
	realm_stop(&realm);
	realm_start(&realm, "counter", NULL);
	g_free(shown);
	shown = console(&realm, "show");
	g_assert_cmpstr(shown, ==, "6");
	realm_stop(&realm);

	/* --- version 2: converted by the mod's step, the old record kept --- */
	write_mod(&realm, "counter", "2.0.0", "  {}\n", counter_v2_lua);
	realm_start(&realm, "counter", NULL);
	g_free(shown);
	shown = console(&realm, "show");
	g_assert_cmpstr(shown, ==, "count=6");
	store = lf_server_get_store(realm.server);
	backup = lf_server_store_read_key(store, "librefall/mod/counter.state-v1", &error);
	g_assert_no_error(error);
	g_assert_nonnull(backup);
	realm_stop(&realm);

	/* --- a hand-written v1 record planted, converted on the next start --- */
	{
		g_autofree gchar *path = NULL;

		path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
		                        "mod-counter.gvariant", NULL);
		g_file_get_contents(path, &fixture, NULL, &error);
	}
	g_assert_no_error(error);
	planted = g_variant_parse(G_VARIANT_TYPE("(ua{sv}a{su})"), fixture, NULL, NULL, &error);
	g_assert_no_error(error);
	{
		g_autoptr(LfServerStore) direct = NULL;

		direct = lf_server_store_new(realm.store, &error);
		g_assert_no_error(error);
		g_clear_pointer(&stored, g_variant_unref);
		stored = lf_server_store_read_mod(direct, "counter", &error);
		g_assert_no_error(error);
		g_assert_true(lf_server_store_write_mod(direct, "counter", planted, NULL, 0,
		                                        &error));
		g_assert_no_error(error);
	}
	realm_start(&realm, "counter", NULL);
	g_free(shown);
	shown = console(&realm, "show");
	g_assert_cmpstr(shown, ==, "count=3");
	realm_stop(&realm);

	/* --- a mod older than its stored state: refused, never overwritten --- */
	write_mod(&realm, "counter", "1.0.0", "  {}\n", counter_old_lua);
	realm_start(&realm, "counter", NULL);
	g_free(shown);
	shown = console(&realm, "show");
	g_assert_true(g_str_has_prefix(shown, "false "));
	g_assert_nonnull(strstr(shown, "newer than the mod"));
	g_free(shown);
	shown = console(&realm, "write");
	g_assert_true(g_str_has_prefix(shown, "error: "));
	realm_stop(&realm);
	{
		g_autoptr(LfServerStore) direct = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) sections = NULL;

		direct = lf_server_store_new(realm.store, &error);
		g_clear_pointer(&stored, g_variant_unref);
		stored = lf_server_store_read_mod(direct, "counter", &error);
		g_assert_no_error(error);
		sections = g_variant_get_child_value(stored, 1);
		state = g_variant_lookup_value(sections, "state", NULL);
		g_assert_nonnull(state);
		g_assert_true(g_variant_lookup(state, "text", "s", &text));
		g_assert_cmpstr(text, ==, "count=3");
	}

	/* the store's own conversion refuses mod records (their steps are the mod's) */
	g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_MOD, planted, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	realm_teardown(&realm);
}

/* --- the protocol of the mod messages --- */

/* lf_online_validate() borrows the payload: a floating one is sunk here */
static gboolean
validate_sunk(
	guint      opcode,
	GVariant  *payload,
	GError   **error
){
	g_autoptr(GVariant) owned = NULL;

	owned = g_variant_ref_sink(payload);
	return lf_online_validate(opcode, owned, error);
}

static void
test_protocol(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	g_autofree gchar *min = NULL;

	g_assert_true(validate_sunk(LF_ONLINE_OPCODE_COMMAND, g_variant_new("(ts)", (guint64)1,
	                                 "roll 2d6"), &error));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_COMMAND, g_variant_new("(ts)", (guint64)1,
	                                  "Roll"), NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_COMMAND, g_variant_new("(ts)", (guint64)1,
	                                  "roll \x01"), NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_COMMAND, g_variant_new("(ts)", (guint64)0,
	                                  "roll"), NULL));
	g_assert_true(validate_sunk(LF_ONLINE_OPCODE_RULE,
	                                 g_variant_new_parsed("(uint64 2, 'formula-gold', {'value': <int64 3>})"),
	                                 &error));
	g_assert_no_error(error);
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_RULE,
	                                  g_variant_new_parsed("(uint64 2, 'formula-move-speed', @a{sv} {})"),
	                                  NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_RULE,
	                                  g_variant_new_parsed("(uint64 2, 'damage', @a{sv} {})"), NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_RULE,
	                                  g_variant_new_parsed("(uint64 2, 'formula-gold', {'Bad Key': <1>})"),
	                                  NULL));
	g_assert_true(validate_sunk(LF_ONLINE_OPCODE_MODS,
	                                 g_variant_new_parsed("([('a', '1', 'x', ['b >= 1.2'])], ['formula-gold'], [('roll', 'r')])"),
	                                 &error));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_MODS,
	                                  g_variant_new_parsed("([('a', '1', 'x', ['b >= x'])], @as [], @a(ss) [])"),
	                                  NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_RULE_RESULT,
	                                  g_variant_new_parsed("(uint64 1, true, <'text'>)"), NULL));
	g_assert_false(validate_sunk(LF_ONLINE_OPCODE_RULE_RESULT,
	                                  g_variant_new_parsed("(uint64 1, true, <nan>)"), NULL));
	g_assert_true(validate_sunk(LF_ONLINE_OPCODE_RULE_RESULT,
	                                 g_variant_new_parsed("(uint64 1, true, <2.5>)"), &error));

	g_assert_true(lf_online_mod_requirement_parse("helper >= 1.2.0", &id, &min));
	g_assert_cmpstr(id, ==, "helper");
	g_assert_cmpstr(min, ==, "1.2.0");
	g_assert_false(lf_online_mod_requirement_parse(">= 1", NULL, NULL));
	g_assert_cmpint(lf_online_mod_version_compare("1.10.0", "1.9"), >, 0);
	g_assert_cmpint(lf_online_mod_version_compare("1.2", "1.2.0"), ==, 0);
	g_assert_true(lf_online_rule_is_valid("formula-gold"));
	g_assert_false(lf_online_rule_is_valid("formula-move-speed"));
}

/* M19 integration: a server mod's data folder overlays the realm's big
 * content catalogue (its big-content.yaml), as a mod does the game's */
static void
test_big_content(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *file = NULL;
	LfContentCatalogue *catalogue;
	Realm realm;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "moth-realm", "1.0.0", "  {}\n", "x = 1\n");
	data = g_build_filename(realm.mods, "moth-realm", "data", NULL);
	g_assert_cmpint(g_mkdir_with_parents(data, 0700), ==, 0);
	file = g_build_filename(data, LF_BIG_CONTENT_OVERLAY_FILE, NULL);
	g_assert_true(g_file_set_contents(file,
		"version: 1\n"
		"sigil-sets:\n"
		"  - id: moth-veil\n"
		"    name: The Moth Veil\n"
		"    pieces:\n"
		"      - { id: moth-wing, name: Wing, slot: crown }\n"
		"      - { id: moth-dust, name: Dust, slot: band }\n"
		"    bonuses:\n"
		"      - { pieces: 2, effects: [ { kind: gold, amount: 10 } ] }\n"
		"shared-quests: { claim-cap: 6 }\n", -1, &error));
	g_assert_no_error(error);
	realm_start(&realm, "moth-realm", NULL);
	catalogue = lf_server_content_get_catalogue(lf_server_get_content(realm.server));
	g_assert_cmpuint(lf_content_catalogue_get_document_count(catalogue), ==, 2);
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(catalogue)->claim_cap, ==, 6);
	realm_teardown(&realm);
}

/* --- the gaps unit (U16.5): rules asked in the background, structured
 *     fields, hook handlers on a budget --- */

static gint
gold_of(gint level)
{
	LfHookEvent *event;

	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD);
	if (event == NULL)
		return -1;
	lf_hook_event_set_int(event, "level", level);
	return lf_formula_hooks_finish_int(event, 10);
}

static void
pump_client(
	LfOnlineClient *client,
	gdouble         seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		lf_online_client_iterate(client);
		g_usleep(1000);
	}
}

/* online.rule-timeout 0: no wait; the answer serves the same formula
 * next; nothing is asked in a realm-run room */
static void
test_rule_async(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autoptr(LfHookBus) game_bus = NULL;
	guint port;
	gint64 started;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "gold-rule", "1.0.0", "  {}\n", gold_lua);
	realm.config = realm_config(&realm, "gold-rule", NULL);
	realm.context = g_main_context_new();
	realm.thread = g_thread_new("test-realm", realm_thread, &realm);
	while (!g_atomic_int_get(&realm.ready))
		g_usleep(1000);
	port = lf_server_get_port(realm.server);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, port), ==, LF_ONLINE_STATE_ONLINE);
	game_bus = lf_hook_bus_new();
	lf_formula_hooks_install(game_bus);
	lf_online_client_set_rule_timeout(client, 0);
	g_assert_cmpuint(lf_online_client_bind_rules(client, game_bus), ==, 1);

	/* the first report does not wait: the game's own value */
	started = g_get_monotonic_time();
	g_assert_cmpint(gold_of(3), ==, 10);
	g_assert_cmpint(g_get_monotonic_time() - started, <, 50 * G_TIME_SPAN_MILLISECOND);
	/* the answer came in the background: the same fields get the realm's */
	pump_client(client, 0.5);
	g_assert_cmpint(gold_of(3), ==, 23);
	/* other fields: asked again, the game's own meanwhile */
	g_assert_cmpint(gold_of(4), ==, 10);
	pump_client(client, 0.5);
	g_assert_cmpint(gold_of(4), ==, 24);
	g_assert_cmpuint(lf_online_client_get_rule_timeouts(client), ==, 0);

	/* the blocking mode keeps an answer too: no second wait for the same fields */
	lf_online_client_set_rule_timeout(client, 250);
	g_assert_cmpint(gold_of(5), ==, 25);
	g_assert_cmpint(gold_of(5), ==, 25);

	/* a realm-run room: the realm decides its outcomes, nothing is asked */
	g_object_set_data(G_OBJECT(client), "lf-online-realm-room", GINT_TO_POINTER(TRUE));
	g_assert_cmpint(gold_of(3), ==, 10);
	g_object_set_data(G_OBJECT(client), "lf-online-realm-room", NULL);
	g_assert_cmpint(gold_of(3), ==, 23);

	lf_online_client_disconnect(client);
	lf_formula_hooks_uninstall(game_bus);
	g_atomic_int_set(&realm.stop, 1);
	g_thread_join(realm.thread);
	realm.thread = NULL;
	g_main_context_unref(realm.context);
	realm_teardown(&realm);
}

static const gchar facts_lua[] =
	"function by_attacker(ev) ev:set('value', ev:get('attacker-level') * 100 + #ev:get('attacker-name')) end\n"
	"lf.on('formula-gold', 'by_attacker')\n";

static const gchar slow_rule_lua[] =
	"function slow(ev) local t = os.clock() while os.clock() - t < 0.01 do end ev:set('value', 1) end\n"
	"lf.on('formula-gold', 'slow')\n";

/* a structured field reaches the realm's rule flattened; the wire checks it */
static void
test_rule_facts(void)
{
	Realm realm;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GVariant) fields = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) frame = NULL;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "facts", "1.0.0", "  {}\n", facts_lua);
	realm_start(&realm, "facts", NULL);
	/* the fields are (transfer none): sunk and dropped here */
	fields = g_variant_ref_sink(g_variant_new_parsed("{'value': <int64 10>, 'attacker': <{'level': <int64 7>, "
	                                                 "'name': <'Rat'>}>}"));
	g_assert_true(lf_server_mods_evaluate_rule(realm_mods(&realm), "formula-gold", fields, &value, &error));
	g_assert_no_error(error);
	g_assert_cmpint(g_variant_get_int64(value), ==, 703);

	/* on the wire: facts of scalars pass, deeper or odd ones do not */
	frame = lf_online_encode(LF_ONLINE_OPCODE_RULE, 1,
	                         g_variant_new_parsed("(uint64 1, 'formula-gold', {'value': <int64 1>, "
	                                              "'attacker': <{'level': <int64 7>}>})"), &error);
	g_assert_no_error(error);
	g_assert_nonnull(frame);
	g_clear_pointer(&frame, g_bytes_unref);
	frame = lf_online_encode(LF_ONLINE_OPCODE_RULE, 1,
	                         g_variant_new_parsed("(uint64 1, 'formula-gold', {'value': <int64 1>, "
	                                              "'attacker': <{'inner': <{'level': <int64 7>}>}>})"), &error);
	g_assert_null(frame);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_RULE, 1,
	                         g_variant_new_parsed("(uint64 1, 'formula-gold', {'value': <int64 1>, "
	                                              "'attacker': <{'Bad Key': <int64 7>}>})"), &error);
	g_assert_null(frame);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	realm_teardown(&realm);
}

/* a mod's hook handler over the budget: strikes, then the mod is suspended */
static void
test_hook_budget(void)
{
	static const gchar *const settings[] = {
		"mod-tick-budget", "1000", "mod-budget-strikes", "2", NULL
	};
	Realm realm;
	const gchar *reason;
	guint i;

	if (!realm_prepare(&realm))
		return;
	write_mod(&realm, "slow-rule", "1.0.0", "  {}\n", slow_rule_lua);
	write_mod(&realm, "facts", "1.0.0", "  {}\n", facts_lua);
	realm_start(&realm, "slow-rule,facts", settings);
	for (i = 0; i < 2; i++) {
		g_autoptr(GVariant) value = NULL;
		g_autoptr(GVariant) fields = NULL;

		fields = g_variant_ref_sink(g_variant_new_parsed("{'value': <int64 10>, 'attacker': "
		                                                 "<{'level': <int64 1>, 'name': <'Rat'>}>}"));
		lf_server_mods_evaluate_rule(realm_mods(&realm), "formula-gold", fields, &value, NULL);
	}
	g_assert_cmpuint(lf_server_mods_get_hook_overruns(realm_mods(&realm)), >=, 2);
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "slow-rule", &reason), ==,
	                LF_SERVER_MOD_STATE_SUSPENDED);
	g_assert_nonnull(strstr(reason, "handler ran over the budget"));
	/* the quick mod stays */
	g_assert_cmpint(lf_server_mods_get_state(realm_mods(&realm), "facts", NULL), ==,
	                LF_SERVER_MOD_STATE_LOADED);
	realm_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated data dirs hold no GSettings schemas: GIO's desktop
	 * proxy resolver would abort; a test realm needs no proxy */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/server-mods/protocol", test_protocol);
	g_test_add_func("/server-mods/client-side", test_client_side);
	g_test_add_func("/server-mods/manifest", test_manifest);
	g_test_add_func("/server-mods/example", test_example_mod);
	g_test_add_func("/server-mods/rule", test_rule);
	g_test_add_func("/server-mods/chat-and-commands", test_chat_and_commands);
	g_test_add_func("/server-mods/budget", test_budget);
	g_test_add_func("/server-mods/rule-async", test_rule_async);
	g_test_add_func("/server-mods/rule-facts", test_rule_facts);
	g_test_add_func("/server-mods/hook-budget", test_hook_budget);
	g_test_add_func("/server-mods/state", test_state);
	g_test_add_func("/server-mods/big-content", test_big_content);
	return g_test_run();
}
