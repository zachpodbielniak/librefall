/*
 * lf-online-datagram.c - one end of the room state's DTLS channel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit (M16).  A thin owner of a UDP GSocket and libregnum's
 * LrgMmoDatagram (mutual DTLS 1.2): the client end connects at once;
 * the server end binds a free port per session and connects to the
 * address of the first datagram it receives (peeked, so the DTLS stack
 * still reads the ClientHello).  Both ends pin the other's certificate,
 * which the TLS stream delivered: the channel belongs to that one
 * authenticated session and nobody else can finish its handshake.
 * Nothing here blocks; LrgMmoDatagram itself is non-blocking.
 */

#include "librefall.h"
#include "online/lf-online-datagram-private.h"
#include "online/lf-online-tls-private.h"

#include <glib/gstdio.h>

struct _LfDatagramEnd {
	gboolean         server;
	guint8           family;       /* the server end's: 0 any, 4, 6 */
	GSocket         *socket;
	LrgMmoDatagram  *channel;      /* NULL until the server end has its peer */
	LfDatagramState  state;
	gint64           created_us;
	gint64           up_us;
	gint64           last_receive_us;
	guint64          next_sequence;
	guint64          sent;
	guint64          received;
	guint64          blocked;

	/* the server end's credentials, kept until the peer comes */
	gchar           *dir;
	gchar           *certificate_path;
	gchar           *key_path;
	gchar           *peer_pem;
};

/* a private directory of the user's for the PEM files OpenSSL reads */
static gchar *
private_dir(GError **error)
{
	return g_dir_make_tmp("lf-datagram-XXXXXX", error);
}

/* removes the files written into @dir (and @dir when @remove_dir) */
static void
clear_files(
	const gchar *dir,
	const gchar *const *names,
	gboolean     remove_dir
){
	guint i;

	for (i = 0; names[i] != NULL; i++) {
		g_autofree gchar *path = g_build_filename(dir, names[i], NULL);

		g_unlink(path);
	}
	if (remove_dir)
		g_rmdir(dir);
}

LfDatagramEnd *
lf_datagram_end_new_client(
	const gchar  *host,
	guint16       port,
	guint8        family,
	const gchar  *authority_pem,
	const gchar  *certificate_pem,
	const gchar  *key_pem,
	GError      **error
){
	static const gchar *const names[] = { "authority.pem", "certificate.pem", "key.pem", NULL };
	g_autoptr(GResolver) resolver = NULL;
	g_autolist(GInetAddress) addresses = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GSocket) socket = NULL;
	g_autoptr(LrgMmoDatagram) channel = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *authority = NULL;
	g_autofree gchar *certificate = NULL;
	g_autofree gchar *key = NULL;
	LfDatagramEnd *self;
	GInetAddress *first;
	gboolean written;

	g_return_val_if_fail(host != NULL && authority_pem != NULL, NULL);
	g_return_val_if_fail(certificate_pem != NULL && key_pem != NULL, NULL);

	if (port == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the realm offers no datagram port");
		return NULL;
	}
	/* --- the realm's address: a literal, else the resolver (the TLS
	 *     connection already resolved it, so this is a cache hit) --- */
	first = g_inet_address_new_from_string(host);
	if (first == NULL) {
		GList *l;

		resolver = g_resolver_get_default();
		addresses = g_resolver_lookup_by_name(resolver, host, NULL, error);
		if (addresses == NULL)
			return NULL;
		/* the family the realm's socket listens on ("localhost" may give ::1 first) */
		for (l = addresses; l != NULL && first == NULL; l = l->next) {
			GSocketFamily got;

			got = g_inet_address_get_family(G_INET_ADDRESS(l->data));
			if (family == 0 || (family == 4 && got == G_SOCKET_FAMILY_IPV4) ||
			    (family == 6 && got == G_SOCKET_FAMILY_IPV6))
				first = (GInetAddress *)g_object_ref(l->data);
		}
		if (first == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no IPv%u address for the datagram channel",
			            host, (guint)family);
			return NULL;
		}
	}
	address = g_inet_socket_address_new(first, port);
	socket = g_socket_new(g_inet_address_get_family(first), G_SOCKET_TYPE_DATAGRAM,
	                      G_SOCKET_PROTOCOL_UDP, error);
	g_object_unref(first);
	if (socket == NULL)
		return NULL;
	g_socket_set_blocking(socket, FALSE);
	if (!g_socket_connect(socket, address, NULL, error))
		return NULL;

	/* --- the credentials: on disk only while OpenSSL reads them --- */
	dir = private_dir(error);
	if (dir == NULL)
		return NULL;
	authority = g_build_filename(dir, names[0], NULL);
	certificate = g_build_filename(dir, names[1], NULL);
	key = g_build_filename(dir, names[2], NULL);
	written = lf_online_tls_write_private(authority, authority_pem, error) &&
	          lf_online_tls_write_private(certificate, certificate_pem, error) &&
	          lf_online_tls_write_private(key, key_pem, error);
	if (written)
		channel = lrg_mmo_datagram_new(socket, FALSE, LF_ONLINE_DATAGRAM_IDENTITY, certificate, key,
		                               authority, error);
	clear_files(dir, names, TRUE);
	if (channel == NULL)
		return NULL;

	self = g_new0(LfDatagramEnd, 1);
	self->server = FALSE;
	self->socket = g_steal_pointer(&socket);
	self->channel = g_steal_pointer(&channel);
	self->state = LF_DATAGRAM_PENDING;
	self->created_us = g_get_monotonic_time();
	self->next_sequence = 1;
	return self;
}

