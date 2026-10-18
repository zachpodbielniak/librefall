/*
 * lf-online-tls.h - TLS certificates for librefall servers and clients
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The transport is GIO's TLS (glib-networking) through
 * libregnum's LrgNetServer / LrgNetClient; this header loads the
 * server's certificate and the client's trust anchors, and generates a
 * self-signed certificate (GnuTLS) for a private server or a test.  See
 * docs/online/security.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_TLS_H
#define LF_ONLINE_TLS_H

#include <gio/gio.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_online_tls_generate_self_signed:
 * @hostname: the DNS name clients connect to (also a SAN); "localhost"
 *   adds the 127.0.0.1 and ::1 addresses
 * @days: validity in days, 1 to 3650
 * @certificate_path: where the PEM certificate is written (mode 0644)
 * @key_path: where the PEM private key is written (mode 0600)
 * @error: return location for a #GError
 *
 * Generates an ECDSA P-256 key and a self-signed certificate for
 * @hostname that clients can trust directly (online.ca-file).  Existing
 * files are never overwritten.
 *
 * Returns: %TRUE when both files were written; %LF_ERROR_UNSUPPORTED
 *   when librefall was built without GnuTLS
 */
gboolean
lf_online_tls_generate_self_signed(
	const gchar  *hostname,
	guint         days,
	const gchar  *certificate_path,
	const gchar  *key_path,
	GError      **error
);

/**
 * lf_online_tls_load_certificate:
 * @certificate_path: a PEM certificate (chain)
 * @key_path: its PEM private key
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the server certificate, or %NULL
 *   with %LF_ERROR_CONFIG naming the file
 */
GTlsCertificate *
lf_online_tls_load_certificate(
	const gchar  *certificate_path,
	const gchar  *key_path,
	GError      **error
);

/**
 * lf_online_tls_load_trust:
 * @ca_path: a PEM file of trusted certificates (a self-signed server
 *   certificate, or a private CA)
 * @error: return location for a #GError
 *
 * The client trusts these instead of the system store; host names are
 * still checked.
 *
 * Returns: (transfer full) (nullable): the database, or %NULL with
 *   %LF_ERROR_CONFIG
 */
GTlsDatabase *
lf_online_tls_load_trust(
	const gchar  *ca_path,
	GError      **error
);

G_END_DECLS

#endif /* LF_ONLINE_TLS_H */
