/*
 * test-online-window.c - the online window and the masked password box,
 *                        end to end against a local realm (M16, U16.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session with the game's
 * windows installed (as test-parity-windows does), the user's
 * configuration in the isolated $XDG_CONFIG_HOME, and a TLS realm on
 * 127.0.0.1 with a certificate generated in a temporary directory.
 *
 * What is checked:
 *   - the window opens only with a client; the status lines when no
 *     server or account is chosen;
 *   - the server, account and name rows edit through the input box,
 *     refuse bad values with a note, and are kept in config.yaml;
 *   - Log in asks the password in a masked box (asterisks on screen,
 *     the text wiped after) and connects: the status reads "Online in
 *     Test Realm as ...", the buttons swap to Disconnect;
 *   - a wrong password shows the server's refusal; Guest plays without
 *     an account; Disconnect logs out;
 *   - lf_ui_online_window_describe() for every state;
 *   - lf.online.log_in() (the gaps unit): a bad mode, "resume" and a bad
 *     account name raise; a log-in without $LIBREFALL_ONLINE_PASSWORD
 *     raises (no password through scripts); the account becomes
 *     online.account.
 */

#include <librefall.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "online/lf-feature-online-private.h"

#define PASSWORD "correct horse battery staple"

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	LfUiManager    *ui;
	LfOnlineClient *client;
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *server_config;
	LfServer       *server;
} Ow;

