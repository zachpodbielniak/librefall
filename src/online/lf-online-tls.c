/*
 * lf-online-tls.c - TLS certificates for librefall servers and clients
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Certificate generation uses GnuTLS's X.509 API (the
 * same library glib-networking runs on); loading uses GIO.
 */

#include "librefall.h"
#include "online/lf-online-tls-private.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>

#ifdef LF_HAS_GNUTLS
#include <gnutls/gnutls.h>
#include <gnutls/x509.h>
#include <gnutls/crypto.h>
#endif

#ifdef LF_HAS_GNUTLS

/*
 * write_new_file:
 * Creates @path exclusively with @mode and writes @data.  An existing
 * file is an error: a generated key never replaces a configured one.
 */
static gboolean
write_new_file(
	const gchar  *path,
	const guint8 *data,
	gsize         size,
	gint          mode,
	GError      **error
){
	gint fd;
	gsize written;

	fd = g_open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
	if (fd < 0) {
		gint saved;

		saved = errno;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(saved));
		return FALSE;
	}
	written = 0;
	while (written < size) {
		gssize n;

		n = write(fd, data + written, size - written);
		if (n < 0) {
			gint saved;

			saved = errno;
			if (saved == EINTR)
				continue;
			close(fd);
			g_unlink(path);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(saved));
			return FALSE;
		}
		written += (gsize)n;
	}
	if (close(fd) != 0) {
		gint saved;

		saved = errno;
		g_unlink(path);
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(saved));
		return FALSE;
	}
	return TRUE;
}

static gboolean
gnutls_failed(
	gint          result,
	const gchar  *what,
	GError      **error
){
	if (result >= 0)
		return FALSE;
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "TLS certificate: %s: %s", what,
	            gnutls_strerror(result));
	return TRUE;
}

#endif /* LF_HAS_GNUTLS */

gboolean
lf_online_tls_generate_self_signed(
	const gchar  *hostname,
	guint         days,
	const gchar  *certificate_path,
	const gchar  *key_path,
	GError      **error
){
#ifdef LF_HAS_GNUTLS
	gnutls_x509_privkey_t key;
	gnutls_x509_crt_t crt;
	gnutls_datum_t key_pem;
	gnutls_datum_t crt_pem;
	guint8 serial[16];
	time_t now;
	gboolean ok;

	g_return_val_if_fail(hostname != NULL, FALSE);
	g_return_val_if_fail(certificate_path != NULL && key_path != NULL, FALSE);

	if (hostname[0] == '\0' || strlen(hostname) > 253 || days == 0 || days > 3650) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "TLS certificate: a host name and 1 to 3650 days are needed");
		return FALSE;
	}
	if (g_file_test(certificate_path, G_FILE_TEST_EXISTS) ||
	    g_file_test(key_path, G_FILE_TEST_EXISTS)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO,
		            "TLS certificate: %s or %s exists; not overwritten",
		            certificate_path, key_path);
		return FALSE;
	}

	key = NULL;
	crt = NULL;
	key_pem.data = NULL;
	crt_pem.data = NULL;
	ok = FALSE;
	now = time(NULL);

	/* --- the key: ECDSA on P-256 --- */
	if (gnutls_failed(gnutls_x509_privkey_init(&key), "key", error))
		goto out;
	if (gnutls_failed(gnutls_x509_privkey_generate(key, GNUTLS_PK_ECDSA,
	                  GNUTLS_CURVE_TO_BITS(GNUTLS_ECC_CURVE_SECP256R1), 0), "key", error))
		goto out;

	/* --- the certificate: v3, random serial, the host as CN and SAN --- */
	if (gnutls_failed(gnutls_x509_crt_init(&crt), "certificate", error))
		goto out;
	if (gnutls_failed(gnutls_rnd(GNUTLS_RND_NONCE, serial, sizeof(serial)), "serial", error))
		goto out;
	serial[0] &= 0x7f; /* a positive integer */
	serial[0] |= 0x01; /* never zero, never shortened */
	if (gnutls_failed(gnutls_x509_crt_set_version(crt, 3), "version", error) ||
	    gnutls_failed(gnutls_x509_crt_set_serial(crt, serial, sizeof(serial)), "serial", error) ||
	    gnutls_failed(gnutls_x509_crt_set_activation_time(crt, now - 300), "time", error) ||
	    gnutls_failed(gnutls_x509_crt_set_expiration_time(crt, now + (time_t)days * 86400),
	                  "time", error) ||
	    gnutls_failed(gnutls_x509_crt_set_dn_by_oid(crt, GNUTLS_OID_X520_COMMON_NAME, 0,
	                  hostname, (guint)strlen(hostname)), "name", error) ||
	    gnutls_failed(gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_DNSNAME, hostname,
	                  (guint)strlen(hostname), GNUTLS_FSAN_APPEND), "alt name", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key(crt, key), "key", error))
		goto out;

	/* a self-signed trust anchor that is also the server's certificate */
	if (gnutls_failed(gnutls_x509_crt_set_basic_constraints(crt, 1, 0), "constraints", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key_usage(crt, GNUTLS_KEY_DIGITAL_SIGNATURE |
	                  GNUTLS_KEY_KEY_CERT_SIGN), "usage", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key_purpose_oid(crt, GNUTLS_KP_TLS_WWW_SERVER, 0),
	                  "purpose", error))
		goto out;

	if (g_strcmp0(hostname, "localhost") == 0) {
		static const guint8 v4[4] = { 127, 0, 0, 1 };
		static const guint8 v6[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };

		if (gnutls_failed(gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_IPADDRESS, v4,
		                  sizeof(v4), GNUTLS_FSAN_APPEND), "address", error) ||
		    gnutls_failed(gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_IPADDRESS, v6,
		                  sizeof(v6), GNUTLS_FSAN_APPEND), "address", error))
			goto out;
	}

	if (gnutls_failed(gnutls_x509_crt_sign2(crt, crt, key, GNUTLS_DIG_SHA256, 0), "sign", error))
		goto out;

	/* --- PEM out: the key private to the owner --- */
	if (gnutls_failed(gnutls_x509_privkey_export2(key, GNUTLS_X509_FMT_PEM, &key_pem),
	                  "export", error) ||
	    gnutls_failed(gnutls_x509_crt_export2(crt, GNUTLS_X509_FMT_PEM, &crt_pem),
	                  "export", error))
		goto out;
	if (!write_new_file(key_path, key_pem.data, key_pem.size, 0600, error))
		goto out;
	if (!write_new_file(certificate_path, crt_pem.data, crt_pem.size, 0644, error)) {
		g_unlink(key_path);
		goto out;
	}
	ok = TRUE;

