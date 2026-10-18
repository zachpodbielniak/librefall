/*
 * lf-feature-online.c - the "online" feature: the game's side of a realm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  When enabled (features: online: true) the feature
 * owns an #LfOnlineClient and, every frame after the simulation step:
 *
 *   - drives the client (reads the server, sends at most one input per
 *     tick);
 *   - tells the server which room the player is in (the map pixel
 *     outside, else the dungeon or interior) and where, in the room's
 *     frame: outside, positions are relative to the pixel's scene
 *     origin, so two players in the same pixel agree whatever their
 *     floating origin;
 *   - moves the player to the server's position when the prediction was
 *     corrected (a clamped or refused move);
 *   - opens the online window on the "online" action (unbound by
 *     default);
 *   - draws the online indicator in the HUD: the realm, the name, the
 *     players near, the latency, or the state and the last refusal.
 *
 * Notices and refusals also go to the message line.  The peers' bodies
 * and name plates are U16.2; this unit replicates them.
 */

#include "librefall.h"
#include "online/lf-feature-online-private.h"

#include <math.h>
#include <string.h>
#include <graylib.h>

/* corrections smaller than this are left to the next input */
#define TELEPORT_DISTANCE (LF_ONLINE_CORRECTION_DISTANCE * 4.0)

struct _LfFeatureOnline {
	LfFeature       parent_instance;
	LfGame         *game;        /* borrowed: the game outlives its features */
	LfHookBus      *hooks;       /* owned */
	LfOnlineClient *client;      /* owned */
	guint           update_id;
	guint           draw_id;
	gulong          state_id;
	gulong          notice_id;
	gulong          command_id;  /* M16 (U16.5): server command answers */
	gchar          *room;        /* the room entered last */
	gboolean        auto_tried;
	gboolean        active;
};

G_DEFINE_FINAL_TYPE(LfFeatureOnline, lf_feature_online, LF_TYPE_FEATURE)

/* the offset from engine positions to the room's frame */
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
	       lf_overworld_get_pixel_scene_origin(lf_world_get_overworld(world), x, y, origin);
}

static void
follow_player(LfFeatureOnline *self)
{
	g_autofree gchar *room = NULL;
	LfSession *session;
	LfWorld *world;
	gfloat feet[3];
	gfloat origin[3];
	gfloat yaw;

	session = lf_game_get_session(self->game);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return;
	room = lf_online_room_key_for_world(world);
	if (room == NULL || !room_origin(session, room, origin))
		return;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, NULL);

	if (g_strcmp0(room, self->room) != 0) {
		/* a new space: the arrival restarts prediction there */
		if (lf_online_client_enter(self->client, room, feet[0] - origin[0], feet[1] - origin[1],
		                           feet[2] - origin[2], yaw)) {
			g_free(self->room);
			self->room = g_steal_pointer(&room);
		}
		return;
	}

	lf_online_client_update_position(self->client, feet[0] - origin[0], feet[1] - origin[1],
	                                 feet[2] - origin[2], yaw);

	/* the server moved the player back: follow it */
	if (lf_online_client_get_correction(self->client) > TELEPORT_DISTANCE) {
		gdouble predicted[3];

		if (lf_online_client_get_predicted_position(self->client, predicted)) {
			gfloat to[3];

			to[0] = (gfloat)predicted[0] + origin[0];
			to[1] = (gfloat)predicted[1] + origin[1];
			to[2] = (gfloat)predicted[2] + origin[2];
			lf_session_teleport_player(session, to);
			lf_online_client_update_position(self->client, predicted[0], predicted[1],
			                                 predicted[2], yaw);
		}
	}
}

/* online.auto-connect: once, when the first game frame runs */
static void
auto_connect(LfFeatureOnline *self)
{
	g_autofree gchar *server = NULL;
	g_autofree gchar *account = NULL;
	LfConfig *config;
	LfUiManager *ui;
	gboolean wanted;

	if (self->auto_tried)
		return;
	self->auto_tried = TRUE;
	config = lf_game_get_config(self->game);
	g_object_get(config, "online-auto-connect", &wanted, "online-server", &server,
	             "online-account", &account, NULL);
	ui = lf_game_get_ui(self->game);
	if (!wanted || server == NULL || server[0] == '\0' || ui == NULL)
		return;
	if (account == NULL || account[0] == '\0')
		lf_ui_online_window_connect(ui, LF_ONLINE_MODE_GUEST, NULL);
	else
		lf_ui_online_window_open(ui);
}

