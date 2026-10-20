/*
 * lf-mcp-server.c - the game's Model Context Protocol server: AI agents play a character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  The transports and the clients.  Every client (a
 * socket connection, the stdio client, the HTTP client) is one mcp-glib
 * #McpServer filled by lf_mcp_tools_register(),
 * lf_mcp_resources_register() and lf_mcp_prompts_register(); they all
 * play the same character.
 *
 * Events: from the moment the server exists it listens to the session's
 * "message" signal and to the hook points a player cares about (death,
 * level, kills, loot, quests, places, talk, rest, chat, arrest,
 * autoplay ...), and records each as an #LfMcpEvent (the last
 * %LF_MCP_EVENT_HISTORY are kept for the "events" tool).  Each event is
 * also sent to every ready client as an MCP log notification
 * (notifications/message, logger "librefall", data = the event) and as
 * notifications/resources/updated for the resources it changes, to the
 * clients subscribed to them.
 *
 * The main context: mcp-glib's transports are GIO async on the thread's
 * default #GMainContext, which the game loop does not run.  The server
 * runs it without blocking from %LF_HOOK_PRE_UPDATE, once per tick, at
 * most PUMP_LIMIT dispatches a tick so a flood of requests cannot stall
 * the frame; lf_mcp_server_pump() does the same for a host that is not
 * ticking.  A re-entrant pump (a tool that steps the game) is skipped.
 */

#include "librefall.h"
#include "mcp/lf-mcp-private.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>

/* the owner tag of the server's hook handlers */
#define MCP_OWNER "mcp"

/* main context dispatches per tick, at most */
#define PUMP_LIMIT (64)

/* milliseconds a socket client has for its initialize */
#define HANDSHAKE_TIMEOUT_MS (300000)

/* sun_path holds 108 bytes; a longer path binds truncated */
#define SOCKET_PATH_MAX (100)

/* what every client is told about this server */
#define MCP_INSTRUCTIONS \
	"librefall: The Elder Scrolls II: Daggerfall, running on the librefall engine.  " \
	"You play one character in this running game, through the same commands a player " \
	"or librefallctl has (the tools).  Loop: observe (the resources, or the tool " \
	"\"resource\"; status first), decide, act (one tool call: walks, fights and rests " \
	"answer when they end), then read \"events\" for what happened.  " \
	"Keep the character alive: rest when health is low, flee fights you are losing, " \
	"sell loot when encumbered, save often.  Online, play by the realm's rules like " \
	"any player: no exploits, no griefing.  The prompts play-my-character, " \
	"explore-dungeon and grind-safely describe longer plans."

/*
 * the hook points the game's control layer (U22.1, lf-control.c's
 * event_hooks) already publishes on its registry's event stream, and the
 * session's messages ("messages"): with a registry attached these come
 * from there (topics combat, death, level-up, quest, location, chat,
 * messages), so they are not recorded twice.  Seam: keep in step with
 * lf-control.c.
 */
static const LfHookPoint covered_by_registry[] = {
	LF_HOOK_PLAYER_DIED,
	LF_HOOK_LEVEL_UP,
	LF_HOOK_SKILL_RAISED,
	LF_HOOK_ENTITY_DIED,
	LF_HOOK_QUEST_STARTED,
	LF_HOOK_QUEST_ENDED,
	LF_HOOK_QUEST_TASK_SET,
	LF_HOOK_LOCATION_ENTER,
	LF_HOOK_LOCATION_EXIT,
	LF_HOOK_CHAT_RECEIVED
};

