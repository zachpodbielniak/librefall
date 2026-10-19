/*
 * lf-box-client.c - a multibox client's end of the box channel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  A non-blocking GSocket read a little every frame, the
 * JSON lines of lf-box-controller.c's protocol.
 */

#include "librefall.h"

#include <string.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>

#define RECONNECT_US (G_USEC_PER_SEC)
#define OUT_LIMIT    (64 * 1024)
#define READ_CHUNK   (2048)

enum {
	SIGNAL_SLOT_CHANGED,
	SIGNAL_BROADCAST_CHANGED,
	SIGNAL_FOCUS_REQUESTED,
	SIGNAL_REPLY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfBoxClient {
	GObject    parent_instance;

	gchar     *group;
	guint      box;
	gchar     *socket_path;

	GSocket   *socket;
	GString   *in;
	GString   *out;
	gint64     next_attempt;
	guint      next_id;
	gchar     *name;

	/* the slot */
	gboolean   has_slot;
	guint      slot;
	gboolean   main;
	gboolean   has_frame;
	LfBoxRect  frame;
	gboolean   place;
	gdouble    scale;
	gint       fps;
	gchar     *label;

	/* the broadcast */
	gboolean   broadcast_on;
	gboolean   source;
	gboolean   round_robin;
	GStrv      off;
};

G_DEFINE_FINAL_TYPE(LfBoxClient, lf_box_client, G_TYPE_OBJECT)

static void
disconnect(LfBoxClient *self)
{
	if (self->socket != NULL)
		(void)g_socket_close(self->socket, NULL);
	g_clear_object(&self->socket);
	g_string_truncate(self->in, 0);
	g_string_truncate(self->out, 0);
}

static void
lf_box_client_dispose(GObject *object)
{
	disconnect(LF_BOX_CLIENT(object));
	G_OBJECT_CLASS(lf_box_client_parent_class)->dispose(object);
}

static void
lf_box_client_finalize(GObject *object)
{
	LfBoxClient *self;

	self = LF_BOX_CLIENT(object);
	g_free(self->group);
	g_free(self->socket_path);
	g_free(self->name);
	g_free(self->label);
	g_strfreev(self->off);
	g_string_free(self->in, TRUE);
	g_string_free(self->out, TRUE);
	G_OBJECT_CLASS(lf_box_client_parent_class)->finalize(object);
}

static void
lf_box_client_class_init(LfBoxClientClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_box_client_dispose;
	object_class->finalize = lf_box_client_finalize;

	signals[SIGNAL_SLOT_CHANGED] = g_signal_new("slot-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                            0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_BROADCAST_CHANGED] = g_signal_new("broadcast-changed", G_TYPE_FROM_CLASS(klass),
	                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_FOCUS_REQUESTED] = g_signal_new("focus-requested", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_REPLY] = g_signal_new("reply", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                     0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                     G_TYPE_UINT, G_TYPE_BOOLEAN, G_TYPE_STRING);
}

static void
lf_box_client_init(LfBoxClient *self)
{
	self->in = g_string_new(NULL);
	self->out = g_string_new(NULL);
	self->next_id = 1;
	self->scale = 1.0;
	self->broadcast_on = TRUE;
	self->off = g_new0(gchar *, 1);
}

LfBoxClient *
lf_box_client_new(
	const gchar  *group,
	guint         box,
	const gchar  *runtime_dir,
	GError      **error
){
	LfBoxClient *self;

	if (!lf_multibox_group_is_valid(group)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "'%s' is not a multibox group",
		            group != NULL ? group : "(null)");
		return NULL;
	}
	if (box < 1 || box > LF_MULTIBOX_MAX_CLIENTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no box %u (1 .. %d)", box,
		            LF_MULTIBOX_MAX_CLIENTS);
		return NULL;
	}
	self = (LfBoxClient *)g_object_new(LF_TYPE_BOX_CLIENT, NULL);
	self->group = g_strdup(group);
	self->box = box;
	self->socket_path = lf_box_controller_socket_path(group, runtime_dir);
	self->label = g_strdup_printf("%u", box);
	return self;
}