LfDatagramEnd *
lf_datagram_end_new_server(
	const gchar  *bind,
	const gchar  *dir,
	const gchar  *certificate_path,
	const gchar  *key_path,
	const gchar  *peer_pem,
	GError      **error
){
	g_autoptr(GInetAddress) any = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GSocket) socket = NULL;
	LfDatagramEnd *self;

	g_return_val_if_fail(dir != NULL && certificate_path != NULL && key_path != NULL, NULL);
	g_return_val_if_fail(peer_pem != NULL, NULL);

	/*
	 * the same address the TLS port listens on, any free port; a wildcard
	 * (or no) address is a dual-stack IPv6 socket (GSocket clears
	 * IPV6_V6ONLY), so a client may come over either family
	 */
	any = bind != NULL && bind[0] != '\0' ? g_inet_address_new_from_string(bind) : NULL;
	if (any != NULL && g_inet_address_get_is_any(any))
		g_clear_object(&any);
	if (any == NULL)
		any = g_inet_address_new_any(G_SOCKET_FAMILY_IPV6);
	address = g_inet_socket_address_new(any, 0);
	socket = g_socket_new(g_inet_address_get_family(any), G_SOCKET_TYPE_DATAGRAM,
	                      G_SOCKET_PROTOCOL_UDP, error);
	if (socket == NULL)
		return NULL;
	g_socket_set_blocking(socket, FALSE);
	if (!g_socket_bind(socket, address, FALSE, error))
		return NULL;

	self = g_new0(LfDatagramEnd, 1);
	self->server = TRUE;
	self->family = bind == NULL || bind[0] == '\0' || g_inet_address_get_is_any(any)
	               ? 0 : g_inet_address_get_family(any) == G_SOCKET_FAMILY_IPV6 ? 6 : 4;
	self->socket = g_steal_pointer(&socket);
	self->state = LF_DATAGRAM_PENDING;
	self->created_us = g_get_monotonic_time();
	self->next_sequence = 1;
	self->dir = g_strdup(dir);
	self->certificate_path = g_strdup(certificate_path);
	self->key_path = g_strdup(key_path);
	self->peer_pem = g_strdup(peer_pem);
	return self;
}

void
lf_datagram_end_free(LfDatagramEnd *self)
{
	if (self == NULL)
		return;
	g_clear_object(&self->channel);
	if (self->socket != NULL)
		g_socket_close(self->socket, NULL);
	g_clear_object(&self->socket);
	g_free(self->dir);
	g_free(self->certificate_path);
	g_free(self->key_path);
	g_free(self->peer_pem);
	g_free(self);
}

guint8
lf_datagram_end_get_family(LfDatagramEnd *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->family;
}

guint16
lf_datagram_end_get_port(LfDatagramEnd *self)
{
	g_autoptr(GSocketAddress) local = NULL;

	g_return_val_if_fail(self != NULL, 0);
	local = g_socket_get_local_address(self->socket, NULL);
	return local != NULL && G_IS_INET_SOCKET_ADDRESS(local)
	       ? g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(local)) : 0;
}

/*
 * take_peer:
 * The server end's first datagram names its peer: peek at it (the DTLS
 * stack reads it again), connect the socket to its sender and start the
 * handshake with the session's client certificate as the only anchor.
 * FALSE while nothing came.
 */