/* the hook points recorded as events */
static const LfHookPoint event_points[] = {
	LF_HOOK_PLAYER_DIED,
	LF_HOOK_PLAYER_RESPAWN,
	LF_HOOK_LEVEL_UP,
	LF_HOOK_SKILL_RAISED,
	LF_HOOK_ENTITY_DIED,
	LF_HOOK_ITEM_PICKED_UP,
	LF_HOOK_ITEM_BOUGHT,
	LF_HOOK_ITEM_SOLD,
	LF_HOOK_QUEST_STARTED,
	LF_HOOK_QUEST_ENDED,
	LF_HOOK_QUEST_TASK_SET,
	LF_HOOK_QUEST_PROMPT,
	LF_HOOK_LOCATION_ENTER,
	LF_HOOK_LOCATION_EXIT,
	LF_HOOK_DUNGEON_ENTER,
	LF_HOOK_DUNGEON_EXIT,
	LF_HOOK_INTERIOR_ENTER,
	LF_HOOK_INTERIOR_EXIT,
	LF_HOOK_TALK_STARTED,
	LF_HOOK_TALK_ENDED,
	LF_HOOK_REST_START,
	LF_HOOK_REST_END,
	LF_HOOK_TRAVEL_STARTED,
	LF_HOOK_TRAVEL_STOPPED,
	LF_HOOK_CRIME_COMMITTED,
	LF_HOOK_ARRESTED,
	LF_HOOK_CHAT_RECEIVED,
	LF_HOOK_AUTOPLAY_CHANGED,
	LF_HOOK_ACHIEVEMENT_UNLOCKED,
	LF_HOOK_SAVE_SLOT_WRITTEN,
	LF_HOOK_INVENTORY_CHANGED
};

struct _LfMcpServer {
	GObject                  parent_instance;

	LfSession               *session;      /* strong */
	LfHookBus               *hooks;        /* strong */
	gchar                   *instance;
	gchar                   *socket_path;

	McpUnixSocketServer     *unix_server;
	McpServer               *stdio_server;
	McpServer               *http_server;
	McpHttpServerTransport  *http_transport;
	GPtrArray               *clients;      /* McpServer *, every transport's */

	GQueue                   events;       /* LfMcpEvent *, oldest first */
	guint64                  next_seq;

	LrgCommandRegistry      *registry;     /* strong, nullable */
	gulong                   registry_handlers[3];
	GHashTable              *calls;        /* "c<N>" -> LrgCommandCall *, pending */
	guint64                  next_call;
	GArray                  *hook_ids;     /* guint */
	gulong                   message_handler;
	gboolean                 pumping;
	gboolean                 stopping;     /* lf_mcp_server_stop() runs */
};

G_DEFINE_FINAL_TYPE(LfMcpServer, lf_mcp_server, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* events                                                               */

static void
event_free(gpointer data)
{
	LfMcpEvent *event;

	event = (LfMcpEvent *)data;
	g_free(event->kind);
	if (event->data != NULL)
		json_node_unref(event->data);
	g_free(event);
}

JsonNode *
lf_mcp_event_to_json(const LfMcpEvent *event)
{
	g_autoptr(JsonBuilder) builder = NULL;

	builder = json_builder_new();
	json_builder_begin_object(builder);
	json_builder_set_member_name(builder, "seq");
	json_builder_add_int_value(builder, (gint64)event->seq);
	json_builder_set_member_name(builder, "event");
	json_builder_add_string_value(builder, event->kind);
	json_builder_set_member_name(builder, "tick");
	json_builder_add_int_value(builder, (gint64)event->tick);
	json_builder_set_member_name(builder, "time");
	json_builder_add_double_value(builder, event->time);
	json_builder_set_member_name(builder, "data");
	json_builder_add_value(builder, json_node_copy(event->data));
	json_builder_end_object(builder);
	return json_builder_get_root(builder);
}

/* a client that finished its handshake (notifications before it are refused) */
static gboolean
client_is_ready(McpServer *client)
{
	return mcp_session_get_state(MCP_SESSION(client)) == MCP_SESSION_STATE_READY;
}

/*
 * lf_mcp_server_record:
 * Keeps @data (an object node, taken; NULL for an empty one) as the next
 * event and tells every ready client: a log notification carrying the
 * event, then resources/updated for what it changes.
 */
void
lf_mcp_server_record(
	LfMcpServer *self,
	const gchar *kind,
	JsonNode    *data
){
	g_autoptr(JsonNode) node = NULL;
	const gchar * const *uris;
	LfMcpEvent *event;
	guint i;

	if (data == NULL)
		data = json_node_init_object(json_node_alloc(), json_object_new());
	event = g_new0(LfMcpEvent, 1);
	event->seq = self->next_seq++;
	event->tick = lf_session_get_tick_count(self->session);
	event->time = lf_session_get_time(self->session);
	event->kind = g_strdup(kind);
	event->data = data;
	g_queue_push_tail(&self->events, event);
	while (g_queue_get_length(&self->events) > LF_MCP_EVENT_HISTORY)
		event_free(g_queue_pop_head(&self->events));

	if (self->clients->len == 0)
		return;
	node = lf_mcp_event_to_json(event);
	uris = lf_mcp_resources_for_event(kind);
	for (i = 0; i < self->clients->len; i++) {
		McpServer *client;
		guint u;

		client = (McpServer *)g_ptr_array_index(self->clients, i);
		if (!client_is_ready(client))
			continue;
		mcp_server_emit_log(client, g_str_equal(kind, "player-died") ? MCP_LOG_LEVEL_WARNING
		                                                             : MCP_LOG_LEVEL_INFO,
		                    "librefall", node);
		for (u = 0; uris != NULL && uris[u] != NULL; u++)
			mcp_server_notify_resource_updated(client, uris[u]);
	}
}

/* a hook point the player cares about: its scalar fields become the event's */
static gboolean
on_event_hook(
	LfHookEvent *hook_event,
	gpointer     user_data
){
	LfMcpServer *self;
	g_autoptr(GVariant) fields = NULL;
	JsonNode *data;

	self = LF_MCP_SERVER(user_data);
	if (self->registry != NULL) {
		LfHookPoint point;
		guint i;

		point = lf_hook_event_get_point(hook_event);
		for (i = 0; i < G_N_ELEMENTS(covered_by_registry); i++)
			if (covered_by_registry[i] == point)
				return FALSE;
	}
	fields = lf_hook_event_to_variant(hook_event);
	data = json_gvariant_serialize(fields);
	if (data == NULL || !JSON_NODE_HOLDS_OBJECT(data)) {
		if (data != NULL)
			json_node_unref(data);
		data = json_node_init_object(json_node_alloc(), json_object_new());
	}
	/* "hook" is the kind already */
	json_object_remove_member(json_node_get_object(data), "hook");
	lf_mcp_server_record(self, lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(hook_event)), data);
	return FALSE;
}