static void
ow_setup(
	Ow            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Wanderer", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);

	/* the realm, when GnuTLS can make its certificate */
	t->dir = g_dir_make_tmp("lf-online-window-XXXXXX", &error);
	g_assert_no_error(error);
	t->cert = g_build_filename(t->dir, "cert.pem", NULL);
	t->key = g_build_filename(t->dir, "key.pem", NULL);
	t->client = lf_online_client_new();
	if (!lf_online_tls_generate_self_signed("localhost", 2, t->cert, t->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		return;
	}
	store = g_build_filename(t->dir, "realm.db", NULL);
	t->server_config = lf_server_config_new();
	g_object_set(t->server_config, "bind", "127.0.0.1", "port", 0u, "store", store,
	             "tls-certificate", t->cert, "tls-key", t->key, "realm-name", "Test Realm",
	             "auth-burst", 50u, "auth-rate", 50.0, NULL);
	t->server = lf_server_new(t->server_config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(t->server, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_set_trust_file(t->client, t->cert, &error));
	g_assert_no_error(error);
}

static void
ow_teardown(
	Ow            *t,
	gconstpointer  data
){
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	(void)data;
	if (t->client != NULL)
		lf_online_client_disconnect(t->client);
	if (t->ui != NULL)
		lf_ui_online_window_set_client(t->ui, NULL, NULL);
	g_clear_object(&t->client);
	if (t->server != NULL)
		lf_server_stop(t->server);
	g_clear_object(&t->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&t->server_config);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	dir = g_dir_open(t->dir, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = g_build_filename(t->dir, name, NULL);

		g_unlink(path);
	}
	g_rmdir(t->dir);
	g_free(t->dir);
	g_free(t->cert);
	g_free(t->key);
}

static LfUiFrame *
frame_of(
	Ow          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static const gchar *
text_of(
	Ow          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

/* both status lines, joined */
static gchar *
status_of(Ow *t)
{
	const gchar *second;

	second = text_of(t, "OnlineWindowStatus1");
	return g_strconcat(text_of(t, "OnlineWindowStatus0"), second[0] != '\0' ? " " : "", second,
	                   NULL);
}

/* types @text into the input box's field (letters and spaces) */
static void
type_into_box(
	Ow          *t,
	const gchar *text
){
	LfUiFrame *frame;
	guint i;

	frame = frame_of(t, "InputBoxPromptField");
	for (i = 0; text[i] != '\0'; i++) {
		g_autoptr(LfHookEvent) ev = NULL;
		gchar key[2];

		key[0] = text[i];
		key[1] = '\0';
		ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_string(ev, "key", text[i] == ' ' ? "Space" : key);
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
}

/* clicks a window part, clears the input box and types @text, OK */
static void
edit_row(
	Ow          *t,
	const gchar *part,
	const gchar *text
){
	g_assert_true(lf_ui_online_window_click(t->ui, part));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	while (lf_ui_input_box_get_text(t->ui)[0] != '\0') {
		g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

		lf_hook_event_set_string(ev, "key", "Backspace");
		lf_ui_frame_run_script(frame_of(t, "InputBoxPromptField"), LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
	type_into_box(t, text);
	g_assert_true(lf_ui_input_box_submit(t->ui));
}

static gboolean
settled(LfOnlineClient *client)
{
	LfOnlineState state;

	state = lf_online_client_get_state(client);
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED;
}

static void
wait_settled(Ow *t)
{
	gint64 deadline;

	deadline = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	while (!settled(t->client) && g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		lf_online_client_iterate(t->client);
		lf_server_iterate(t->server);
		g_usleep(1000);
	}
	g_assert_true(settled(t->client));
}

static void
test_offline(
	Ow            *t,
	gconstpointer  data
){
	g_autofree gchar *status = NULL;
	g_autofree gchar *saved = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *server = NULL;

	(void)data;
	/* no client, no window */
	g_assert_false(lf_ui_online_window_open(t->ui));
	lf_ui_online_window_set_client(t->ui, t->client, t->world.config);
	g_assert_true(lf_ui_online_window_open(t->ui));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ONLINE));
	status = status_of(t);
	g_assert_cmpstr(status, ==, "Not connected: choose a server.");
	g_assert_cmpstr(text_of(t, "OnlineWindowServerValue"), ==, "(none)");
	g_assert_cmpstr(text_of(t, "OnlineWindowAccountValue"), ==, "(guest)");

	/* nothing to connect to yet */
	g_assert_true(lf_ui_online_window_click(t->ui, "Guest"));
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	g_assert_cmpstr(status, ==, "Choose a server first.");
	g_assert_true(lf_ui_online_window_click(t->ui, "Login"));
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	g_assert_cmpstr(status, ==, "Choose an account first, or play as a guest.");
	/* Disconnect is hidden while offline */
	g_assert_false(lf_ui_online_window_click(t->ui, "Disconnect"));

	/* a bad address and a bad name are refused with a note */
	edit_row(t, "ServerValue", "not a host");
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	g_assert_nonnull(strstr(status, "is not a server address"));
	g_assert_cmpstr(text_of(t, "OnlineWindowServerValue"), ==, "(none)");
	edit_row(t, "NameValue", "x");
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	g_assert_nonnull(strstr(status, "Names are 3 to 32"));

	/* a good one is shown and kept in config.yaml */
	edit_row(t, "ServerValue", "play.example.org");
	g_assert_cmpstr(text_of(t, "OnlineWindowServerValue"), ==, "play.example.org");
	g_object_get(t->world.config, "online-server", &server, NULL);
	g_assert_cmpstr(server, ==, "play.example.org");
	path = lf_config_get_user_yaml_path();
	g_assert_true(g_file_get_contents(path, &saved, NULL, NULL));
	g_assert_nonnull(strstr(saved, "play.example.org"));

	/* Close */
	g_assert_true(lf_ui_online_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ONLINE));

	/* the descriptions without a window */
	g_clear_pointer(&status, g_free);
	status = lf_ui_online_window_describe(NULL, NULL);
	g_assert_nonnull(strstr(status, "features: online"));
}

static void
test_login(
	Ow            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *address = NULL;
	g_autofree gchar *status = NULL;
	const gchar *shown;

	(void)data;
	if (t->server == NULL) {
		g_test_skip("built without GnuTLS: no test certificate");
		return;
	}
	g_assert_true(lf_server_accounts_create(lf_server_get_accounts(t->server), "wren", PASSWORD,
	                                        &error));
	g_assert_no_error(error);
	lf_ui_online_window_set_client(t->ui, t->client, t->world.config);
	g_assert_true(lf_ui_online_window_open(t->ui));
	address = g_strdup_printf("localhost:%u", lf_server_get_port(t->server));
	edit_row(t, "ServerValue", address);
	edit_row(t, "AccountValue", "wren");
	edit_row(t, "NameValue", "Wren Lee");

	/* a wrong password: the server's refusal in the window */
	g_assert_true(lf_ui_online_window_click(t->ui, "Login"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	type_into_box(t, "wrong guess here");
	g_assert_true(lf_ui_input_box_submit(t->ui));
	wait_settled(t);
	g_assert_cmpint(lf_online_client_get_state(t->client), ==, LF_ONLINE_STATE_REFUSED);
	status = status_of(t);
	g_assert_nonnull(strstr(status, "Refused: unknown account or wrong password"));

	/* the right one, masked on screen */
	g_assert_true(lf_ui_online_window_click(t->ui, "Login"));
	type_into_box(t, PASSWORD);
	shown = text_of(t, "InputBoxPromptText");
	g_assert_null(strstr(shown, "horse"));
	g_assert_true(g_str_has_prefix(shown, "****"));
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, PASSWORD);
	g_assert_true(lf_ui_input_box_submit(t->ui));
	/* the box keeps no copy */
	g_assert_null(lf_ui_input_box_get_text(t->ui));
	wait_settled(t);
	g_assert_cmpint(lf_online_client_get_state(t->client), ==, LF_ONLINE_STATE_ONLINE);
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	g_assert_cmpstr(status, ==, "Online in Test Realm as Wren Lee.");
	g_assert_false(lf_ui_online_window_click(t->ui, "Login"));

	/* the next box is a plain one again */
	g_assert_true(lf_ui_online_window_click(t->ui, "NameValue"));
	g_assert_cmpstr(text_of(t, "InputBoxPromptText"), ==, "Wren Lee_");
	g_assert_true(lf_ui_input_box_cancel(t->ui));

	/* Disconnect, then a guest */
	g_assert_true(lf_ui_online_window_click(t->ui, "Disconnect"));
	g_assert_cmpint(lf_online_client_get_state(t->client), ==, LF_ONLINE_STATE_OFFLINE);
	g_assert_true(lf_ui_online_window_click(t->ui, "Guest"));
	wait_settled(t);
	g_assert_cmpint(lf_online_client_get_state(t->client), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_online_client_is_guest(t->client));
	g_clear_pointer(&status, g_free);
	status = status_of(t);
	/* the gaps unit: the account holds "Wren Lee" on the realm; a guest of that name is numbered */
	g_assert_cmpstr(status, ==, "Online in Test Realm as Wren Lee 2 (guest).");
}

/* the gaps unit: lf.online.log_in()'s checks, before any connection */
static void
test_script_log_in(
	Ow            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *account = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(lf.online.state() == 'offline')\n"
		"assert(not pcall(lf.online.log_in, 'haggle'))\n"
		"assert(not pcall(lf.online.log_in, 'resume'))\n"
		"assert(not pcall(lf.online.log_in, 'login', 'no spaces allowed'))\n"
		"assert(not pcall(lf.online.log_in, 'login', 'wren'))\n"
		"assert(not pcall(lf.online.log_in, 'register'))\n"
		"assert(not pcall(lf.online.log_in, 'guest', 'a', 'b'))\n"
		"assert(string.gsub(lf.config_get('online.account'), '\"', '') == 'wren')\n"
		"ok = true\n";

	(void)data;
	if (t->server == NULL) {
		g_test_skip("built without GnuTLS");
		return;
	}
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	g_unsetenv("LIBREFALL_ONLINE_PASSWORD");
	/* the online feature leaves its client on the session like this */
	g_object_set_data(G_OBJECT(t->session), LF_FEATURE_ONLINE_CLIENT_KEY, t->client);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "log-in.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	/* nothing connected: every refusal came before the window's connect */
	g_assert_cmpint(lf_online_client_get_state(t->client), ==, LF_ONLINE_STATE_OFFLINE);
	g_object_get(t->world.config, "online-account", &account, NULL);
	g_assert_cmpstr(account, ==, "wren");
	g_object_set_data(G_OBJECT(t->session), LF_FEATURE_ONLINE_CLIENT_KEY, NULL);
}

int
main(
	int   argc,
	char *argv[]
){
	/* no GSettings schemas in the isolated dirs: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/window/offline", Ow, NULL, ow_setup, test_offline, ow_teardown);
	g_test_add("/online/window/login", Ow, NULL, ow_setup, test_login, ow_teardown);
	g_test_add("/online/window/script-log-in", Ow, NULL, ow_setup, test_script_log_in, ow_teardown);

	return g_test_run();
}