/* queues one message */
static gboolean
queue(
	LfBoxClient *self,
	JsonObject  *message
){
	g_autoptr(JsonNode) node = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autofree gchar *text = NULL;

	if (self->socket == NULL)
		return FALSE;
	node = json_node_new(JSON_NODE_OBJECT);
	json_node_set_object(node, message);
	generator = json_generator_new();
	json_generator_set_root(generator, node);
	text = json_generator_to_data(generator, NULL);
	if (strlen(text) + 1 > LF_BOX_CHANNEL_LINE_MAX || self->out->len + strlen(text) + 1 > OUT_LIMIT)
		return FALSE;
	g_string_append(self->out, text);
	g_string_append_c(self->out, '\n');
	return TRUE;
}

static void
send_name(LfBoxClient *self)
{
	g_autoptr(JsonObject) message = NULL;

	message = json_object_new();
	json_object_set_string_member(message, "op", "name");
	if (self->name != NULL)
		json_object_set_string_member(message, "name", self->name);
	else
		json_object_set_null_member(message, "name");
	(void)queue(self, message);
}

static void
try_connect(LfBoxClient *self)
{
	g_autoptr(GSocket) socket = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(JsonObject) hello = NULL;

	if (g_get_monotonic_time() < self->next_attempt)
		return;
	self->next_attempt = g_get_monotonic_time() + RECONNECT_US;
	if (!g_file_test(self->socket_path, G_FILE_TEST_EXISTS))
		return;
	socket = g_socket_new(G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL);
	if (socket == NULL)
		return;
	address = g_unix_socket_address_new(self->socket_path);
	/* a local stream socket connects at once or not at all */
	if (!g_socket_connect(socket, address, NULL, NULL))
		return;
	g_socket_set_blocking(socket, FALSE);
	self->socket = g_steal_pointer(&socket);

	hello = json_object_new();
	json_object_set_string_member(hello, "op", "hello");
	json_object_set_int_member(hello, "box", self->box);
	json_object_set_int_member(hello, "pid", (gint64)getpid());
	(void)queue(self, hello);
	send_name(self);
}

static void
flush(LfBoxClient *self)
{
	while (self->socket != NULL && self->out->len > 0) {
		g_autoptr(GError) error = NULL;
		gssize sent;

		sent = g_socket_send(self->socket, self->out->str, self->out->len, NULL, &error);
		if (sent < 0) {
			if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
				disconnect(self);
			return;
		}
		g_string_erase(self->out, 0, sent);
	}
}

static gint
int_of(
	JsonObject  *object,
	const gchar *name,
	gint         fallback
){
	JsonNode *node;

	if (!json_object_has_member(object, name))
		return fallback;
	node = json_object_get_member(object, name);
	if (!JSON_NODE_HOLDS_VALUE(node))
		return fallback;
	return (gint)json_node_get_int(node);
}

static gboolean
bool_of(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	if (!json_object_has_member(object, name))
		return FALSE;
	node = json_object_get_member(object, name);
	return JSON_NODE_HOLDS_VALUE(node) && json_node_get_value_type(node) == G_TYPE_BOOLEAN &&
	       json_node_get_boolean(node);
}