/* the session's on-screen messages (the HUD's line, quest pop-ups) */
static void
on_session_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	JsonNode *data;
	JsonObject *object;

	(void)session;
	/* the control layer publishes these as "messages" */
	if (LF_MCP_SERVER(user_data)->registry != NULL)
		return;
	object = json_object_new();
	json_object_set_string_member(object, "text", text != NULL ? text : "");
	data = json_node_init_object(json_node_alloc(), object);
	json_object_unref(object);
	lf_mcp_server_record(LF_MCP_SERVER(user_data), "message", data);
}

GQueue *
lf_mcp_server_peek_events(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return &self->events;
}

guint64
lf_mcp_server_get_next_seq(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), 0);

	return self->next_seq;
}

/* ------------------------------------------------------------------ */
/* the command registry                                                 */

/* a published event: its topic is the kind, an object payload the data */
static void
on_registry_event(
	LrgCommandRegistry *registry,
	const gchar        *topic,
	JsonNode           *data,
	guint64             seq,
	gpointer            user_data
){
	JsonNode *copy;

	(void)registry;
	(void)seq;
	if (data != NULL && JSON_NODE_HOLDS_OBJECT(data)) {
		copy = json_node_copy(data);
	} else {
		JsonObject *object;

		/* a scalar or array payload rides as "value" */
		object = json_object_new();
		if (data != NULL && !JSON_NODE_HOLDS_NULL(data))
			json_object_set_member(object, "value", json_node_copy(data));
		copy = json_node_init_object(json_node_alloc(), object);
		json_object_unref(object);
	}
	lf_mcp_server_record(LF_MCP_SERVER(user_data), topic, copy);
}

static void
on_command_list_changed(
	LrgCommandRegistry *registry,
	LrgCommand         *command,
	gpointer            user_data
){
	(void)registry;
	(void)command;
	lf_mcp_tools_sync(LF_MCP_SERVER(user_data));
}

static void
disconnect_registry(LfMcpServer *self)
{
	guint i;

	if (self->registry == NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS(self->registry_handlers); i++)
		if (self->registry_handlers[i] != 0)
			g_signal_handler_disconnect(self->registry, self->registry_handlers[i]);
	memset(self->registry_handlers, 0, sizeof(self->registry_handlers));
	g_clear_object(&self->registry);
}