static gboolean
online_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureOnline *self;
	LfSession *session;
	LfUiManager *ui;
	LfInput *input;

	(void)event;
	self = (LfFeatureOnline *)user_data;
	if (!self->active)
		return FALSE;
	lf_online_client_iterate(self->client);
	session = lf_game_get_session(self->game);
	if (session == NULL)
		return FALSE;

	/* the UI and the session may come after the activation (front end) */
	ui = lf_game_get_ui(self->game);
	if (ui != NULL && lf_ui_online_window_get_client(ui) != self->client)
		lf_ui_online_window_set_client(ui, self->client, lf_game_get_config(self->game));
	if (g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY) != self->client)
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, self->client);
	auto_connect(self);

	/* the online key opens the window, or closes it */
	input = lf_game_get_input(self->game);
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "online")) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_ONLINE);
		else if (!lf_ui_windows_any_open(ui))
			lf_ui_online_window_open(ui);
	}
	follow_player(self);
	return FALSE;
}

/* the HUD indicator, top right */
static gboolean
online_draw(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureOnline *self;
	g_autoptr(GrlColor) colour = NULL;
	g_autoptr(GrlColor) shade = NULL;
	g_autofree gchar *line = NULL;
	LfOnlineState state;
	gint width;
	gint text_width;

	self = (LfFeatureOnline *)user_data;
	if (!self->active || lf_hook_event_get_boolean(event, "front-end", FALSE))
		return FALSE;
	state = lf_online_client_get_state(self->client);
	if (state == LF_ONLINE_STATE_OFFLINE)
		return FALSE;

	if (state == LF_ONLINE_STATE_ONLINE) {
		g_autoptr(GArray) near = NULL;
		gint latency;

		near = lf_online_client_list_entities(self->client);
		latency = lf_online_client_get_latency(self->client);
		line = latency >= 0
		       ? g_strdup_printf(LF_TR("%s: %s, %u near, %d ms"),
		                         lf_online_client_get_realm_name(self->client),
		                         lf_online_client_get_display_name(self->client), near->len, latency)
		       : g_strdup_printf(LF_TR("%s: %s, %u near"),
		                         lf_online_client_get_realm_name(self->client),
		                         lf_online_client_get_display_name(self->client), near->len);
		colour = grl_color_new(150, 220, 150, 255);
	} else {
		line = lf_ui_online_window_describe(self->client, lf_game_get_config(self->game));
		colour = state == LF_ONLINE_STATE_REFUSED || state == LF_ONLINE_STATE_FAILED
		         ? grl_color_new(235, 140, 120, 255) : grl_color_new(230, 220, 180, 255);
		/* long refusals are cut for the HUD; the window shows them whole */
		if (g_utf8_strlen(line, -1) > 72) {
			gchar *cut;

			cut = g_utf8_substring(line, 0, 70);
			g_free(line);
			line = g_strconcat(cut, "...", NULL);
			g_free(cut);
		}
	}

	width = lf_hook_event_get_int(event, "width", 1280);
	text_width = grl_measure_text(line, 16);
	shade = grl_color_new(0, 0, 0, 140);
	grl_draw_rectangle(width - text_width - 20, 8, text_width + 12, 22, shade);
	grl_draw_text(line, width - text_width - 14, 12, 16, colour);
	return FALSE;
}

/* --- M16 (U16.5): the server's mods --- */

#define SERVER_COMMAND_OWNER "online-server"

