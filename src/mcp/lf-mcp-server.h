/*
 * lf-mcp-server.h - the game's Model Context Protocol server: AI agents play a character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  #LfMcpServer serves one running game (one
 * #LfSession, one character) to MCP clients on mcp-glib
 * (deps/mcp-glib): the game's command registry as MCP tools, the
 * character's state as resources (librefall://character, inventory,
 * quests, location, messages, nearby), three prompts (play my
 * character, explore a dungeon, grind safely) and the game's events as
 * notifications.  Three transports, any combination:
 *
 *   socket   a Unix socket ($XDG_RUNTIME_DIR/librefall/mcp/<instance>.sock),
 *            any number of clients at once; `librefall-mcp` relays an
 *            MCP client's stdio to it
 *   stdio    stdin/stdout of the game process itself (one client; for a
 *            headless game an MCP client starts directly)
 *   http     MCP over HTTP POST + SSE on a TCP port (loopback by
 *            default; a bearer token is required off loopback)
 *
 * One server per instance: several agents each run (or attach to) their
 * own game, each with its own socket, named by its --profile.  The
 * server runs on the thread's default #GMainContext, which it iterates
 * itself once per game tick (%LF_HOOK_PRE_UPDATE), so a windowed game
 * and a headless one serve alike.  See docs/control/mcp.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MCP_SERVER_H
#define LF_MCP_SERVER_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_MCP_SOCKET_ENV:
 *
 * The environment variable naming the socket `librefall --mcp` listens
 * on and `librefall-mcp` connects to, over the default.
 */
#define LF_MCP_SOCKET_ENV "LIBREFALL_MCP_SOCKET"

/**
 * LF_MCP_TOKEN_ENV:
 *
 * The environment variable holding the bearer token the HTTP transport
 * requires (`--mcp-http`).
 */
#define LF_MCP_TOKEN_ENV "LIBREFALL_MCP_TOKEN"

/**
 * LF_MCP_MESSAGE_HISTORY:
 *
 * How many of the game's recent messages librefall://messages keeps.
 */
#define LF_MCP_MESSAGE_HISTORY (64)

#define LF_TYPE_MCP_SERVER (lf_mcp_server_get_type())

G_DECLARE_FINAL_TYPE(LfMcpServer, lf_mcp_server, LF, MCP_SERVER, GObject)

/**
 * lf_mcp_server_new:
 * @session: the game to serve
 *
 * A server for @session, not listening yet.  It starts recording the
 * game's messages and events at once (for librefall://messages and the
 * notifications) and iterates the default main context every tick of
 * @session.
 *
 * Returns: (transfer full): the server
 */
LfMcpServer *
lf_mcp_server_new(LfSession *session);

/**
 * lf_mcp_server_get_session:
 * @self: an #LfMcpServer
 *
 * Returns: (transfer none): the game served
 */
LfSession *
lf_mcp_server_get_session(LfMcpServer *self);

/**
 * lf_mcp_server_set_instance:
 * @self: an #LfMcpServer
 * @instance: (nullable): the instance name (a --profile), %NULL for the
 *   process id
 *
 * Names the instance: the default socket path and the server name
 * reported to clients use it.  Call before listening.
 */
void
lf_mcp_server_set_instance(
	LfMcpServer *self,
	const gchar *instance
);

/**
 * lf_mcp_server_get_instance:
 * @self: an #LfMcpServer
 *
 * Returns: (transfer none): the instance name (the profile, or
 *   "pid<N>")
 */
const gchar *
lf_mcp_server_get_instance(LfMcpServer *self);

/**
 * lf_mcp_server_set_registry: (skip)
 * @self: an #LfMcpServer
 * @registry: (nullable): the game's command registry (M22 U22.1's
 *   lf_control_get_registry()), %NULL for none
 *
 * The commands clients get as tools: every listed command of @registry
 * (hidden ones left out) becomes one MCP tool with the command's JSON
 * schema, and commands added or removed later are added to or removed
 * from every client (notifications/tools/list_changed).  The registry's
 * events (lrg_command_registry_publish()) become notifications too.
 * Set it before listening.
 */
void
lf_mcp_server_set_registry(
	LfMcpServer        *self,
	LrgCommandRegistry *registry
);

/**
 * lf_mcp_server_get_registry: (skip)
 * @self: an #LfMcpServer
 *
 * Returns: (transfer none) (nullable): the command registry served
 */
LrgCommandRegistry *
lf_mcp_server_get_registry(LfMcpServer *self);

