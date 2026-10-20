/*
 * lf-mcp-tools.c - the MCP tools: the game's command registry, plus "resource" and "events"
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  Every listed command of the game's #LrgCommandRegistry
 * (M22 U22.1) is one MCP tool, generated, so a command added to the
 * registry is a tool with nothing written here:
 *
 *   name          the command's name with each '.' made '_' (MCP hosts
 *                 accept ^[a-zA-Z0-9_-]{1,64}$): "window.focus" is
 *                 "window_focus"; a clash takes "__" instead
 *   description   the summary, the long description, the example, and
 *                 for an async command how its outcome arrives
 *   inputSchema   lrg_command_get_input_schema()
 *   hints         READ_ONLY -> readOnlyHint, DESTRUCTIVE -> destructiveHint
 *
 * A call runs lrg_command_registry_invoke() with the origin "mcp".  A
 * completed call answers with its result as JSON text (or isError and
 * the message).  Every command is an mcp-glib deferred tool
 * (mcp_server_add_deferred_tool()): one that takes game time (an async
 * walk, fight, rest, travel) keeps the request open while the game ticks
 * and answers it when it ends, with a progress heartbeat each second when
 * the client gave a progress token; the client cancelling the request
 * cancels the command.  Its outcome is also a "command-completed" event
 * on the events stream (lf_mcp_server_track_call()).
 *
 * Two tools belong to the MCP layer itself, for clients that do not
 * surface resources or notifications to the model (most agent hosts do
 * not); a command with one of these names is served as "game_<name>":
 *
 *   resource   reads one librefall:// resource by name
 *   events     the recorded events after a sequence number (what the
 *              notifications carried), optionally only some kinds
 */

#include "librefall.h"
#include "mcp/lf-mcp-private.h"

#include <string.h>

/* events handed out per call, at most */
#define EVENTS_LIMIT (200)

/* ------------------------------------------------------------------ */
/* schemas                                                              */

static JsonNode *
parse_json(const gchar *text)
{
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;

	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, text, -1, &error))
		g_error("mcp: a built-in schema does not parse: %s", error->message);
	return json_node_copy(json_parser_get_root(parser));
}

/* the "resource" tool's schema: one name out of lf_mcp_resource_names */
static JsonNode *
resource_schema(void)
{
	g_autoptr(GString) text = NULL;
	guint i;

	text = g_string_new("{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\","
	                    "\"description\":\"which resource\",\"enum\":[");
	for (i = 0; lf_mcp_resource_names[i] != NULL; i++)
		g_string_append_printf(text, "%s\"%s\"", i > 0 ? "," : "", lf_mcp_resource_names[i]);
	g_string_append(text, "]}},\"required\":[\"name\"],\"additionalProperties\":false}");
	return parse_json(text->str);
}

#define EVENTS_SCHEMA \
	"{\"type\":\"object\",\"properties\":{" \
	"\"since\":{\"type\":\"integer\",\"minimum\":0,\"description\":\"the last sequence number " \
	"already seen (0: everything still recorded)\"}," \
	"\"kinds\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},\"description\":\"only these " \
	"kinds (message, chat-received, player-died, level-up, entity-died, item-picked-up, " \
	"quest-started, location-enter, ...)\"}," \
	"\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":200,\"description\":\"at most " \
	"this many, the oldest first (default 50)\"}}," \
	"\"additionalProperties\":false}"

/* ------------------------------------------------------------------ */
/* results                                                              */

static McpToolResult *
result_text(
	const gchar *text,
	gboolean     is_error
){
	McpToolResult *result;

	result = mcp_tool_result_new(is_error);
	mcp_tool_result_add_text(result, text);
	return result;
}

static McpToolResult *
call_resource(
	LfMcpServer *self,
	JsonObject  *arguments
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *uri = NULL;
	g_autofree gchar *text = NULL;
	const gchar *name;

	name = arguments != NULL && json_object_has_member(arguments, "name")
	       ? json_object_get_string_member_with_default(arguments, "name", NULL) : NULL;
	if (name == NULL)
		return result_text("resource: give \"name\" (status, vitals, position, map, nearby, inventory, "
		                   "equipment, spells, quests, messages, party, time, info, mcp)", TRUE);
	uri = g_strconcat("librefall://", name, NULL);
	text = lf_mcp_resources_read(self, uri, &error);
	if (text == NULL)
		return result_text(error->message, TRUE);
	return result_text(text, FALSE);
}

