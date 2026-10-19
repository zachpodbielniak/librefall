/*
 * test-mcp.c - the game's MCP server, driven by mcp-glib's own client (U22.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A new game in the synthetic world (lf-test-session.h), served by an
 * #LfMcpServer on a Unix socket in a temporary directory; an #McpClient
 * of the same mcp-glib connects to it the way librefall-mcp's clients
 * do.  Server and client share the default main context, which the
 * tests iterate while they wait.  The command registry is a small one
 * of the test's own (an echo, a refusal, an async walk), so the bridge
 * is checked without the game's commands: tools/list against the
 * registry, tools/call round trips (a result, an error, a pending call
 * whose outcome arrives as an event), commands added while a client is
 * attached.  Covered too: the handshake and the capabilities, the
 * MCP-only tools, resources/list and resources/read (and a bad URI),
 * the prompts, the event notifications (log messages and resource
 * updates), the "events" tool's paging, the socket rules (a live game's
 * socket is refused, a dead one's replaced) and the HTTP transport's
 * loopback rule.
 */

#include <librefall.h>
#include <mcp.h>

#include <signal.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gio/gunixsocketaddress.h>

#include "fixtures/lf-test-session.h"

#define STEP (1.0 / 60.0)

/* the fixture's data: serve no command registry */
#define NO_REGISTRY ((gconstpointer)"no-registry")

/* how long a wait may take before the test fails */
#define WAIT_US (10 * G_USEC_PER_SEC)

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LrgCommandRegistry *registry;
	LrgCommandCall     *walking;   /* the async walk's pending call */
	LfMcpServer  *mcp;
	gchar        *dir;        /* short temporary directory for sockets */
	gchar        *path;
	McpClient    *client;
	GSocketConnection *connection;
	/* what the client heard */
	GPtrArray    *logs;       /* JsonNode * (the event objects) */
	GPtrArray    *updated;    /* gchar * (URIs) */
	guint         tools_changed;
} Fx;

/* ------------------------------------------------------------------ */
/* the test's command registry                                          */

/* test.echo TEXT: answers {"text": TEXT, "player": NAME} */
static void
cmd_echo(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	JsonObject *result;
	Fx *f;

	(void)command;
	f = (Fx *)user_data;
	result = json_object_new();
	json_object_set_string_member(result, "text", lrg_command_call_get_string(call, "text"));
	json_object_set_string_member(result, "player", lf_entity_get_name(LF_ENTITY(lf_session_get_player(f->session))));
	lrg_command_call_return_object(call, result);
}

/* test.refuse: always refused */
static void
cmd_refuse(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	(void)command;
	(void)user_data;
	lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "the character is resting");
}

/* test.walk: left pending; the test completes it */
static void
cmd_walk(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	(void)command;
	((Fx *)user_data)->walking = g_object_ref(call);
}

static void
cmd_noop(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	(void)command;
	(void)user_data;
	lrg_command_call_return_value(call, NULL);
}

static LrgCommandRegistry *
make_registry(Fx *f)
{
	LrgCommandRegistry *registry;
	LrgCommand *command;

	registry = lrg_command_registry_new();
	command = lrg_command_registry_add(registry, "test.echo", "test", "Say something back", cmd_echo, f, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_READ_ONLY);
	lrg_command_set_example(command, "test.echo hello");
	lrg_command_add_param_full(command, "text", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "what to say");
	lrg_command_registry_add(registry, "test.refuse", "test", "Always refused", cmd_refuse, f, NULL);
	command = lrg_command_registry_add(registry, "walk-to", "act", "Walk somewhere", cmd_walk, f, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_ASYNC);
	lrg_command_add_param_full(command, "x", LRG_COMMAND_PARAM_NUMBER, LRG_COMMAND_PARAM_FLAG_REQUIRED, "east");
	/* a command named like an MCP-only tool is served under another name */
	lrg_command_registry_add(registry, "events", "observe", "The registry's own events command", cmd_noop, f,
	                         NULL);
	command = lrg_command_registry_add(registry, "secret", "test", "Hidden", cmd_noop, f, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_HIDDEN);
	return registry;
}

/* ------------------------------------------------------------------ */
/* waiting on async calls                                               */

typedef struct {
	GAsyncResult *result;
} Wait;

static void
on_done(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	(void)source;
	((Wait *)user_data)->result = g_object_ref(result);
}

/* iterates the default context until @wait has its result */
static void
wait_for(Wait *wait)
{
	gint64 deadline;

	deadline = g_get_monotonic_time() + WAIT_US;
	while (wait->result == NULL && g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, FALSE);
	g_assert_nonnull(wait->result);
}

/* iterates until @check(@data) holds */
static gboolean
spin_until(
	gboolean (*check)(gpointer data),
	gpointer   data
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + WAIT_US;
	while (!check(data) && g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, FALSE);
	return check(data);
}

/* ------------------------------------------------------------------ */
/* fixture                                                              */

static void
on_log(
	McpClient   *client,
	const gchar *level,
	const gchar *logger,
	JsonNode    *data,
	gpointer     user_data
){
	(void)client;
	(void)level;
	g_assert_cmpstr(logger, ==, "librefall");
	g_ptr_array_add(((Fx *)user_data)->logs, json_node_copy(data));
}

static void
on_updated(
	McpClient   *client,
	const gchar *uri,
	gpointer     user_data
){
	(void)client;
	g_ptr_array_add(((Fx *)user_data)->updated, g_strdup(uri));
}

static void
on_tools_changed(Fx *f)
{
	f->tools_changed++;
}

static gboolean
on_tools_changed_seen(gpointer data)
{
	return ((Fx *)data)->tools_changed > 0;
}

