/*
 * lf-gowl-client.c - a client of gowl's IPC wire protocol
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  Framing (gowl's docs/ipc.org, "The wire protocol"):
 * one JSON value per line, UTF-8, `\n`-terminated, up to 1 MiB; every
 * request with an `id` gets exactly one response line with that id; the
 * events a request causes arrive before its response on a subscribed
 * connection, which is why calls and events use two connections here.
 */

#include "librefall.h"

#include <string.h>

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>

/* the wire's line limit */
#define LINE_MAX_BYTES (1024 * 1024)

G_DEFINE_QUARK(lf-gowl-error-quark, lf_gowl_error)

G_DEFINE_ENUM_TYPE(LfGowlError, lf_gowl_error,
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_PARSE, "parse"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_INVALID_REQUEST, "invalid-request"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_NO_METHOD, "no-method"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_INVALID_PARAMS, "invalid-params"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_INTERNAL, "internal"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_FAILED, "failed"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_NOT_FOUND, "not-found"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_GOWL_ERROR_UNSUPPORTED, "unsupported"))

enum {
	SIGNAL_EVENT,
	SIGNAL_CLOSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfGowlClient {
	GObject            parent_instance;

	gchar             *socket_path;
	gint64             next_id;

	/* the call connection */
	GSocketConnection *call;
	GDataInputStream  *call_in;

	/* the event connection */
	GSocketConnection *events;
	GDataInputStream  *events_in;
	GCancellable      *events_cancel;
};

G_DEFINE_FINAL_TYPE(LfGowlClient, lf_gowl_client, G_TYPE_OBJECT)

gchar *
lf_gowl_client_default_socket(void)
{
	const gchar *env;

	env = g_getenv("GOWL_SOCKET");
	if (env != NULL && *env != '\0')
		return g_strdup(env);
	return g_build_filename(g_get_user_runtime_dir(), "gowl.sock", NULL);
}

static void
drop_call(LfGowlClient *self)
{
	if (self->call != NULL)
		(void)g_io_stream_close(G_IO_STREAM(self->call), NULL, NULL);
	g_clear_object(&self->call_in);
	g_clear_object(&self->call);
}

static void
drop_events(LfGowlClient *self)
{
	if (self->events_cancel != NULL)
		g_cancellable_cancel(self->events_cancel);
	g_clear_object(&self->events_cancel);
	if (self->events != NULL)
		(void)g_io_stream_close(G_IO_STREAM(self->events), NULL, NULL);
	g_clear_object(&self->events_in);
	g_clear_object(&self->events);
}

static void
lf_gowl_client_dispose(GObject *object)
{
	LfGowlClient *self;

	self = LF_GOWL_CLIENT(object);
	drop_events(self);
	drop_call(self);
	G_OBJECT_CLASS(lf_gowl_client_parent_class)->dispose(object);
}

static void
lf_gowl_client_finalize(GObject *object)
{
	g_free(LF_GOWL_CLIENT(object)->socket_path);
	G_OBJECT_CLASS(lf_gowl_client_parent_class)->finalize(object);
}

static void
lf_gowl_client_class_init(LfGowlClientClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_gowl_client_dispose;
	object_class->finalize = lf_gowl_client_finalize;

	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                     0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                     G_TYPE_STRING, JSON_TYPE_OBJECT);
	signals[SIGNAL_CLOSED] = g_signal_new("closed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_gowl_client_init(LfGowlClient *self)
{
	self->next_id = 1;
}

LfGowlClient *
lf_gowl_client_new(const gchar *socket_path)
{
	LfGowlClient *self;

	self = (LfGowlClient *)g_object_new(LF_TYPE_GOWL_CLIENT, NULL);
	self->socket_path = socket_path != NULL ? g_strdup(socket_path) : lf_gowl_client_default_socket();
	return self;
}

const gchar *
lf_gowl_client_get_socket_path(LfGowlClient *self)
{
	g_return_val_if_fail(LF_IS_GOWL_CLIENT(self), NULL);
	return self->socket_path;
}

/* a connection to the socket, its reads and writes timing out */
static GSocketConnection *
open_connection(
	LfGowlClient  *self,
	GError       **error
){
	g_autoptr(GSocketClient) client = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GError) local = NULL;
	GSocketConnection *connection;

	client = g_socket_client_new();
	g_socket_client_set_timeout(client, LF_GOWL_CALL_TIMEOUT);
	address = g_unix_socket_address_new(self->socket_path);
	connection = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, &local);
	if (connection == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "gowl at %s: %s", self->socket_path, local->message);
		return NULL;
	}
	return connection;
}

