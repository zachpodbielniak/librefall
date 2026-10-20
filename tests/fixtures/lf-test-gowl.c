/*
 * lf-test-gowl.c - a stand-in for the gowl compositor's IPC socket
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  Blocking GIO in threads of its own, so the code under
 * test may call it synchronously from the main thread.
 */

#include "lf-test-gowl.h"

#include <string.h>

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>

typedef struct {
	gint64  id;
	gint    pid;
	gchar  *title;
	guint   tags;
	gint    x;
	gint    y;
	gint    width;
	gint    height;
	gboolean floating;
	gchar  *monitor;
} Window;

typedef struct {
	gchar   *name;
	gint     x;
	gint     y;
	gint     width;
	gint     height;
	gint     bar;
	gboolean focused;
	gboolean enabled;
	guint    tags;
} Monitor;

typedef struct {
	LfTestGowl        *owner;
	GSocketConnection *connection;
	GMutex             write_lock;
	gboolean           subscribed;
	GThread           *thread;
} Conn;

struct _LfTestGowl {
	gchar          *path;
	GSocketListener *listener;
	GCancellable   *cancel;
	GThread        *accept_thread;
	GMutex          lock;
	GPtrArray      *windows;    /* Window */
	GPtrArray      *monitors;   /* Monitor */
	GPtrArray      *conns;      /* Conn */
	GHashTable     *calls;      /* method -> GPtrArray of JsonObject */
	gint64          next_window;
	gint64          seq;
};

static void
window_free(Window *window)
{
	g_free(window->title);
	g_free(window->monitor);
	g_free(window);
}

static void
monitor_free(Monitor *monitor)
{
	g_free(monitor->name);
	g_free(monitor);
}

static gchar *
node_line(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = NULL;
	g_autofree gchar *text = NULL;

	generator = json_generator_new();
	json_generator_set_root(generator, node);
	text = json_generator_to_data(generator, NULL);
	return g_strconcat(text, "\n", NULL);
}

static void
conn_write(
	Conn       *conn,
	JsonObject *object
){
	g_autoptr(JsonNode) node = NULL;
	g_autofree gchar *line = NULL;

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, object);
	line = node_line(node);
	g_mutex_lock(&conn->write_lock);
	(void)g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(conn->connection)),
	                                line, strlen(line), NULL, NULL, NULL);
	g_mutex_unlock(&conn->write_lock);
}

/* --- objects (the lock held) --- */

static JsonObject *
window_object(Window *window)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_int_member(object, "id", window->id);
	json_object_set_string_member(object, "app_id", "");
	json_object_set_string_member(object, "title", window->title);
	json_object_set_int_member(object, "pid", window->pid);
	json_object_set_string_member(object, "monitor", window->monitor != NULL ? window->monitor : "DP-1");
	json_object_set_int_member(object, "tags", window->tags);
	json_object_set_int_member(object, "x", window->x);
	json_object_set_int_member(object, "y", window->y);
	json_object_set_int_member(object, "width", window->width);
	json_object_set_int_member(object, "height", window->height);
	json_object_set_boolean_member(object, "floating", window->floating);
	json_object_set_null_member(object, "parent");
	json_object_set_boolean_member(object, "embedded", FALSE);
	return object;
}

static JsonObject *
monitor_object(Monitor *monitor)
{
	JsonObject *object;
	JsonObject *area;

	object = json_object_new();
	json_object_set_string_member(object, "name", monitor->name);
	json_object_set_boolean_member(object, "focused", monitor->focused);
	json_object_set_boolean_member(object, "enabled", monitor->enabled);
	json_object_set_int_member(object, "x", monitor->x);
	json_object_set_int_member(object, "y", monitor->y);
	json_object_set_int_member(object, "width", monitor->width);
	json_object_set_int_member(object, "height", monitor->height);
	area = json_object_new();
	json_object_set_int_member(area, "x", monitor->x);
	json_object_set_int_member(area, "y", monitor->y + monitor->bar);
	json_object_set_int_member(area, "width", monitor->width);
	json_object_set_int_member(area, "height", monitor->height - monitor->bar);
	json_object_set_object_member(object, "area", area);
	json_object_set_int_member(object, "tags", monitor->tags);
	return object;
}