/* a client connected and initialized on the fixture's socket */
static McpClient *
connect_client(
	Fx                 *f,
	GSocketConnection **out_connection
){
	g_autoptr(GSocketClient) socket_client = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(McpStdioTransport) transport = NULL;
	g_autoptr(GError) error = NULL;
	McpClient *client;
	Wait wait = { NULL };

	address = g_unix_socket_address_new(f->path);
	socket_client = g_socket_client_new();
	*out_connection = g_socket_client_connect(socket_client, G_SOCKET_CONNECTABLE(address), NULL, &error);
	g_assert_no_error(error);
	transport = mcp_stdio_transport_new_with_streams(g_io_stream_get_input_stream(G_IO_STREAM(*out_connection)),
	                                                 g_io_stream_get_output_stream(G_IO_STREAM(*out_connection)));
	client = mcp_client_new("test-mcp", "1.0");
	mcp_client_set_transport(client, MCP_TRANSPORT(transport));
	mcp_client_connect_async(client, NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_true(mcp_client_connect_finish(client, wait.result, &error));
	g_assert_no_error(error);
	g_object_unref(wait.result);
	return client;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	lf_ts_world_setup(&f->world);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 5, "saves-dir", saves, "saves-autosave", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);

	/* sockets want short paths: not the isolated home's */
	f->dir = g_dir_make_tmp("lfmcp-XXXXXX", &error);
	g_assert_no_error(error);
	f->path = g_build_filename(f->dir, "game.sock", NULL);
	f->registry = make_registry(f);
	f->mcp = lf_mcp_server_new(f->session);
	lf_mcp_server_set_instance(f->mcp, "fixture");
	/* NO_REGISTRY: the server records the hooks and messages itself */
	if (data != NO_REGISTRY) {
		lf_mcp_server_set_registry(f->mcp, f->registry);
		g_assert_true(lf_mcp_server_get_registry(f->mcp) == f->registry);
	}
	g_assert_true(lf_mcp_server_listen_socket(f->mcp, f->path, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_mcp_server_get_socket_path(f->mcp), ==, f->path);

	f->logs = g_ptr_array_new_with_free_func((GDestroyNotify)json_node_unref);
	f->updated = g_ptr_array_new_with_free_func(g_free);
	f->client = connect_client(f, &f->connection);
	g_signal_connect(f->client, "log-message", G_CALLBACK(on_log), f);
	g_signal_connect(f->client, "resource-updated", G_CALLBACK(on_updated), f);
	g_signal_connect_swapped(f->client, "tools-changed", G_CALLBACK(on_tools_changed), f);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->client);
	if (f->connection != NULL)
		g_io_stream_close(G_IO_STREAM(f->connection), NULL, NULL);
	g_clear_object(&f->connection);
	lf_mcp_server_stop(f->mcp);
	g_assert_false(g_file_test(f->path, G_FILE_TEST_EXISTS));
	/* let the closed sessions finish on the context */
	while (g_main_context_iteration(NULL, FALSE))
		;
	g_clear_object(&f->mcp);
	g_clear_object(&f->walking);
	g_clear_object(&f->registry);
	g_clear_object(&f->session);
	g_rmdir(f->dir);
	g_free(f->dir);
	g_free(f->path);
	g_ptr_array_unref(f->logs);
	g_ptr_array_unref(f->updated);
	lf_ts_world_teardown(&f->world);
}

/* ------------------------------------------------------------------ */
/* helpers on the client                                                */

static McpToolResult *
call_tool(
	Fx          *f,
	const gchar *name,
	const gchar *arguments_json
){
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	JsonObject *arguments;
	McpToolResult *result;
	Wait wait = { NULL };

	arguments = NULL;
	parser = json_parser_new();
	if (arguments_json != NULL) {
		g_assert_true(json_parser_load_from_data(parser, arguments_json, -1, &error));
		arguments = json_node_get_object(json_parser_get_root(parser));
	}
	mcp_client_call_tool_async(f->client, name, arguments, NULL, on_done, &wait);
	wait_for(&wait);
	result = mcp_client_call_tool_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	return result;
}

/* the first text block of a tool result, parsed */
static JsonNode *
result_json(McpToolResult *result)
{
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	JsonArray *content;
	JsonObject *first;

	content = mcp_tool_result_get_content(result);
	g_assert_cmpuint(json_array_get_length(content), >=, 1);
	first = json_array_get_object_element(content, 0);
	g_assert_cmpstr(json_object_get_string_member(first, "type"), ==, "text");
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, json_object_get_string_member(first, "text"), -1, &error));
	g_assert_no_error(error);
	return json_node_copy(json_parser_get_root(parser));
}

static JsonNode *
read_resource(
	Fx          *f,
	const gchar *uri,
	GError     **error
){
	g_autoptr(JsonParser) parser = NULL;
	GList *contents;
	JsonNode *node;
	Wait wait = { NULL };

	mcp_client_read_resource_async(f->client, uri, NULL, on_done, &wait);
	wait_for(&wait);
	contents = mcp_client_read_resource_finish(f->client, wait.result, error);
	g_object_unref(wait.result);
	if (contents == NULL)
		return NULL;
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser,
		mcp_resource_contents_get_text((McpResourceContents *)contents->data), -1, NULL));
	node = json_node_copy(json_parser_get_root(parser));
	g_list_free_full(contents, (GDestroyNotify)mcp_resource_contents_unref);
	return node;
}

/* ------------------------------------------------------------------ */
/* tests                                                                */

static void
test_initialize(
	Fx            *f,
	gconstpointer  data
){
	McpServerCapabilities *caps;

	(void)data;
	caps = mcp_client_get_server_capabilities(f->client);
	g_assert_nonnull(caps);
	g_assert_true(mcp_server_capabilities_get_tools(caps));
	g_assert_true(mcp_server_capabilities_get_resources(caps));
	g_assert_true(mcp_server_capabilities_get_prompts(caps));
	g_assert_true(mcp_server_capabilities_get_logging(caps));
	g_assert_nonnull(mcp_client_get_server_instructions(f->client));
	g_assert_nonnull(strstr(mcp_client_get_server_instructions(f->client), "Daggerfall"));
	g_assert_cmpuint(lf_mcp_server_get_client_count(f->mcp), ==, 1);
	g_assert_cmpstr(lf_mcp_server_get_instance(f->mcp), ==, "fixture");
}