out:
	if (key_pem.data != NULL) {
		/* the key's PEM text is a secret: wipe it before freeing */
		memset(key_pem.data, 0, key_pem.size);
		gnutls_free(key_pem.data);
	}
	if (crt_pem.data != NULL)
		gnutls_free(crt_pem.data);
	if (crt != NULL)
		gnutls_x509_crt_deinit(crt);
	if (key != NULL)
		gnutls_x509_privkey_deinit(key);
	return ok;
#else
	(void)hostname;
	(void)days;
	(void)certificate_path;
	(void)key_path;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "librefall was built without GnuTLS (gnutls-devel): cannot generate certificates");
	return FALSE;
#endif
}

GTlsCertificate *
lf_online_tls_load_certificate(
	const gchar  *certificate_path,
	const gchar  *key_path,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	GTlsCertificate *certificate;

	g_return_val_if_fail(certificate_path != NULL && key_path != NULL, NULL);

	certificate = g_tls_certificate_new_from_files(certificate_path, key_path, &local);
	if (certificate == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "TLS certificate %s / %s: %s",
		            certificate_path, key_path, local->message);
	return certificate;
}

GTlsDatabase *
lf_online_tls_load_trust(
	const gchar  *ca_path,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	GTlsDatabase *database;

	g_return_val_if_fail(ca_path != NULL, NULL);

	database = g_tls_file_database_new(ca_path, &local);
	if (database == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "TLS trust %s: %s", ca_path,
		            local->message);
	return database;
}

/* ------------------------------------------------------------------ */
/* The gaps unit: certificates issued in memory (the datagram channel) */

gboolean
lf_online_tls_write_private(
	const gchar  *path,
	const gchar  *text,
	GError      **error
){
#ifdef LF_HAS_GNUTLS
	g_return_val_if_fail(path != NULL && text != NULL, FALSE);
	return write_new_file(path, (const guint8 *)text, strlen(text), 0600, error);
#else
	(void)path;
	(void)text;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "librefall was built without GnuTLS");
	return FALSE;
#endif
}

