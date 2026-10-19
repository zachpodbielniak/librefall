/*
 * test-online-datagram.c - the room state's DTLS datagram channel (the
 *                          gaps unit, M16)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a TLS realm on 127.0.0.1 with a certificate generated in a
 * temporary directory, guest clients, the datagram channel on
 * 127.0.0.1 UDP ports.
 *
 * What is checked:
 *   - issued certificates: a server's and a client's, PEM, the expiry;
 *     bad names and lifetimes refused;
 *   - the offer: a client that asks (lf_online_client_set_datagrams())
 *     gets the channel, both ends finish the mutual handshake, the room
 *     state then arrives over it (the server's counts, the client's),
 *     positions still reconcile; the handshake time, the states' rate
 *     and size are measured and logged;
 *   - fallback: a realm without datagrams refuses the request and the
 *     state comes over TLS; a client that gives the channel up gets the
 *     state over TLS again; a client end that hears nothing fails after
 *     its handshake deadline;
 *   - binding: a client certificate other than the one issued to the
 *     session cannot finish the server end's handshake;
 *   - the protocol: the new messages' payloads are checked.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-online-datagram-private.h"
#include "online/lf-online-tls-private.h"

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *config;
	LfServer       *server;
	gboolean        skipped;
} Dt;

static void
dt_setup(
	Dt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;

	t->dir = g_dir_make_tmp("lf-datagram-test-XXXXXX", &error);
	g_assert_no_error(error);
	t->cert = g_build_filename(t->dir, "cert.pem", NULL);
	t->key = g_build_filename(t->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, t->cert, t->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		t->skipped = TRUE;
		return;
	}
	store = g_build_filename(t->dir, "realm.db", NULL);
	t->config = lf_server_config_new();
	g_object_set(t->config, "bind", "127.0.0.1", "port", 0u, "store", store, "tls-certificate", t->cert,
	             "tls-key", t->key, "realm-name", "Datagram Realm", "auth-burst", 50u, "auth-rate", 50.0,
	             "datagrams", data == NULL, NULL);
	t->server = lf_server_new(t->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(t->server, &error));
	g_assert_no_error(error);
}

static void
dt_teardown(
	Dt            *t,
	gconstpointer  data
){
	(void)data;
	if (t->server != NULL)
		lf_server_stop(t->server);
	g_clear_object(&t->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&t->config);
	if (t->cert != NULL)
		g_unlink(t->cert);
	if (t->key != NULL)
		g_unlink(t->key);
	if (t->dir != NULL) {
		g_autofree gchar *store = g_build_filename(t->dir, "realm.db", NULL);

		g_unlink(store);
		g_rmdir(t->dir);
	}
	g_free(t->cert);
	g_free(t->key);
	g_free(t->dir);
}

typedef gboolean (*Condition)(Dt *t, LfOnlineClient *client);

static void
pump(
	Dt             *t,
	LfOnlineClient *client
){
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(client);
	lf_server_iterate(t->server);
	g_usleep(1000);
}

static gboolean
run_until(
	Dt             *t,
	LfOnlineClient *client,
	Condition       condition,
	gdouble         seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		pump(t, client);
		if (condition(t, client))
			return TRUE;
	}
	return condition(t, client);
}

static void
run_for(
	Dt             *t,
	LfOnlineClient *client,
	gdouble         seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline)
		pump(t, client);
}

static gboolean
is_online(
	Dt             *t,
	LfOnlineClient *client
){
	(void)t;
	return lf_online_client_get_state(client) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
datagram_up(
	Dt             *t,
	LfOnlineClient *client
){
	(void)t;
	return lf_online_client_is_datagram_up(client);
}

static guint64 states_wanted;

static gboolean
enough_states(
	Dt             *t,
	LfOnlineClient *client
){
	(void)t;
	return lf_online_client_get_datagram_states(client) >= states_wanted;
}

static gboolean
server_refused(
	Dt             *t,
	LfOnlineClient *client
){
	LfServerDatagramStats stats;

	(void)client;
	lf_server_get_datagram_stats(t->server, &stats);
	return stats.refused >= 1;
}

static gboolean
server_fell_back(
	Dt             *t,
	LfOnlineClient *client
){
	LfServerDatagramStats stats;

	(void)client;
	lf_server_get_datagram_stats(t->server, &stats);
	return stats.fallbacks >= 1;
}

/* a guest client of the test realm, online, in a room, its trust the test certificate */
static LfOnlineClient *
guest(
	Dt          *t,
	const gchar *name,
	gboolean     datagrams
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, t->cert, &error));
	g_assert_no_error(error);
	lf_online_client_set_datagrams(client, datagrams);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(t->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", name, "default"));
	g_assert_true(run_until(t, client, is_online, 30.0));
	g_assert_true(lf_online_client_enter(client, "dungeon:101,200", 1.0, 0.0, 2.0, 0.0));
	return client;
}