static void
test_tools_list(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) expected = NULL;
	GList *tools;
	GList *l;
	guint i;
	Wait wait = { NULL };

	(void)data;
	expected = lf_mcp_server_list_tool_names(f->mcp);
	g_assert_true(g_strv_contains((const gchar * const *)expected, "resource"));
	g_assert_true(g_strv_contains((const gchar * const *)expected, "events"));
	/* the registry's listed commands, '.' made '_', a clash prefixed, hidden ones not */
	g_assert_true(g_strv_contains((const gchar * const *)expected, "test_echo"));
	g_assert_true(g_strv_contains((const gchar * const *)expected, "test_refuse"));
	g_assert_true(g_strv_contains((const gchar * const *)expected, "walk-to"));
	g_assert_true(g_strv_contains((const gchar * const *)expected, "game_events"));
	g_assert_false(g_strv_contains((const gchar * const *)expected, "secret"));
	g_assert_cmpuint(g_strv_length(expected), ==, 2 + 4);

	mcp_client_list_tools_async(f->client, NULL, on_done, &wait);
	wait_for(&wait);
	tools = mcp_client_list_tools_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	g_assert_cmpuint(g_list_length(tools), ==, g_strv_length(expected));
	for (l = tools; l != NULL; l = l->next) {
		McpTool *tool;
		JsonNode *schema;
		const gchar *name;

		tool = MCP_TOOL(l->data);
		name = mcp_tool_get_name(tool);
		g_assert_true(g_strv_contains((const gchar * const *)expected, name));
		/* MCP hosts accept ^[a-zA-Z0-9_-]{1,64}$ only */
		g_assert_cmpuint(strlen(name), <=, 64);
		for (i = 0; name[i] != '\0'; i++)
			g_assert_true(g_ascii_isalnum(name[i]) || name[i] == '_' || name[i] == '-');
		g_assert_nonnull(mcp_tool_get_description(tool));
		schema = mcp_tool_get_input_schema(tool);
		g_assert_nonnull(schema);
		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(schema), "type"), ==, "object");
		if (g_str_equal(name, "test_echo")) {
			JsonObject *properties;

			/* the registry's own schema and flags */
			properties = json_object_get_object_member(json_node_get_object(schema), "properties");
			g_assert_true(json_object_has_member(properties, "text"));
			g_assert_true(mcp_tool_get_read_only_hint(tool));
			g_assert_nonnull(strstr(mcp_tool_get_description(tool), "test.echo hello"));
		}
		if (g_str_equal(name, "walk-to"))
			g_assert_nonnull(strstr(mcp_tool_get_description(tool), "answers when the command ends"));
	}
	g_list_free_full(tools, g_object_unref);
}

static void
test_tools_call(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(McpToolResult) result = NULL;
	g_autoptr(McpToolResult) bad = NULL;
	g_autoptr(McpToolResult) missing = NULL;
	g_autoptr(JsonNode) sheet = NULL;
	JsonObject *object;

	(void)data;
	result = call_tool(f, "resource", "{\"name\":\"character\"}");
	g_assert_false(mcp_tool_result_get_is_error(result));
	sheet = result_json(result);
	object = json_node_get_object(sheet);
	g_assert_cmpstr(json_object_get_string_member(object, "resource"), ==, "character");
	g_assert_true(json_object_get_boolean_member(object, "present"));
	g_assert_cmpstr(json_object_get_string_member(object, "name"), ==,
	                lf_entity_get_name(LF_ENTITY(lf_session_get_player(f->session))));
	g_assert_cmpint(json_object_get_int_member(object, "health"), ==,
	                lf_entity_get_health(LF_ENTITY(lf_session_get_player(f->session))));
	g_assert_true(json_object_has_member(json_object_get_object_member(object, "attributes"), "strength"));

	/* a resource that does not exist, and none named: errors, not crashes */
	bad = call_tool(f, "resource", "{\"name\":\"treasure\"}");
	g_assert_true(mcp_tool_result_get_is_error(bad));
	missing = call_tool(f, "resource", "{}");
	g_assert_true(mcp_tool_result_get_is_error(missing));

	/* --- a command: the call goes through the registry and back --- */
	{
		g_autoptr(McpToolResult) echo = NULL;
		g_autoptr(McpToolResult) refused = NULL;
		g_autoptr(McpToolResult) bad = NULL;
		g_autoptr(JsonNode) said = NULL;
		JsonArray *content;

		echo = call_tool(f, "test_echo", "{\"text\":\"hail\"}");
		g_assert_false(mcp_tool_result_get_is_error(echo));
		said = result_json(echo);
		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(said), "text"), ==, "hail");
		g_assert_cmpstr(json_object_get_string_member(json_node_get_object(said), "player"), ==,
		                lf_entity_get_name(LF_ENTITY(lf_session_get_player(f->session))));

		/* refused by the game, and refused by the registry's parameter check */
		refused = call_tool(f, "test_refuse", NULL);
		g_assert_true(mcp_tool_result_get_is_error(refused));
		content = mcp_tool_result_get_content(refused);
		g_assert_nonnull(strstr(json_object_get_string_member(json_array_get_object_element(content, 0), "text"),
		                        "the character is resting"));
		g_assert_nonnull(strstr(json_object_get_string_member(json_array_get_object_element(content, 0), "text"),
		                        "refused"));
		bad = call_tool(f, "test_echo", "{\"loud\":true}");
		g_assert_true(mcp_tool_result_get_is_error(bad));
	}
}

static void
on_client_progress(
	McpClient   *client,
	const gchar *token,
	gdouble      progress,
	gdouble      total,
	const gchar *message,
	gpointer     user_data
){
	(void)client;
	(void)progress;
	(void)total;
	g_assert_cmpstr(token, ==, "walk");
	g_assert_nonnull(strstr(message, "walk-to"));
	(*(guint *)user_data)++;
}

/* an async command keeps the request open and answers when it ends,
 * with progress while it runs; the outcome is an event too */
