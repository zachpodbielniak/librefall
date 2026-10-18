/*
 * test-online-server.c - a local test realm: librefall-server's LfServer
 *                        and LfOnlineClient over TLS on localhost
 *                        (M16, U16.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every test generates its own self-signed certificate for
 * "localhost" in a temporary directory, runs a server on 127.0.0.1 with
 * a free port and a store file in the same directory, and connects
 * clients that trust only that certificate.  Server and clients share
 * the test's main context (the client's TLS handshake runs on a worker
 * thread), so everything is in one process.
 *
 * What is checked:
 *   - guests, registration, login, wrong passwords, existing accounts,
 *     resuming with a token (rotated), logout ending the token;
 *   - the version notice for an older client and another protocol;
 *   - an untrusted certificate fails the connection;
 *   - rooms: one per space key, opened and closed as players come and
 *     go, a full room;
 *   - replication: a moving player and a room's door seen by another
 *     player, interpolated; removals;
 *   - prediction: inputs over max-speed are clamped by the server and the
 *     client's prediction reconciles to the authoritative position;
 *   - rate limits: the log-in gate per address, a message flood, a
 *     malformed message;
 *   - token expiry through the account service's clock;
 *   - the profile saved at logout and read at the next login.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define PASSWORD "correct horse battery staple"

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;   /* LfOnlineClient* */
} Realm;

typedef gboolean (*Condition) (gpointer data);

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

/* runs the realm until @condition holds; FALSE after @seconds */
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

/* runs the realm for @seconds */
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

/* sets up the realm; FALSE (and the test skipped) without GnuTLS */
static gboolean
realm_setup(
	Realm       *realm,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;
	guint i;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-online-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}

	store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", store,
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "Test Realm", "motd", "Welcome, tester", "auth-burst", 50u,
	             "auth-rate", 50.0, NULL);
	for (i = 0; settings != NULL && settings[i] != NULL; i += 2) {
		lf_server_config_set_from_string(realm->config, settings[i], settings[i + 1], &error);
		g_assert_no_error(error);
	}
	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_server_get_port(realm->server), >, 0);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->clients != NULL) {
		guint i;

		for (i = 0; i < realm->clients->len; i++)
			lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
		g_ptr_array_unref(realm->clients);
	}
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_object_unref(realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->config);
	if (realm->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm->dir);
	}
	g_free(realm->dir);
	g_free(realm->cert);
	g_free(realm->key);
}

/* a client that trusts the realm's certificate */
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

/* connects and waits for the answer */
static LfOnlineState
realm_connect(
	Realm          *realm,
	LfOnlineClient *client,
	LfOnlineMode    mode,
	const gchar    *account,
	const gchar    *secret,
	const gchar    *display
){
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       mode, account, secret, display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	return lf_online_client_get_state(client);
}

static LfOnlineClient *
realm_guest(
	Realm       *realm,
	const gchar *display
){
	LfOnlineClient *client;

	client = realm_client(realm);
	g_assert_cmpint(realm_connect(realm, client, LF_ONLINE_MODE_GUEST, "", "", display), ==,
	                LF_ONLINE_STATE_ONLINE);
	return client;
}

typedef struct {
	Realm *realm;
	guint  count;
} PlayerCount;

static gboolean
player_count_is(gpointer data)
{
	PlayerCount *wanted;

	wanted = (PlayerCount *)data;
	return lf_server_get_player_count(wanted->realm->server) == wanted->count;
}

static void
wait_players(
	Realm *realm,
	guint  count
){
	PlayerCount wanted;

	wanted.realm = realm;
	wanted.count = count;
	g_assert_true(run_until(realm, player_count_is, &wanted, 10.0));
}

/* --- logins --- */