/* the game's loaded client mods, for the server's required ones */
static void
offer_local_mods(LfFeatureOnline *self)
{
	g_auto(GStrv) ids = NULL;
	g_autoptr(GPtrArray) loaded = NULL;
	g_autoptr(GPtrArray) versions = NULL;
	LfModHost *host;
	guint i;

	host = lf_game_get_mod_host(self->game);
	loaded = g_ptr_array_new();
	versions = g_ptr_array_new();
	if (host != NULL) {
		ids = lf_mod_host_list_mods(host);
		for (i = 0; ids[i] != NULL; i++) {
			const gchar *version;

			if (!lf_mod_host_is_loaded(host, ids[i]))
				continue;
			version = NULL;
			lf_mod_host_get_mod_info(host, ids[i], &version, NULL, NULL, NULL);
			g_ptr_array_add(loaded, ids[i]);
			g_ptr_array_add(versions, (gpointer)(version != NULL ? version : "0"));
		}
	}
	g_ptr_array_add(loaded, NULL);
	g_ptr_array_add(versions, NULL);
	lf_online_client_set_local_mods(self->client, (const gchar * const *)loaded->pdata,
	                                (const gchar * const *)versions->pdata);
}

/* a slash command of the server's: the line goes to the server */
static gboolean
run_server_command(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_autofree gchar *line = NULL;
	LfFeatureOnline *self;

	(void)runner;
	self = (LfFeatureOnline *)user_data;
	line = argument != NULL && argument[0] != '\0' ? g_strdup_printf("%s %s", command, argument)
	                                               : g_strdup(command);
	if (self->client == NULL || lf_online_client_send_command(self->client, line) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "/%s: not online", command);
		return FALSE;
	}
	return TRUE;
}

/* online: the server's rules on the game's bus and its commands in /slash */
static void
bind_server_mods(
	LfFeatureOnline *self,
	LfSession       *session
){
	g_auto(GStrv) commands = NULL;
	LfMacroRunner *runner;
	gint timeout;
	guint bound;
	guint i;

	g_object_get(lf_game_get_config(self->game), "online-rule-timeout", &timeout, NULL);
	lf_online_client_set_rule_timeout(self->client, (guint)MAX(timeout, 1));
	bound = lf_online_client_bind_rules(self->client, lf_game_get_hooks(self->game));
	if (bound > 0)
		g_message("online: the realm decides %u formula(s)", bound);

	runner = session != NULL ? lf_macro_runner_get_for_session(session) : NULL;
	if (runner == NULL)
		return;
	lf_macro_runner_unregister_owner(runner, SERVER_COMMAND_OWNER);
	commands = lf_online_client_list_commands(self->client);
	for (i = 0; commands[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;

		/* the game's own commands win over a server's */
		if (!lf_macro_runner_register_command(runner, commands[i], NULL, SERVER_COMMAND_OWNER,
		                                      run_server_command, self, NULL, &error))
			g_message("online: the realm's /%s is not available: %s", commands[i], error->message);
	}
}

static void
unbind_server_mods(
	LfFeatureOnline *self,
	LfSession       *session
){
	LfMacroRunner *runner;

	if (self->client != NULL)
		lf_online_client_unbind_rules(self->client);
	runner = session != NULL ? lf_macro_runner_get_for_session(session) : NULL;
	if (runner != NULL)
		lf_macro_runner_unregister_owner(runner, SERVER_COMMAND_OWNER);
}

static void
on_command_result(
	LfOnlineClient *client,
	guint64         request,
	gboolean        ok,
	const gchar    *text,
	gpointer        user_data
){
	LfFeatureOnline *self;
	LfSession *session;

	(void)client;
	(void)request;
	self = (LfFeatureOnline *)user_data;
	session = lf_game_get_session(self->game);
	if (session != NULL && text != NULL && text[0] != '\0')
		lf_session_post_message_for(session, text, ok ? 6.0 : 8.0);
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfFeatureOnline *self;
	LfSession *session;

	self = (LfFeatureOnline *)user_data;
	session = lf_game_get_session(self->game);
	if (state != LF_ONLINE_STATE_ONLINE)
		g_clear_pointer(&self->room, g_free);
	/* M16 (U16.5): the realm's mods: checked, bound, released */
	if (state == LF_ONLINE_STATE_CONNECTING)
		offer_local_mods(self);
	if (state == LF_ONLINE_STATE_ONLINE)
		bind_server_mods(self, session);
	else
		unbind_server_mods(self, session);
	if (session == NULL)
		return;
	if (state == LF_ONLINE_STATE_ONLINE) {
		g_autofree gchar *text = NULL;

		text = lf_ui_online_window_describe(client, lf_game_get_config(self->game));
		lf_session_post_message(session, text);
	} else if (state == LF_ONLINE_STATE_REFUSED || state == LF_ONLINE_STATE_FAILED) {
		g_autofree gchar *text = NULL;

		text = lf_ui_online_window_describe(client, lf_game_get_config(self->game));
		lf_session_post_message_for(session, text, 8.0);
	}
}

static void
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	LfFeatureOnline *self;
	LfSession *session;

	(void)client;
	self = (LfFeatureOnline *)user_data;
	session = lf_game_get_session(self->game);
	if (session != NULL)
		lf_session_post_message_for(session, text, kind == LF_ONLINE_NOTICE_MOTD ? 8.0 : 5.0);
}

