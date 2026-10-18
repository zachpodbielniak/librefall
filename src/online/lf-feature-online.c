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
 *
 * M18 (U18.1): the feature also owns the client's #LfOnlineMarket and,
 * per session, the player's #LfOnlineGoods (a new game or a loaded save
 * gets new goods), hands them to the auction house and trade windows
 * (the banker of a region's capital is its auctioneer online) and
 * invites the nearest player to trade on the "trade" action (unbound by
 * default).
 */

#include "librefall.h"
#include "online/lf-feature-online-private.h"

#include <math.h>
#include <string.h>
#include <graylib.h>

/* how long the game waits at its end for the market's pending answers */
#define GOODS_DRAIN_US (2 * G_USEC_PER_SEC)

/* corrections smaller than this are left to the next input */
#define TELEPORT_DISTANCE (LF_ONLINE_CORRECTION_DISTANCE * 4.0)

struct _LfFeatureOnline {
	LfFeature       parent_instance;
	LfGame         *game;        /* borrowed: the game outlives its features */
	LfHookBus      *hooks;       /* owned */
	LfOnlineClient *client;      /* owned */
	LfOnlineMarket *market;      /* owned: the client's market end */
	LfOnlineGoods  *goods;       /* owned: the current session's goods */
	LfOnlineCrafting *crafting;  /* owned: the current session's crafting end (M18 U18.2) */
	LfProfessions  *gathering;   /* borrowed: the professions whose gathers go to the realm */
	guint           update_id;
	guint           draw_id;
	gulong          state_id;
	gulong          notice_id;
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

/* M18 (U18.2): stops sending gathers to the realm */
static void
gathering_off(LfFeatureOnline *self)
{
	if (self->gathering == NULL)
		return;
	lf_professions_set_gather_handler(self->gathering, NULL, NULL, NULL);
	g_object_remove_weak_pointer(G_OBJECT(self->gathering), (gpointer *)&self->gathering);
	self->gathering = NULL;
}

/* online.professions on and the session's professions there: their
 * gathers go to the realm (the handler sends only while online) */
static void
gathering_follow(
	LfFeatureOnline *self,
	LfSession       *session
){
	LfProfessions *professions;
	gboolean wanted;

	wanted = FALSE;
	g_object_get(lf_game_get_config(self->game), "online-professions", &wanted, NULL);
	professions = wanted && self->crafting != NULL ? lf_professions_get_for_session(session) : NULL;
	if (professions == self->gathering)
		return;
	gathering_off(self);
	if (professions == NULL)
		return;
	self->gathering = professions;
	g_object_add_weak_pointer(G_OBJECT(professions), (gpointer *)&self->gathering);
	lf_professions_set_gather_handler(professions, lf_online_crafting_gather_handler,
	                                  g_object_ref(self->crafting), g_object_unref);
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
	/* M18: the player's goods follow the session (new game, loaded save) */
	if (self->goods == NULL || lf_online_goods_get_session(self->goods) != session) {
		g_clear_object(&self->goods);
		self->goods = lf_online_goods_new(self->market, session);
		{
			g_autofree gchar *saves = NULL;
			g_autofree gchar *journals = NULL;
			LfSaveGame *save_game;

			/* the market journal lives with the saves (the profile's) */
			save_game = lf_session_get_save_game(session);
			if (save_game != NULL)
				saves = g_strdup(lf_save_game_get_directory(save_game));
			if (saves == NULL || saves[0] == '\0') {
				g_free(saves);
				saves = lf_save_game_default_directory();
			}
			journals = g_build_filename(saves, "online", NULL);
			lf_online_goods_set_journal_dir(self->goods, journals);
			/* M18 (U18.2): the crafting end follows the session too */
			gathering_off(self);
			g_clear_object(&self->crafting);
			self->crafting = lf_online_crafting_new(self->client, session);
			lf_online_crafting_set_goods(self->crafting, self->goods);
			lf_online_crafting_set_journal_dir(self->crafting, journals);
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY, self->crafting);
		}
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY, self->goods);
	}
	if (ui != NULL && lf_ui_crafting_window_get_crafting(ui) != self->crafting)
		lf_ui_crafting_window_set_crafting(ui, self->crafting);
	gathering_follow(self, session);
	if (ui != NULL && lf_ui_market_window_get_goods(ui) != self->goods)
		lf_ui_market_window_set_goods(ui, self->goods);
	auto_connect(self);

	/* the online key opens the window, or closes it */
	input = lf_game_get_input(self->game);
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "online")) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_ONLINE);
		else if (!lf_ui_windows_any_open(ui))
			lf_ui_online_window_open(ui);
	}
	/* M18 (U18.2): the crafting-orders key opens the notice board */
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "crafting-orders")) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS);
		else if (!lf_ui_windows_any_open(ui))
			lf_ui_crafting_window_open(ui);
	}
	/* the trade key asks the nearest player near enough */
	if (input != NULL && lf_input_was_pressed(input, "trade") &&
	    lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE)
		lf_online_market_trade(self->market, LF_TRADE_ACTION_INVITE, NULL, 0, NULL);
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
	self->market = lf_online_market_new(self->client);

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
	/* M18: answers the goods still wait for, for a moment, so a request
	 * sent just before the game stops is not left unresolved */
	if (self->goods != NULL && self->client != NULL) {
		gint64 deadline;

		deadline = g_get_monotonic_time() + GOODS_DRAIN_US;
		while ((lf_online_goods_get_pending_count(self->goods) > 0 ||
		        (self->crafting != NULL && lf_online_crafting_get_pending_count(self->crafting) > 0)) &&
		       lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE &&
		       g_get_monotonic_time() < deadline) {
			lf_online_client_iterate(self->client);
			g_usleep(1000);
		}
	}
	ui = lf_game_get_ui(game);
	if (ui != NULL) {
		lf_ui_online_window_set_client(ui, NULL, NULL);
		lf_ui_market_window_set_goods(ui, NULL);
		lf_ui_crafting_window_set_crafting(ui, NULL);
	}
	gathering_off(self);
	session = lf_game_get_session(game);
	if (session != NULL) {
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, NULL);
		if (self->goods != NULL &&
		    g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY) == self->goods)
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY, NULL);
		if (self->crafting != NULL &&
		    g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY) == self->crafting)
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY, NULL);
	}
	g_clear_object(&self->crafting);
	g_clear_object(&self->goods);
	if (self->client != NULL) {
		g_signal_handler_disconnect(self->client, self->state_id);
		g_signal_handler_disconnect(self->client, self->notice_id);
		/* an orderly goodbye when the game stops */
		lf_online_client_disconnect(self->client);
		g_clear_object(&self->market);
		g_clear_object(&self->client);
	}
	g_clear_pointer(&self->room, g_free);
}

static void
lf_feature_online_finalize(GObject *object)
{
	LfFeatureOnline *self;

	self = LF_FEATURE_ONLINE(object);
	gathering_off(self);
	g_clear_object(&self->crafting);
	g_clear_object(&self->goods);
	g_clear_object(&self->market);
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
