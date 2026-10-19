/*
 * lf-control-online.c - the control layer's "online" commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  A headless game has no window, so the online feature
 * (which lives in the window's game) does not run; this is its headless
 * stand-in: an #LfOnlineClient the control layer owns, logged in with
 * online.connect (an account and password, a token, or as a guest),
 * following the player into the realm's rooms every tick (positions in
 * the room's frame, corrections from the server applied), the realm's
 * chat lines as "chat" events, `online.say` and the roster.  In a
 * windowed game the commands report the online feature's client
 * (status, roster, say) and leave connecting to its window.
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "online/lf-feature-online-private.h"

#include <string.h>

#define CTL(user_data) LF_CONTROL(user_data)

#define CLIENT_KEY "lf-control-online-client"

/* corrections smaller than this are left to the next input (the feature's) */
#define TELEPORT_DISTANCE (LF_ONLINE_CORRECTION_DISTANCE * 4.0)

/* the headless client and what it follows (object data of the control) */
typedef struct {
	LfControl      *control;   /* borrowed: owns this */
	LfOnlineClient *client;    /* owned */
	gchar          *room;
	guint           tick;      /* the post-update handler */
	gulong          line;      /* the presence's chat-line handler */
} HeadlessOnline;

static void
headless_online_free(gpointer data)
{
	HeadlessOnline *online = data;
	LfHookBus *hooks;

	if (online->client != NULL) {
		if (online->line != 0)
			g_signal_handler_disconnect(lf_online_client_get_presence(online->client), online->line);
		if (lf_online_client_get_state(online->client) == LF_ONLINE_STATE_ONLINE)
			lf_online_client_disconnect(online->client);
		g_object_unref(online->client);
	}
	hooks = lf_control_get_session(online->control) != NULL
	        ? lf_session_get_hooks(lf_control_get_session(online->control)) : NULL;
	if (hooks != NULL && online->tick != 0)
		lf_hook_bus_disconnect(hooks, online->tick);
	g_free(online->room);
	g_free(online);
}

/* the client the commands talk to: the headless one, else the window's feature's */
static LfOnlineClient *
client_of(LfControl *self)
{
	HeadlessOnline *online = g_object_get_data(G_OBJECT(self), CLIENT_KEY);
	LfSession *session;

	if (online != NULL)
		return online->client;
	session = lf_control_get_session(self);
	return session != NULL ? g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY) : NULL;
}

/* the offset from engine positions to a room's frame (the feature's rule) */
static gboolean
room_origin(
	LfSession   *session,
	const gchar *room,
	gfloat      *origin
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gint x;
	gint y;

	memset(origin, 0, 3 * sizeof(gfloat));
	if (!lf_online_room_key_parse(room, &kind, &x, &y))
		return FALSE;
	if (kind != LF_ONLINE_SPACE_EXTERIOR)
		return TRUE;
	world = lf_session_get_world(session);
	return world != NULL && lf_world_get_overworld(world) != NULL &&
	       lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin);
}

/* every tick: read the server, report the room and the position */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	HeadlessOnline *online = user_data;
	g_autofree gchar *room = NULL;
	LfSession *session;
	LfWorld *world;
	gfloat feet[3];
	gfloat origin[3];
	gfloat yaw;

	(void)event;
	lf_online_client_iterate(online->client);
	session = lf_control_get_session(online->control);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL || lf_online_client_get_state(online->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	room = lf_online_room_key_for_world(world);
	if (room == NULL || !room_origin(session, room, origin))
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, NULL);
	if (g_strcmp0(room, online->room) != 0) {
		if (lf_online_client_enter(online->client, room, feet[0] - origin[0], feet[1] - origin[1],
		                           feet[2] - origin[2], yaw)) {
			g_free(online->room);
			online->room = g_steal_pointer(&room);
		}
		return FALSE;
	}
	lf_online_client_update_position(online->client, feet[0] - origin[0], feet[1] - origin[1],
	                                 feet[2] - origin[2], yaw);
	if (lf_online_client_get_correction(online->client) > TELEPORT_DISTANCE) {
		gdouble predicted[3];

		if (lf_online_client_get_predicted_position(online->client, predicted)) {
			gfloat to[3];

			to[0] = (gfloat)predicted[0] + origin[0];
			to[1] = (gfloat)predicted[1] + origin[1];
			to[2] = (gfloat)predicted[2] + origin[2];
			lf_session_teleport_player(session, to);
		}
	}
	return FALSE;
}

