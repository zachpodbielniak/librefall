/*
 * lf-online-datagram-private.h - one end of the room state's DTLS channel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit (M16): the realm's room state over libregnum's
 * LrgMmoDatagram (mutual DTLS over UDP), beside the TLS stream that
 * stays the authority for everything else.  Private: the client
 * (lf-online-client.c) and the server (lf-server.c) each hold ends.
 * See docs/online/architecture.org, "The datagram channel".
 */

#ifndef LF_ONLINE_DATAGRAM_PRIVATE_H
#define LF_ONLINE_DATAGRAM_PRIVATE_H

#include <gio/gio.h>

G_BEGIN_DECLS

/* how long a channel may take from the offer to the end of its handshake */
#define LF_DATAGRAM_HANDSHAKE_US (10 * G_TIME_SPAN_SECOND)

/* the client's keep-alive (it holds a NAT's mapping open; the server
 * drops a channel it heard nothing on for LF_DATAGRAM_SILENT_US) */
#define LF_DATAGRAM_KEEPALIVE_US (2 * G_TIME_SPAN_SECOND)
#define LF_DATAGRAM_SILENT_US    (10 * G_TIME_SPAN_SECOND)

/* the client gives the channel up after this long without a state on it */
#define LF_DATAGRAM_STARVED_US   (3 * G_TIME_SPAN_SECOND)

/* the replication page budget while a player's channel is up: the
 * page, the state's fields and the frame stay under LF_ONLINE_DATAGRAM_MAX */
#define LF_DATAGRAM_PAGE_BUDGET (900)

/* how long the certificates issued for one session live */
#define LF_DATAGRAM_CERT_SECONDS (24u * 3600u)

typedef enum {
	LF_DATAGRAM_PENDING,   /* waiting for the peer or the handshake */
	LF_DATAGRAM_UP,        /* the handshake is done: data flows */
	LF_DATAGRAM_FAILED     /* timed out or broken: fall back to TLS */
} LfDatagramState;

typedef struct _LfDatagramEnd LfDatagramEnd;

/*
 * lf_datagram_end_new_client:
 * A UDP socket connected to @host:@port (the first of @host's addresses
 * of @family: 4, 6, or 0 for any) and the client end of the DTLS
 * channel: @authority_pem (the server's certificate from the offer) is
 * its only trust anchor, checked for LF_ONLINE_DATAGRAM_IDENTITY;
 * @certificate_pem / @key_pem are the client certificate issued to the
 * session.  The PEM text goes to a private temporary directory only for
 * as long as OpenSSL reads it.
 */
LfDatagramEnd *
lf_datagram_end_new_client(
	const gchar  *host,
	guint16       port,
	guint8        family,
	const gchar  *authority_pem,
	const gchar  *certificate_pem,
	const gchar  *key_pem,
	GError      **error
);

/*
 * lf_datagram_end_new_server:
 * A UDP socket bound to @bind on a free port (an empty or wildcard
 * @bind: a dual-stack socket on every address), not yet connected: the
 * first datagram from the client names the peer (the socket is then
 * connected to it) and starts the server end of the handshake with
 * @certificate_path / @key_path (the server's DTLS certificate) and
 * @peer_pem (the client certificate issued to this session) as the only
 * trust anchor: no other client can finish the handshake.  @dir is a
 * private directory for the peer's anchor while OpenSSL reads it.
 */
LfDatagramEnd *
lf_datagram_end_new_server(
	const gchar  *bind,
	const gchar  *dir,
	const gchar  *certificate_path,
	const gchar  *key_path,
	const gchar  *peer_pem,
	GError      **error
);

void
lf_datagram_end_free(LfDatagramEnd *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDatagramEnd, lf_datagram_end_free)

/* the family a client reaches the server end with: 0 (a dual-stack
 * socket on every address), 4 or 6 (bound to an address of that family) */
guint8
lf_datagram_end_get_family(LfDatagramEnd *self);

/* the local UDP port (the server's is what the offer names) */
guint16
lf_datagram_end_get_port(LfDatagramEnd *self);

/*
 * lf_datagram_end_advance:
 * Runs the handshake (and, on the server, takes the peer from its first
 * datagram); never blocks.  FAILED after LF_DATAGRAM_HANDSHAKE_US or on
 * an error (@error says which), UP once the handshake is done.
 */
LfDatagramState
lf_datagram_end_advance(
	LfDatagramEnd  *self,
	GError        **error
);

LfDatagramState
lf_datagram_end_get_state(LfDatagramEnd *self);

/* microseconds from the end's creation to the end of its handshake, -1 */
gint64
lf_datagram_end_get_handshake_us(LfDatagramEnd *self);

/*
 * lf_datagram_end_send:
 * Sends @frame (at most LF_ONLINE_DATAGRAM_MAX bytes) as the next
 * datagram; FALSE when the channel is not up, the frame is too large or
 * the socket would block (the caller sends it over TLS instead).
 */
gboolean
lf_datagram_end_send(
	LfDatagramEnd *self,
	GBytes        *frame
);

/*
 * lf_datagram_end_receive:
 * The next datagram that came, NULL when none (duplicates and replays
 * are dropped by the channel); a broken channel turns FAILED.
 */
GBytes *
lf_datagram_end_receive(LfDatagramEnd *self);

/* g_get_monotonic_time() of the last datagram received, 0 for none */
gint64
lf_datagram_end_get_last_receive_us(LfDatagramEnd *self);

/* datagrams sent and received, and sends that would have blocked */
void
lf_datagram_end_get_counts(
	LfDatagramEnd *self,
	guint64       *sent,
	guint64       *received,
	guint64       *blocked
);

/*
 * LfServerDatagramStats:
 * What the realm's datagram channels did since it started (the gaps
 * unit; tests and the measurements in docs/online/architecture.org).
 */
typedef struct {
	guint64 offered;       /* channels issued */
	guint64 refused;       /* requests refused (off, no GnuTLS, no socket) */
	guint64 up;            /* handshakes finished on the server's end */
	guint64 handshake_us;  /* their summed time from the offer */
	guint64 fallbacks;     /* channels given up: failed, silent, the client's word */
	guint64 states;        /* room states sent over a channel */
	guint64 bytes;         /* their frames' bytes */
	guint64 too_large;     /* states that went over TLS for their size */
} LfServerDatagramStats;

void
lf_server_get_datagram_stats(
	LfServer              *self,
	LfServerDatagramStats *stats
);

G_END_DECLS

#endif /* LF_ONLINE_DATAGRAM_PRIVATE_H */
