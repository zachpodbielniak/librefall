/*
 * lf-test-realm.h - a local test realm: an LfServer over TLS on
 *                   127.0.0.1 and LfOnlineClients in the same process
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2 (the harness of U16.1's test-online-server, shared).
 * Each realm generates its own self-signed certificate for "localhost"
 * in a temporary directory, keeps its store there, listens on a free
 * port and runs on the test's main context; the clients trust only its
 * certificate.  Without GnuTLS the setup skips the test.
 */

#ifndef LF_TEST_REALM_H
#define LF_TEST_REALM_H

#include <librefall.h>

G_BEGIN_DECLS

#define LF_TR_PASSWORD "correct horse battery staple"

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;   /* LfOnlineClient* */
} LfTrRealm;

typedef gboolean (*LfTrCondition) (gpointer data);

/* sets up the realm with "key", "value" pairs of server.yaml (NULL
 * ends); FALSE (and the test skipped) without GnuTLS */
gboolean
lf_tr_setup(
	LfTrRealm          *realm,
	const gchar *const *settings
);

void
lf_tr_teardown(LfTrRealm *realm);

/* stops the server and starts a new one on the same store and port 0 */
void
lf_tr_restart(LfTrRealm *realm);

/* one pass: the main context, every client, the server */
void
lf_tr_iterate(LfTrRealm *realm);

gboolean
lf_tr_run_until(
	LfTrRealm     *realm,
	LfTrCondition  condition,
	gpointer       data,
	gdouble        seconds
);

void
lf_tr_run_for(
	LfTrRealm *realm,
	gdouble    seconds
);

/* a client of the realm (owned by the realm) */
LfOnlineClient *
lf_tr_client(LfTrRealm *realm);

/* connects and waits for the answer */
LfOnlineState
lf_tr_connect(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	LfOnlineMode    mode,
	const gchar    *account,
	const gchar    *secret,
	const gchar    *display
);

/* a guest online, or fails the test */
LfOnlineClient *
lf_tr_guest(
	LfTrRealm   *realm,
	const gchar *display
);

/* an account (registered when new) online, or fails the test */
LfOnlineClient *
lf_tr_account(
	LfTrRealm   *realm,
	const gchar *account,
	const gchar *display
);

/* enters @room at the position and waits until the server has it */
void
lf_tr_enter(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z
);

/* waits until the server counts @count players */
void
lf_tr_wait_players(
	LfTrRealm *realm,
	guint      count
);

/* the number of chat lines of @client whose formatted text contains
 * @needle */
guint
lf_tr_count_lines(
	LfOnlineClient *client,
	const gchar    *needle
);

/* runs until lf_tr_count_lines(@client, @needle) >= @count */
gboolean
lf_tr_wait_line(
	LfTrRealm      *realm,
	LfOnlineClient *client,
	const gchar    *needle,
	guint           count
);

G_END_DECLS

#endif /* LF_TEST_REALM_H */