/* does @kinds (a JSON array of strings, or NULL) admit @kind? */
static gboolean
kind_wanted(
	JsonArray   *kinds,
	const gchar *kind
){
	guint i;

	if (kinds == NULL || json_array_get_length(kinds) == 0)
		return TRUE;
	for (i = 0; i < json_array_get_length(kinds); i++) {
		JsonNode *node;

		node = json_array_get_element(kinds, i);
		if (JSON_NODE_HOLDS_VALUE(node) && json_node_get_value_type(node) == G_TYPE_STRING &&
		    g_strcmp0(json_node_get_string(node), kind) == 0)
			return TRUE;
	}
	return FALSE;
}

static McpToolResult *
call_events(
	LfMcpServer *self,
	JsonObject  *arguments
){
	g_autoptr(JsonBuilder) b = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autofree gchar *text = NULL;
	JsonArray *kinds;
	GQueue *events;
	GList *link;
	gint64 since;
	gint64 limit;
	gint64 oldest;
	guint64 last;
	guint count;
	gboolean more;

	since = 0;
	limit = 50;
	kinds = NULL;
	if (arguments != NULL) {
		since = json_object_get_int_member_with_default(arguments, "since", 0);
		limit = json_object_get_int_member_with_default(arguments, "limit", 50);
		if (json_object_has_member(arguments, "kinds") &&
		    JSON_NODE_HOLDS_ARRAY(json_object_get_member(arguments, "kinds")))
			kinds = json_object_get_array_member(arguments, "kinds");
	}
	if (since < 0 || limit < 1)
		return result_text("events: \"since\" must be 0 or more and \"limit\" 1 or more", TRUE);
	limit = MIN(limit, EVENTS_LIMIT);

	events = lf_mcp_server_peek_events(self);
	oldest = events->head != NULL ? (gint64)((LfMcpEvent *)events->head->data)->seq : 0;
	b = json_builder_new();
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "events");
	json_builder_begin_array(b);
	count = 0;
	more = FALSE;
	last = (guint64)since;
	for (link = events->head; link != NULL; link = link->next) {
		LfMcpEvent *event;
		JsonNode *node;

		event = (LfMcpEvent *)link->data;
		if ((gint64)event->seq <= since || !kind_wanted(kinds, event->kind))
			continue;
		if ((gint64)count == limit) {
			more = TRUE;
			break;
		}
		node = lf_mcp_event_to_json(event);
		json_builder_add_value(b, node);
		last = event->seq;
		count++;
	}
	json_builder_end_array(b);
	/* "next" is what to pass as since next time; skipped kinds are passed over */
	if (!more)
		last = MAX(last, lf_mcp_server_get_next_seq(self) - 1);
	json_builder_set_member_name(b, "next");
	json_builder_add_int_value(b, (gint64)last);
	json_builder_set_member_name(b, "more");
	json_builder_add_boolean_value(b, more);
	/* events older than the record were dropped: say so */
	json_builder_set_member_name(b, "missed");
	json_builder_add_boolean_value(b, oldest > 0 && since + 1 < oldest);
	json_builder_end_object(b);

	root = json_builder_get_root(b);
	generator = json_generator_new();
	json_generator_set_root(generator, root);
	text = json_generator_to_data(generator, NULL);
	return result_text(text, FALSE);
}

/* ------------------------------------------------------------------ */
/* the registry's commands                                              */

/* the MCP layer's own tools */
static const gchar * const own_tools[] = { "resource", "events", NULL };

/* tool name -> command name, rebuilt by tool_map() */
#define TOOL_MAP_KEY "lf-mcp-tool-map"

/* @command_name as a tool name: '.' -> @dot */
static gchar *
tool_name_for(
	const gchar *command_name,
	const gchar *dot
){
	gchar **parts;
	gchar *name;

	parts = g_strsplit(command_name, ".", -1);
	name = g_strjoinv(dot, parts);
	g_strfreev(parts);
	return name;
}

/*
 * tool_map:
 * The registry's listed commands by tool name, in registry order (the
 * keys of the returned table, and @order when given).  Rebuilt on every
 * call: a registry is small and changes rarely.
 */