void
lf_mcp_server_set_registry(
	LfMcpServer        *self,
	LrgCommandRegistry *registry
){
	g_return_if_fail(LF_IS_MCP_SERVER(self));
	g_return_if_fail(registry == NULL || LRG_IS_COMMAND_REGISTRY(registry));

	if (registry == self->registry)
		return;
	disconnect_registry(self);
	if (registry != NULL) {
		self->registry = g_object_ref(registry);
		self->registry_handlers[0] = g_signal_connect(registry, "event", G_CALLBACK(on_registry_event), self);
		self->registry_handlers[1] = g_signal_connect(registry, "command-added",
		                                              G_CALLBACK(on_command_list_changed), self);
		self->registry_handlers[2] = g_signal_connect(registry, "command-removed",
		                                              G_CALLBACK(on_command_list_changed), self);
	}
	/* clients already attached see the new list */
	lf_mcp_tools_sync(self);
}

LrgCommandRegistry *
lf_mcp_server_get_registry(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return self->registry;
}

/* a followed call ended: its outcome is an event, the call is dropped */
static void
on_call_completed(
	LrgCommandCall *call,
	gpointer        user_data
){
	LfMcpServer *self;
	const gchar *id;
	JsonObject *object;
	JsonNode *data;

	self = LF_MCP_SERVER(user_data);
	id = (const gchar *)g_object_get_data(G_OBJECT(call), "lf-mcp-call-id");
	object = json_object_new();
	json_object_set_string_member(object, "call", id != NULL ? id : "");
	json_object_set_string_member(object, "command", lrg_command_call_get_name(call));
	if (lrg_command_call_get_error(call) != NULL) {
		json_object_set_boolean_member(object, "ok", FALSE);
		json_object_set_string_member(object, "error", lrg_command_call_get_error(call)->message);
	} else {
		json_object_set_boolean_member(object, "ok", TRUE);
		if (lrg_command_call_get_result(call) != NULL)
			json_object_set_member(object, "result", json_node_copy(lrg_command_call_get_result(call)));
	}
	data = json_node_init_object(json_node_alloc(), object);
	json_object_unref(object);
	lf_mcp_server_record(self, "command-completed", data);
	if (id != NULL)
		g_hash_table_remove(self->calls, id);
}

gchar *
lf_mcp_server_track_call(
	LfMcpServer    *self,
	LrgCommandCall *call
){
	gchar *id;

	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);
	g_return_val_if_fail(LRG_IS_COMMAND_CALL(call), NULL);

	id = g_strdup_printf("c%" G_GUINT64_FORMAT, ++self->next_call);
	g_object_set_data_full(G_OBJECT(call), "lf-mcp-call-id", g_strdup(id), g_free);
	g_hash_table_insert(self->calls, g_strdup(id), g_object_ref(call));
	g_signal_connect_object(call, "completed", G_CALLBACK(on_call_completed), self, 0);
	return id;
}

GPtrArray *
lf_mcp_server_peek_clients(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return self->clients;
}

/* ------------------------------------------------------------------ */
/* the main context                                                     */