static void
test_tools_async(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(McpToolResult) answered = NULL;
	g_autoptr(McpToolResult) completed = NULL;
	g_autoptr(JsonNode) arrived = NULL;
	g_autoptr(JsonNode) page = NULL;
	g_autoptr(JsonParser) parser = NULL;
	JsonObject *result;
	JsonObject *arguments;
	JsonArray *events;
	JsonObject *outcome;
	guint progress;
	gulong handler;
	Wait wait = { NULL };
	gint64 deadline;

	(void)data;
	progress = 0;
	handler = g_signal_connect(f->client, "progress", G_CALLBACK(on_client_progress), &progress);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, "{\"x\":12.5}", -1, NULL));
	arguments = json_node_get_object(json_parser_get_root(parser));
	mcp_client_call_tool_with_progress_async(f->client, "walk-to", arguments, "walk", NULL, on_done, &wait);

	/* --- the walk runs: no answer yet, a heartbeat each second --- */
	deadline = g_get_monotonic_time() + 3 * G_USEC_PER_SEC / 2;
	while (g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, FALSE);
	g_assert_null(wait.result);
	g_assert_nonnull(f->walking);
	g_assert_false(lrg_command_call_is_done(f->walking));
	g_assert_cmpfloat(lrg_command_call_get_double(f->walking, "x", 0.0), ==, 12.5);
	g_assert_cmpstr(lrg_command_call_get_origin(f->walking), ==, "mcp");
	g_assert_cmpuint(progress, >=, 1);

	/* --- the game finishes the walk: the same request is answered --- */
	result = json_object_new();
	json_object_set_boolean_member(result, "arrived", TRUE);
	lrg_command_call_return_object(f->walking, result);
	wait_for(&wait);
	answered = mcp_client_call_tool_finish(f->client, wait.result, &error);
	g_object_unref(wait.result);
	g_assert_no_error(error);
	g_assert_false(mcp_tool_result_get_is_error(answered));
	arrived = result_json(answered);
	g_assert_true(json_object_get_boolean_member(json_node_get_object(arrived), "arrived"));
	g_signal_handler_disconnect(f->client, handler);

	/* --- and the events stream has its outcome --- */
	completed = call_tool(f, "events", "{\"kinds\":[\"command-completed\"]}");
	page = result_json(completed);
	events = json_object_get_array_member(json_node_get_object(page), "events");
	g_assert_cmpuint(json_array_get_length(events), ==, 1);
	outcome = json_object_get_object_member(json_array_get_object_element(events, 0), "data");
	g_assert_cmpstr(json_object_get_string_member(outcome, "command"), ==, "walk-to");
	g_assert_true(json_object_get_boolean_member(outcome, "ok"));
}

/* the client going away cancels the command it was waiting for */
static void
test_tools_async_cancel(
	Fx            *f,
	gconstpointer  data
){
	Wait wait = { NULL };
	gint64 deadline;

	(void)data;
	mcp_client_call_tool_async(f->client, "walk-to", NULL, NULL, on_done, &wait);
	/* x is required: refused at once */
	wait_for(&wait);
	g_object_unref(wait.result);
	wait.result = NULL;
	{
		g_autoptr(JsonParser) parser = json_parser_new();

		g_assert_true(json_parser_load_from_data(parser, "{\"x\":3}", -1, NULL));
		mcp_client_call_tool_async(f->client, "walk-to", json_node_get_object(json_parser_get_root(parser)),
		                           NULL, on_done, &wait);
		deadline = g_get_monotonic_time() + G_USEC_PER_SEC / 5;
		while (g_get_monotonic_time() < deadline)
			g_main_context_iteration(NULL, FALSE);
	}
	g_assert_nonnull(f->walking);
	g_assert_false(lrg_command_call_is_done(f->walking));
	g_io_stream_close(G_IO_STREAM(f->connection), NULL, NULL);
	deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
	while (!lrg_command_call_is_cancelled(f->walking) && g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, FALSE);
	g_assert_true(lrg_command_call_is_cancelled(f->walking));
	while (wait.result == NULL && g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&wait.result);
}

/* the game's own registry (U22.1's control layer): every listed command
 * is a tool, and a command runs on the synthetic session through MCP */
static void
test_game_registry(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfControl) control = NULL;
	g_autoptr(GPtrArray) commands = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(McpToolResult) status = NULL;
	g_autoptr(McpToolResult) vitals = NULL;
	g_autoptr(JsonNode) parsed = NULL;
	g_autoptr(JsonNode) health = NULL;
	g_auto(GStrv) names = NULL;
	GList *tools;
	guint i;
	Wait wait = { NULL };

	(void)data;
	control = lf_control_new(f->world.config, f->world.hooks);
	lf_control_set_session(control, f->session);
	lf_mcp_server_set_registry(f->mcp, lf_control_get_registry(control));

	/* --- tools/list: the two MCP tools and one per listed command --- */
	commands = lrg_command_registry_list(lf_control_get_registry(control), FALSE);
	g_assert_cmpuint(commands->len, >, 20);
	names = lf_mcp_server_list_tool_names(f->mcp);
	g_assert_cmpuint(g_strv_length(names), ==, commands->len + 2);
	for (i = 0; i < commands->len; i++) {
		g_autofree gchar *expected = NULL;
		gchar **parts;

		parts = g_strsplit(lrg_command_get_name(LRG_COMMAND(g_ptr_array_index(commands, i))), ".", -1);
		expected = g_strjoinv("_", parts);
		g_strfreev(parts);
		g_assert_true(g_strv_contains((const gchar * const *)names, expected));
	}
	g_assert_true(spin_until(on_tools_changed_seen, f));
	mcp_client_list_tools_async(f->client, NULL, on_done, &wait);
	wait_for(&wait);
	tools = mcp_client_list_tools_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	g_assert_cmpuint(g_list_length(tools), ==, commands->len + 2);
	g_list_free_full(tools, g_object_unref);

	/* --- the commands run on the session --- */
	status = call_tool(f, "status", NULL);
	g_assert_false(mcp_tool_result_get_is_error(status));
	parsed = result_json(status);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(json_node_get_object(parsed),
	                                                                           "character"), "name"), ==,
	                lf_entity_get_name(LF_ENTITY(lf_session_get_player(f->session))));
	vitals = call_tool(f, "vitals", NULL);
	health = result_json(vitals);
	g_assert_cmpint(json_object_get_int_member(json_node_get_object(health), "health"), ==,
	                lf_entity_get_health(LF_ENTITY(lf_session_get_player(f->session))));

	lf_mcp_server_set_registry(f->mcp, NULL);
	lf_control_set_session(control, NULL);
}