static Window *
find_window(
	LfTestGowl *self,
	gint64      id
){
	guint i;

	for (i = 0; i < self->windows->len; i++) {
		Window *window;

		window = (Window *)g_ptr_array_index(self->windows, i);
		if (window->id == id)
			return window;
	}
	return NULL;
}

/* --- events --- */

static void
push_locked(
	LfTestGowl  *self,
	const gchar *event,
	JsonObject  *data
){
	guint i;

	for (i = 0; i < self->conns->len; i++) {
		g_autoptr(JsonObject) message = NULL;
		JsonObject *params;
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		if (!conn->subscribed)
			continue;
		message = json_object_new();
		json_object_set_string_member(message, "jsonrpc", "2.0");
		json_object_set_string_member(message, "method", "event");
		params = json_object_new();
		json_object_set_string_member(params, "event", event);
		json_object_set_int_member(params, "seq", ++self->seq);
		json_object_set_int_member(params, "time", g_get_real_time() / 1000);
		json_object_set_object_member(params, "data", json_object_ref(data));
		json_object_set_object_member(message, "params", params);
		conn_write(conn, message);
	}
}

void
lf_test_gowl_push(
	LfTestGowl  *self,
	const gchar *event,
	JsonObject  *data
){
	g_mutex_lock(&self->lock);
	push_locked(self, event, data);
	g_mutex_unlock(&self->lock);
}

/* --- methods (the lock held) --- */

static JsonNode *
error_result(
	gint64       code,
	const gchar *message,
	JsonObject **error_out
){
	*error_out = json_object_new();
	json_object_set_int_member(*error_out, "code", code);
	json_object_set_string_member(*error_out, "message", message);
	return NULL;
}