static GDataInputStream *
line_reader(GSocketConnection *connection)
{
	GDataInputStream *in;

	in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(connection)));
	g_data_input_stream_set_newline_type(in, G_DATA_STREAM_NEWLINE_TYPE_LF);
	return in;
}

/* writes one request line */
static gboolean
send_request(
	GSocketConnection  *connection,
	gint64              id,
	const gchar        *method,
	JsonObject         *params,
	GError            **error
){
	g_autoptr(JsonBuilder) builder = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *line = NULL;

	builder = json_builder_new();
	json_builder_begin_object(builder);
	json_builder_set_member_name(builder, "jsonrpc");
	json_builder_add_string_value(builder, "2.0");
	json_builder_set_member_name(builder, "id");
	json_builder_add_int_value(builder, id);
	json_builder_set_member_name(builder, "method");
	json_builder_add_string_value(builder, method);
	if (params != NULL) {
		JsonNode *node;

		node = json_node_new(JSON_NODE_OBJECT);
		json_node_set_object(node, params);
		json_builder_set_member_name(builder, "params");
		json_builder_add_value(builder, node);
	}
	json_builder_end_object(builder);
	root = json_builder_get_root(builder);
	generator = json_generator_new();
	json_generator_set_root(generator, root);
	text = json_generator_to_data(generator, NULL);
	line = g_strconcat(text, "\n", NULL);
	if (!g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(connection)),
	                               line, strlen(line), NULL, NULL, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "gowl: %s", local->message);
		return FALSE;
	}
	return TRUE;
}

/* reads lines until the response of @id; returns its object */
static JsonObject *
read_response(
	GDataInputStream  *in,
	gint64             id,
	GError           **error
){
	for (;;) {
		g_autofree gchar *line = NULL;
		g_autoptr(JsonParser) parser = NULL;
		g_autoptr(GError) local = NULL;
		JsonNode *root;
		JsonObject *object;
		gsize length;

		line = g_data_input_stream_read_line(in, &length, NULL, &local);
		if (line == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "gowl: %s",
			            local != NULL ? local->message : "the compositor hung up");
			return NULL;
		}
		if (length > LINE_MAX_BYTES) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl: an answer over 1 MiB");
			return NULL;
		}
		parser = json_parser_new();
		if (!json_parser_load_from_data(parser, line, (gssize)length, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl: %s", local->message);
			return NULL;
		}
		root = json_parser_get_root(parser);
		if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
			continue;
		object = json_node_get_object(root);
		/* events (no id) and other answers are not ours */
		if (!json_object_has_member(object, "id") ||
		    json_node_get_value_type(json_object_get_member(object, "id")) != G_TYPE_INT64 ||
		    json_object_get_int_member(object, "id") != id)
			continue;
		return json_object_ref(object);
	}
}

/* the result of a response, or its error */
static JsonNode *
response_result(
	JsonObject  *response,
	const gchar *method,
	GError     **error
){
	if (json_object_has_member(response, "error")) {
		JsonObject *problem;
		gint64 code;
		const gchar *message;

		problem = json_object_get_object_member(response, "error");
		code = problem != NULL && json_object_has_member(problem, "code")
		       ? json_object_get_int_member(problem, "code") : LF_GOWL_ERROR_FAILED;
		message = problem != NULL && json_object_has_member(problem, "message")
		          ? json_object_get_string_member(problem, "message") : "error";
		g_set_error(error, LF_GOWL_ERROR, (gint)code, "gowl %s: %s", method,
		            message != NULL ? message : "error");
		return NULL;
	}
	if (!json_object_has_member(response, "result")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gowl %s: no result", method);
		return NULL;
	}
	return json_node_copy(json_object_get_member(response, "result"));
}

gboolean
lf_gowl_client_connect(
	LfGowlClient  *self,
	GError       **error
){
	g_autoptr(JsonNode) pong = NULL;

	g_return_val_if_fail(LF_IS_GOWL_CLIENT(self), FALSE);

	pong = lf_gowl_client_call(self, "rpc.ping", NULL, error);
	return pong != NULL;
}

gboolean
lf_gowl_client_is_connected(LfGowlClient *self)
{
	g_return_val_if_fail(LF_IS_GOWL_CLIENT(self), FALSE);
	return self->call != NULL;
}