static void
test_guest(void)
{
	Realm realm;
	LfOnlineClient *client;

	if (!realm_setup(&realm, NULL))
		return;
	client = realm_guest(&realm, "Wandering Guest");
	g_assert_true(g_str_has_prefix(lf_online_client_get_account(client), "guest-"));
	g_assert_cmpstr(lf_online_client_get_display_name(client), ==, "Wandering Guest");
	g_assert_true(lf_online_client_is_guest(client));
	g_assert_cmpstr(lf_online_client_get_realm_name(client), ==, "Test Realm");
	g_assert_cmpstr(lf_online_client_get_motd(client), ==, "Welcome, tester");
	g_assert_cmpstr(lf_online_client_get_server_version(client), ==, LF_VERSION_STRING);
	g_assert_cmpuint(lf_online_client_get_entity_id(client), >, 0);
	g_assert_true(g_str_has_prefix(lf_online_client_get_token(client), "g."));
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 1);
	g_assert_cmpuint(lf_server_accounts_get_guest_count(lf_server_get_accounts(realm.server)), ==, 1);

	/* a bad display name falls back to a generated one */
	client = realm_guest(&realm, "<script>");
	g_assert_true(g_str_has_prefix(lf_online_client_get_display_name(client), "Guest "));
	g_assert_true(lf_online_display_name_is_valid(lf_online_client_get_display_name(client)));
	wait_players(&realm, 2);
	realm_teardown(&realm);
}

static void
test_guests_closed(void)
{
	static const gchar *const settings[] = { "allow-guests", "false", NULL };
	Realm realm;
	LfOnlineClient *client;
	const gchar *message;

	if (!realm_setup(&realm, settings))
		return;
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_GUEST, "", "", NULL), ==,
	                LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, &message), ==,
	                LF_ONLINE_REFUSAL_GUESTS_CLOSED);
	g_assert_nonnull(message);
	realm_teardown(&realm);
}

static void
test_accounts(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autofree gchar *token = NULL;
	g_autofree gchar *rotated = NULL;

	if (!realm_setup(&realm, NULL))
		return;

	/* register, which logs in */
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_REGISTER, "wren", PASSWORD,
	                              "Wren"), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_cmpstr(lf_online_client_get_account(client), ==, "wren");
	g_assert_cmpstr(lf_online_client_get_display_name(client), ==, "Wren");
	g_assert_false(lf_online_client_is_guest(client));
	g_assert_cmpint(lf_online_client_get_token_expires(client), >, g_get_real_time() / G_USEC_PER_SEC);
	token = g_strdup(lf_online_client_get_token(client));

	/* one seat per account */
	{
		LfOnlineClient *twin;

		twin = realm_client(&realm);
		g_assert_cmpint(realm_connect(&realm, twin, LF_ONLINE_MODE_LOGIN, "wren", PASSWORD, NULL),
		                ==, LF_ONLINE_STATE_REFUSED);
		g_assert_cmpint(lf_online_client_get_refusal(twin, NULL), ==,
		                LF_ONLINE_REFUSAL_ALREADY_ONLINE);
	}

	/* the connection drops without a goodbye: the token resumes, rotated */
	g_ptr_array_remove(realm.clients, client);
	wait_players(&realm, 0);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_RESUME, "", token, NULL), ==,
	                LF_ONLINE_STATE_ONLINE);
	g_assert_cmpstr(lf_online_client_get_account(client), ==, "wren");
	/* the stored display name wins over the account id */
	g_assert_cmpstr(lf_online_client_get_display_name(client), ==, "Wren");
	rotated = g_strdup(lf_online_client_get_token(client));
	g_assert_cmpstr(rotated, !=, token);

	/* a goodbye ends the session token */
	lf_online_client_disconnect(client);
	wait_players(&realm, 0);
	run_for(&realm, 0.3);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_RESUME, "", rotated, NULL), ==,
	                LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==,
	                LF_ONLINE_REFUSAL_TOKEN_EXPIRED);

	/* wrong password, existing account, a reserved name */
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_LOGIN, "wren",
	                              "not the right password", NULL), ==, LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==,
	                LF_ONLINE_REFUSAL_BAD_CREDENTIALS);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_REGISTER, "wren", PASSWORD,
	                              NULL), ==, LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==,
	                LF_ONLINE_REFUSAL_ACCOUNT_EXISTS);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_REGISTER, "guest-abc", PASSWORD,
	                              NULL), ==, LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==,
	                LF_ONLINE_REFUSAL_INVALID_NAME);

	/* and the right one */
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_LOGIN, "wren", PASSWORD, NULL),
	                ==, LF_ONLINE_STATE_ONLINE);
	realm_teardown(&realm);
}