/* the registry's events are notifications; new commands are new tools */
static void
test_registry_live(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(McpToolResult) result = NULL;
	g_autoptr(JsonNode) page = NULL;
	g_auto(GStrv) names = NULL;
	JsonObject *payload;
	JsonArray *events;
	GList *tools;
	Wait wait = { NULL };

	(void)data;
	/* --- a published event --- */
	payload = json_object_new();
	json_object_set_string_member(payload, "foe", "Rat");
	{
		g_autoptr(JsonNode) node = NULL;

		node = json_node_init_object(json_node_alloc(), payload);
		lrg_command_registry_publish(f->registry, "combat", node);
	}
	json_object_unref(payload);
	lrg_command_registry_publish(f->registry, "tick", NULL);
	result = call_tool(f, "events", "{\"kinds\":[\"combat\",\"tick\"]}");
	page = result_json(result);
	events = json_object_get_array_member(json_node_get_object(page), "events");
	g_assert_cmpuint(json_array_get_length(events), ==, 2);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(
		json_array_get_object_element(events, 0), "data"), "foe"), ==, "Rat");

	/* --- a command added while attached: a new tool, and the client is told --- */
	lrg_command_registry_add(f->registry, "dance", "act", "Dance", cmd_noop, f, NULL);
	names = lf_mcp_server_list_tool_names(f->mcp);
	g_assert_true(g_strv_contains((const gchar * const *)names, "dance"));
	g_assert_true(spin_until(on_tools_changed_seen, f));
	mcp_client_list_tools_async(f->client, NULL, on_done, &wait);
	wait_for(&wait);
	tools = mcp_client_list_tools_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	g_assert_cmpuint(g_list_length(tools), ==, g_strv_length(names));
	g_list_free_full(tools, g_object_unref);

	/* removed again */
	g_assert_true(lrg_command_registry_unregister(f->registry, "dance"));
	g_strfreev(names);
	names = lf_mcp_server_list_tool_names(f->mcp);
	g_assert_false(g_strv_contains((const gchar * const *)names, "dance"));
	{
		g_autoptr(McpToolResult) gone = NULL;
		Wait call = { NULL };

		/* the client's tool list no longer has it: the call is refused */
		mcp_client_call_tool_async(f->client, "dance", NULL, NULL, on_done, &call);
		wait_for(&call);
		gone = mcp_client_call_tool_finish(f->client, call.result, &error);
		g_object_unref(call.result);
		g_assert_null(gone);
		g_assert_error(error, MCP_ERROR, MCP_ERROR_METHOD_NOT_FOUND);
	}
}

static void
test_resources(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) inventory = NULL;
	g_autoptr(JsonNode) location = NULL;
	g_autoptr(JsonNode) nearby = NULL;
	g_autoptr(JsonNode) quests = NULL;
	g_autoptr(JsonNode) instance = NULL;
	g_autoptr(JsonNode) none = NULL;
	g_autofree gchar *direct = NULL;
	GList *resources;
	GList *l;
	guint found;
	Wait wait = { NULL };
	LfEntity *player;

	(void)data;
	mcp_client_list_resources_async(f->client, NULL, on_done, &wait);
	wait_for(&wait);
	resources = mcp_client_list_resources_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	found = 0;
	for (l = resources; l != NULL; l = l->next) {
		const gchar *uri;

		uri = mcp_resource_get_uri(MCP_RESOURCE(l->data));
		g_assert_true(g_str_has_prefix(uri, "librefall://"));
		g_assert_cmpstr(mcp_resource_get_mime_type(MCP_RESOURCE(l->data)), ==, "application/json");
		found++;
	}
	g_assert_cmpuint(found, ==, 7);
	g_list_free_full(resources, g_object_unref);

	/* --- the inventory: the quick character's items, their sum of weights --- */
	player = LF_ENTITY(lf_session_get_player(f->session));
	inventory = read_resource(f, "librefall://inventory", &error);
	g_assert_no_error(error);
	g_assert_cmpint(json_object_get_int_member(json_node_get_object(inventory), "count"), ==,
	                (gint64)lf_item_collection_get_count(lf_entity_get_items(player)));
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(json_node_get_object(inventory), "items")),
	                 ==, lf_item_collection_get_count(lf_entity_get_items(player)));
	g_assert_cmpint(json_object_get_int_member(json_node_get_object(inventory), "gold"), ==,
	                lf_entity_get_gold(player));

	/* --- the location: the fixture starts in the dungeon --- */
	location = read_resource(f, "librefall://location", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(location), "space"), ==, "dungeon");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(location), "place"), ==, LF_TS_DUNGEON_NAME);
	g_assert_true(json_object_has_member(json_node_get_object(location), "date"));

	/* --- nearby and quests answer with their arrays --- */
	nearby = read_resource(f, "librefall://nearby", &error);
	g_assert_no_error(error);
	g_assert_true(json_object_has_member(json_node_get_object(nearby), "creatures"));
	g_assert_true(json_object_has_member(json_node_get_object(nearby), "loot"));
	quests = read_resource(f, "librefall://quests", &error);
	g_assert_no_error(error);
	g_assert_true(json_object_has_member(json_node_get_object(quests), "journal"));
	instance = read_resource(f, "librefall://instance", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(instance), "instance"), ==, "fixture");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(instance), "socket"), ==, f->path);

	/* --- an unknown URI is an error to the client and to C --- */
	none = read_resource(f, "librefall://treasure", &error);
	g_assert_null(none);
	g_assert_nonnull(error);
	g_clear_error(&error);
	direct = lf_mcp_server_read_resource(f->mcp, "librefall://treasure", &error);
	g_assert_null(direct);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_prompts(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(McpPromptResult) result = NULL;
	g_autoptr(JsonNode) json = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GHashTable) arguments = NULL;
	GList *prompts;
	GList *l;
	guint count;
	Wait wait = { NULL };
	Wait got = { NULL };

	(void)data;
	mcp_client_list_prompts_async(f->client, NULL, on_done, &wait);
	wait_for(&wait);
	prompts = mcp_client_list_prompts_finish(f->client, wait.result, &error);
	g_assert_no_error(error);
	g_object_unref(wait.result);
	count = 0;
	for (l = prompts; l != NULL; l = l->next) {
		const gchar *name;

		name = mcp_prompt_get_name(MCP_PROMPT(l->data));
		g_assert_true(g_str_equal(name, "play-my-character") || g_str_equal(name, "explore-dungeon") ||
		              g_str_equal(name, "grind-safely"));
		count++;
	}
	g_assert_cmpuint(count, ==, 3);
	g_list_free_full(prompts, g_object_unref);

	/* the plan ends with the character as it stands, and honours its arguments */
	arguments = g_hash_table_new(g_str_hash, g_str_equal);
	g_hash_table_insert(arguments, (gpointer)"minutes", (gpointer)"15");
	mcp_client_get_prompt_async(f->client, "grind-safely", arguments, NULL, on_done, &got);
	wait_for(&got);
	result = mcp_client_get_prompt_finish(f->client, got.result, &error);
	g_assert_no_error(error);
	g_object_unref(got.result);
	json = mcp_prompt_result_to_json(result);
	generator = json_generator_new();
	json_generator_set_root(generator, json);
	text = json_generator_to_data(generator, NULL);
	g_assert_nonnull(strstr(text, "15 minutes"));
	g_assert_nonnull(strstr(text, "Right now:"));
	g_assert_nonnull(strstr(text, lf_entity_get_name(LF_ENTITY(lf_session_get_player(f->session)))));
}