static const gchar *
string_of(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	if (!json_object_has_member(object, name))
		return NULL;
	node = json_object_get_member(object, name);
	if (!JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(node);
}

static void
handle(
	LfBoxClient *self,
	JsonObject  *message
){
	const gchar *op;

	op = string_of(message, "op");
	if (g_strcmp0(op, "slot") == 0) {
		const gchar *label;

		self->has_slot = TRUE;
		self->slot = (guint)MAX(int_of(message, "slot", 0), 0);
		self->main = bool_of(message, "main");
		self->place = bool_of(message, "place");
		self->has_frame = json_object_has_member(message, "width");
		if (self->has_frame) {
			self->frame.x = int_of(message, "x", 0);
			self->frame.y = int_of(message, "y", 0);
			self->frame.width = MAX(int_of(message, "width", 0), 1);
			self->frame.height = MAX(int_of(message, "height", 0), 1);
		}
		self->scale = json_object_has_member(message, "scale")
		              ? CLAMP(json_object_get_double_member(message, "scale"), 0.25, 1.0) : 1.0;
		self->fps = CLAMP(int_of(message, "fps", 0), 0, 1000);
		label = string_of(message, "label");
		if (label != NULL && g_utf8_validate(label, -1, NULL)) {
			g_free(self->label);
			self->label = g_strdup(label);
		}
		g_signal_emit(self, signals[SIGNAL_SLOT_CHANGED], 0);
	} else if (g_strcmp0(op, "broadcast") == 0) {
		GStrvBuilder *builder;
		JsonArray *off;
		guint i;

		self->broadcast_on = bool_of(message, "on");
		self->source = bool_of(message, "source");
		self->round_robin = bool_of(message, "round_robin");
		builder = g_strv_builder_new();
		off = json_object_has_member(message, "off") &&
		      JSON_NODE_HOLDS_ARRAY(json_object_get_member(message, "off"))
		      ? json_object_get_array_member(message, "off") : NULL;
		for (i = 0; off != NULL && i < json_array_get_length(off); i++) {
			JsonNode *element;

			element = json_array_get_element(off, i);
			if (JSON_NODE_HOLDS_VALUE(element) && json_node_get_value_type(element) == G_TYPE_STRING &&
			    lf_multibox_group_is_valid(json_node_get_string(element)))
				g_strv_builder_add(builder, json_node_get_string(element));
		}
		g_strfreev(self->off);
		self->off = g_strv_builder_end(builder);
		g_strv_builder_unref(builder);
		g_signal_emit(self, signals[SIGNAL_BROADCAST_CHANGED], 0);
	} else if (g_strcmp0(op, "focus") == 0) {
		g_signal_emit(self, signals[SIGNAL_FOCUS_REQUESTED], 0);
	} else if (g_strcmp0(op, "reply") == 0) {
		const gchar *text;

		text = string_of(message, "text");
		g_signal_emit(self, signals[SIGNAL_REPLY], 0, (guint)MAX(int_of(message, "id", 0), 0),
		              bool_of(message, "ok"), text != NULL ? text : "");
	}
}

static void
receive(LfBoxClient *self)
{
	gchar buffer[READ_CHUNK];
	gchar *newline;

	while (self->socket != NULL) {
		g_autoptr(GError) error = NULL;
		gssize got;

		got = g_socket_receive(self->socket, buffer, sizeof(buffer), NULL, &error);
		if (got < 0) {
			if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
				disconnect(self);
			break;
		}
		if (got == 0) {
			/* the launcher went: try again later */
			disconnect(self);
			break;
		}
		g_string_append_len(self->in, buffer, got);
		if (self->in->len > LF_BOX_CHANNEL_LINE_MAX && strchr(self->in->str, '\n') == NULL) {
			disconnect(self);
			break;
		}
	}
	/* whole lines only; a handler may disconnect */
	while ((newline = strchr(self->in->str, '\n')) != NULL) {
		g_autofree gchar *line = NULL;
		g_autoptr(JsonParser) parser = NULL;
		JsonNode *root;

		line = g_strndup(self->in->str, (gsize)(newline - self->in->str));
		g_string_erase(self->in, 0, newline - self->in->str + 1);
		parser = json_parser_new();
		if (json_parser_load_from_data(parser, line, -1, NULL) &&
		    (root = json_parser_get_root(parser)) != NULL && JSON_NODE_HOLDS_OBJECT(root))
			handle(self, json_node_get_object(root));
	}
}

void
lf_box_client_iterate(LfBoxClient *self)
{
	g_return_if_fail(LF_IS_BOX_CLIENT(self));

	if (self->socket == NULL)
		try_connect(self);
	if (self->socket == NULL)
		return;
	flush(self);
	receive(self);
	flush(self);
}

gboolean
lf_box_client_is_connected(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	return self->socket != NULL;
}

guint
lf_box_client_get_box(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), 0);
	return self->box;
}