static void
test_registration_closed(void)
{
	static const gchar *const settings[] = { "allow-registration", "false", NULL };
	Realm realm;
	LfOnlineClient *client;
	g_autoptr(GError) error = NULL;

	if (!realm_setup(&realm, settings))
		return;
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_REGISTER, "wren", PASSWORD,
	                              NULL), ==, LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==,
	                LF_ONLINE_REFUSAL_REGISTRATION_CLOSED);

	/* the administrator still can */
	g_assert_true(lf_server_accounts_create(lf_server_get_accounts(realm.server), "wren", PASSWORD,
	                                        &error));
	g_assert_no_error(error);
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_LOGIN, "wren", PASSWORD, NULL),
	                ==, LF_ONLINE_STATE_ONLINE);
	realm_teardown(&realm);
}

/* --- the version notice --- */

static void
test_version_mismatch(void)
{
	Realm realm;
	LfOnlineClient *client;
	const gchar *message;

	if (!realm_setup(&realm, NULL))
		return;

	client = realm_client(&realm);
	lf_online_client_set_version(client, "0.0.1", LF_ONLINE_PROTOCOL_VERSION);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_GUEST, "", "", NULL), ==,
	                LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, &message), ==, LF_ONLINE_REFUSAL_VERSION);
	g_assert_nonnull(strstr(message, "0.0.1"));
	g_assert_nonnull(strstr(message, LF_VERSION_STRING));
	g_assert_nonnull(strstr(message, "update librefall"));
	g_assert_cmpstr(lf_online_client_get_server_version(client), ==, LF_VERSION_STRING);

	client = realm_client(&realm);
	lf_online_client_set_version(client, LF_VERSION_STRING, LF_ONLINE_PROTOCOL_VERSION + 1);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_GUEST, "", "", NULL), ==,
	                LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, &message), ==, LF_ONLINE_REFUSAL_VERSION);
	g_assert_nonnull(strstr(message, "ask its administrator"));
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 0);
	realm_teardown(&realm);
}