static GHashTable *
tool_map(
	LfMcpServer *self,
	GPtrArray   *order
){
	LrgCommandRegistry *registry;
	g_autoptr(GPtrArray) commands = NULL;
	GHashTable *map;
	guint i;

	map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	registry = lf_mcp_server_get_registry(self);
	if (registry == NULL)
		return map;
	commands = lrg_command_registry_list(registry, FALSE);
	for (i = 0; i < commands->len; i++) {
		LrgCommand *command;
		g_autofree gchar *name = NULL;
		g_autofree gchar *prefixed = NULL;

		command = LRG_COMMAND(g_ptr_array_index(commands, i));
		name = tool_name_for(lrg_command_get_name(command), "_");
		if (g_hash_table_contains(map, name)) {
			g_free(name);
			name = tool_name_for(lrg_command_get_name(command), "__");
		}
		if (g_strv_contains(own_tools, name)) {
			prefixed = g_strconcat("game_", name, NULL);
			g_free(name);
			name = g_steal_pointer(&prefixed);
		}
		if (strlen(name) > 64 || g_hash_table_contains(map, name)) {
			g_warning("mcp: command %s has no free tool name; not served", lrg_command_get_name(command));
			continue;
		}
		if (order != NULL)
			g_ptr_array_add(order, g_strdup(name));
		g_hash_table_insert(map, g_steal_pointer(&name), g_strdup(lrg_command_get_name(command)));
	}
	return map;
}

/* the tool a client sees for @command, named @name */
static McpTool *
command_tool(
	LrgCommand  *command,
	const gchar *name
){
	g_autoptr(GString) text = NULL;
	g_autoptr(JsonNode) schema = NULL;
	McpTool *tool;
	LrgCommandFlags flags;

	flags = lrg_command_get_flags(command);
	text = g_string_new(lrg_command_get_summary(command));
	if (lrg_command_get_description(command) != NULL && *lrg_command_get_description(command) != '\0')
		g_string_append_printf(text, "\n\n%s", lrg_command_get_description(command));
	if (lrg_command_get_example(command) != NULL && *lrg_command_get_example(command) != '\0')
		g_string_append_printf(text, "\n\nAs a librefallctl line: %s", lrg_command_get_example(command));
	if ((flags & LRG_COMMAND_FLAG_ASYNC) != 0)
		g_string_append(text, "\n\nTakes game time: the call answers when the command ends (a walk on "
		                      "arrival, a fight when no foe is left), with progress notifications every "
		                      "second when asked for; what happens meanwhile streams through \"events\".");
	tool = mcp_tool_new(name, text->str);
	if (lrg_command_get_group(command) != NULL)
		mcp_tool_set_title(tool, lrg_command_get_name(command));
	schema = lrg_command_get_input_schema(command);
	if (schema != NULL)
		mcp_tool_set_input_schema(tool, schema);
	if ((flags & LRG_COMMAND_FLAG_READ_ONLY) != 0) {
		mcp_tool_set_read_only_hint(tool, TRUE);
	} else {
		mcp_tool_set_read_only_hint(tool, FALSE);
		mcp_tool_set_destructive_hint(tool, (flags & LRG_COMMAND_FLAG_DESTRUCTIVE) != 0);
	}
	/* online, a command reaches other players' world */
	mcp_tool_set_open_world_hint(tool, FALSE);
	return tool;
}