/**
 * lf_mcp_server_listen_socket:
 * @self: an #LfMcpServer
 * @path: (nullable) (type filename): the socket, %NULL for
 *   $LIBREFALL_MCP_SOCKET or lf_mcp_default_socket_path()
 * @error: return location for a #GError
 *
 * Starts serving on a Unix socket, any number of clients at once.  A
 * socket file left by a game that is gone is replaced; one a live game
 * answers on is not (%LF_ERROR_NOT_ALLOWED).
 *
 * Returns: %TRUE when listening
 */
gboolean
lf_mcp_server_listen_socket(
	LfMcpServer  *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_mcp_server_get_socket_path:
 * @self: an #LfMcpServer
 *
 * Returns: (transfer none) (nullable) (type filename): the socket being
 *   listened on
 */
const gchar *
lf_mcp_server_get_socket_path(LfMcpServer *self);

/**
 * lf_mcp_server_serve_stdio:
 * @self: an #LfMcpServer
 * @error: return location for a #GError
 *
 * Serves one client on the process's stdin and stdout.  Nothing else
 * may write to stdout afterwards (main.c sends g_print() to stderr).
 * The client closing stdin requests the game's quit.
 *
 * Returns: %TRUE when serving
 */
gboolean
lf_mcp_server_serve_stdio(
	LfMcpServer  *self,
	GError      **error
);

/**
 * lf_mcp_server_listen_http:
 * @self: an #LfMcpServer
 * @host: (nullable): the address to bind, %NULL for 127.0.0.1
 * @port: the TCP port, 0 for any free one
 * @token: (nullable): the bearer token clients must send, %NULL for
 *   $LIBREFALL_MCP_TOKEN
 * @error: return location for a #GError
 *
 * Serves MCP over HTTP (POST requests, server-sent events).  Binding
 * anything but a loopback address without a token fails
 * (%LF_ERROR_INVALID_DATA): the game would be anyone's to play.
 *
 * Returns: %TRUE when listening
 */
gboolean
lf_mcp_server_listen_http(
	LfMcpServer  *self,
	const gchar  *host,
	guint         port,
	const gchar  *token,
	GError      **error
);

/**
 * lf_mcp_server_get_http_port:
 * @self: an #LfMcpServer
 *
 * Returns: the HTTP port listened on, 0 when not listening
 */
guint
lf_mcp_server_get_http_port(LfMcpServer *self);

/**
 * lf_mcp_server_get_client_count:
 * @self: an #LfMcpServer
 *
 * Returns: how many MCP clients are attached (all transports)
 */
guint
lf_mcp_server_get_client_count(LfMcpServer *self);

/**
 * lf_mcp_server_stop:
 * @self: an #LfMcpServer
 *
 * Closes every transport and client; the socket file is removed.
 * Stopping twice is harmless.
 */
void
lf_mcp_server_stop(LfMcpServer *self);

/**
 * lf_mcp_server_pump:
 * @self: an #LfMcpServer
 *
 * Runs the default main context's ready work without blocking (clients
 * connecting, requests, replies).  The server does this itself once per
 * game tick; a host loop that is not ticking (a paused headless game)
 * calls it.
 */
void
lf_mcp_server_pump(LfMcpServer *self);

/**
 * lf_mcp_server_list_tool_names:
 * @self: an #LfMcpServer
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of the
 *   tools a client sees, in order
 */
gchar **
lf_mcp_server_list_tool_names(LfMcpServer *self);

/**
 * lf_mcp_server_read_resource:
 * @self: an #LfMcpServer
 * @uri: a resource URI (librefall://character, ...)
 * @error: return location for a #GError
 *
 * The resource's JSON text, exactly what resources/read returns
 * (%LF_ERROR_NOT_FOUND for an unknown URI).
 *
 * Returns: (transfer full) (nullable): the JSON text
 */
gchar *
lf_mcp_server_read_resource(
	LfMcpServer  *self,
	const gchar  *uri,
	GError      **error
);

/**
 * lf_mcp_default_socket_path:
 * @instance: an instance name (a profile, or "pid<N>")
 *
 * $XDG_RUNTIME_DIR/librefall/mcp/@instance.sock (the runtime directory
 * falls back to a private one under the temporary directory).
 *
 * Returns: (transfer full) (type filename): the path
 */
gchar *
lf_mcp_default_socket_path(const gchar *instance);

/**
 * lf_mcp_list_instances:
 *
 * The games serving MCP on this machine for this user: every
 * *.sock in the runtime directory's librefall/mcp/ that answers a
 * connection.
 *
 * Returns: (transfer full) (element-type filename): the live sockets'
 *   paths, sorted
 */
GPtrArray *
lf_mcp_list_instances(void);

G_END_DECLS

#endif /* LF_MCP_SERVER_H */