static void
test_untrusted(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autofree gchar *other_cert = NULL;
	g_autofree gchar *other_key = NULL;
	g_autoptr(GError) error = NULL;

	if (!realm_setup(&realm, NULL))
		return;

	/* a client trusting another certificate never gets in */
	other_cert = g_build_filename(realm.dir, "other-cert.pem", NULL);
	other_key = g_build_filename(realm.dir, "other-key.pem", NULL);
	g_assert_true(lf_online_tls_generate_self_signed("localhost", 2, other_cert, other_key, &error));
	g_assert_no_error(error);
	client = lf_online_client_new();
	g_ptr_array_add(realm.clients, client);
	g_assert_true(lf_online_client_set_trust_file(client, other_cert, &error));
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_GUEST, "", "", NULL), ==,
	                LF_ONLINE_STATE_FAILED);
	g_assert_cmpuint(lf_server_get_player_count(realm.server), ==, 0);

	/* generating over existing files is refused */
	g_assert_false(lf_online_tls_generate_self_signed("localhost", 2, other_cert, other_key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	realm_teardown(&realm);
}

/* --- rooms --- */

static void
test_rooms(void)
{
	static const gchar *const settings[] = { "room-capacity", "2", NULL };
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	LfServerRoom *room;

	if (!realm_setup(&realm, settings))
		return;
	a = realm_guest(&realm, "Alpha");
	b = realm_guest(&realm, "Bravo");
	c = realm_guest(&realm, "Charlie");

	g_assert_true(lf_online_client_enter(a, "exterior:100,200", 10.0, 0.0, 10.0, 0.0));
	g_assert_true(lf_online_client_enter(b, "dungeon:101,200", 0.0, 0.0, 0.0, 0.0));
	g_assert_false(lf_online_client_enter(b, "dungeon:9999,1", 0.0, 0.0, 0.0, 0.0));
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_get_room_count(realm.server), ==, 2);
	room = lf_server_get_room(realm.server, "dungeon:101,200");
	g_assert_nonnull(room);
	g_assert_cmpint(lf_server_room_get_kind(room), ==, LF_ONLINE_SPACE_DUNGEON);
	g_assert_cmpuint(lf_server_room_get_player_count(room), ==, 1);

	/* Bravo walks out of the dungeon: the dungeon's room closes */
	g_assert_true(lf_online_client_enter(b, "exterior:100,200", 12.0, 0.0, 10.0, 0.0));
	run_for(&realm, 0.3);
	g_assert_null(lf_server_get_room(realm.server, "dungeon:101,200"));
	room = lf_server_get_room(realm.server, "exterior:100,200");
	g_assert_nonnull(room);
	g_assert_cmpuint(lf_server_room_get_player_count(room), ==, 2);
	g_assert_cmpstr(lf_server_get_player_room(realm.server, lf_online_client_get_account(b)), ==,
	                "exterior:100,200");

	/* a full room: Charlie stays out of it */
	g_assert_true(lf_online_client_enter(c, "exterior:100,200", 0.0, 0.0, 0.0, 0.0));
	run_for(&realm, 0.3);
	g_assert_cmpuint(lf_server_room_get_player_count(room), ==, 2);
	g_assert_null(lf_server_get_player_room(realm.server, lf_online_client_get_account(c)));

	/* leaving the realm leaves the room */
	lf_online_client_disconnect(a);
	wait_players(&realm, 2);
	g_assert_cmpuint(lf_server_room_get_player_count(room), ==, 1);
	realm_teardown(&realm);
}

/* --- replication --- */

typedef struct {
	LfOnlineClient *viewer;
	guint64         entity;
	gdouble         target[3];
	guint32         flags;
	gboolean        gone;
} Sees;

static gboolean
sees_entity_at(gpointer data)
{
	Sees *sees;
	gdouble p[3];

	sees = (Sees *)data;
	if (!lf_online_client_get_entity(sees->viewer, sees->entity, NULL, NULL, p, NULL, NULL))
		return FALSE;
	return fabs(p[0] - sees->target[0]) < 0.01 && fabs(p[1] - sees->target[1]) < 0.01 &&
	       fabs(p[2] - sees->target[2]) < 0.01;
}

static gboolean
sees_flags(gpointer data)
{
	Sees *sees;
	guint32 flags;

	sees = (Sees *)data;
	return lf_online_client_get_entity(sees->viewer, sees->entity, NULL, NULL, NULL, NULL, &flags) &&
	       flags == sees->flags;
}

static gboolean
sees_gone(gpointer data)
{
	Sees *sees;
	g_autoptr(GArray) ids = NULL;
	guint i;

	sees = (Sees *)data;
	ids = lf_online_client_list_entities(sees->viewer);
	for (i = 0; i < ids->len; i++) {
		if (g_array_index(ids, guint64, i) == sees->entity)
			return FALSE;
	}
	return !lf_online_client_get_entity(sees->viewer, sees->entity, NULL, NULL, NULL, NULL, NULL);
}

