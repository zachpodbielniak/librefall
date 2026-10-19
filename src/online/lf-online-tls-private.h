/*
 * lf-online-tls-private.h - certificates issued in memory (the gaps unit)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private: the datagram channel's certificates (lf-online-datagram.c).
 */

#ifndef LF_ONLINE_TLS_PRIVATE_H
#define LF_ONLINE_TLS_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * lf_online_tls_issue:
 * A fresh ECDSA P-256 key and a self-signed certificate for @name (its
 * CN and DNS name) valid @seconds from now (five minutes back for clock
 * skew), usable as its own trust anchor, for a TLS server (@server) or
 * client, as PEM text in @certificate_pem and @key_pem (the caller wipes
 * and frees the key).  The datagram channel pins both ends' certificates
 * this way: each is the other's only authority.  @expires is when it
 * ends (Unix seconds).  LF_ERROR_UNSUPPORTED without GnuTLS.
 */
gboolean
lf_online_tls_issue(
	const gchar  *name,
	guint         seconds,
	gboolean      server,
	gchar       **certificate_pem,
	gchar       **key_pem,
	gint64       *expires,
	GError      **error
);

/*
 * lf_online_tls_write_private:
 * Writes @text to a new file @path readable by its owner only (0600);
 * FALSE when it exists or cannot be written.
 */
gboolean
lf_online_tls_write_private(
	const gchar  *path,
	const gchar  *text,
	GError      **error
);

G_END_DECLS

#endif /* LF_ONLINE_TLS_PRIVATE_H */
