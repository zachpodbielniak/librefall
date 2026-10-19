/*
 * lf-mcp-private.h - the MCP server's parts that speak mcp-glib (not installed, not scanned)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  lf-mcp-server.c owns the transports and the clients;
 * the other files fill each client's #McpServer:
 *
 *   lf-mcp-tools.c       the tools (the command registry, plus the two
 *                        MCP-only tools "resource" and "events")
 *   lf-mcp-resources.c   librefall://character ... as JSON text
 *   lf-mcp-prompts.c     play-my-character, explore-dungeon, grind-safely
 *
 * The public header (lf-mcp-server.h) keeps mcp-glib's types out of the
 * Librefall-1 API; this one is where they meet.
 */

#ifndef LF_MCP_PRIVATE_H
#define LF_MCP_PRIVATE_H

#include <glib-object.h>
#include <json-glib/json-glib.h>
#include <mcp.h>

#include "mcp/lf-mcp-server.h"

G_BEGIN_DECLS

/* how many events the "events" tool can still hand out */
#define LF_MCP_EVENT_HISTORY (256)

/*
 * LfMcpEvent:
 * One thing that happened in the game, as the notifications and the
 * "events" tool give it: a sequence number (from 1, never reused), the
 * tick and game seconds it happened at, a kind ("message", "chat", or a
 * hook point nick such as "level-up") and its fields as a JSON object.
 */
typedef struct {
	guint64   seq;
	guint64   tick;
	gdouble   time;
	gchar    *kind;
	JsonNode *data;    /* an object */
} LfMcpEvent;

/* --- lf-mcp-server.c: what the other parts read --- */

/* the recorded events, oldest first (LfMcpEvent *) */
GQueue *
lf_mcp_server_peek_events(LfMcpServer *self);

/* the sequence number the next event gets */
guint64
lf_mcp_server_get_next_seq(LfMcpServer *self);

/* the JSON object of one event (a new node) */
JsonNode *
lf_mcp_event_to_json(const LfMcpEvent *event);

/* records an event of @kind; @data (an object node, or NULL) is taken */
void
lf_mcp_server_record(
	LfMcpServer *self,
	const gchar *kind,
	JsonNode    *data
);

/* follows a pending command call; its completion is recorded as a
 * "command-completed" event.  Returns its id ("c<N>"), owned by the
 * caller */
gchar *
lf_mcp_server_track_call(
	LfMcpServer    *self,
	LrgCommandCall *call
);

/* the clients (McpServer *) served now */
GPtrArray *
lf_mcp_server_peek_clients(LfMcpServer *self);

/* --- lf-mcp-tools.c --- */

/* registers every tool on @server */
void
lf_mcp_tools_register(
	LfMcpServer *self,
	McpServer   *server
);

/* the names lf_mcp_tools_register() registers, in order */
gchar **
lf_mcp_tools_list_names(LfMcpServer *self);

/* the registry's command list changed: every client gets the new tool
 * list (added and removed tools, notifications/tools/list_changed) */
void
lf_mcp_tools_sync(LfMcpServer *self);

/* --- lf-mcp-resources.c --- */

/* the resource names (character, inventory, ...), NULL-terminated */
extern const gchar * const lf_mcp_resource_names[];

/* registers every resource on @server */
void
lf_mcp_resources_register(
	LfMcpServer *self,
	McpServer   *server
);

/* the JSON text of a resource, by URI ("librefall://character") */
gchar *
lf_mcp_resources_read(
	LfMcpServer  *self,
	const gchar  *uri,
	GError      **error
);

/* the URIs an event of @kind changes (static strings, NULL-terminated) */
const gchar * const *
lf_mcp_resources_for_event(const gchar *kind);

/* --- lf-mcp-prompts.c --- */

/* registers the prompts on @server */
void
lf_mcp_prompts_register(
	LfMcpServer *self,
	McpServer   *server
);

/* the prompt names, NULL-terminated */
extern const gchar * const lf_mcp_prompt_names[];

G_END_DECLS

#endif /* LF_MCP_PRIVATE_H */