static void
test_replication(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfServerRoom *room;
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autofree gchar *name = NULL;
	Sees sees;
	LfOnlineEntityKind kind;
	gdouble position[3];
	guint64 door;
	gint step;

	if (!realm_setup(&realm, NULL))
		return;
	a = realm_guest(&realm, "Alpha");
	b = realm_guest(&realm, "Bravo");
	g_assert_true(lf_online_client_enter(a, "exterior:100,200", 10.0, 1.0, 10.0, 0.0));
	g_assert_true(lf_online_client_enter(b, "exterior:100,200", 20.0, 1.0, 10.0, 180.0));

	/* Bravo sees Alpha arrive */
	sees.viewer = b;
	sees.entity = lf_online_client_get_entity_id(a);
	sees.target[0] = 10.0;
	sees.target[1] = 1.0;
	sees.target[2] = 10.0;
	g_assert_true(run_until(&realm, sees_entity_at, &sees, 5.0));
	g_assert_true(lf_online_client_get_entity(b, sees.entity, &kind, &name, NULL, NULL, NULL));
	g_assert_cmpint(kind, ==, LF_ONLINE_ENTITY_PLAYER);
	g_assert_cmpstr(name, ==, "Alpha");
	ids = lf_online_client_list_entities(b);
	g_assert_cmpuint(ids->len, ==, 1);
	g_assert_cmpuint(g_array_index(ids, guint64, 0), ==, sees.entity);

	/* Alpha walks east at 4 units per second for a second */
	for (step = 1; step <= 20; step++) {
		lf_online_client_update_position(a, 10.0 + 0.2 * step, 1.0, 10.0, 90.0);
		run_for(&realm, 0.05);
	}
	sees.target[0] = 14.0;
	g_assert_true(run_until(&realm, sees_entity_at, &sees, 5.0));
	g_assert_true(lf_server_get_player_position(realm.server, lf_online_client_get_account(a),
	                                            position));
	g_assert_cmpfloat_with_epsilon(position[0], 14.0, 0.01);

	/* a door the room publishes, opened, then gone */
	room = lf_server_get_room(realm.server, "exterior:100,200");
	g_assert_nonnull(room);
	door = lf_server_room_publish(room, 77, LF_ONLINE_ENTITY_DOOR, "Tavern door", 18.0, 1.0, 12.0,
	                              0.0, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(door, >, 0);
	g_assert_cmpuint(lf_server_room_publish(room, 1, LF_ONLINE_ENTITY_PLAYER, "fake", 0.0, 0.0,
	                                        0.0, 0.0, 0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	sees.entity = door;
	sees.flags = 0;
	g_assert_true(run_until(&realm, sees_flags, &sees, 5.0));
	g_assert_cmpuint(lf_server_room_publish(room, 77, LF_ONLINE_ENTITY_DOOR, "Tavern door", 18.0,
	                                        1.0, 12.0, 90.0, 1, &error), ==, door);
	sees.flags = 1;
	g_assert_true(run_until(&realm, sees_flags, &sees, 5.0));
	g_assert_cmpuint(lf_server_room_get_object_count(room), ==, 1);
	g_assert_true(lf_server_room_remove(room, 77));
	g_assert_false(lf_server_room_remove(room, 77));
	g_assert_true(run_until(&realm, sees_gone, &sees, 5.0));

	/* Alpha leaves: Bravo's world loses the body */
	sees.entity = lf_online_client_get_entity_id(a);
	lf_online_client_disconnect(a);
	g_assert_true(run_until(&realm, sees_gone, &sees, 5.0));
	realm_teardown(&realm);
}

/* --- prediction --- */

typedef struct {
	LfOnlineClient *client;
	guint64         ack;
} Acked;

static gboolean
acked(gpointer data)
{
	Acked *wanted;
	gdouble p[3];
	guint64 ack;

	wanted = (Acked *)data;
	return lf_online_client_get_server_position(wanted->client, p, &ack) && ack >= wanted->ack;
}

static void
test_prediction(void)
{
	static const gchar *const settings[] = { "max-speed", "4", NULL };
	Realm realm;
	LfOnlineClient *a;
	gdouble predicted[3];
	gdouble server[3];
	guint64 ack;
	Acked wait;
	gint step;
	gboolean corrected;

	if (!realm_setup(&realm, settings))
		return;
	a = realm_guest(&realm, "Alpha");
	g_assert_true(lf_online_client_enter(a, "dungeon:101,200", 0.0, 0.0, 0.0, 0.0));
	wait.client = a;
	wait.ack = 1;
	g_assert_true(run_until(&realm, acked, &wait, 5.0));

	/* walking within max-speed: prediction and server agree */
	for (step = 1; step <= 10; step++) {
		lf_online_client_update_position(a, 0.1 * step, 0.0, 0.0, 0.0);
		run_for(&realm, 0.06);
	}
	run_for(&realm, 0.3);
	g_assert_true(lf_online_client_get_predicted_position(a, predicted));
	g_assert_cmpfloat_with_epsilon(predicted[0], 1.0, 0.001);
	g_assert_cmpfloat(lf_online_client_get_correction(a), <, LF_ONLINE_CORRECTION_DISTANCE);
	g_assert_cmpuint(lf_server_get_clamped_inputs(realm.server), ==, 0);

	/* a teleport-sized step (cheat or lag): the server clamps it, the
	 * reconciled prediction falls behind the player, and the game (this
	 * loop does what the online feature does each frame) moves the
	 * player back to the prediction until both agree */
	lf_online_client_update_position(a, 50.0, 0.0, 0.0, 0.0);
	corrected = FALSE;
	for (step = 0; step < 40; step++) {
		run_for(&realm, 0.03);
		if (lf_online_client_get_correction(a) > LF_ONLINE_CORRECTION_DISTANCE &&
		    lf_online_client_get_server_position(a, server, &ack) &&
		    lf_online_client_get_predicted_position(a, predicted) &&
		    predicted[0] < 10.0) {
			corrected = TRUE;
			lf_online_client_update_position(a, predicted[0], predicted[1], predicted[2], 0.0);
		}
	}
	g_assert_true(corrected);
	g_assert_cmpuint(lf_server_get_clamped_inputs(realm.server), >, 0);
	run_for(&realm, 0.4);
	g_assert_true(lf_online_client_get_server_position(a, server, &ack));
	g_assert_cmpfloat(server[0], <, 10.0);
	g_assert_cmpfloat(server[0], >, 1.0);
	g_assert_true(lf_online_client_get_predicted_position(a, predicted));
	g_assert_cmpfloat_with_epsilon(predicted[0], server[0], 0.001);
	g_assert_cmpfloat(lf_online_client_get_correction(a), <, LF_ONLINE_CORRECTION_DISTANCE);
	realm_teardown(&realm);
}

/* --- rate limits and hostile clients --- */

static void
test_login_gate(void)
{
	static const gchar *const settings[] = { "auth-burst", "2", "auth-rate", "0.01", NULL };
	Realm realm;
	LfOnlineClient *client;

	if (!realm_setup(&realm, settings))
		return;
	realm_guest(&realm, "Alpha");
	realm_guest(&realm, "Bravo");
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_GUEST, "", "", NULL), ==,
	                LF_ONLINE_STATE_REFUSED);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_RATE_LIMITED);
	realm_teardown(&realm);
}