/* a chat line: an event, and a message line as the window shows it */
static void
on_chat_line(
	LfOnlinePresence *presence,
	LfOnlineChatLine *line,
	gpointer          user_data
){
	HeadlessOnline *online = user_data;
	g_autoptr(JsonNode) node = NULL;
	JsonObject *object;

	(void)presence;
	if (lf_online_chat_line_is_hidden(line))
		return;
	object = json_object_new();
	json_object_set_string_member(object, "channel",
	                              lf_enum_to_nick(LF_TYPE_ONLINE_CHAT_CHANNEL,
	                                              (gint)lf_online_chat_line_get_channel(line)));
	json_object_set_string_member(object, "sender", lf_online_chat_line_get_sender(line) != NULL
	                                               ? lf_online_chat_line_get_sender(line) : "");
	json_object_set_string_member(object, "text", lf_online_chat_line_get_text(line) != NULL
	                                             ? lf_online_chat_line_get_text(line) : "");
	json_object_set_boolean_member(object, "outgoing", lf_online_chat_line_is_outgoing(line));
	node = lf_control_object_node(object);
	lf_control_publish(online->control, "chat", node);
}

static JsonObject *
status_json(LfOnlineClient *client)
{
	JsonObject *object;

	object = json_object_new();
	if (client == NULL) {
		json_object_set_string_member(object, "state", "offline");
		return object;
	}
	json_object_set_string_member(object, "state",
	                              lf_enum_to_nick(LF_TYPE_ONLINE_STATE, (gint)lf_online_client_get_state(client)));
	if (lf_online_client_get_realm_name(client) != NULL)
		json_object_set_string_member(object, "realm", lf_online_client_get_realm_name(client));
	if (lf_online_client_get_display_name(client) != NULL)
		json_object_set_string_member(object, "name", lf_online_client_get_display_name(client));
	if (lf_online_client_get_account(client) != NULL)
		json_object_set_string_member(object, "account", lf_online_client_get_account(client));
	json_object_set_boolean_member(object, "guest", lf_online_client_is_guest(client));
	if (lf_online_client_get_room(client) != NULL)
		json_object_set_string_member(object, "room", lf_online_client_get_room(client));
	json_object_set_double_member(object, "latency_ms", lf_online_client_get_latency(client));
	if (lf_online_client_get_state(client) == LF_ONLINE_STATE_REFUSED ||
	    lf_online_client_get_state(client) == LF_ONLINE_STATE_FAILED) {
		const gchar *message = NULL;
		LfOnlineRefusal refusal = lf_online_client_get_refusal(client, &message);

		json_object_set_string_member(object, "refusal", lf_enum_to_nick(LF_TYPE_ONLINE_REFUSAL, (gint)refusal));
		if (message != NULL)
			json_object_set_string_member(object, "message", message);
	}
	return object;
}