/* ------------------------------------------------------------------ */

static void
test_issue(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *cert = NULL;
	g_autofree gchar *key = NULL;
	gint64 expires;
	gint64 now;

	now = g_get_real_time() / G_USEC_PER_SEC;
	if (!lf_online_tls_issue("wren", 3600, FALSE, &cert, &key, &expires, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_true(g_str_has_prefix(cert, "-----BEGIN CERTIFICATE-----"));
	g_assert_true(g_str_has_prefix(key, "-----BEGIN "));
	g_assert_cmpint(expires, >=, now + 3599);
	g_assert_cmpint(expires, <=, now + 3601);
	g_clear_pointer(&cert, g_free);
	g_clear_pointer(&key, g_free);
	g_assert_false(lf_online_tls_issue("", 3600, FALSE, &cert, &key, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_online_tls_issue("wren", 0, TRUE, &cert, &key, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_null(cert);
	g_assert_null(key);
}

/* the channel: offered, both handshakes, the room state over it; measured */
static void
test_channel(
	Dt            *t,
	gconstpointer  data
){
	g_autoptr(LfOnlineClient) client = NULL;
	LfServerDatagramStats stats;
	gdouble server_pos[3];
	gint64 started;
	gint64 elapsed;
	guint64 before;
	gint step;

	(void)data;
	if (t->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	client = guest(t, "Wren", TRUE);
	g_assert_true(run_until(t, client, datagram_up, 15.0));
	g_assert_cmpint(lf_online_client_get_datagram_handshake_ms(client), >=, 0);
	g_assert_cmpint(lf_online_client_get_datagram_handshake_ms(client), <, 10000);

	/* the room state now comes over the channel: two seconds' worth */
	before = lf_online_client_get_datagram_states(client);
	states_wanted = before + 5;
	g_assert_true(run_until(t, client, enough_states, 10.0));
	/* two seconds of walking (a step every 50 ms, a state each tick) */
	started = g_get_monotonic_time();
	before = lf_online_client_get_datagram_states(client);
	for (step = 1; step <= 40; step++) {
		lf_online_client_update_position(client, 1.0 + 2.0 * step / 40.0, 0.0, 2.0 + 2.0 * step / 40.0, 0.0);
		run_for(t, client, 0.05);
	}
	run_for(t, client, 0.3);
	elapsed = g_get_monotonic_time() - started;
	g_assert_cmpuint(lf_online_client_get_datagram_states(client), >, before);
	/* the server took the move and said so over the channel */
	g_assert_true(lf_online_client_get_server_position(client, server_pos, NULL));
	g_assert_cmpfloat(fabs(server_pos[0] - 3.0), <, 0.5);

	lf_server_get_datagram_stats(t->server, &stats);
	g_assert_cmpuint(stats.offered, ==, 1);
	g_assert_cmpuint(stats.up, ==, 1);
	g_assert_cmpuint(stats.states, >=, lf_online_client_get_datagram_states(client));
	g_assert_cmpuint(stats.fallbacks, ==, 0);
	g_test_message("datagram channel on loopback: handshake %d ms (server %.1f ms); %" G_GUINT64_FORMAT
	               " states in %.2f s over it, %.0f bytes a state on average, %" G_GUINT64_FORMAT
	               " too large for a datagram",
	               lf_online_client_get_datagram_handshake_ms(client),
	               stats.up > 0 ? (gdouble)stats.handshake_us / (gdouble)stats.up / 1000.0 : 0.0,
	               lf_online_client_get_datagram_states(client) - before, (gdouble)elapsed / G_USEC_PER_SEC,
	               stats.states > 0 ? (gdouble)stats.bytes / (gdouble)stats.states : 0.0, stats.too_large);

	/* the client gives the channel up: the state goes over TLS again */
	lf_online_client_set_datagrams(client, FALSE);
	g_assert_false(lf_online_client_is_datagram_up(client));
	run_for(t, client, 0.5);
	before = lf_online_client_get_datagram_states(client);
	lf_online_client_update_position(client, 6.0, 0.0, 4.0, 0.0);
	run_for(t, client, 1.5);
	g_assert_true(lf_online_client_get_server_position(client, server_pos, NULL));
	g_assert_cmpfloat(fabs(server_pos[0] - 6.0), <, 0.5);
	g_assert_cmpuint(lf_online_client_get_datagram_states(client), ==, before);
	lf_online_client_disconnect(client);
}

/* a realm without datagrams: refused, everything over TLS */
static void
test_refused(
	Dt            *t,
	gconstpointer  data
){
	g_autoptr(LfOnlineClient) client = NULL;
	gdouble server_pos[3];

	(void)data;
	if (t->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	client = guest(t, "Dorn", TRUE);
	g_assert_true(run_until(t, client, server_refused, 10.0));
	lf_online_client_update_position(client, 5.0, 0.0, 2.0, 0.0);
	run_for(t, client, 1.5);
	g_assert_false(lf_online_client_is_datagram_up(client));
	g_assert_cmpuint(lf_online_client_get_datagram_states(client), ==, 0);
	g_assert_true(lf_online_client_get_server_position(client, server_pos, NULL));
	g_assert_cmpfloat(fabs(server_pos[0] - 5.0), <, 0.5);
	lf_online_client_disconnect(client);
}

/* a client that never asks never gets one */
static void
test_not_asked(
	Dt            *t,
	gconstpointer  data
){
	g_autoptr(LfOnlineClient) client = NULL;
	LfServerDatagramStats stats;

	(void)data;
	if (t->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	client = guest(t, "Ilse", FALSE);
	run_for(t, client, 1.0);
	lf_server_get_datagram_stats(t->server, &stats);
	g_assert_cmpuint(stats.offered, ==, 0);
	g_assert_false(lf_online_client_is_datagram_up(client));
	/* asking later works */
	lf_online_client_set_datagrams(client, TRUE);
	g_assert_true(run_until(t, client, datagram_up, 15.0));
	/* the server ends a channel whose client falls silent: here the
	 * client says it gave up, which counts as the fall back */
	lf_online_client_set_datagrams(client, FALSE);
	g_assert_true(run_until(t, client, server_fell_back, 5.0));
	lf_online_client_disconnect(client);
}

/* ------------------------------------------------------------------ */
/* the ends alone                                                     */

static gboolean
advance_both(
	LfDatagramEnd   *a,
	LfDatagramEnd   *b,
	LfDatagramState  wanted_a,
	gdouble          seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		lf_datagram_end_advance(a, NULL);
		if (b != NULL)
			lf_datagram_end_advance(b, NULL);
		if (lf_datagram_end_get_state(a) == wanted_a)
			return TRUE;
		g_usleep(1000);
	}
	return lf_datagram_end_get_state(a) == wanted_a;
}

/* a certificate other than the one issued to the session cannot finish
 * the handshake; the one issued can; a datagram travels both ways */
static void
test_binding(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *server_cert = NULL;
	g_autofree gchar *server_key = NULL;
	g_autofree gchar *server_cert_pem = NULL;
	g_autofree gchar *server_key_pem = NULL;
	g_autofree gchar *issued_cert = NULL;
	g_autofree gchar *issued_key = NULL;
	g_autofree gchar *other_cert = NULL;
	g_autofree gchar *other_key = NULL;
	g_autoptr(LfDatagramEnd) server = NULL;
	g_autoptr(LfDatagramEnd) intruder = NULL;
	g_autoptr(LfDatagramEnd) client = NULL;
	g_autoptr(GBytes) sent = NULL;
	g_autoptr(GBytes) got = NULL;
	gint64 deadline;

	if (!lf_online_tls_issue(LF_ONLINE_DATAGRAM_IDENTITY, 3600, TRUE, &server_cert_pem, &server_key_pem, NULL,
	                         &error)) {
		g_test_skip("built without GnuTLS");
		return;
	}
	dir = g_dir_make_tmp("lf-datagram-bind-XXXXXX", &error);
	g_assert_no_error(error);
	server_cert = g_build_filename(dir, "server.pem", NULL);
	server_key = g_build_filename(dir, "server.key", NULL);
	g_assert_true(lf_online_tls_write_private(server_cert, server_cert_pem, &error));
	g_assert_true(lf_online_tls_write_private(server_key, server_key_pem, &error));
	g_assert_true(lf_online_tls_issue("wren", 3600, FALSE, &issued_cert, &issued_key, NULL, &error));
	g_assert_true(lf_online_tls_issue("wren", 3600, FALSE, &other_cert, &other_key, NULL, &error));

	/* the intruder: a well-made client certificate, not the session's */
	server = lf_datagram_end_new_server("127.0.0.1", dir, server_cert, server_key, issued_cert, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_datagram_end_get_port(server), !=, 0);
	intruder = lf_datagram_end_new_client("127.0.0.1", lf_datagram_end_get_port(server), 4, server_cert_pem,
	                                      other_cert, other_key, &error);
	g_assert_no_error(error);
	g_assert_true(advance_both(server, intruder, LF_DATAGRAM_FAILED, 8.0));
	g_assert_cmpint(lf_datagram_end_get_state(intruder), !=, LF_DATAGRAM_UP);
	g_clear_pointer(&server, lf_datagram_end_free);
	g_clear_pointer(&intruder, lf_datagram_end_free);

	/* the session's own: up, and a datagram arrives */
	server = lf_datagram_end_new_server("127.0.0.1", dir, server_cert, server_key, issued_cert, &error);
	g_assert_no_error(error);
	client = lf_datagram_end_new_client("127.0.0.1", lf_datagram_end_get_port(server), 4, server_cert_pem,
	                                    issued_cert, issued_key, &error);
	g_assert_no_error(error);
	g_assert_true(advance_both(client, server, LF_DATAGRAM_UP, 8.0));
	g_assert_true(advance_both(server, client, LF_DATAGRAM_UP, 8.0));
	g_assert_cmpint(lf_datagram_end_get_handshake_us(client), >=, 0);
	sent = g_bytes_new_static("state", 5);
	g_assert_true(lf_datagram_end_send(server, sent));
	deadline = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
	while (got == NULL && g_get_monotonic_time() < deadline) {
		got = lf_datagram_end_receive(client);
		g_usleep(1000);
	}
	g_assert_nonnull(got);
	g_assert_true(g_bytes_equal(got, sent));
	g_assert_cmpint(lf_datagram_end_get_last_receive_us(client), >, 0);
	/* larger than a datagram carries: refused, the caller uses TLS */
	{
		g_autofree guint8 *big = g_malloc0(LF_ONLINE_DATAGRAM_MAX + 1);
		g_autoptr(GBytes) large = g_bytes_new(big, LF_ONLINE_DATAGRAM_MAX + 1);

		g_assert_false(lf_datagram_end_send(server, large));
	}

	/* the private files are gone once OpenSSL read them */
	{
		g_autoptr(GDir) listing = g_dir_open(dir, 0, NULL);
		const gchar *name;
		guint files;

		files = 0;
		while ((name = g_dir_read_name(listing)) != NULL)
			files++;
		g_assert_cmpuint(files, ==, 2);
	}
	g_unlink(server_cert);
	g_unlink(server_key);
	g_rmdir(dir);
}

/* a client end nobody answers fails at its handshake deadline */
static void
test_deadline(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *server_cert_pem = NULL;
	g_autofree gchar *server_key_pem = NULL;
	g_autofree gchar *cert = NULL;
	g_autofree gchar *key = NULL;
	g_autoptr(GSocket) silent = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GSocketAddress) local = NULL;
	g_autoptr(GInetAddress) loopback = NULL;
	g_autoptr(LfDatagramEnd) client = NULL;
	g_autoptr(GBytes) probe = NULL;

	if (!lf_online_tls_issue(LF_ONLINE_DATAGRAM_IDENTITY, 3600, TRUE, &server_cert_pem, &server_key_pem, NULL,
	                         &error)) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_true(lf_online_tls_issue("wren", 3600, FALSE, &cert, &key, NULL, &error));
	/* a bound socket that never reads: the UDP port of a blocked realm */
	loopback = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
	address = g_inet_socket_address_new(loopback, 0);
	silent = g_socket_new(G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_DATAGRAM, G_SOCKET_PROTOCOL_UDP, &error);
	g_assert_no_error(error);
	g_assert_true(g_socket_bind(silent, address, FALSE, &error));
	local = g_socket_get_local_address(silent, &error);
	client = lf_datagram_end_new_client("127.0.0.1",
	                                    g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(local)), 4,
	                                    server_cert_pem, cert, key, &error);
	g_assert_no_error(error);
	g_assert_true(advance_both(client, NULL, LF_DATAGRAM_FAILED, 15.0));
	g_assert_null(lf_datagram_end_receive(client));
	probe = g_bytes_new_static("x", 1);
	g_assert_false(lf_datagram_end_send(client, probe));
}

/* the new messages' payloads */
static gboolean
valid(
	guint     opcode,
	GVariant *payload
){
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;

	frame = lf_online_encode(opcode, 1, payload, &error);
	return frame != NULL;
}

static void
test_payloads(void)
{
	static const gchar pem[] = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
	static const gchar key[] = "-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n";

	g_assert_true(valid(LF_ONLINE_OPCODE_DATAGRAM_REQUEST, g_variant_new("(b)", TRUE)));
	g_assert_true(valid(LF_ONLINE_OPCODE_DATAGRAM_STATUS, g_variant_new("(us)", 1u, "up")));
	g_assert_false(valid(LF_ONLINE_OPCODE_DATAGRAM_STATUS, g_variant_new("(us)", 7u, "up")));
	g_assert_true(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                    g_variant_new("(qssssxy)", (guint16)4000, "librefall-realm", pem, pem, key, (gint64)1,
	                                  (guint8)4)));
	g_assert_false(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                     g_variant_new("(qssssxy)", (guint16)4000, "librefall-realm", pem, pem, key, (gint64)1,
	                                   (guint8)5)));
	g_assert_true(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                    g_variant_new("(qssssxy)", (guint16)0, "", "", "", "", (gint64)0, (guint8)0)));
	/* a refusal carries nothing; an offer carries PEM text */
	g_assert_false(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                     g_variant_new("(qssssxy)", (guint16)0, "librefall-realm", "", "", "", (gint64)0, (guint8)0)));
	g_assert_false(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                     g_variant_new("(qssssxy)", (guint16)4000, "librefall-realm", "nonsense", pem, key,
	                                   (gint64)1, (guint8)0)));
	g_assert_false(valid(LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	                     g_variant_new("(qssssxy)", (guint16)4000, "", pem, pem, key, (gint64)1, (guint8)0)));
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_DATAGRAM_REQUEST));
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_DATAGRAM_STATUS));
	g_assert_false(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_DATAGRAM_OFFER));
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/datagram/issue", test_issue);
	g_test_add_func("/online/datagram/payloads", test_payloads);
	g_test_add_func("/online/datagram/binding", test_binding);
	g_test_add_func("/online/datagram/deadline", test_deadline);
	g_test_add("/online/datagram/channel", Dt, NULL, dt_setup, test_channel, dt_teardown);
	g_test_add("/online/datagram/refused", Dt, "off", dt_setup, test_refused, dt_teardown);
	g_test_add("/online/datagram/not-asked", Dt, NULL, dt_setup, test_not_asked, dt_teardown);
	return g_test_run();
}