void
lf_mcp_server_pump(LfMcpServer *self)
{
	guint i;

	g_return_if_fail(LF_IS_MCP_SERVER(self));

	/* a tool that steps the game must not serve requests from inside itself */
	if (self->pumping)
		return;
	self->pumping = TRUE;
	for (i = 0; i < PUMP_LIMIT && g_main_context_iteration(NULL, FALSE); i++)
		;
	self->pumping = FALSE;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_mcp_server_pump(LF_MCP_SERVER(user_data));
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* clients                                                              */

/* fills one client: tools, resources, prompts, and the log notifications */
static void
fill_client(
	LfMcpServer *self,
	McpServer   *client
){
	mcp_server_set_instructions(client, MCP_INSTRUCTIONS);
	lf_mcp_tools_register(self, client);
	lf_mcp_resources_register(self, client);
	lf_mcp_prompts_register(self, client);
	mcp_server_capabilities_set_logging(mcp_server_get_capabilities(client), TRUE);
	g_ptr_array_add(self->clients, g_object_ref(client));
}

static void
on_socket_session_created(
	McpUnixSocketServer *unix_server,
	McpServer           *client,
	gpointer             user_data
){
	(void)unix_server;
	fill_client(LF_MCP_SERVER(user_data), client);
}

static void
on_socket_session_closed(
	McpUnixSocketServer *unix_server,
	McpServer           *client,
	gpointer             user_data
){
	(void)unix_server;
	g_ptr_array_remove(LF_MCP_SERVER(user_data)->clients, client);
}

/* @user_data: a reference on the server, released here */
static void
on_started(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(LfMcpServer) self = NULL;
	g_autoptr(GError) error = NULL;

	self = LF_MCP_SERVER(user_data);
	if (mcp_server_start_finish(MCP_SERVER(source), result, &error))
		return;
	/* stopped before a client came: nothing went wrong */
	if (self->stopping)
		g_debug("mcp: a transport stopped before its client: %s", error->message);
	else
		g_warning("mcp: a client did not start: %s", error->message);
}

/* the stdio client went away: nobody is left to play, the game ends */
static void
on_stdio_state(
	McpSession *session,
	gint        old_state,
	gint        new_state,
	gpointer    user_data
){
	LfMcpServer *self;

	(void)session;
	self = LF_MCP_SERVER(user_data);
	if ((new_state == MCP_SESSION_STATE_DISCONNECTED || new_state == MCP_SESSION_STATE_ERROR) &&
	    old_state != MCP_SESSION_STATE_DISCONNECTED) {
		g_message("mcp: the stdio client closed; quitting");
		lf_session_request_quit(self->session, 0);
	}
}

/* ------------------------------------------------------------------ */
/* sockets                                                              */

/* the runtime directory, private; falls back to the temporary directory
 * when the runtime one is missing or too deep for a socket path */
static gchar *
runtime_dir(void)
{
	g_autofree gchar *dir = NULL;

	/* librefall/mcp/: the control sockets of U22.1 are librefall/NAME.sock,
	 * and a lister of those must not take an MCP socket for one */
	dir = g_build_filename(g_get_user_runtime_dir(), "librefall", "mcp", NULL);
	if (strlen(dir) + strlen("/.sock") + 32 > SOCKET_PATH_MAX) {
		g_free(dir);
		dir = g_strdup_printf("%s/librefall-%d/mcp", g_get_tmp_dir(), (gint)getuid());
	}
	if (g_mkdir_with_parents(dir, 0700) != 0)
		g_debug("mcp: cannot create %s: %s", dir, g_strerror(errno));
	return g_steal_pointer(&dir);
}

gchar *
lf_mcp_default_socket_path(const gchar *instance)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(instance != NULL && *instance != '\0', NULL);

	dir = runtime_dir();
	name = g_strdup_printf("%s.sock", instance);
	return g_build_filename(dir, name, NULL);
}

/* does a game answer on @path? */
static gboolean
socket_answers(const gchar *path)
{
	g_autoptr(GSocketClient) client = NULL;
	g_autoptr(GSocketAddress) address = NULL;
	g_autoptr(GSocketConnection) connection = NULL;

	address = g_unix_socket_address_new(path);
	client = g_socket_client_new();
	g_socket_client_set_timeout(client, 1);
	connection = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, NULL);
	if (connection == NULL)
		return FALSE;
	g_io_stream_close(G_IO_STREAM(connection), NULL, NULL);
	return TRUE;
}

/*
 * sweep_stale:
 * Removes the sockets in the MCP directory that no game answers on: a
 * game killed outright (SIGKILL, a crash, SIGTERM without a handler)
 * leaves its file behind.  Only sockets, only ours, only dead ones.
 */
static void
sweep_stale(void)
{
	g_autofree gchar *dir = NULL;
	g_autoptr(GDir) listing = NULL;
	const gchar *name;

	dir = runtime_dir();
	listing = g_dir_open(dir, 0, NULL);
	if (listing == NULL)
		return;
	while ((name = g_dir_read_name(listing)) != NULL) {
		g_autofree gchar *path = NULL;
		struct stat st;

		if (!g_str_has_suffix(name, ".sock"))
			continue;
		path = g_build_filename(dir, name, NULL);
		if (g_lstat(path, &st) != 0 || !S_ISSOCK(st.st_mode) || st.st_uid != getuid())
			continue;
		if (!socket_answers(path) && g_unlink(path) == 0)
			g_debug("mcp: removed the stale socket %s", path);
	}
}