/* a JSON node as compact text */
static gchar *
node_text(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = NULL;

	generator = json_generator_new();
	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/* a finished command call as a tool result: its result, or the error with
 * its kind and JSON-RPC code (isError) */
static McpToolResult *
command_result(LrgCommandCall *call)
{
	McpToolResult *result;

	if (lrg_command_call_get_error(call) != NULL) {
		g_autofree gchar *text = NULL;
		const GError *error;

		error = lrg_command_call_get_error(call);
		text = g_strdup_printf("%s (%s, %d)", error->message,
		                       error->domain == LRG_COMMAND_ERROR
		                       ? lf_enum_to_nick(LRG_TYPE_COMMAND_ERROR, error->code) : "failed",
		                       lrg_command_error_to_jsonrpc_code(error));
		return result_text(text, TRUE);
	}
	result = mcp_tool_result_new(FALSE);
	if (lrg_command_call_get_result(call) == NULL || JSON_NODE_HOLDS_NULL(lrg_command_call_get_result(call))) {
		mcp_tool_result_add_text(result, "{\"ok\":true}");
	} else {
		g_autofree gchar *text = NULL;

		text = node_text(lrg_command_call_get_result(call));
		mcp_tool_result_add_text(result, text);
	}
	return result;
}

/*
 * Pending:
 * A command still running for an MCP tools/call: the game's call and the
 * MCP call it answers.  The MCP request stays open (mcp-glib's deferred
 * tools) until the command completes; meanwhile a heartbeat sends
 * progress once a second when the client asked for it, and the client
 * cancelling the request cancels the command.
 */
typedef struct {
	McpToolCall    *mcp;         /* strong */
	LrgCommandCall *call;        /* strong */
	gchar          *command;
	gulong          completed_handler;
	gulong          cancelled_handler;
	guint           heartbeat;
	gint64          started_us;
} Pending;

static void
pending_free(Pending *pending)
{
	if (pending->completed_handler != 0)
		g_signal_handler_disconnect(pending->call, pending->completed_handler);
	if (pending->cancelled_handler != 0)
		g_signal_handler_disconnect(pending->mcp, pending->cancelled_handler);
	if (pending->heartbeat != 0)
		g_source_remove(pending->heartbeat);
	g_object_unref(pending->mcp);
	g_object_unref(pending->call);
	g_free(pending->command);
	g_free(pending);
}

/* the command ended: the MCP request is answered with its outcome */
static void
on_command_completed(
	LrgCommandCall *call,
	gpointer        user_data
){
	Pending *pending;
	g_autoptr(McpToolResult) result = NULL;

	pending = (Pending *)user_data;
	result = command_result(call);
	mcp_tool_call_return_result(pending->mcp, result);
	pending_free(pending);
}

/* the client cancelled the request (or went away): the command stops */
static void
on_mcp_cancelled(
	McpToolCall *mcp,
	gpointer     user_data
){
	Pending *pending;
	LrgCommandCall *call;

	(void)mcp;
	pending = (Pending *)user_data;
	call = g_object_ref(pending->call);
	pending_free(pending);
	lrg_command_call_cancel(call);
	g_object_unref(call);
}

/* still running: progress = real seconds so far, no total */
static gboolean
on_heartbeat(gpointer user_data)
{
	Pending *pending;
	g_autofree gchar *message = NULL;
	gdouble seconds;

	pending = (Pending *)user_data;
	seconds = (gdouble)(g_get_monotonic_time() - pending->started_us) / G_USEC_PER_SEC;
	message = g_strdup_printf("%s: still running (%.0f s)", pending->command, seconds);
	mcp_tool_call_send_progress(pending->mcp, seconds, 0.0, message);
	return G_SOURCE_CONTINUE;
}

/*
 * on_command_tool:
 * Every registry command is a deferred tool: the command runs through
 * lrg_command_registry_invoke() with the origin "mcp"; one that completes
 * at once is answered at once, one that takes game time (an async walk,
 * fight, rest, travel) answers the same request when it ends.  The
 * outcome is also recorded as a "command-completed" event for the
 * events stream (lf_mcp_server_track_call()).
 */
static void
on_command_tool(
	McpServer   *server,
	McpToolCall *mcp,
	gpointer     user_data
){
	LfMcpServer *self;
	g_autoptr(GHashTable) map = NULL;
	g_autoptr(LrgCommandCall) call = NULL;
	g_autoptr(JsonObject) empty = NULL;
	JsonObject *arguments;
	const gchar *command;
	Pending *pending;

	(void)server;
	self = LF_MCP_SERVER(user_data);
	map = tool_map(self, NULL);
	command = (const gchar *)g_hash_table_lookup(map, mcp_tool_call_get_name(mcp));
	if (command == NULL || lf_mcp_server_get_registry(self) == NULL) {
		g_autoptr(McpToolResult) gone = result_text("no such command any more (tools/list again)", TRUE);

		mcp_tool_call_return_result(mcp, gone);
		return;
	}
	arguments = mcp_tool_call_get_arguments(mcp);
	if (arguments == NULL)
		arguments = empty = json_object_new();
	call = lrg_command_registry_invoke(lf_mcp_server_get_registry(self), command, arguments, "mcp");
	if (lrg_command_call_is_done(call)) {
		g_autoptr(McpToolResult) result = command_result(call);

		mcp_tool_call_return_result(mcp, result);
		return;
	}

	/* --- still running: the request stays open until it ends --- */
	g_free(lf_mcp_server_track_call(self, call));
	pending = g_new0(Pending, 1);
	pending->mcp = g_object_ref(mcp);
	pending->call = g_object_ref(call);
	pending->command = g_strdup(command);
	pending->started_us = g_get_monotonic_time();
	pending->completed_handler = g_signal_connect(call, "completed", G_CALLBACK(on_command_completed), pending);
	pending->cancelled_handler = g_signal_connect(mcp, "cancelled", G_CALLBACK(on_mcp_cancelled), pending);
	if (mcp_tool_call_has_progress_token(mcp))
		pending->heartbeat = g_timeout_add(1000, on_heartbeat, pending);
}

static McpToolResult *
on_tool(
	McpServer   *server,
	const gchar *name,
	JsonObject  *arguments,
	gpointer     user_data
){
	LfMcpServer *self;

	(void)server;
	self = LF_MCP_SERVER(user_data);
	if (g_str_equal(name, "resource"))
		return call_resource(self, arguments);
	if (g_str_equal(name, "events"))
		return call_events(self, arguments);
	return result_text("unknown tool", TRUE);
}

/* ------------------------------------------------------------------ */
/* registration                                                         */

/*
 * add_command_tools:
 * One tool per listed command on @client; the names given are kept on
 * the client (TOOL_MAP_KEY) so lf_mcp_tools_sync() can take them back.
 */
static void
add_command_tools(
	LfMcpServer *self,
	McpServer   *client
){
	g_autoptr(GHashTable) map = NULL;
	g_autoptr(GPtrArray) order = NULL;
	LrgCommandRegistry *registry;
	guint i;

	registry = lf_mcp_server_get_registry(self);
	order = g_ptr_array_new_with_free_func(g_free);
	map = tool_map(self, order);
	for (i = 0; registry != NULL && i < order->len; i++) {
		g_autoptr(McpTool) tool = NULL;
		const gchar *name;
		LrgCommand *command;

		name = (const gchar *)g_ptr_array_index(order, i);
		command = lrg_command_registry_lookup(registry, (const gchar *)g_hash_table_lookup(map, name));
		if (command == NULL)
			continue;
		tool = command_tool(command, name);
		mcp_server_add_deferred_tool(client, tool, on_command_tool, self, NULL);
	}
	g_ptr_array_add(order, NULL);
	g_object_set_data_full(G_OBJECT(client), TOOL_MAP_KEY, g_ptr_array_free(g_steal_pointer(&order), FALSE),
	                       (GDestroyNotify)g_strfreev);
}

void
lf_mcp_tools_register(
	LfMcpServer *self,
	McpServer   *server
){
	g_autoptr(McpTool) resource = NULL;
	g_autoptr(McpTool) events = NULL;
	g_autoptr(JsonNode) resource_input = NULL;
	g_autoptr(JsonNode) events_input = NULL;

	resource = mcp_tool_new("resource", "Read the game state: one of the librefall:// resources as "
	                        "JSON, each the result of the read-only command of the same name (status, "
	                        "vitals, position, map, nearby, inventory, equipment, spells, quests, "
	                        "messages, party, time, info), or mcp (this server).");
	resource_input = resource_schema();
	mcp_tool_set_input_schema(resource, resource_input);
	mcp_tool_set_read_only_hint(resource, TRUE);
	mcp_tool_set_idempotent_hint(resource, TRUE);
	mcp_server_add_tool(server, resource, on_tool, self, NULL);

	events = mcp_tool_new("events", "What happened in the game since a sequence number: messages, "
	                      "chat, deaths, kills, loot, levels, quest steps, places entered, and the "
	                      "outcome of commands that took game time (command-completed).  Pass the "
	                      "returned \"next\" as \"since\" on the next call.");
	events_input = parse_json(EVENTS_SCHEMA);
	mcp_tool_set_input_schema(events, events_input);
	mcp_tool_set_read_only_hint(events, TRUE);
	mcp_server_add_tool(server, events, on_tool, self, NULL);

	/* --- the registry's commands, and the list they were made from --- */
	add_command_tools(self, server);
}

gchar **
lf_mcp_tools_list_names(LfMcpServer *self)
{
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GHashTable) map = NULL;

	names = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(names, g_strdup("resource"));
	g_ptr_array_add(names, g_strdup("events"));
	map = tool_map(self, names);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&names), FALSE);
}

void
lf_mcp_tools_sync(LfMcpServer *self)
{
	GPtrArray *clients;
	guint i;

	clients = lf_mcp_server_peek_clients(self);
	for (i = 0; i < clients->len; i++) {
		McpServer *client;
		gchar **served;
		guint t;

		client = (McpServer *)g_ptr_array_index(clients, i);
		/* drop the command tools this client was given, add the current ones */
		served = (gchar **)g_object_get_data(G_OBJECT(client), TOOL_MAP_KEY);
		for (t = 0; served != NULL && served[t] != NULL; t++)
			mcp_server_remove_tool(client, served[t]);
		add_command_tools(self, client);
		if (mcp_session_get_state(MCP_SESSION(client)) == MCP_SESSION_STATE_READY)
			mcp_server_notify_tools_changed(client);
	}
}