void
lf_box_client_set_name(
	LfBoxClient *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_BOX_CLIENT(self));
	if (name != NULL && *name == '\0')
		name = NULL;
	if (g_strcmp0(self->name, name) == 0)
		return;
	g_free(self->name);
	self->name = name != NULL ? g_utf8_make_valid(name, MIN((gssize)strlen(name), LF_BOX_LABEL_MAX)) : NULL;
	send_name(self);
}

void
lf_box_client_report_focus(LfBoxClient *self)
{
	g_autoptr(JsonObject) message = NULL;

	g_return_if_fail(LF_IS_BOX_CLIENT(self));
	message = json_object_new();
	json_object_set_string_member(message, "op", "focused");
	(void)queue(self, message);
}

guint
lf_box_client_send_command(
	LfBoxClient *self,
	const gchar *line
){
	g_autoptr(JsonObject) message = NULL;
	guint id;

	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), 0);
	g_return_val_if_fail(line != NULL, 0);

	id = self->next_id;
	message = json_object_new();
	json_object_set_string_member(message, "op", "command");
	json_object_set_int_member(message, "id", id);
	json_object_set_string_member(message, "line", line);
	if (!queue(self, message))
		return 0;
	self->next_id++;
	flush(self);
	return id;
}

gboolean
lf_box_client_has_slot(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	return self->has_slot;
}

guint
lf_box_client_get_slot_index(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), 0);
	return self->slot;
}

gboolean
lf_box_client_is_main(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	return self->main;
}

gboolean
lf_box_client_get_frame(
	LfBoxClient *self,
	LfBoxRect   *frame
){
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	g_return_val_if_fail(frame != NULL, FALSE);
	if (!self->has_frame)
		return FALSE;
	*frame = self->frame;
	return TRUE;
}

gboolean
lf_box_client_get_places_itself(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	return self->place;
}

gdouble
lf_box_client_get_scale(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), 1.0);
	return self->scale;
}

gint
lf_box_client_get_fps(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), 0);
	return self->fps;
}

const gchar *
lf_box_client_get_label(LfBoxClient *self)
{
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), NULL);
	return self->label;
}

const gchar * const *
lf_box_client_get_broadcast(
	LfBoxClient *self,
	gboolean    *on,
	gboolean    *source,
	gboolean    *round_robin
){
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), NULL);
	if (on != NULL)
		*on = self->broadcast_on;
	if (source != NULL)
		*source = self->source;
	if (round_robin != NULL)
		*round_robin = self->round_robin;
	return (const gchar * const *)self->off;
}

gboolean
lf_box_client_apply_to_multibox(
	LfBoxClient *self,
	LfMultibox  *multibox
){
	g_return_val_if_fail(LF_IS_BOX_CLIENT(self), FALSE);
	g_return_val_if_fail(LF_IS_MULTIBOX(multibox), FALSE);

	if (!self->has_slot)
		return FALSE;
	lf_multibox_set_source(multibox, self->source ? LF_MULTIBOX_SOURCE_THIS : LF_MULTIBOX_SOURCE_OTHER);
	lf_multibox_set_disabled_groups(multibox, (const gchar * const *)self->off);
	lf_multibox_set_round_robin(multibox, self->round_robin);
	lf_multibox_set_broadcasting(multibox, self->broadcast_on);
	return TRUE;
}
