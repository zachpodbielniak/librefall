/*
 * lf-gowl-client.h - a small client of the gowl compositor's IPC wire
 *                    protocol (JSON-RPC 2.0, one object per line)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  gowl (the author's GObject Wayland compositor, also
 * embedded in cmacs as `cmacs --gowl`) listens on a Unix socket:
 * `$GOWL_SOCKET`, else `$XDG_RUNTIME_DIR/gowl.sock`.  This client speaks
 * its wire protocol directly (no `gowl-msg` subprocess): one connection
 * for calls, answered in order (lf_gowl_client_call(), blocking with a
 * timeout), and a second one subscribed to events, read asynchronously
 * from the thread-default main context (#LfGowlClient::event).  It is
 * self-contained (GIO and json-glib only), so it could move into a
 * library of its own when a second program wants it; see
 * docs/control/multibox-layouts.org ("The gowl client").
 *
 * Errors the compositor answers come back in the %LF_GOWL_ERROR domain
 * with the wire's code (-32001 no such window, -32002 refused, ...);
 * a socket that cannot be reached or hangs up is %LF_ERROR_IO.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GOWL_CLIENT_H
#define LF_GOWL_CLIENT_H

#include <glib-object.h>
#include <json-glib/json-glib.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_GOWL_ERROR:
 * The error domain of the compositor's answers.
 */
#define LF_GOWL_ERROR (lf_gowl_error_quark())

/**
 * lf_gowl_error_quark:
 *
 * Returns: the %LF_GOWL_ERROR quark
 */
GQuark
lf_gowl_error_quark(void);

/**
 * LfGowlError:
 * @LF_GOWL_ERROR_PARSE: the request was not JSON (-32700)
 * @LF_GOWL_ERROR_INVALID_REQUEST: not a request (-32600)
 * @LF_GOWL_ERROR_NO_METHOD: no such method (-32601)
 * @LF_GOWL_ERROR_INVALID_PARAMS: a bad parameter (-32602)
 * @LF_GOWL_ERROR_INTERNAL: a compositor fault (-32603)
 * @LF_GOWL_ERROR_FAILED: the method failed (-32000)
 * @LF_GOWL_ERROR_NOT_FOUND: no such window, output or layout (-32001)
 * @LF_GOWL_ERROR_REFUSED: refused (locked, an embedded window) (-32002)
 * @LF_GOWL_ERROR_UNSUPPORTED: not in this build (-32003)
 *
 * The wire protocol's error codes, used as the %LF_GOWL_ERROR codes.
 */
typedef enum {
	LF_GOWL_ERROR_PARSE = -32700,
	LF_GOWL_ERROR_INVALID_REQUEST = -32600,
	LF_GOWL_ERROR_NO_METHOD = -32601,
	LF_GOWL_ERROR_INVALID_PARAMS = -32602,
	LF_GOWL_ERROR_INTERNAL = -32603,
	LF_GOWL_ERROR_FAILED = -32000,
	LF_GOWL_ERROR_NOT_FOUND = -32001,
	LF_GOWL_ERROR_REFUSED = -32002,
	LF_GOWL_ERROR_UNSUPPORTED = -32003
} LfGowlError;

GType lf_gowl_error_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GOWL_ERROR (lf_gowl_error_get_type())

/**
 * LF_GOWL_CALL_TIMEOUT:
 * Seconds a call waits for its answer.
 */
#define LF_GOWL_CALL_TIMEOUT (3)

#define LF_TYPE_GOWL_CLIENT (lf_gowl_client_get_type())
G_DECLARE_FINAL_TYPE(LfGowlClient, lf_gowl_client, LF, GOWL_CLIENT, GObject)

/**
 * lf_gowl_client_default_socket:
 *
 * Returns: (transfer full): `$GOWL_SOCKET` when set, else `gowl.sock` in
 *   the user's runtime directory
 */
gchar *
lf_gowl_client_default_socket(void);

/**
 * lf_gowl_client_new:
 * @socket_path: (nullable): the compositor's socket, %NULL for
 *   lf_gowl_client_default_socket()
 *
 * Nothing is connected until the first call (or
 * lf_gowl_client_connect()).
 *
 * Returns: (transfer full): a new client
 */
LfGowlClient *
lf_gowl_client_new(const gchar *socket_path);

/**
 * lf_gowl_client_get_socket_path:
 * @self: an #LfGowlClient
 *
 * Returns: (transfer none): the socket it talks to
 */
const gchar *
lf_gowl_client_get_socket_path(LfGowlClient *self);

/**
 * lf_gowl_client_connect:
 * @self: an #LfGowlClient
 * @error: return location for a #GError
 *
 * Opens the call connection and checks the compositor answers
 * (`rpc.ping`).
 *
 * Returns: %TRUE when gowl answered; %FALSE with %LF_ERROR_IO when
 *   nothing listens, or the call's error
 */
gboolean
lf_gowl_client_connect(
	LfGowlClient  *self,
	GError       **error
);

/**
 * lf_gowl_client_is_connected:
 * @self: an #LfGowlClient
 *
 * Returns: whether the call connection is open
 */
gboolean
lf_gowl_client_is_connected(LfGowlClient *self);

/**
 * lf_gowl_client_call:
 * @self: an #LfGowlClient
 * @method: a wire method ("gowl.state", "layout.apply")
 * @params: (nullable): its parameters
 * @error: return location for a #GError
 *
 * Sends one request and waits (at most %LF_GOWL_CALL_TIMEOUT seconds)
 * for the answer carrying its id, skipping any other line.  Connects
 * first when needed; a connection that broke is dropped, so the next
 * call reconnects.
 *
 * Returns: (transfer full) (nullable): the result (a JSON null is a
 *   null node, not %NULL); %NULL with the compositor's error in
 *   %LF_GOWL_ERROR, or %LF_ERROR_IO / %LF_ERROR_INVALID_DATA for the
 *   transport
 */
JsonNode *
lf_gowl_client_call(
	LfGowlClient  *self,
	const gchar   *method,
	JsonObject    *params,
	GError       **error
);

/**
 * lf_gowl_client_subscribe:
 * @self: an #LfGowlClient
 * @patterns: (array zero-terminated=1): event name globs ("window.*")
 * @error: return location for a #GError
 *
 * Opens the event connection (replacing an earlier one) and subscribes
 * to @patterns; events then arrive as #LfGowlClient::event from the
 * thread-default main context of this call.  When the compositor hangs
 * up, #LfGowlClient::closed is emitted.
 *
 * Returns: %TRUE when subscribed
 */
gboolean
lf_gowl_client_subscribe(
	LfGowlClient         *self,
	const gchar * const  *patterns,
	GError              **error
);

/**
 * lf_gowl_client_close:
 * @self: an #LfGowlClient
 *
 * Closes both connections (no #LfGowlClient::closed for this).
 */
void
lf_gowl_client_close(LfGowlClient *self);

/**
 * LfGowlClient::event:
 * @client: the #LfGowlClient
 * @name: the event's name ("window.added")
 * @data: (nullable): its `data` object
 *
 * An event the compositor pushed on the subscribed connection.
 */

/**
 * LfGowlClient::closed:
 * @client: the #LfGowlClient
 *
 * The event connection ended (the compositor quit or dropped it).
 */

G_END_DECLS

#endif /* LF_GOWL_CLIENT_H */