static void
cmd_connect(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autofree gchar *server = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *display = NULL;
	g_autofree gchar *ca_file = NULL;
	g_autofree gchar *host = NULL;
	GError *error = NULL;
	HeadlessOnline *online;
	LfSession *session;
	LfOnlineMode mode;
	const gchar *secret;
	const gchar *colon;
	guint port = 7710;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	if (!lf_control_is_headless(self)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
		                                  "online.connect: a windowed game connects in its online window");
		return;
	}
	online = g_object_get_data(G_OBJECT(self), CLIENT_KEY);
	if (online != NULL && lf_online_client_get_state(online->client) != LF_ONLINE_STATE_OFFLINE &&
	    lf_online_client_get_state(online->client) != LF_ONLINE_STATE_FAILED &&
	    lf_online_client_get_state(online->client) != LF_ONLINE_STATE_REFUSED) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
		                                  "online.connect: already connected (online.disconnect first)");
		return;
	}

	/* --- where and who: the call, else the configuration --- */
	g_object_get(lf_session_get_config(session), "online-server", &server, "online-account", &account,
	             "online-display-name", &display, "online-ca-file", &ca_file, NULL);
	if (lrg_command_call_has_param(call, "server")) {
		g_free(server);
		server = g_strdup(lrg_command_call_get_string(call, "server"));
	}
	if (lrg_command_call_has_param(call, "account")) {
		g_free(account);
		account = g_strdup(lrg_command_call_get_string(call, "account"));
	}
	if (server == NULL || server[0] == '\0') {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
		                                  "online.connect: no server (server=HOST[:PORT] or online.server)");
		return;
	}
	colon = strrchr(server, ':');
	if (colon != NULL && strchr(server, ']') == NULL) {
		host = g_strndup(server, (gsize)(colon - server));
		port = (guint)g_ascii_strtoull(colon + 1, NULL, 10);
	} else {
		host = g_strdup(server);
	}
	secret = lrg_command_call_has_param(call, "password") ? lrg_command_call_get_string(call, "password")
	                                                       : g_getenv("LIBREFALL_ONLINE_PASSWORD");
	if (lrg_command_call_get_boolean(call, "guest", FALSE) || account == NULL || account[0] == '\0') {
		mode = LF_ONLINE_MODE_GUEST;
		secret = "";
	} else if (lrg_command_call_has_param(call, "token")) {
		mode = LF_ONLINE_MODE_RESUME;
		secret = lrg_command_call_get_string(call, "token");
	} else {
		mode = LF_ONLINE_MODE_LOGIN;
		if (secret == NULL) {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
			                                  "online.connect: the account's password (password=... or "
			                                  "LIBREFALL_ONLINE_PASSWORD)");
			return;
		}
	}

	/* --- a fresh client --- */
	g_object_set_data(G_OBJECT(self), CLIENT_KEY, NULL);
	online = g_new0(HeadlessOnline, 1);
	online->control = self;
	online->client = lf_online_client_new();
	if (ca_file != NULL && ca_file[0] != '\0' && !lf_online_client_set_trust_file(online->client, ca_file, &error)) {
		headless_online_free(online);
		lf_control_fail(call, error);
		return;
	}
	if (lrg_command_call_get_boolean(call, "plaintext", FALSE))
		lf_online_client_set_plaintext(online->client, TRUE);
	online->line = g_signal_connect(lf_online_client_get_presence(online->client), "chat-line",
	                                G_CALLBACK(on_chat_line), online);
	online->tick = lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_POST_UPDATE, LF_CONTROL_OWNER,
	                                        on_post_update, online, NULL, LF_HOOK_PRIORITY_DEFAULT);
	g_object_set_data_full(G_OBJECT(self), CLIENT_KEY, online, headless_online_free);
	if (!lf_online_client_connect(online->client, host, port, mode, mode == LF_ONLINE_MODE_GUEST ? "" : account,
	                              secret, display, NULL)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_FAILED, "online.connect: cannot start connecting");
		return;
	}
	lrg_command_call_return_object(call, status_json(online->client));
}

static void
cmd_disconnect(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);

	(void)command;
	if (g_object_get_data(G_OBJECT(self), CLIENT_KEY) == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "online.disconnect: not connected here");
		return;
	}
	g_object_set_data(G_OBJECT(self), CLIENT_KEY, NULL);
	lrg_command_call_return_object(call, status_json(NULL));
}

static void
cmd_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	(void)command;
	lrg_command_call_return_object(call, status_json(client_of(CTL(user_data))));
}