static JsonNode *
dispatch(
	LfTestGowl  *self,
	Conn        *conn,
	const gchar *method,
	JsonObject  *params,
	JsonObject **error_out
){
	JsonNode *result;
	guint i;

	result = NULL;
	if (g_strcmp0(method, "rpc.ping") == 0) {
		result = json_node_new(JSON_NODE_VALUE);
		json_node_set_string(result, "pong");
	} else if (g_strcmp0(method, "events.subscribe") == 0) {
		JsonObject *object;

		conn->subscribed = TRUE;
		object = json_object_new();
		json_object_set_boolean_member(object, "subscribed", TRUE);
		result = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(result, object);
	} else if (g_strcmp0(method, "monitors.list") == 0) {
		JsonArray *list;

		list = json_array_new();
		for (i = 0; i < self->monitors->len; i++)
			json_array_add_object_element(list, monitor_object((Monitor *)g_ptr_array_index(self->monitors, i)));
		result = json_node_new(JSON_NODE_ARRAY);
		json_node_take_array(result, list);
	} else if (g_strcmp0(method, "windows.list") == 0) {
		JsonArray *list;

		list = json_array_new();
		for (i = 0; i < self->windows->len; i++)
			json_array_add_object_element(list, window_object((Window *)g_ptr_array_index(self->windows, i)));
		result = json_node_new(JSON_NODE_ARRAY);
		json_node_take_array(result, list);
	} else if (g_strcmp0(method, "layout.apply") == 0) {
		JsonArray *entries;
		JsonArray *list;

		entries = params != NULL && json_object_has_member(params, "windows")
		          ? json_object_get_array_member(params, "windows") : NULL;
		if (entries == NULL)
			return error_result(-32602, "windows is required", error_out);
		/* all or nothing: every window must exist */
		for (i = 0; i < json_array_get_length(entries); i++) {
			if (find_window(self, json_object_get_int_member(json_array_get_object_element(entries, i), "id")) == NULL)
				return error_result(-32001, "no such window", error_out);
		}
		list = json_array_new();
		for (i = 0; i < json_array_get_length(entries); i++) {
			g_autoptr(JsonObject) changed = NULL;
			JsonObject *entry;
			JsonArray *what;
			Window *window;

			entry = json_array_get_object_element(entries, i);
			window = find_window(self, json_object_get_int_member(entry, "id"));
			window->x = (gint)json_object_get_int_member(entry, "x");
			window->y = (gint)json_object_get_int_member(entry, "y");
			window->width = (gint)json_object_get_int_member(entry, "width");
			window->height = (gint)json_object_get_int_member(entry, "height");
			window->floating = TRUE;
			if (json_object_has_member(entry, "monitor")) {
				g_free(window->monitor);
				window->monitor = g_strdup(json_object_get_string_member(entry, "monitor"));
			}
			json_array_add_object_element(list, window_object(window));
			/* gowl announces the move */
			changed = json_object_new();
			json_object_set_int_member(changed, "id", window->id);
			what = json_array_new();
			json_array_add_string_element(what, "geometry");
			json_object_set_array_member(changed, "changed", what);
			json_object_set_object_member(changed, "window", window_object(window));
			push_locked(self, "window.changed", changed);
		}
		result = json_node_new(JSON_NODE_ARRAY);
		json_node_take_array(result, list);
	} else if (g_strcmp0(method, "spawn") == 0) {
		JsonObject *object;

		/* nothing is started: a pid to match by */
		if (params == NULL || !json_object_has_member(params, "argv"))
			return error_result(-32602, "spawn needs 'argv' or 'command'", error_out);
		object = json_object_new();
		json_object_set_int_member(object, "pid", 4242);
		result = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(result, object);
	} else if (g_strcmp0(method, "window.set_geometry") == 0 ||
	           g_strcmp0(method, "window.send_to_monitor") == 0) {
		g_autoptr(JsonObject) changed = NULL;
		JsonArray *what;
		Window *window;
		const gchar *monitor;

		window = params != NULL ? find_window(self, json_object_get_int_member(params, "id")) : NULL;
		if (window == NULL)
			return error_result(-32001, "no such window", error_out);
		if (g_strcmp0(method, "window.set_geometry") == 0) {
			if (json_object_has_member(params, "x"))
				window->x = (gint)json_object_get_int_member(params, "x");
			if (json_object_has_member(params, "y"))
				window->y = (gint)json_object_get_int_member(params, "y");
			if (json_object_has_member(params, "width"))
				window->width = (gint)json_object_get_int_member(params, "width");
			if (json_object_has_member(params, "height"))
				window->height = (gint)json_object_get_int_member(params, "height");
			window->floating = TRUE;
		} else {
			if (!json_object_has_member(params, "monitor"))
				return error_result(-32602, "window.send_to_monitor needs 'monitor'", error_out);
			monitor = json_object_get_string_member(params, "monitor");
			g_free(window->monitor);
			window->monitor = g_strdup(monitor);
			if (json_object_has_member(params, "tags"))
				window->tags = (guint)json_object_get_int_member(params, "tags");
		}
		changed = json_object_new();
		json_object_set_int_member(changed, "id", window->id);
		what = json_array_new();
		json_array_add_string_element(what, g_strcmp0(method, "window.set_geometry") == 0
		                              ? "geometry" : "monitor");
		json_object_set_array_member(changed, "changed", what);
		json_object_set_object_member(changed, "window", window_object(window));
		push_locked(self, "window.changed", changed);
		result = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(result, window_object(window));
	} else if (g_strcmp0(method, "window.set_tags") == 0 || g_strcmp0(method, "window.focus") == 0) {
		Window *window;

		window = params != NULL ? find_window(self, json_object_get_int_member(params, "id")) : NULL;
		if (window == NULL)
			return error_result(-32001, "no such window", error_out);
		if (g_strcmp0(method, "window.set_tags") == 0)
			window->tags = (guint)json_object_get_int_member(params, "tags");
		result = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(result, window_object(window));
	} else {
		return error_result(-32601, "no such method", error_out);
	}
	return result;
}