static gboolean
has_message_event(gpointer data)
{
	Fx *f;
	guint i;

	f = (Fx *)data;
	for (i = 0; i < f->logs->len; i++) {
		JsonObject *event;

		event = json_node_get_object((JsonNode *)g_ptr_array_index(f->logs, i));
		if (g_strcmp0(json_object_get_string_member(event, "event"), "message") == 0)
			return TRUE;
	}
	return FALSE;
}

static gboolean
has_messages_update(gpointer data)
{
	Fx *f;
	guint i;

	f = (Fx *)data;
	for (i = 0; i < f->updated->len; i++)
		if (g_str_equal((const gchar *)g_ptr_array_index(f->updated, i), "librefall://messages"))
			return TRUE;
	return FALSE;
}

static void
test_notifications(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) messages = NULL;
	g_autoptr(McpToolResult) first = NULL;
	g_autoptr(McpToolResult) second = NULL;
	g_autoptr(McpToolResult) filtered = NULL;
	g_autoptr(JsonNode) page = NULL;
	g_autoptr(JsonNode) rest = NULL;
	g_autoptr(JsonNode) only = NULL;
	g_autofree gchar *since = NULL;
	JsonArray *events;
	JsonObject *last;
	Wait wait = { NULL };
	guint i;

	(void)data;
	mcp_client_subscribe_resource_async(f->client, "librefall://messages", NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_true(mcp_client_subscribe_resource_finish(f->client, wait.result, &error));
	g_assert_no_error(error);
	g_object_unref(wait.result);

	/* --- a message on screen: a log notification and an update --- */
	lf_session_post_message(f->session, "The rat bites you.");
	g_assert_true(spin_until(has_message_event, f));
	g_assert_true(spin_until(has_messages_update, f));
	messages = read_resource(f, "librefall://messages", &error);
	g_assert_no_error(error);
	events = json_object_get_array_member(json_node_get_object(messages), "messages");
	g_assert_cmpuint(json_array_get_length(events), >=, 1);
	last = json_array_get_object_element(events, json_array_get_length(events) - 1);
	g_assert_cmpstr(json_object_get_string_member(last, "text"), ==, "The rat bites you.");
	g_assert_cmpstr(json_object_get_string_member(last, "kind"), ==, "message");

	/* --- a hook point the server listens to becomes an event too --- */
	{
		g_autoptr(LfHookEvent) level = NULL;

		level = lf_hook_event_new(LF_HOOK_LEVEL_UP);
		lf_hook_event_set_int(level, "level", 2);
		lf_hook_bus_emit(f->world.hooks, level);
	}

	/* --- the events tool pages through the record --- */
	for (i = 0; i < 5; i++) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("line %u", i);
		lf_session_post_message(f->session, text);
	}
	first = call_tool(f, "events", "{\"since\":0,\"limit\":3}");
	page = result_json(first);
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(json_node_get_object(page), "events")), ==, 3);
	g_assert_true(json_object_get_boolean_member(json_node_get_object(page), "more"));
	g_assert_false(json_object_get_boolean_member(json_node_get_object(page), "missed"));
	since = g_strdup_printf("{\"since\":%" G_GINT64_FORMAT "}",
	                        json_object_get_int_member(json_node_get_object(page), "next"));
	second = call_tool(f, "events", since);
	rest = result_json(second);
	g_assert_false(json_object_get_boolean_member(json_node_get_object(rest), "more"));
	events = json_object_get_array_member(json_node_get_object(rest), "events");
	g_assert_cmpuint(json_array_get_length(events), >=, 4);
	last = json_array_get_object_element(events, json_array_get_length(events) - 1);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(last, "data"), "text"), ==, "line 4");

	/* only some kinds */
	filtered = call_tool(f, "events", "{\"kinds\":[\"level-up\"]}");
	only = result_json(filtered);
	events = json_object_get_array_member(json_node_get_object(only), "events");
	g_assert_cmpuint(json_array_get_length(events), ==, 1);
	last = json_array_get_object_element(events, 0);
	g_assert_cmpstr(json_object_get_string_member(last, "event"), ==, "level-up");
	g_assert_cmpint(json_object_get_int_member(json_object_get_object_member(last, "data"), "level"), ==, 2);
}