static gboolean
refused(gpointer data)
{
	return lf_online_client_get_state(LF_ONLINE_CLIENT(data)) == LF_ONLINE_STATE_REFUSED;
}

static void
test_flood(void)
{
	Realm realm;
	LfOnlineClient *client;
	gint i;

	if (!realm_setup(&realm, NULL))
		return;
	client = realm_guest(&realm, "Flooder");
	for (i = 0; i < 400; i++)
		lf_online_client_send(client, LF_ONLINE_OPCODE_PING, g_variant_new("(x)", (gint64)i));
	g_assert_true(run_until(&realm, refused, client, 10.0));
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_RATE_LIMITED);
	g_assert_cmpuint(lf_server_get_dropped_messages(realm.server), >, 0);
	wait_players(&realm, 0);
	realm_teardown(&realm);
}

static void
test_malformed_client(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autoptr(GBytes) junk = NULL;
	g_autoptr(GBytes) wrong = NULL;
	g_autoptr(GBytes) empty = NULL;
	g_autoptr(GError) error = NULL;

	if (!realm_setup(&realm, NULL))
		return;

	/* garbage after the welcome */
	client = realm_guest(&realm, "Alpha");
	junk = g_bytes_new("not a frame at all", 18);
	g_assert_true(lf_online_client_send_raw(client, junk));
	g_assert_true(run_until(&realm, refused, client, 5.0));
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_PROTOCOL);

	/* a server opcode from a client */
	client = realm_guest(&realm, "Bravo");
	empty = g_bytes_new_static("", 0);
	wrong = lrg_mmo_protocol_encode(LF_ONLINE_OPCODE_NOTICE, 999, empty, FALSE, &error);
	g_assert_no_error(error);
	g_assert_true(lf_online_client_send_raw(client, wrong));
	g_assert_true(run_until(&realm, refused, client, 5.0));
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_PROTOCOL);

	/* a second hello */
	client = realm_guest(&realm, "Charlie");
	lf_online_client_send(client, LF_ONLINE_OPCODE_HELLO,
	                      g_variant_new("(usyssss)", (guint32)LF_ONLINE_PROTOCOL_VERSION,
	                                    LF_VERSION_STRING, (guint8)LF_ONLINE_MODE_GUEST, "", "",
	                                    "", ""));
	g_assert_true(run_until(&realm, refused, client, 5.0));
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_PROTOCOL);
	wait_players(&realm, 0);
	realm_teardown(&realm);
}