static gpointer
conn_thread(gpointer data)
{
	Conn *conn;
	LfTestGowl *self;
	g_autoptr(GDataInputStream) in = NULL;

	conn = (Conn *)data;
	self = conn->owner;
	in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(conn->connection)));
	for (;;) {
		g_autofree gchar *line = NULL;
		g_autoptr(JsonParser) parser = NULL;
		g_autoptr(JsonObject) response = NULL;
		JsonObject *request;
		JsonObject *problem;
		JsonNode *result;
		const gchar *method;
		JsonObject *params;
		gsize length;

		line = g_data_input_stream_read_line(in, &length, self->cancel, NULL);
		if (line == NULL)
			break;
		parser = json_parser_new();
		if (!json_parser_load_from_data(parser, line, (gssize)length, NULL) ||
		    !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
			continue;
		request = json_node_get_object(json_parser_get_root(parser));
		method = json_object_get_string_member(request, "method");
		params = json_object_has_member(request, "params") ? json_object_get_object_member(request, "params") : NULL;

		problem = NULL;
		g_mutex_lock(&self->lock);
		{
			GPtrArray *calls;

			calls = (GPtrArray *)g_hash_table_lookup(self->calls, method);
			if (calls == NULL) {
				calls = g_ptr_array_new_with_free_func((GDestroyNotify)json_object_unref);
				g_hash_table_replace(self->calls, g_strdup(method), calls);
			}
			g_ptr_array_add(calls, params != NULL ? json_object_ref(params) : json_object_new());
		}
		result = dispatch(self, conn, method, params, &problem);
		g_mutex_unlock(&self->lock);

		/* a notification is answered by nothing */
		if (!json_object_has_member(request, "id")) {
			if (result != NULL)
				json_node_unref(result);
			if (problem != NULL)
				json_object_unref(problem);
			continue;
		}
		response = json_object_new();
		json_object_set_string_member(response, "jsonrpc", "2.0");
		json_object_set_member(response, "id", json_node_copy(json_object_get_member(request, "id")));
		if (problem != NULL)
			json_object_set_object_member(response, "error", problem);
		else
			json_object_set_member(response, "result", result);
		conn_write(conn, response);
	}
	return NULL;
}

static gpointer
accept_thread(gpointer data)
{
	LfTestGowl *self;

	self = (LfTestGowl *)data;
	for (;;) {
		GSocketConnection *connection;
		Conn *conn;

		connection = g_socket_listener_accept(self->listener, NULL, self->cancel, NULL);
		if (connection == NULL)
			break;
		conn = g_new0(Conn, 1);
		conn->owner = self;
		conn->connection = connection;
		g_mutex_init(&conn->write_lock);
		g_mutex_lock(&self->lock);
		g_ptr_array_add(self->conns, conn);
		g_mutex_unlock(&self->lock);
		conn->thread = g_thread_new("mock-gowl-conn", conn_thread, conn);
	}
	return NULL;
}

LfTestGowl *
lf_test_gowl_new(const gchar *socket_path)
{
	LfTestGowl *self;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GError) error = NULL;

	self = g_new0(LfTestGowl, 1);
	self->path = g_strdup(socket_path);
	g_mutex_init(&self->lock);
	self->windows = g_ptr_array_new_with_free_func((GDestroyNotify)window_free);
	self->monitors = g_ptr_array_new_with_free_func((GDestroyNotify)monitor_free);
	self->conns = g_ptr_array_new();
	self->calls = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
	self->next_window = 100;
	self->cancel = g_cancellable_new();
	self->listener = g_socket_listener_new();
	address = g_unix_socket_address_new(socket_path);
	if (!g_socket_listener_add_address(self->listener, address, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT,
	                                   NULL, NULL, &error))
		g_error("mock gowl: %s", error->message);
	self->accept_thread = g_thread_new("mock-gowl", accept_thread, self);
	return self;
}

void
lf_test_gowl_free(LfTestGowl *self)
{
	guint i;

	if (self == NULL)
		return;
	g_cancellable_cancel(self->cancel);
	g_socket_listener_close(self->listener);
	g_thread_join(self->accept_thread);
	for (i = 0; i < self->conns->len; i++) {
		Conn *conn;

		conn = (Conn *)g_ptr_array_index(self->conns, i);
		(void)g_io_stream_close(G_IO_STREAM(conn->connection), NULL, NULL);
		g_thread_join(conn->thread);
		g_object_unref(conn->connection);
		g_mutex_clear(&conn->write_lock);
		g_free(conn);
	}
	g_ptr_array_unref(self->conns);
	g_object_unref(self->listener);
	g_object_unref(self->cancel);
	g_ptr_array_unref(self->windows);
	g_ptr_array_unref(self->monitors);
	g_hash_table_unref(self->calls);
	g_mutex_clear(&self->lock);
	(void)g_unlink(self->path);
	g_free(self->path);
	g_free(self);
}