/* with a registry, the control layer's stream is the source: no doubles */
static void
test_notifications_registry(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) messages = NULL;
	g_autoptr(McpToolResult) all = NULL;
	g_autoptr(JsonNode) page = NULL;
	JsonArray *events;
	JsonArray *lines;
	JsonObject *payload;
	guint i;

	(void)data;
	/* what the control layer covers is not recorded from the hooks too */
	lf_session_post_message(f->session, "not twice");
	{
		g_autoptr(LfHookEvent) level = NULL;
		g_autoptr(LfHookEvent) picked = NULL;

		level = lf_hook_event_new(LF_HOOK_LEVEL_UP);
		lf_hook_bus_emit(f->world.hooks, level);
		/* ... while what it does not cover still is */
		picked = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
		lf_hook_event_set_string(picked, "name", "Dagger");
		lf_hook_bus_emit(f->world.hooks, picked);
	}
	/* the control layer's message and chat topics */
	payload = json_object_new();
	json_object_set_string_member(payload, "text", "You feel rested.");
	{
		g_autoptr(JsonNode) node = NULL;

		node = json_node_init_object(json_node_alloc(), payload);
		lrg_command_registry_publish(f->registry, "messages", node);
	}
	json_object_unref(payload);
	payload = json_object_new();
	json_object_set_string_member(payload, "text", "well met");
	json_object_set_string_member(payload, "sender", "wren");
	json_object_set_string_member(payload, "channel", "say");
	{
		g_autoptr(JsonNode) node = NULL;

		node = json_node_init_object(json_node_alloc(), payload);
		lrg_command_registry_publish(f->registry, "chat", node);
	}
	json_object_unref(payload);

	all = call_tool(f, "events", "{}");
	page = result_json(all);
	events = json_object_get_array_member(json_node_get_object(page), "events");
	g_assert_cmpuint(json_array_get_length(events), ==, 3);
	for (i = 0; i < json_array_get_length(events); i++) {
		const gchar *kind;

		kind = json_object_get_string_member(json_array_get_object_element(events, i), "event");
		g_assert_true(g_str_equal(kind, "item-picked-up") || g_str_equal(kind, "messages") ||
		              g_str_equal(kind, "chat"));
	}

	/* librefall://messages reads both topics */
	messages = read_resource(f, "librefall://messages", &error);
	g_assert_no_error(error);
	lines = json_object_get_array_member(json_node_get_object(messages), "messages");
	g_assert_cmpuint(json_array_get_length(lines), ==, 2);
	g_assert_cmpstr(json_object_get_string_member(json_array_get_object_element(lines, 0), "text"), ==,
	                "You feel rested.");
	g_assert_cmpstr(json_object_get_string_member(json_array_get_object_element(lines, 1), "kind"), ==, "chat");
	g_assert_cmpstr(json_object_get_string_member(json_array_get_object_element(lines, 1), "from"), ==, "wren");
}