static void
cmd_say(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfOnlineClient *client;
	GError *error = NULL;

	(void)command;
	client = client_of(CTL(user_data));
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "online.say: not online");
		return;
	}
	if (!lf_online_presence_run_command(lf_online_client_get_presence(client),
	                                    lrg_command_call_has_param(call, "channel")
	                                    ? lrg_command_call_get_string(call, "channel") : "say",
	                                    lrg_command_call_get_string(call, "text"), &error)) {
		lf_control_fail(call, error);
		return;
	}
	lrg_command_call_return_value(call, NULL);
}

static void
cmd_players(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	client = client_of(CTL(user_data));
	list = json_array_new();
	if (client != NULL)
		ids = lf_online_client_list_entities(client);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		guint64 id = g_array_index(ids, guint64, i);
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble position[3];
		gdouble yaw;
		JsonObject *entry;

		if (!lf_online_client_get_entity(client, id, &kind, &name, position, &yaw, NULL))
			continue;
		entry = json_object_new();
		json_object_set_int_member(entry, "id", (gint64)id);
		json_object_set_string_member(entry, "kind", lf_enum_to_nick(LF_TYPE_ONLINE_ENTITY_KIND, (gint)kind));
		json_object_set_string_member(entry, "name", name != NULL ? name : "");
		json_object_set_double_member(entry, "x", position[0]);
		json_object_set_double_member(entry, "y", position[1]);
		json_object_set_double_member(entry, "z", position[2]);
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "entities", list);
	lrg_command_call_return_object(call, object);
}

void
lf_control_register_online(LfControl *self)
{
	LrgCommandRegistry *registry = lf_control_get_registry(self);
	LrgCommand *command;

	command = lrg_command_registry_add(registry, "online.connect", "online", "Log in to a realm (headless): "
	                                   "an account and password, a token, or as a guest", cmd_connect, self, NULL);
	lrg_command_set_example(command, "online connect server=realm.example:7710 guest=true");
	lrg_command_add_param_full(command, "server", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "HOST or HOST:PORT (online.server)");
	lrg_command_add_param_full(command, "account", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "the account (online.account); none: a guest");
	lrg_command_add_param_full(command, "password", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "its password (else LIBREFALL_ONLINE_PASSWORD)");
	lrg_command_add_param_full(command, "token", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "a session token instead of the password");
	lrg_command_add_param_full(command, "guest", LRG_COMMAND_PARAM_BOOLEAN, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "play as a guest");
	lrg_command_add_param_full(command, "plaintext", LRG_COMMAND_PARAM_BOOLEAN, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "no TLS (a local test realm started with --plaintext)");
	command = lrg_command_registry_add(registry, "online.disconnect", "online", "Leave the realm (headless)",
	                                   cmd_disconnect, self, NULL);
	lrg_command_set_example(command, "online disconnect");
	command = lrg_command_registry_add(registry, "online.status", "online", "The realm connection: state, "
	                                   "realm, name, room, latency, refusal", cmd_status, self, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_READ_ONLY);
	lrg_command_set_example(command, "online status");
	command = lrg_command_registry_add(registry, "online.say", "online", "A chat line to a channel (say by "
	                                   "default: party, guild, realm, ...)", cmd_say, self, NULL);
	lrg_command_set_example(command, "online say 'hello there'");
	lrg_command_add_param_full(command, "text", LRG_COMMAND_PARAM_STRING,
	                           LRG_COMMAND_PARAM_FLAG_REQUIRED | LRG_COMMAND_PARAM_FLAG_REST, "the line");
	lrg_command_add_param_full(command, "channel", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "a chat command: say, party, guild, realm, yell ...");
	command = lrg_command_registry_add(registry, "online.players", "online", "The realm's entities near the "
	                                   "player: other players, realm foes, bots", cmd_players, self, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_READ_ONLY);
	lrg_command_set_example(command, "online players");
}