void
lf_test_gowl_add_monitor(
	LfTestGowl  *self,
	const gchar *name,
	gint         x,
	gint         y,
	gint         width,
	gint         height,
	gint         bar,
	gboolean     focused,
	guint        tags
){
	Monitor *monitor;

	monitor = g_new0(Monitor, 1);
	monitor->name = g_strdup(name);
	monitor->x = x;
	monitor->y = y;
	monitor->width = width;
	monitor->height = height;
	monitor->bar = bar;
	monitor->focused = focused;
	monitor->enabled = TRUE;
	monitor->tags = tags;
	g_mutex_lock(&self->lock);
	g_ptr_array_add(self->monitors, monitor);
	g_mutex_unlock(&self->lock);
}

void
lf_test_gowl_clear_monitors(LfTestGowl *self)
{
	g_mutex_lock(&self->lock);
	g_ptr_array_set_size(self->monitors, 0);
	g_mutex_unlock(&self->lock);
}

void
lf_test_gowl_set_monitor_enabled(
	LfTestGowl  *self,
	const gchar *name,
	gboolean     enabled
){
	guint i;

	g_mutex_lock(&self->lock);
	for (i = 0; i < self->monitors->len; i++) {
		Monitor *monitor;

		monitor = (Monitor *)g_ptr_array_index(self->monitors, i);
		if (g_strcmp0(monitor->name, name) == 0)
			monitor->enabled = enabled;
	}
	g_mutex_unlock(&self->lock);
}

void
lf_test_gowl_set_window_monitor(
	LfTestGowl  *self,
	gint64       id,
	const gchar *monitor
){
	Window *window;

	g_mutex_lock(&self->lock);
	window = find_window(self, id);
	if (window != NULL) {
		g_free(window->monitor);
		window->monitor = g_strdup(monitor);
	}
	g_mutex_unlock(&self->lock);
}

gint64
lf_test_gowl_add_window(
	LfTestGowl  *self,
	gint         pid,
	const gchar *title,
	guint        tags
){
	Window *window;
	gint64 id;

	window = g_new0(Window, 1);
	window->pid = pid;
	window->title = g_strdup(title);
	window->tags = tags;
	window->width = 640;
	window->height = 480;
	g_mutex_lock(&self->lock);
	id = window->id = self->next_window++;
	g_ptr_array_add(self->windows, window);
	g_mutex_unlock(&self->lock);
	return id;
}

void
lf_test_gowl_remove_window(
	LfTestGowl *self,
	gint64      id
){
	Window *window;

	g_mutex_lock(&self->lock);
	window = find_window(self, id);
	if (window != NULL)
		g_ptr_array_remove(self->windows, window);
	g_mutex_unlock(&self->lock);
}

JsonObject *
lf_test_gowl_window_object(
	LfTestGowl *self,
	gint64      id
){
	JsonObject *object;
	Window *window;

	g_mutex_lock(&self->lock);
	window = find_window(self, id);
	object = window != NULL ? window_object(window) : NULL;
	g_mutex_unlock(&self->lock);
	return object;
}

GPtrArray *
lf_test_gowl_calls(
	LfTestGowl  *self,
	const gchar *method
){
	GPtrArray *copy;
	GPtrArray *calls;
	guint i;

	copy = g_ptr_array_new_with_free_func((GDestroyNotify)json_object_unref);
	g_mutex_lock(&self->lock);
	calls = (GPtrArray *)g_hash_table_lookup(self->calls, method);
	for (i = 0; calls != NULL && i < calls->len; i++)
		g_ptr_array_add(copy, json_object_ref((JsonObject *)g_ptr_array_index(calls, i)));
	g_mutex_unlock(&self->lock);
	return copy;
}

void
lf_test_gowl_clear_calls(LfTestGowl *self)
{
	g_mutex_lock(&self->lock);
	g_hash_table_remove_all(self->calls);
	g_mutex_unlock(&self->lock);
}

guint
lf_test_gowl_subscribers(LfTestGowl *self)
{
	guint count;
	guint i;

	count = 0;
	g_mutex_lock(&self->lock);
	for (i = 0; i < self->conns->len; i++) {
		if (((Conn *)g_ptr_array_index(self->conns, i))->subscribed)
			count++;
	}
	g_mutex_unlock(&self->lock);
	return count;
}