static gboolean
take_peer(
	LfDatagramEnd  *self,
	GError        **error
){
	static const gchar *const names[] = { "peer.pem", NULL };
	g_autoptr(GSocketAddress) from = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *anchor = NULL;
	GInputVector vector;
	gchar probe[1];
	gint flags;
	gssize got;

	vector.buffer = probe;
	vector.size = sizeof(probe);
	flags = G_SOCKET_MSG_PEEK;
	got = g_socket_receive_message(self->socket, &from, &vector, 1, NULL, NULL, &flags, NULL, &local);
	if (got < 0) {
		if (g_error_matches(local, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
			return FALSE;
		g_propagate_error(error, g_steal_pointer(&local));
		self->state = LF_DATAGRAM_FAILED;
		return FALSE;
	}
	if (from == NULL || !g_socket_connect(self->socket, from, NULL, error)) {
		self->state = LF_DATAGRAM_FAILED;
		return FALSE;
	}
	anchor = g_build_filename(self->dir, names[0], NULL);
	g_unlink(anchor);
	if (lf_online_tls_write_private(anchor, self->peer_pem, error))
		self->channel = lrg_mmo_datagram_new(self->socket, TRUE, NULL, self->certificate_path,
		                                     self->key_path, anchor, error);
	clear_files(self->dir, names, FALSE);
	if (self->channel == NULL) {
		self->state = LF_DATAGRAM_FAILED;
		return FALSE;
	}
	return TRUE;
}

LfDatagramState
lf_datagram_end_advance(
	LfDatagramEnd  *self,
	GError        **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(self != NULL, LF_DATAGRAM_FAILED);

	if (self->state != LF_DATAGRAM_PENDING)
		return self->state;
	if (g_get_monotonic_time() - self->created_us > LF_DATAGRAM_HANDSHAKE_US) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_IO,
		                    "the datagram handshake did not finish in time (UDP blocked?)");
		self->state = LF_DATAGRAM_FAILED;
		return self->state;
	}
	if (self->channel == NULL && (!self->server || !take_peer(self, error)))
		return self->state;
	if (lrg_mmo_datagram_handshake(self->channel, &local)) {
		self->state = LF_DATAGRAM_UP;
		self->up_us = g_get_monotonic_time();
		return self->state;
	}
	if (!g_error_matches(local, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "datagram handshake: %s", local->message);
		self->state = LF_DATAGRAM_FAILED;
	}
	return self->state;
}

LfDatagramState
lf_datagram_end_get_state(LfDatagramEnd *self)
{
	g_return_val_if_fail(self != NULL, LF_DATAGRAM_FAILED);
	return self->state;
}

gint64
lf_datagram_end_get_handshake_us(LfDatagramEnd *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->up_us != 0 ? self->up_us - self->created_us : -1;
}

gboolean
lf_datagram_end_send(
	LfDatagramEnd *self,
	GBytes        *frame
){
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(self != NULL && frame != NULL, FALSE);

	if (self->state != LF_DATAGRAM_UP || g_bytes_get_size(frame) > LF_ONLINE_DATAGRAM_MAX)
		return FALSE;
	/*
	 * a send that would block is not retried later: the caller sends the
	 * same message over TLS now, and a pending datagram would only hold
	 * up the next one (LrgMmoDatagram wants the blocked one again first)
	 */
	if (lrg_mmo_datagram_send(self->channel, self->next_sequence, frame, &error)) {
		self->next_sequence++;
		self->sent++;
		return TRUE;
	}
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK) ||
	    g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PENDING)) {
		self->blocked++;
		/* a new sequence for what comes next: the pending one is given up */
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PENDING))
			self->state = LF_DATAGRAM_FAILED;
		return FALSE;
	}
	g_debug("online datagram: send: %s", error->message);
	self->state = LF_DATAGRAM_FAILED;
	return FALSE;
}

GBytes *
lf_datagram_end_receive(LfDatagramEnd *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	if (self->state != LF_DATAGRAM_UP)
		return NULL;
	for (;;) {
		g_autoptr(GError) error = NULL;
		GBytes *bytes;
		guint64 sequence;

		bytes = lrg_mmo_datagram_receive(self->channel, &sequence, &error);
		if (bytes != NULL) {
			self->received++;
			self->last_receive_us = g_get_monotonic_time();
			return bytes;
		}
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
			return NULL;
		/* a duplicate, a replay or an expired one: dropped, read on */
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA))
			continue;
		g_debug("online datagram: receive: %s", error->message);
		self->state = LF_DATAGRAM_FAILED;
		return NULL;
	}
}

gint64
lf_datagram_end_get_last_receive_us(LfDatagramEnd *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->last_receive_us;
}

void
lf_datagram_end_get_counts(
	LfDatagramEnd *self,
	guint64       *sent,
	guint64       *received,
	guint64       *blocked
){
	g_return_if_fail(self != NULL);
	if (sent != NULL)
		*sent = self->sent;
	if (received != NULL)
		*received = self->received;
	if (blocked != NULL)
		*blocked = self->blocked;
}