GPtrArray *
lf_mcp_list_instances(void)
{
	g_autofree gchar *dir = NULL;
	g_autoptr(GDir) listing = NULL;
	GPtrArray *found;
	const gchar *name;

	found = g_ptr_array_new_with_free_func(g_free);
	dir = runtime_dir();
	listing = g_dir_open(dir, 0, NULL);
	if (listing == NULL)
		return found;
	while ((name = g_dir_read_name(listing)) != NULL) {
		g_autofree gchar *path = NULL;

		if (!g_str_has_suffix(name, ".sock"))
			continue;
		path = g_build_filename(dir, name, NULL);
		if (socket_answers(path))
			g_ptr_array_add(found, g_steal_pointer(&path));
	}
	g_ptr_array_sort_values(found, (GCompareFunc)g_strcmp0);
	return found;
}

gboolean
lf_mcp_server_listen_socket(
	LfMcpServer  *self,
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *chosen = NULL;
	g_autoptr(McpUnixSocketServer) server = NULL;

	g_return_val_if_fail(LF_IS_MCP_SERVER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->unix_server != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "already listening on %s", self->socket_path);
		return FALSE;
	}

	/* --- the path: given, $LIBREFALL_MCP_SOCKET, or the instance's --- */
	if (path != NULL && *path != '\0')
		chosen = g_strdup(path);
	else if (g_getenv(LF_MCP_SOCKET_ENV) != NULL && *g_getenv(LF_MCP_SOCKET_ENV) != '\0')
		chosen = g_strdup(g_getenv(LF_MCP_SOCKET_ENV));
	else {
		sweep_stale();
		chosen = lf_mcp_default_socket_path(lf_mcp_server_get_instance(self));
	}
	if (strlen(chosen) >= SOCKET_PATH_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the MCP socket path is too long for a Unix socket: %s", chosen);
		return FALSE;
	}

	/* --- a live game keeps its socket; a dead one's is replaced; anything
	 * else at the path is not ours to delete --- */
	{
		struct stat st;

		if (g_lstat(chosen, &st) == 0) {
			if (!S_ISSOCK(st.st_mode)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s exists and is not a socket; not replacing it", chosen);
				return FALSE;
			}
			if (socket_answers(chosen)) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
				            "another game already serves MCP on %s (give this one another --profile "
				            "or --mcp-socket)", chosen);
				return FALSE;
			}
			if (g_unlink(chosen) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot remove the stale socket %s: %s", chosen,
				            g_strerror(errno));
				return FALSE;
			}
		}
	}

	server = mcp_unix_socket_server_new("librefall", LF_VERSION_STRING, chosen);
	mcp_unix_socket_server_set_instructions(server, MCP_INSTRUCTIONS);
	/* the socket opens before the world loads, and loading does not run
	 * the main context: a client that connected early must not be timed
	 * out by the time its initialize is read (mcp-glib's default: 10 s) */
	g_object_set(server, "handshake-timeout-ms", (guint)HANDSHAKE_TIMEOUT_MS, NULL);
	g_signal_connect(server, "session-created", G_CALLBACK(on_socket_session_created), self);
	g_signal_connect(server, "session-closed", G_CALLBACK(on_socket_session_closed), self);
	if (!mcp_unix_socket_server_start(server, error))
		return FALSE;
	/* the socket is the user's alone */
	if (g_chmod(chosen, 0600) != 0)
		g_debug("mcp: chmod %s: %s", chosen, g_strerror(errno));

	self->unix_server = g_steal_pointer(&server);
	g_free(self->socket_path);
	self->socket_path = g_steal_pointer(&chosen);
	g_message("mcp: serving %s on %s", lf_mcp_server_get_instance(self), self->socket_path);
	return TRUE;
}

const gchar *
lf_mcp_server_get_socket_path(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return self->socket_path;
}

/* ------------------------------------------------------------------ */
/* stdio and HTTP                                                       */

gboolean
lf_mcp_server_serve_stdio(
	LfMcpServer  *self,
	GError      **error
){
	g_autoptr(McpStdioTransport) transport = NULL;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_MCP_SERVER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->stdio_server != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "already serving on stdio");
		return FALSE;
	}
	name = g_strdup_printf("librefall-%s", lf_mcp_server_get_instance(self));
	self->stdio_server = mcp_server_new(name, LF_VERSION_STRING);
	fill_client(self, self->stdio_server);
	transport = mcp_stdio_transport_new();
	mcp_server_set_transport(self->stdio_server, MCP_TRANSPORT(transport));
	g_signal_connect(self->stdio_server, "state-changed", G_CALLBACK(on_stdio_state), self);
	mcp_server_start_async(self->stdio_server, NULL, on_started, g_object_ref(self));
	return TRUE;
}