static gboolean
online_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	LfFeatureOnline *self;
	g_autofree gchar *ca_file = NULL;
	LfConfig *config;
	LfUiManager *ui;
	LfSession *session;

	self = LF_FEATURE_ONLINE(feature);
	config = lf_game_get_config(game);
	self->game = game;
	self->client = lf_online_client_new();
	g_object_get(config, "online-ca-file", &ca_file, NULL);
	if (ca_file != NULL && ca_file[0] != '\0' &&
	    !lf_online_client_set_trust_file(self->client, ca_file, error)) {
		g_clear_object(&self->client);
		return FALSE;
	}
	self->state_id = g_signal_connect(self->client, "state-changed", G_CALLBACK(on_state), self);
	self->notice_id = g_signal_connect(self->client, "notice", G_CALLBACK(on_notice), self);
	self->command_id = g_signal_connect(self->client, "command-result",
	                                    G_CALLBACK(on_command_result), self);

	self->hooks = (LfHookBus *)g_object_ref(lf_game_get_hooks(game));
	self->update_id = lf_hook_bus_connect(self->hooks, LF_HOOK_POST_UPDATE, online_update, self,
	                                      NULL, LF_HOOK_PRIORITY_DEFAULT);
	self->draw_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DRAW_HUD, online_draw, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);

	ui = lf_game_get_ui(game);
	if (ui != NULL)
		lf_ui_online_window_set_client(ui, self->client, config);
	session = lf_game_get_session(game);
	if (session != NULL)
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, self->client);
	self->active = TRUE;
	return TRUE;
}

static void
online_deactivate(
	LfFeature *feature,
	LfGame    *game
){
	LfFeatureOnline *self;
	LfUiManager *ui;
	LfSession *session;

	self = LF_FEATURE_ONLINE(feature);
	self->active = FALSE;
	if (self->hooks != NULL) {
		if (self->update_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->update_id);
		if (self->draw_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->draw_id);
		self->update_id = 0;
		self->draw_id = 0;
	}
	g_clear_object(&self->hooks);
	ui = lf_game_get_ui(game);
	if (ui != NULL)
		lf_ui_online_window_set_client(ui, NULL, NULL);
	session = lf_game_get_session(game);
	if (session != NULL)
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, NULL);
	if (self->client != NULL) {
		unbind_server_mods(self, session);
		g_signal_handler_disconnect(self->client, self->state_id);
		g_signal_handler_disconnect(self->client, self->notice_id);
		g_signal_handler_disconnect(self->client, self->command_id);
		/* an orderly goodbye when the game stops */
		lf_online_client_disconnect(self->client);
		g_clear_object(&self->client);
	}
	g_clear_pointer(&self->room, g_free);
}

static void
lf_feature_online_finalize(GObject *object)
{
	LfFeatureOnline *self;

	self = LF_FEATURE_ONLINE(object);
	g_clear_object(&self->client);
	g_clear_object(&self->hooks);
	g_free(self->room);
	G_OBJECT_CLASS(lf_feature_online_parent_class)->finalize(object);
}

static void
lf_feature_online_class_init(LfFeatureOnlineClass *klass)
{
	LfFeatureClass *fc;

	G_OBJECT_CLASS(klass)->finalize = lf_feature_online_finalize;
	fc = LF_FEATURE_CLASS(klass);
	fc->id = "online";
	fc->description = "Online play on a librefall realm server (connect window, HUD indicator)";
	fc->default_enabled = FALSE;
	fc->activate = online_activate;
	fc->deactivate = online_deactivate;
}

static void
lf_feature_online_init(LfFeatureOnline *self)
{
	(void)self;
}