gboolean
lf_online_tls_issue(
	const gchar  *name,
	guint         seconds,
	gboolean      server,
	gchar       **certificate_pem,
	gchar       **key_pem,
	gint64       *expires,
	GError      **error
){
#ifdef LF_HAS_GNUTLS
	gnutls_x509_privkey_t key;
	gnutls_x509_crt_t crt;
	gnutls_datum_t key_out;
	gnutls_datum_t crt_out;
	guint8 serial[16];
	time_t now;
	gboolean ok;

	g_return_val_if_fail(name != NULL && certificate_pem != NULL && key_pem != NULL, FALSE);

	*certificate_pem = NULL;
	*key_pem = NULL;
	if (name[0] == '\0' || strlen(name) > 253 || seconds == 0 || seconds > 30u * 86400u) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "certificate: a name and 1 second to 30 days are needed");
		return FALSE;
	}
	key = NULL;
	crt = NULL;
	key_out.data = NULL;
	crt_out.data = NULL;
	ok = FALSE;
	now = time(NULL);

	/* --- the key: ECDSA on P-256, fast enough to make one per log-in --- */
	if (gnutls_failed(gnutls_x509_privkey_init(&key), "key", error) ||
	    gnutls_failed(gnutls_x509_privkey_generate(key, GNUTLS_PK_ECDSA,
	                  GNUTLS_CURVE_TO_BITS(GNUTLS_ECC_CURVE_SECP256R1), 0), "key", error))
		goto out;

	/* --- self-signed, its own anchor (keyCertSign: OpenSSL then takes
	 *     it as self-issued), for the server or the client end --- */
	if (gnutls_failed(gnutls_x509_crt_init(&crt), "certificate", error) ||
	    gnutls_failed(gnutls_rnd(GNUTLS_RND_NONCE, serial, sizeof(serial)), "serial", error))
		goto out;
	serial[0] &= 0x7f;
	serial[0] |= 0x01;
	if (gnutls_failed(gnutls_x509_crt_set_version(crt, 3), "version", error) ||
	    gnutls_failed(gnutls_x509_crt_set_serial(crt, serial, sizeof(serial)), "serial", error) ||
	    gnutls_failed(gnutls_x509_crt_set_activation_time(crt, now - 300), "time", error) ||
	    gnutls_failed(gnutls_x509_crt_set_expiration_time(crt, now + (time_t)seconds), "time", error) ||
	    gnutls_failed(gnutls_x509_crt_set_dn_by_oid(crt, GNUTLS_OID_X520_COMMON_NAME, 0, name,
	                  (guint)strlen(name)), "name", error) ||
	    gnutls_failed(gnutls_x509_crt_set_subject_alt_name(crt, GNUTLS_SAN_DNSNAME, name,
	                  (guint)strlen(name), GNUTLS_FSAN_APPEND), "alt name", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key(crt, key), "key", error) ||
	    gnutls_failed(gnutls_x509_crt_set_basic_constraints(crt, 1, 0), "constraints", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key_usage(crt, GNUTLS_KEY_DIGITAL_SIGNATURE |
	                  GNUTLS_KEY_KEY_CERT_SIGN), "usage", error) ||
	    gnutls_failed(gnutls_x509_crt_set_key_purpose_oid(crt, server ? GNUTLS_KP_TLS_WWW_SERVER
	                                                                  : GNUTLS_KP_TLS_WWW_CLIENT, 0),
	                  "purpose", error) ||
	    gnutls_failed(gnutls_x509_crt_sign2(crt, crt, key, GNUTLS_DIG_SHA256, 0), "sign", error) ||
	    gnutls_failed(gnutls_x509_privkey_export2(key, GNUTLS_X509_FMT_PEM, &key_out), "export", error) ||
	    gnutls_failed(gnutls_x509_crt_export2(crt, GNUTLS_X509_FMT_PEM, &crt_out), "export", error))
		goto out;
	*key_pem = g_strndup((const gchar *)key_out.data, key_out.size);
	*certificate_pem = g_strndup((const gchar *)crt_out.data, crt_out.size);
	if (expires != NULL)
		*expires = (gint64)now + (gint64)seconds;
	ok = TRUE;

out:
	if (key_out.data != NULL) {
		memset(key_out.data, 0, key_out.size);
		gnutls_free(key_out.data);
	}
	if (crt_out.data != NULL)
		gnutls_free(crt_out.data);
	if (crt != NULL)
		gnutls_x509_crt_deinit(crt);
	if (key != NULL)
		gnutls_x509_privkey_deinit(key);
	return ok;
#else
	(void)name;
	(void)seconds;
	(void)server;
	*certificate_pem = NULL;
	*key_pem = NULL;
	if (expires != NULL)
		*expires = 0;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "librefall was built without GnuTLS (gnutls-devel): cannot issue certificates");
	return FALSE;
#endif
}