/* 127.0.0.0/8, ::1 and "localhost" */
static gboolean
is_loopback(const gchar *host)
{
	g_autoptr(GInetAddress) address = NULL;

	if (host == NULL || g_ascii_strcasecmp(host, "localhost") == 0)
		return TRUE;
	address = g_inet_address_new_from_string(host);
	return address != NULL && g_inet_address_get_is_loopback(address);
}

gboolean
lf_mcp_server_listen_http(
	LfMcpServer  *self,
	const gchar  *host,
	guint         port,
	const gchar  *token,
	GError      **error
){
	g_autofree gchar *name = NULL;
	const gchar *bind;
	guint i;

	g_return_val_if_fail(LF_IS_MCP_SERVER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->http_server != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "already serving HTTP");
		return FALSE;
	}
	if (port > G_MAXUINT16) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "--mcp-http: no TCP port %u", port);
		return FALSE;
	}
	if (token == NULL || *token == '\0')
		token = g_getenv(LF_MCP_TOKEN_ENV);
	if (token != NULL && *token == '\0')
		token = NULL;
	bind = host != NULL && *host != '\0' ? host : "127.0.0.1";
	if (!is_loopback(bind) && token == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--mcp-http on %s needs a token (%s): anyone who reaches the port "
		            "would play this character", bind, LF_MCP_TOKEN_ENV);
		return FALSE;
	}

	self->http_transport = mcp_http_server_transport_new_full(bind, port);
	if (token != NULL) {
		mcp_http_server_transport_set_require_auth(self->http_transport, TRUE);
		mcp_http_server_transport_set_auth_token(self->http_transport, token);
	}
	name = g_strdup_printf("librefall-%s", lf_mcp_server_get_instance(self));
	self->http_server = mcp_server_new(name, LF_VERSION_STRING);
	fill_client(self, self->http_server);
	mcp_server_set_transport(self->http_server, MCP_TRANSPORT(self->http_transport));
	mcp_server_start_async(self->http_server, NULL, on_started, g_object_ref(self));

	/* the transport listens while starting; give it a few dispatches */
	for (i = 0; i < 16 && mcp_http_server_transport_get_actual_port(self->http_transport) == 0; i++)
		g_main_context_iteration(NULL, FALSE);
	if (mcp_http_server_transport_get_actual_port(self->http_transport) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "--mcp-http: cannot listen on %s:%u", bind, port);
		mcp_server_stop(self->http_server);
		g_ptr_array_remove(self->clients, self->http_server);
		g_clear_object(&self->http_server);
		g_clear_object(&self->http_transport);
		return FALSE;
	}
	g_message("mcp: serving %s over HTTP on %s:%u", lf_mcp_server_get_instance(self), bind,
	          mcp_http_server_transport_get_actual_port(self->http_transport));
	return TRUE;
}

guint
lf_mcp_server_get_http_port(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), 0);

	return self->http_transport != NULL ? mcp_http_server_transport_get_actual_port(self->http_transport) : 0;
}

/* ------------------------------------------------------------------ */
/* the rest of the API                                                  */

guint
lf_mcp_server_get_client_count(LfMcpServer *self)
{
	guint count;

	g_return_val_if_fail(LF_IS_MCP_SERVER(self), 0);

	/* the socket's clients come and go; stdio and HTTP count while they serve */
	count = self->unix_server != NULL ? mcp_unix_socket_server_get_session_count(self->unix_server) : 0;
	if (self->stdio_server != NULL && client_is_ready(self->stdio_server))
		count++;
	if (self->http_transport != NULL && mcp_http_server_transport_has_client(self->http_transport))
		count++;
	return count;
}

