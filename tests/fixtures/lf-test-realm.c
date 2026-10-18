/*
 * lf-test-realm.c - a local test realm for the online tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  See lf-test-realm.h.
 */

#include "lf-test-realm.h"

#include <string.h>
#include <glib/gstdio.h>

void
lf_tr_iterate(LfTrRealm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

gboolean
lf_tr_run_until(
	LfTrRealm     *realm,
	LfTrCondition  condition,
	gpointer       data,
	gdouble        seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		lf_tr_iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

void
lf_tr_run_for(
	LfTrRealm *realm,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		lf_tr_iterate(realm);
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

static void
start_server(LfTrRealm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_server_get_port(realm->server), >, 0);
}

gboolean
lf_tr_setup(
	LfTrRealm          *realm,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;
	guint i;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-realm-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "Test Realm", "auth-burst", 50u, "auth-rate", 50.0, NULL);
	for (i = 0; settings != NULL && settings[i] != NULL; i += 2) {
		lf_server_config_set_from_string(realm->config, settings[i], settings[i + 1], &error);
		g_assert_no_error(error);
	}
	start_server(realm);
	return TRUE;
}

void
lf_tr_restart(LfTrRealm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	lf_tr_run_for(realm, 0.3);
	lf_server_stop(realm->server);
	g_clear_object(&realm->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	start_server(realm);
}

void
lf_tr_teardown(LfTrRealm *realm)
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
	g_free(realm->store);
}

LfOnlineClient *
lf_tr_client(LfTrRealm *realm)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	return client;
}

LfOnlineState
lf_tr_connect(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	LfOnlineMode    mode,
	const gchar    *account,
	const gchar    *secret,
	const gchar    *display
){
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       mode, account, secret, display, NULL));
	g_assert_true(lf_tr_run_until(realm, settled, client, 30.0));
	return lf_online_client_get_state(client);
}

LfOnlineClient *
lf_tr_guest(
	LfTrRealm   *realm,
	const gchar *display
){
	LfOnlineClient *client;

	client = lf_tr_client(realm);
	g_assert_cmpint(lf_tr_connect(realm, client, LF_ONLINE_MODE_GUEST, "", "", display), ==,
	                LF_ONLINE_STATE_ONLINE);
	return client;
}

LfOnlineClient *
lf_tr_account(
	LfTrRealm   *realm,
	const gchar *account,
	const gchar *display
){
	LfOnlineClient *client;
	LfOnlineState state;

	client = lf_tr_client(realm);
	state = lf_tr_connect(realm, client, LF_ONLINE_MODE_LOGIN, account, LF_TR_PASSWORD, display);
	if (state != LF_ONLINE_STATE_ONLINE)
		state = lf_tr_connect(realm, client, LF_ONLINE_MODE_REGISTER, account, LF_TR_PASSWORD,
		                      display);
	g_assert_cmpint(state, ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

typedef struct {
	LfTrRealm   *realm;
	const gchar *account;
	const gchar *room;
} InRoom;

static gboolean
in_room(gpointer data)
{
	InRoom *wanted;

	wanted = (InRoom *)data;
	return g_strcmp0(lf_server_get_player_room(wanted->realm->server, wanted->account),
	                 wanted->room) == 0;
}

void
lf_tr_enter(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z
){
	InRoom wanted;

	g_assert_true(lf_online_client_enter(client, room, x, y, z, 0.0));
	wanted.realm = realm;
	wanted.account = lf_online_client_get_account(client);
	wanted.room = room;
	g_assert_true(lf_tr_run_until(realm, in_room, &wanted, 10.0));
}

typedef struct {
	LfTrRealm *realm;
	guint      count;
} PlayerCount;

static gboolean
player_count_is(gpointer data)
{
	PlayerCount *wanted;

	wanted = (PlayerCount *)data;
	return lf_server_get_player_count(wanted->realm->server) == wanted->count;
}

void
lf_tr_wait_players(
	LfTrRealm *realm,
	guint      count
){
	PlayerCount wanted;

	wanted.realm = realm;
	wanted.count = count;
	g_assert_true(lf_tr_run_until(realm, player_count_is, &wanted, 10.0));
}

guint
lf_tr_count_lines(
	LfOnlineClient *client,
	const gchar    *needle
){
	g_autoptr(GPtrArray) lines = NULL;
	guint count;
	guint i;

	lines = lf_online_presence_get_lines(lf_online_client_get_presence(client));
	count = 0;
	for (i = 0; i < lines->len; i++) {
		g_autofree gchar *text = NULL;

		text = lf_online_chat_line_format((LfOnlineChatLine *)g_ptr_array_index(lines, i));
		if (strstr(text, needle) != NULL)
			count++;
	}
	return count;
}

typedef struct {
	LfOnlineClient *client;
	const gchar    *needle;
	guint           count;
} LineWait;

static gboolean
line_seen(gpointer data)
{
	LineWait *wait;

	wait = (LineWait *)data;
	return lf_tr_count_lines(wait->client, wait->needle) >= wait->count;
}

gboolean
lf_tr_wait_line(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	const gchar    *needle,
	guint           count
){
	LineWait wait;

	wait.client = client;
	wait.needle = needle;
	wait.count = count;
	return lf_tr_run_until(realm, line_seen, &wait, 5.0);
}