/* --- tokens --- */

static void
test_token_expiry(void)
{
	Realm realm;
	LfServerAccounts *accounts;
	g_autoptr(LfServerIdentity) guest = NULL;
	g_autoptr(LfServerIdentity) again = NULL;
	g_autoptr(LfServerIdentity) wren = NULL;
	g_autoptr(LfServerIdentity) stale = NULL;
	g_autoptr(GError) error = NULL;

	if (!realm_setup(&realm, NULL))
		return;
	accounts = lf_server_get_accounts(realm.server);

	/* a guest token resumes the same guest until it expires */
	guest = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_GUEST, "", "", "Tester",
	                                        &error);
	g_assert_no_error(error);
	again = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_RESUME, "",
	                                        lf_server_identity_get_token(guest), NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_server_identity_get_account(again), ==, lf_server_identity_get_account(guest));
	g_assert_cmpstr(lf_server_identity_get_display_name(again), ==, "Tester");

	/* an account token: one hour */
	g_assert_true(lf_server_accounts_create(accounts, "wren", PASSWORD, &error));
	g_assert_no_error(error);
	g_assert_false(lf_server_accounts_create(accounts, "wren", PASSWORD, &error));
	g_assert_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_ACCOUNT_EXISTS);
	g_clear_error(&error);
	g_assert_false(lf_server_accounts_create(accounts, "short", "tiny", &error));
	g_assert_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_BAD_CREDENTIALS);
	g_clear_error(&error);
	wren = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_LOGIN, "wren", PASSWORD, NULL,
	                                       &error);
	g_assert_no_error(error);
	g_assert_false(lf_server_identity_is_guest(wren));

	/* two hours later both are expired */
	lf_server_accounts_set_clock_offset(accounts, 7200);
	stale = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_RESUME, "",
	                                        lf_server_identity_get_token(guest), NULL, &error);
	g_assert_null(stale);
	g_assert_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_TOKEN_EXPIRED);
	g_clear_error(&error);
	stale = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_RESUME, "",
	                                        lf_server_identity_get_token(wren), NULL, &error);
	g_assert_null(stale);
	g_assert_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_TOKEN_EXPIRED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_server_accounts_get_guest_count(accounts), ==, 0);

	/* a ban: the password no longer logs in */
	lf_server_accounts_set_clock_offset(accounts, 0);
	g_assert_true(lf_server_accounts_set_banned(accounts, "wren", TRUE, &error));
	g_assert_no_error(error);
	stale = lf_server_accounts_authenticate(accounts, LF_ONLINE_MODE_LOGIN, "wren", PASSWORD, NULL,
	                                        &error);
	g_assert_null(stale);
	g_assert_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_BAD_CREDENTIALS);
	realm_teardown(&realm);
}