void
lf_mcp_server_stop(LfMcpServer *self)
{
	g_return_if_fail(LF_IS_MCP_SERVER(self));

	self->stopping = TRUE;
	if (self->unix_server != NULL) {
		g_signal_handlers_disconnect_by_data(self->unix_server, self);
		mcp_unix_socket_server_stop(self->unix_server);
		g_clear_object(&self->unix_server);
	}
	if (self->stdio_server != NULL) {
		g_signal_handlers_disconnect_by_data(self->stdio_server, self);
		mcp_server_stop(self->stdio_server);
		g_clear_object(&self->stdio_server);
	}
	if (self->http_server != NULL) {
		mcp_server_stop(self->http_server);
		g_clear_object(&self->http_server);
		g_clear_object(&self->http_transport);
	}
	g_ptr_array_set_size(self->clients, 0);
	/* the transports' last callbacks run now, while stopping is known */
	while (g_main_context_iteration(NULL, FALSE))
		;
	self->stopping = FALSE;
}

void
lf_mcp_server_set_instance(
	LfMcpServer *self,
	const gchar *instance
){
	g_return_if_fail(LF_IS_MCP_SERVER(self));

	g_free(self->instance);
	self->instance = instance != NULL && *instance != '\0' ? g_strdup(instance) : NULL;
}

const gchar *
lf_mcp_server_get_instance(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	if (self->instance == NULL)
		self->instance = g_strdup_printf("pid-%d", (gint)getpid());
	return self->instance;
}

LfSession *
lf_mcp_server_get_session(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return self->session;
}

gchar **
lf_mcp_server_list_tool_names(LfMcpServer *self)
{
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);

	return lf_mcp_tools_list_names(self);
}

gchar *
lf_mcp_server_read_resource(
	LfMcpServer  *self,
	const gchar  *uri,
	GError      **error
){
	g_return_val_if_fail(LF_IS_MCP_SERVER(self), NULL);
	g_return_val_if_fail(uri != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_mcp_resources_read(self, uri, error);
}

/* ------------------------------------------------------------------ */
/* GObject                                                              */

static void
lf_mcp_server_dispose(GObject *object)
{
	LfMcpServer *self;
	guint i;

	self = LF_MCP_SERVER(object);
	lf_mcp_server_stop(self);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	if (self->session != NULL && self->message_handler != 0)
		g_signal_handler_disconnect(self->session, self->message_handler);
	self->message_handler = 0;
	disconnect_registry(self);
	g_hash_table_remove_all(self->calls);
	g_clear_object(&self->hooks);
	g_clear_object(&self->session);
	G_OBJECT_CLASS(lf_mcp_server_parent_class)->dispose(object);
}

static void
lf_mcp_server_finalize(GObject *object)
{
	LfMcpServer *self;

	self = LF_MCP_SERVER(object);
	g_queue_clear_full(&self->events, event_free);
	g_ptr_array_unref(self->clients);
	g_array_unref(self->hook_ids);
	g_hash_table_unref(self->calls);
	g_free(self->instance);
	g_free(self->socket_path);
	G_OBJECT_CLASS(lf_mcp_server_parent_class)->finalize(object);
}

static void
lf_mcp_server_class_init(LfMcpServerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_mcp_server_dispose;
	object_class->finalize = lf_mcp_server_finalize;
}

static void
lf_mcp_server_init(LfMcpServer *self)
{
	self->clients = g_ptr_array_new_with_free_func(g_object_unref);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	g_queue_init(&self->events);
	self->next_seq = 1;
	self->calls = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
}

LfMcpServer *
lf_mcp_server_new(LfSession *session)
{
	LfMcpServer *self;
	guint i;
	guint id;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMcpServer *)g_object_new(LF_TYPE_MCP_SERVER, NULL);
	self->session = g_object_ref(session);
	self->message_handler = g_signal_connect(session, "message", G_CALLBACK(on_session_message), self);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = g_object_ref(lf_session_get_hooks(session));
		/* after the game's own handlers: the event reports what happened */
		for (i = 0; i < G_N_ELEMENTS(event_points); i++) {
			id = lf_hook_bus_connect_full(self->hooks, event_points[i], MCP_OWNER, on_event_hook, self,
			                              NULL, LF_HOOK_PRIORITY_LATE);
			g_array_append_val(self->hook_ids, id);
		}
		id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, MCP_OWNER, on_pre_update, self, NULL,
		                              LF_HOOK_PRIORITY_EARLY);
		g_array_append_val(self->hook_ids, id);
	}
	return self;
}