/* a second game on a live socket is refused; a dead game's file is replaced */
static void
test_socket_rules(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfMcpServer) second = NULL;
	g_autoptr(LfMcpServer) third = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *stale = NULL;
	g_autoptr(GPtrArray) games = NULL;

	(void)data;
	second = lf_mcp_server_new(f->session);
	g_assert_false(lf_mcp_server_listen_socket(second, f->path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a plain file is not a socket: never deleted */
	stale = g_build_filename(f->dir, "stale.sock", NULL);
	g_assert_true(g_file_set_contents(stale, "", 0, NULL));
	third = lf_mcp_server_new(f->session);
	g_assert_false(lf_mcp_server_listen_socket(third, stale, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_test(stale, G_FILE_TEST_EXISTS));
	g_assert_cmpint(g_unlink(stale), ==, 0);

	/* a socket a crashed game left (bound, then closed without unlinking) */
	{
		g_autoptr(GSocket) dead = NULL;
		g_autoptr(GSocketAddress) address = NULL;

		dead = g_socket_new(G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, &error);
		g_assert_no_error(error);
		address = g_unix_socket_address_new(stale);
		g_assert_true(g_socket_bind(dead, address, FALSE, &error));
		g_assert_no_error(error);
		g_socket_close(dead, NULL);
	}
	g_assert_true(g_file_test(stale, G_FILE_TEST_EXISTS));
	g_assert_true(lf_mcp_server_listen_socket(third, stale, &error));
	g_assert_no_error(error);
	lf_mcp_server_stop(third);
	g_assert_false(g_file_test(stale, G_FILE_TEST_EXISTS));
	lf_mcp_server_stop(third);

	/* a path too long for a Unix socket */
	{
		g_autoptr(LfMcpServer) fourth = NULL;
		g_autofree gchar *deep = NULL;

		deep = g_strnfill(120, 'x');
		fourth = lf_mcp_server_new(f->session);
		g_assert_false(lf_mcp_server_listen_socket(fourth, deep, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* the default path is in the runtime directory and listed while live */
	{
		g_autoptr(LfMcpServer) named = NULL;
		g_autofree gchar *expected = NULL;
		gboolean listed;
		guint i;

		named = lf_mcp_server_new(f->session);
		lf_mcp_server_set_instance(named, "test-mcp-list");
		expected = lf_mcp_default_socket_path("test-mcp-list");
		g_assert_true(g_str_has_suffix(expected, "/mcp/test-mcp-list.sock"));
		g_assert_true(lf_mcp_server_listen_socket(named, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpstr(lf_mcp_server_get_socket_path(named), ==, expected);
		games = lf_mcp_list_instances();
		listed = FALSE;
		for (i = 0; i < games->len; i++)
			listed = listed || g_str_equal((const gchar *)g_ptr_array_index(games, i), expected);
		g_assert_true(listed);
		lf_mcp_server_stop(named);
		g_assert_false(g_file_test(expected, G_FILE_TEST_EXISTS));
	}
}

/* HTTP: loopback without a token, nothing else without one */
static void
test_http(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfMcpServer) http = NULL;
	g_autoptr(LfMcpServer) open = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	g_unsetenv(LF_MCP_TOKEN_ENV);
	open = lf_mcp_server_new(f->session);
	g_assert_false(lf_mcp_server_listen_http(open, "0.0.0.0", 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_mcp_server_get_http_port(open), ==, 0);

	http = lf_mcp_server_new(f->session);
	g_assert_true(lf_mcp_server_listen_http(http, NULL, 0, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mcp_server_get_http_port(http), >, 0);
	g_assert_false(lf_mcp_server_listen_http(http, NULL, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	lf_mcp_server_stop(http);
	g_assert_cmpuint(lf_mcp_server_get_http_port(http), ==, 0);
}

/* the server keeps recording while the game steps, and pumps on its own */
static void
test_pump_on_tick(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint64 before;
	guint i;
	Wait wait = { NULL };

	(void)data;
	before = lf_session_get_tick_count(f->session);
	/* the request is answered while only the game's ticks run the context */
	mcp_client_ping_async(f->client, NULL, on_done, &wait);
	for (i = 0; i < 600 && wait.result == NULL; i++)
		lf_session_step(f->session, STEP);
	g_assert_nonnull(wait.result);
	g_assert_true(mcp_client_ping_finish(f->client, wait.result, &error));
	g_assert_no_error(error);
	g_object_unref(wait.result);
	g_assert_cmpuint(lf_session_get_tick_count(f->session), >, before);
}

/* SIGTERM: a headless game on the synthetic world quits cleanly (status
 * 0) and removes its control and MCP sockets */
static void
test_sigterm(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess) game = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *binary = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *control = NULL;
	g_autofree gchar *mcp = NULL;
	guint i;

	(void)data;
	self = g_file_read_link("/proc/self/exe", NULL);
	tests = g_path_get_dirname(self);
	out = g_path_get_dirname(tests);
	binary = g_build_filename(out, "librefall", NULL);
	saves = g_build_filename(f->world.root, "saves-sigterm", NULL);
	control = g_build_filename(f->dir, "librefall", "sig.sock", NULL);
	mcp = g_build_filename(f->dir, "librefall", "mcp", "sig.sock", NULL);

	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE);
	g_subprocess_launcher_setenv(launcher, "XDG_RUNTIME_DIR", f->dir, TRUE);
	g_subprocess_launcher_setenv(launcher, LF_INSTALL_ENV, f->world.arena2, TRUE);
	/* the game's own XDG tree, under the fixture's */
	{
		const gchar *const xdg[] = { "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME" };
		guint x;

		for (x = 0; x < G_N_ELEMENTS(xdg); x++) {
			g_autofree gchar *path = g_build_filename(f->world.root, "sigterm-home", xdg[x], NULL);

			g_assert_cmpint(g_mkdir_with_parents(path, 0700), ==, 0);
			g_subprocess_launcher_setenv(launcher, xdg[x], path, TRUE);
		}
	}
	game = g_subprocess_launcher_spawn(launcher, &error, binary, "--no-c-config", "--no-yaml-config", "--no-mods",
	                                   "--headless", "-s", "control.instance=sig", "--new-game", "--quick-start",
	                                   "--saves-dir", saves, "--mcp", NULL);
	g_assert_no_error(error);
	for (i = 0; i < 600 && !(g_file_test(control, G_FILE_TEST_EXISTS) && g_file_test(mcp, G_FILE_TEST_EXISTS));
	     i++)
		g_usleep(G_USEC_PER_SEC / 20);
	g_assert_true(g_file_test(control, G_FILE_TEST_EXISTS));
	g_assert_true(g_file_test(mcp, G_FILE_TEST_EXISTS));

	g_subprocess_send_signal(game, SIGTERM);
	g_assert_true(g_subprocess_wait(game, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(g_subprocess_get_if_exited(game));
	g_assert_cmpint(g_subprocess_get_exit_status(game), ==, 0);
	g_assert_false(g_file_test(control, G_FILE_TEST_EXISTS));
	g_assert_false(g_file_test(mcp, G_FILE_TEST_EXISTS));
	{
		g_autofree gchar *dir = g_build_filename(f->dir, "librefall", "mcp", NULL);
		g_autofree gchar *parent = g_build_filename(f->dir, "librefall", NULL);

		g_rmdir(dir);
		g_rmdir(parent);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/mcp/initialize", Fx, NULL, fx_setup, test_initialize, fx_teardown);
	g_test_add("/mcp/tools/list", Fx, NULL, fx_setup, test_tools_list, fx_teardown);
	g_test_add("/mcp/tools/call", Fx, NULL, fx_setup, test_tools_call, fx_teardown);
	g_test_add("/mcp/tools/async", Fx, NULL, fx_setup, test_tools_async, fx_teardown);
	g_test_add("/mcp/tools/async-cancel", Fx, NULL, fx_setup, test_tools_async_cancel, fx_teardown);
	g_test_add("/mcp/tools/registry-live", Fx, NULL, fx_setup, test_registry_live, fx_teardown);
	g_test_add("/mcp/tools/game-registry", Fx, NULL, fx_setup, test_game_registry, fx_teardown);
	g_test_add("/mcp/resources", Fx, NULL, fx_setup, test_resources, fx_teardown);
	g_test_add("/mcp/prompts", Fx, NULL, fx_setup, test_prompts, fx_teardown);
	g_test_add("/mcp/notifications", Fx, NO_REGISTRY, fx_setup, test_notifications, fx_teardown);
	g_test_add("/mcp/notifications/registry", Fx, NULL, fx_setup, test_notifications_registry, fx_teardown);
	g_test_add("/mcp/socket-rules", Fx, NULL, fx_setup, test_socket_rules, fx_teardown);
	g_test_add("/mcp/http", Fx, NULL, fx_setup, test_http, fx_teardown);
	g_test_add("/mcp/pump-on-tick", Fx, NULL, fx_setup, test_pump_on_tick, fx_teardown);
	g_test_add("/mcp/sigterm", Fx, NULL, fx_setup, test_sigterm, fx_teardown);
	return g_test_run();
}