/* --- the store --- */

static void
test_profile_saved(void)
{
	Realm realm;
	LfOnlineClient *client;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *space;
	const gchar *role;
	gdouble x;
	gdouble y;
	gdouble z;
	gint64 created;
	gint step;

	if (!realm_setup(&realm, NULL))
		return;
	client = realm_client(&realm);
	g_assert_cmpint(realm_connect(&realm, client, LF_ONLINE_MODE_REGISTER, "wren", PASSWORD,
	                              "Wren Lee"), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_online_client_enter(client, "interior:100,200:1,2:3", 1.0, 0.0, 1.0, 0.0));
	for (step = 1; step <= 5; step++) {
		lf_online_client_update_position(client, 1.0 + 0.1 * step, 0.0, 1.0, 0.0);
		run_for(&realm, 0.06);
	}
	run_for(&realm, 0.2);
	lf_online_client_disconnect(client);
	wait_players(&realm, 0);

	profile = lf_server_store_load_account(lf_server_get_store(realm.server), "wren", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(profile, "space", "&s", &space));
	g_assert_cmpstr(space, ==, "interior:100,200:1,2:3");
	g_assert_true(g_variant_lookup(profile, "position", "(ddd)", &x, &y, &z));
	g_assert_cmpfloat_with_epsilon(x, 1.5, 0.001);
	g_assert_true(g_variant_lookup(profile, "role", "&s", &role));
	g_assert_cmpstr(role, ==, "player");
	g_assert_true(g_variant_lookup(profile, "created", "x", &created));
	g_assert_cmpint(created, >, 0);

	/* guests leave nothing behind */
	g_clear_pointer(&profile, g_variant_unref);
	client = realm_guest(&realm, "Guesty");
	g_assert_true(lf_online_client_enter(client, "exterior:1,1", 0.0, 0.0, 0.0, 0.0));
	run_for(&realm, 0.2);
	{
		g_autofree gchar *account = g_strdup(lf_online_client_get_account(client));

		lf_online_client_disconnect(client);
		wait_players(&realm, 0);
		profile = lf_server_store_load_account(lf_server_get_store(realm.server), account, &error);
		g_assert_null(profile);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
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

	g_test_add_func("/online/server/guest", test_guest);
	g_test_add_func("/online/server/guests-closed", test_guests_closed);
	g_test_add_func("/online/server/accounts", test_accounts);
	g_test_add_func("/online/server/registration-closed", test_registration_closed);
	g_test_add_func("/online/server/version-mismatch", test_version_mismatch);
	g_test_add_func("/online/server/untrusted", test_untrusted);
	g_test_add_func("/online/server/rooms", test_rooms);
	g_test_add_func("/online/server/replication", test_replication);
	g_test_add_func("/online/server/prediction", test_prediction);
	g_test_add_func("/online/server/login-gate", test_login_gate);
	g_test_add_func("/online/server/flood", test_flood);
	g_test_add_func("/online/server/malformed", test_malformed_client);
	g_test_add_func("/online/server/token-expiry", test_token_expiry);
	g_test_add_func("/online/server/profile", test_profile_saved);

	return g_test_run();
}