JsonNode *
lf_gowl_client_call(
	LfGowlClient  *self,
	const gchar   *method,
	JsonObject    *params,
	GError       **error
){
	g_autoptr(JsonObject) response = NULL;
	gint64 id;

	g_return_val_if_fail(LF_IS_GOWL_CLIENT(self), NULL);
	g_return_val_if_fail(method != NULL, NULL);

	if (self->call == NULL) {
		self->call = open_connection(self, error);
		if (self->call == NULL)
			return NULL;
		self->call_in = line_reader(self->call);
	}
	id = self->next_id++;
	if (!send_request(self->call, id, method, params, error)) {
		drop_call(self);
		return NULL;
	}
	response = read_response(self->call_in, id, error);
	if (response == NULL) {
		/* a broken or slow connection: the next call starts afresh */
		drop_call(self);
		return NULL;
	}
	return response_result(response, method, error);
}

/* --- events --- */

static void read_next_event(LfGowlClient *self);

/* one line of the event connection; @user_data is a GWeakRef to the
 * client, so a pending read never keeps it alive */
static void
on_event_line(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(LfGowlClient) self = NULL;
	g_autofree gchar *line = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonParser) parser = NULL;
	GWeakRef *weak;
	JsonNode *root;
	gsize length;

	weak = (GWeakRef *)user_data;
	self = (LfGowlClient *)g_weak_ref_get(weak);
	g_weak_ref_clear(weak);
	g_free(weak);
	line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source), result, &length, &error);
	if (self == NULL)
		return;
	if (line == NULL) {
		/* the stream ended: the compositor quit or dropped us */
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) &&
		    G_DATA_INPUT_STREAM(source) == self->events_in) {
			drop_events(self);
			g_signal_emit(self, signals[SIGNAL_CLOSED], 0);
		}
		return;
	}
	parser = json_parser_new();
	if (json_parser_load_from_data(parser, line, (gssize)length, NULL) &&
	    (root = json_parser_get_root(parser)) != NULL && JSON_NODE_HOLDS_OBJECT(root)) {
		JsonObject *object;
		JsonObject *params;

		object = json_node_get_object(root);
		params = json_object_has_member(object, "params") &&
		         JSON_NODE_HOLDS_OBJECT(json_object_get_member(object, "params"))
		         ? json_object_get_object_member(object, "params") : NULL;
		if (g_strcmp0(json_object_has_member(object, "method")
		              ? json_object_get_string_member(object, "method") : NULL, "event") == 0 &&
		    params != NULL && json_object_has_member(params, "event")) {
			JsonObject *data;

			data = json_object_has_member(params, "data") &&
			       JSON_NODE_HOLDS_OBJECT(json_object_get_member(params, "data"))
			       ? json_object_get_object_member(params, "data") : NULL;
			g_signal_emit(self, signals[SIGNAL_EVENT], 0,
			              json_object_get_string_member(params, "event"), data);
		}
	}
	/* a handler may have closed the client or subscribed again */
	if (self->events_in == G_DATA_INPUT_STREAM(source))
		read_next_event(self);
}

static void
read_next_event(LfGowlClient *self)
{
	GWeakRef *weak;

	weak = g_new0(GWeakRef, 1);
	g_weak_ref_init(weak, self);
	g_data_input_stream_read_line_async(self->events_in, G_PRIORITY_DEFAULT, self->events_cancel,
	                                    on_event_line, weak);
}

gboolean
lf_gowl_client_subscribe(
	LfGowlClient         *self,
	const gchar * const  *patterns,
	GError              **error
){
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(JsonObject) response = NULL;
	g_autoptr(JsonNode) result = NULL;
	JsonArray *list;
	gint64 id;
	guint i;

	g_return_val_if_fail(LF_IS_GOWL_CLIENT(self), FALSE);
	g_return_val_if_fail(patterns != NULL, FALSE);

	drop_events(self);
	self->events = open_connection(self, error);
	if (self->events == NULL)
		return FALSE;
	self->events_in = line_reader(self->events);
	self->events_cancel = g_cancellable_new();

	params = json_object_new();
	list = json_array_new();
	for (i = 0; patterns[i] != NULL; i++)
		json_array_add_string_element(list, patterns[i]);
	json_object_set_array_member(params, "events", list);
	id = self->next_id++;
	if (!send_request(self->events, id, "events.subscribe", params, error) ||
	    (response = read_response(self->events_in, id, error)) == NULL ||
	    (result = response_result(response, "events.subscribe", error)) == NULL) {
		drop_events(self);
		return FALSE;
	}
	/* events wait for as long as they take: no timeout from here on */
	g_socket_set_timeout(g_socket_connection_get_socket(self->events), 0);
	read_next_event(self);
	return TRUE;
}

void
lf_gowl_client_close(LfGowlClient *self)
{
	g_return_if_fail(LF_IS_GOWL_CLIENT(self));
	drop_events(self);
	drop_call(self);
}
