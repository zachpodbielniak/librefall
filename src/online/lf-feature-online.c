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
 * Notices and refusals also go to the message line.
 *
 * U16.2 (presence) adds: the other players' bodies (lf-online-peers.c)
 * in the 3D pass and their name plates in the HUD; the chat lines on
 * the HUD (online.chat-lines, online.chat-fade); the "chat",
 * "chat-window" and "roster" actions (unbound by default); the chat
 * commands as slash commands of the session's macro runner (owner
 * "online"; /say and /s overridden while the feature is active); the
 * body's look sent to the server; the "chat-received" hook for every
 * line that reaches the log.
 *
 * M18 (U18.1): the feature also owns the client's #LfOnlineMarket and,
 * per session, the player's #LfOnlineGoods (a new game or a loaded save
 * gets new goods), hands them to the auction house and trade windows
 * (the banker of a region's capital is its auctioneer online) and
 * invites the nearest player to trade on the "trade" action (unbound by
 * default).
 *
 * U19.1: the group finder's game side (lf-finder-game.c) runs with the
 * others; its window opens on the "group-finder" action (unbound by
 * default), and inside an instance's dungeon the room reported is the
 * instance's.
 */

#include "librefall.h"
#include "online/lf-feature-online-private.h"
#include "online/lf-online-peers-private.h"
#include "online/lf-party-game-private.h"
#include "online/lf-multibox-game-private.h"
#include "online/lf-world-game-private.h"
#include "online/lf-finder-game-private.h"
#include "online/lf-pvp-game-private.h"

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
	LfPartyGame    *party;       /* owned: U16.3 parties and raid groups */
	LfMultiboxGame *multibox;    /* owned: U16.4 multiboxing */
	LfWorldGame    *world;       /* owned: U17.1 the shared world */
	LfOnlineMarket *market;      /* owned: the client's market end */
	LfOnlineGoods  *goods;       /* owned: the current session's goods */
	LfOnlineCrafting *crafting;  /* owned: the current session's crafting end (M18 U18.2) */
	LfProfessions  *gathering;   /* borrowed: the professions whose gathers go to the realm */
	LfOnlineEstate *estate;      /* owned: M18, the realm's holdings */
	LfFinderGame   *finder;      /* owned: U19.1 the group finder */
	LfPvpGame      *pvp;         /* owned: U19.2 player against player */
	guint           update_id;
	guint           draw_id;
	gboolean        iterated;    /* the update ran since the last draw */
	gulong          state_id;
	gulong          notice_id;
	gulong          command_id;  /* M16 (U16.5): server command answers */
	gchar          *room;        /* the room entered last */
	gboolean        auto_tried;
	gboolean        active;

	/* U16.2: presence */
	LfOnlinePeers  *peers;
	guint           body_draw_id;
	gulong          line_id;
	LfMacroRunner  *runner;      /* weak: the runner the commands are on */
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
	       lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin);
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
	/* U19.1: a member of an instance in its dungeon is in the instance's room */
	{
		gchar *instance;

		instance = lf_finder_game_room_key(self->finder, room);
		g_free(room);
		room = instance;
	}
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

/* ------------------------------------------------------------------ */
/* U16.2: slash commands                                              */

#define ONLINE_COMMAND_OWNER "online"

/* a chat command run from a macro or a typed line */
static gboolean
run_chat_command(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfFeatureOnline *self;
	LfOnlinePresence *presence;

	self = (LfFeatureOnline *)user_data;
	if (self->client == NULL)
		return TRUE;
	presence = lf_online_client_get_presence(self->client);
	/* offline, /say keeps its classic meaning: a line on the message line */
	if ((g_ascii_strcasecmp(command, "say") == 0 || g_ascii_strcasecmp(command, "s") == 0) &&
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE) {
		LfSession *session;

		session = lf_macro_runner_get_session(runner);
		if (session != NULL && argument != NULL && argument[0] != '\0')
			lf_session_post_message(session, argument);
		return TRUE;
	}
	/*
	 * the gaps unit: "/realm" is both the realm chat channel (registered
	 * here first) and the world's realm character command; the bare
	 * command and its words "import" and "rest" are the character's
	 * (M17), any other text is a line to the realm's channel
	 */
	if (g_ascii_strcasecmp(command, "realm") == 0) {
		g_autofree gchar *word = g_ascii_strdown(argument != NULL ? argument : "", -1);

		g_strstrip(word);
		if (word[0] == '\0' || strcmp(word, "import") == 0 || strcmp(word, "rest") == 0)
			return lf_world_game_run_command(runner, lf_online_world_get_for_client(self->client),
			                                 "realm", word, error);
	}
	if (!lf_online_presence_run_command(presence, command, argument, error))
		return FALSE;
	return TRUE;
}

/* the chat commands on the session's macro runner, once per runner */
static void
register_commands(
	LfFeatureOnline *self,
	LfSession       *session
){
	g_auto(GStrv) names = NULL;
	LfMacroRunner *runner;
	guint i;

	runner = lf_macro_runner_get_for_session(session);
	if (runner == NULL || runner == self->runner)
		return;
	if (self->runner != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->runner), (gpointer *)&self->runner);
	self->runner = runner;
	g_object_add_weak_pointer(G_OBJECT(runner), (gpointer *)&self->runner);

	names = lf_online_presence_list_commands();
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *help = NULL;
		gboolean ok;

		help = g_strdup_printf(LF_TR("/%s - online chat (docs/manual/chat.org)"), names[i]);
		if (strcmp(names[i], "say") == 0 || strcmp(names[i], "s") == 0)
			ok = lf_macro_runner_override_command(runner, names[i], help, ONLINE_COMMAND_OWNER,
			                                      run_chat_command, self, NULL, &error);
		else
			ok = lf_macro_runner_register_command(runner, names[i], help, ONLINE_COMMAND_OWNER,
			                                      run_chat_command, self, NULL, &error);
		/* a mod's command of the same name keeps its place */
		if (!ok)
			g_debug("online: /%s: %s", names[i], error->message);
	}
}

static void
unregister_commands(LfFeatureOnline *self)
{
	if (self->runner == NULL)
		return;
	lf_macro_runner_unregister_owner(self->runner, ONLINE_COMMAND_OWNER);
	g_object_remove_weak_pointer(G_OBJECT(self->runner), (gpointer *)&self->runner);
	self->runner = NULL;
}

/* every line of the log is offered to "chat-received" (a mod may hide it) */
static void
on_chat_line(
	LfOnlinePresence *presence,
	LfOnlineChatLine *line,
	gpointer          user_data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfFeatureOnline *self;

	(void)presence;
	self = (LfFeatureOnline *)user_data;
	if (self->hooks == NULL ||
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_CHAT_RECEIVED) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_CHAT_RECEIVED);
	lf_hook_event_set_string(event, "channel",
	                         lf_enum_to_nick(LF_TYPE_ONLINE_CHAT_CHANNEL,
	                                         (gint)lf_online_chat_line_get_channel(line)));
	lf_hook_event_set_string(event, "sender", lf_online_chat_line_get_sender(line));
	lf_hook_event_set_string(event, "target", lf_online_chat_line_get_target(line));
	lf_hook_event_set_string(event, "text", lf_online_chat_line_get_text(line));
	lf_hook_event_set_int(event, "entity", (gint64)lf_online_chat_line_get_entity(line));
	lf_hook_event_set_boolean(event, "outgoing", lf_online_chat_line_is_outgoing(line));
	if (lf_hook_bus_emit(self->hooks, event))
		lf_online_chat_line_set_hidden(line, TRUE);
}

/*
 * worn_looks:
 * M21 integration (transmog on M16's peers): one entry per equipped
 * slot, the slot's nick and the appearance id drawn there: the item's
 * transmogrified look (a "hidden." one too) while transmog.enabled is
 * on, else its own; slots whose item has no appearance are left out.
 * (transfer floating)
 */
static GVariant *
worn_looks(LfSession *session)
{
	GVariantBuilder builder;
	LfEquipTable *equipment;
	LfTransmog *transmog;
	LfPlayer *player;
	gint slot;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ss)"));
	player = lf_session_get_player(session);
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	transmog = lf_transmog_get_for_session(session);
	for (slot = 0; equipment != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		g_autofree gchar *own = NULL;
		const gchar *look;
		LfItem *item;

		item = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		if (item == NULL)
			continue;
		look = transmog != NULL && lf_transmog_is_enabled(transmog) ? lf_item_get_look(item) : NULL;
		if (look == NULL)
			look = own = lf_transmog_get_appearance_id(item);
		if (look == NULL || look[0] == '\0')
			continue;
		g_variant_builder_add(&builder, "(ss)", lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, slot), look);
	}
	return g_variant_builder_end(&builder);
}

/* the other players of the room follow the replication */
static void
follow_peers(
	LfFeatureOnline *self,
	LfSession       *session,
	gdouble          delta
){
	LfPlayer *player;
	gfloat origin[3];

	if (lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE || self->room == NULL ||
	    !room_origin(session, self->room, origin)) {
		lf_online_peers_clear(self->peers);
		return;
	}
	lf_online_peers_update(self->peers, self->client, origin, delta);

	/* this player's own look, for the others (sent when it changes) */
	player = lf_session_get_player(session);
	if (player != NULL)
		lf_online_presence_set_appearance(lf_online_client_get_presence(self->client),
		                                  lf_player_get_race(player),
		                                  lf_entity_get_gender(LF_ENTITY(player)),
		                                  (guint)(lf_player_get_face_index(player) % 4));
	/* M21 integration: the worn items' looks (sent when they change) */
	lf_online_presence_set_looks(lf_online_client_get_presence(self->client), worn_looks(session));
}

/* the 3D pass: the other players' bodies */
static gboolean
online_draw_bodies(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFeatureOnline *self;
	LfSession *session;
	gfloat eye[3];

	(void)event;
	self = (LfFeatureOnline *)user_data;
	if (!self->active || lf_online_peers_get_count(self->peers) == 0)
		return FALSE;
	session = lf_game_get_session(self->game);
	if (session == NULL || lf_session_get_assets(session) == NULL)
		return FALSE;
	lf_camera_rig_get_eye(lf_game_get_rig(self->game), eye);
	lf_online_peers_draw(self->peers, lf_online_client_get_presence(self->client), self->hooks,
	                     lf_session_get_assets(session), eye);
	return FALSE;
}

/* the HUD's chat lines, bottom left, newest lowest */
static void
draw_chat_lines(
	LfFeatureOnline *self,
	gint             height
){
	g_autoptr(GPtrArray) lines = NULL;
	g_autoptr(GPtrArray) shown = NULL;
	LfConfig *config;
	gdouble fade;
	gint wanted;
	gint64 now;
	gint font;
	gint line_h;
	gint base_x;
	gint base_y;
	gint i;
	guint j;

	config = lf_game_get_config(self->game);
	g_object_get(config, "online-chat-lines", &wanted, "online-chat-fade", &fade, NULL);
	if (wanted <= 0)
		return;
	now = g_get_real_time() / G_USEC_PER_SEC;
	lines = lf_online_presence_get_lines(lf_online_client_get_presence(self->client));
	shown = g_ptr_array_new();
	for (i = (gint)lines->len - 1; i >= 0 && shown->len < (guint)wanted; i--) {
		LfOnlineChatLine *line;

		line = (LfOnlineChatLine *)g_ptr_array_index(lines, (guint)i);
		if (lf_online_chat_line_is_hidden(line))
			continue;
		if ((gdouble)(now - lf_online_chat_line_get_time(line)) > fade)
			break;
		g_ptr_array_add(shown, line);
	}
	if (shown->len == 0)
		return;
	/* the HUD layout's "chat-lines" at the bottom left, newest lowest;
	 * sized by the canvas and the HUD text size, fewer lines when space
	 * is short (the oldest go first) */
	font = 14;
	line_h = 16;
	base_x = 8;
	base_y = height - 96;
	if (lf_game_get_ui(self->game) != NULL) {
		LfUiManager *ui;
		gint widest;
		gint x;
		gint y;
		gint have;

		ui = lf_game_get_ui(self->game);
		font = MAX(10, (gint)(3.0f * lf_ui_hud_pieces_get_text_pixels(ui) + 0.5f));
		line_h = font + font / 6 + 2;
		widest = 0;
		for (j = 0; j < shown->len; j++) {
			g_autofree gchar *text = NULL;

			text = lf_online_chat_line_format((LfOnlineChatLine *)g_ptr_array_index(shown, j));
			widest = MAX(widest, grl_measure_text(text, font) + 8);
		}
		if (!lf_ui_hud_pieces_claim_pixels(ui, "chat-lines", widest, line_h * (gint)shown->len, line_h,
		                                   &x, &y, &have))
			return;
		/* the newest at the bottom of the place; lines that do not fit go */
		base_x = x;
		base_y = y + have - line_h + 2;
		while (shown->len > 0 && line_h * (gint)shown->len > have)
			g_ptr_array_remove_index(shown, shown->len - 1);
	}
	for (j = 0; j < shown->len; j++) {
		g_autoptr(GrlColor) colour = NULL;
		g_autoptr(GrlColor) shade = NULL;
		g_autofree gchar *text = NULL;
		LfOnlineChatLine *line;
		gint y;

		line = (LfOnlineChatLine *)g_ptr_array_index(shown, j);
		text = lf_online_chat_line_format(line);
		y = base_y - (gint)j * line_h;
		switch (lf_online_chat_line_get_channel(line)) {
		case LF_ONLINE_CHAT_WHISPER:
			colour = grl_color_new(235, 150, 235, 255);
			break;
		case LF_ONLINE_CHAT_PARTY:
			colour = grl_color_new(140, 190, 255, 255);
			break;
		case LF_ONLINE_CHAT_YELL:
			colour = grl_color_new(255, 120, 100, 255);
			break;
		case LF_ONLINE_CHAT_REALM:
		case LF_ONLINE_CHAT_TRADE:
		case LF_ONLINE_CHAT_CUSTOM:
		case LF_ONLINE_CHAT_REGION:
			colour = grl_color_new(250, 200, 140, 255);
			break;
		case LF_ONLINE_CHAT_SYSTEM:
			colour = grl_color_new(230, 220, 120, 255);
			break;
		case LF_ONLINE_CHAT_SAY:
		default:
			colour = grl_color_new(240, 240, 235, 255);
			break;
		}
		shade = grl_color_new(0, 0, 0, 110);
		grl_draw_rectangle(base_x, y - 2, grl_measure_text(text, font) + 8, line_h + 1, shade);
		grl_draw_text(text, base_x + 4, y, font, colour);
	}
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

/* the finder window's Enter button */
static gboolean
finder_enter(
	gpointer   user_data,
	GError   **error
){
	LfFeatureOnline *self;

	self = (LfFeatureOnline *)user_data;
	return self->finder != NULL && lf_finder_game_enter(self->finder, error);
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

	self = (LfFeatureOnline *)user_data;
	if (!self->active)
		return FALSE;
	/* the gaps unit: online.datagrams, followed live (the client asks or gives up) */
	{
		gboolean datagrams;

		g_object_get(lf_game_get_config(self->game), "online-datagrams", &datagrams, NULL);
		lf_online_client_set_datagrams(self->client, datagrams);
	}
	lf_online_client_iterate(self->client);
	self->iterated = TRUE;
	/* the gaps unit: journaled wagon loads and takes, once in a room */
	if (self->estate != NULL)
		lf_online_estate_poll(self->estate);
	session = lf_game_get_session(self->game);
	if (session == NULL)
		return FALSE;

	/* the UI and the session may come after the activation (front end) */
	ui = lf_game_get_ui(self->game);
	if (ui != NULL && lf_ui_online_window_get_client(ui) != self->client) {
		lf_ui_online_window_set_client(ui, self->client, lf_game_get_config(self->game));
		lf_ui_finder_window_set_finder(ui, lf_finder_game_get_finder(self->finder), finder_enter, self, NULL);
		lf_ui_pvp_window_set_client(ui, self->client);
	}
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
			/* the gaps unit: the wagon loads and takes are journaled too */
			if (self->estate != NULL) {
				lf_online_estate_set_journal_dir(self->estate, journals);
				lf_online_estate_set_session(self->estate, session);
			}
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY, self->crafting);
		}
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY, self->goods);
	}
	if (ui != NULL && lf_ui_crafting_window_get_crafting(ui) != self->crafting)
		lf_ui_crafting_window_set_crafting(ui, self->crafting);
	gathering_follow(self, session);
	if (ui != NULL && lf_ui_market_window_get_goods(ui) != self->goods)
		lf_ui_market_window_set_goods(ui, self->goods);
	/* M18: the realm's holdings for the realty window and lf.realty */
	if (ui != NULL && lf_ui_realty_window_get_estate(ui) != self->estate)
		lf_ui_realty_window_set_estate(ui, self->estate);
	if (g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_ESTATE_KEY) != self->estate)
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_ESTATE_KEY, self->estate);
	auto_connect(self);
	register_commands(self, session);

	/* the online key opens the window, or closes it */
	input = lf_game_get_input(self->game);
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "online")) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ONLINE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_ONLINE);
		else if (!lf_ui_windows_any_open(ui))
			lf_ui_online_window_open(ui);
	}
	/* U16.2: typing, the chat window, the roster */
	if (ui != NULL && input != NULL) {
		if (lf_input_was_pressed(input, "chat") && !lf_ui_windows_any_open(ui))
			lf_ui_chat_window_type(ui);
		if (lf_input_was_pressed(input, "chat-window")) {
			if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHAT))
				lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_CHAT);
			else if (!lf_ui_windows_any_open(ui))
				lf_ui_chat_window_open(ui);
		}
		if (lf_input_was_pressed(input, "roster")) {
			if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ROSTER))
				lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_ROSTER);
			else if (!lf_ui_windows_any_open(ui))
				lf_ui_roster_window_open(ui);
		}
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
	/* M18: the realty key (unbound by default) */
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "realty"))
		lf_ui_windows_handle_action(ui, "realty");
	/* U19.1: the group finder's key, window and place */
	if (ui != NULL) {
		LfWorld *world;
		LfLocation *location;
		gint x;
		gint y;

		if (input != NULL && lf_input_was_pressed(input, "group-finder")) {
			if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FINDER))
				lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_FINDER);
			else if (!lf_ui_windows_any_open(ui))
				lf_ui_finder_window_open(ui);
		}
		world = lf_session_get_world(session);
		if (world != NULL && lf_world_get_space(world) != LF_SPACE_NONE) {
			lf_world_get_map_pixel(world, &x, &y);
			location = lf_world_get_location(world);
			lf_ui_finder_window_set_here(ui, x, y, location != NULL ? lf_location_get_name(location) : NULL);
		}
	}
	/* U19.2: the pvp key opens the PvP window, or closes it */
	if (ui != NULL && input != NULL && lf_input_was_pressed(input, "pvp")) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_QUEUE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
		else if (!lf_ui_windows_any_open(ui))
			lf_ui_pvp_window_open(ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
	}
	follow_player(self);
	follow_peers(self, session, lf_hook_event_get_double(event, "delta", 0.0));
	lf_party_game_update(self->party, session);
	lf_multibox_game_update(self->multibox, session);
	lf_world_game_update(self->world, session);
	lf_finder_game_update(self->finder, session);
	lf_pvp_game_update(self->pvp, session, ui);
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
	if (!self->active)
		return FALSE;
	/*
	 * a paused game (a window open, the online window connecting) runs no
	 * update: the connection is kept alive from the draw instead, or the
	 * realm drops an idle player and the connection never completes
	 */
	if (!self->iterated)
		lf_online_client_iterate(self->client);
	self->iterated = FALSE;
	if (lf_hook_event_get_boolean(event, "front-end", FALSE))
		return FALSE;
	/* photo mode and a hidden HUD show none of it */
	if (lf_hook_event_get_boolean(event, "photo", FALSE) ||
	    lf_hook_event_get_boolean(event, "hud-hidden", FALSE))
		return FALSE;
	state = lf_online_client_get_state(self->client);
	if (state == LF_ONLINE_STATE_OFFLINE)
		return FALSE;

	/* U16.2: name plates and chat lines, under no window */
	if (state == LF_ONLINE_STATE_ONLINE &&
	    (lf_game_get_ui(self->game) == NULL || !lf_ui_windows_any_open(lf_game_get_ui(self->game)))) {
		LfConfig *config;
		gboolean plates;
		gdouble distance;
		gdouble fov;

		config = lf_game_get_config(self->game);
		g_object_get(config, "online-name-plates", &plates, "online-name-plate-distance", &distance,
		             "video-fov", &fov, NULL);
		if (plates && lf_online_peers_get_count(self->peers) > 0) {
			gfloat eye[3];
			gfloat target[3];

			lf_camera_rig_get_eye(lf_game_get_rig(self->game), eye);
			lf_camera_rig_get_target(lf_game_get_rig(self->game), target);
			lf_online_peers_draw_plates(self->peers, lf_online_client_get_presence(self->client),
			                            eye, target, (gfloat)fov,
			                            (gint)lf_hook_event_get_int(event, "width", 1280),
			                            (gint)lf_hook_event_get_int(event, "height", 720),
			                            (gfloat)distance);
		}
		draw_chat_lines(self, (gint)lf_hook_event_get_int(event, "height", 720));
	}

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

	/* U16.3: the party frames */
	lf_party_game_draw(self->party, event);

	/* the HUD layout's "online-status" under the compass */
	if (lf_game_get_ui(self->game) != NULL) {
		guint32 ink;

		ink = ((guint32)colour->r << 24) | ((guint32)colour->g << 16) | ((guint32)colour->b << 8) | 0xFFu;
		(void)lf_ui_hud_pieces_draw_line(lf_game_get_ui(self->game), "online-status", line, 3.0f, 0x0000008Cu, ink);
		return FALSE;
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
	/* the gaps unit: 0 asks in the background, never waiting */
	lf_online_client_set_rule_timeout(self->client, (guint)MAX(timeout, 0));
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

/*
 * resolve_link:
 * The gaps unit (G4): "[words]" in a chat line names the first item of
 * the player's pack called that (case does not matter); its saved state
 * travels as the line's item link.  Gold is never linked.
 */
static GVariant *
resolve_link(
	const gchar *name,
	gpointer     user_data
){
	LfFeatureOnline *self;
	LfSession *session;
	LfPlayer *player;
	LfItemCollection *pack;
	g_autofree gchar *wanted = NULL;
	guint i;

	self = (LfFeatureOnline *)user_data;
	session = self->game != NULL ? lf_game_get_session(self->game) : NULL;
	player = session != NULL ? lf_session_get_player(session) : NULL;
	if (player == NULL)
		return NULL;
	wanted = g_utf8_casefold(name, -1);
	pack = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; i < lf_item_collection_get_count(pack); i++) {
		g_autofree gchar *item_name = NULL;
		g_autofree gchar *folded = NULL;
		g_autoptr(GVariant) state = NULL;
		LfItem *item;
		GVariantDict link;

		item = lf_item_collection_get_item(pack, i);
		if (item == NULL || lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY)
			continue;
		item_name = lf_item_get_name(item);
		folded = g_utf8_casefold(item_name, -1);
		if (g_strcmp0(folded, wanted) != 0)
			continue;
		state = lf_item_save_state(item);
		g_variant_dict_init(&link, NULL);
		g_variant_dict_insert_value(&link, "state", state);
		g_variant_dict_insert(&link, "name", "s", item_name);
		return g_variant_ref_sink(g_variant_dict_end(&link));
	}
	return NULL;
}

static gboolean
online_activate(
	LfFeature  *feature,
	LfGame     *game,
	GError    **error
){
	LfFeatureOnline *self;
	g_autofree gchar *ca_file = NULL;
	g_autofree gchar *ca_expanded = NULL;
	const gchar *home;
	LfConfig *config;
	LfUiManager *ui;
	LfSession *session;

	self = LF_FEATURE_ONLINE(feature);
	config = lf_game_get_config(game);
	self->game = game;
	self->client = lf_online_client_new();
	/* the gaps unit: before the first log-in, so the welcome asks at once */
	{
		gboolean datagrams;

		g_object_get(config, "online-datagrams", &datagrams, NULL);
		lf_online_client_set_datagrams(self->client, datagrams);
	}
	/* a leading ~/ is the account's home; the stored option stays as written */
	g_object_get(config, "online-ca-file", &ca_file, NULL);
	if (ca_file != NULL && ca_file[0] != '\0') {
		home = g_get_home_dir();
		ca_expanded = lf_fs_expand_home(ca_file, home != NULL ? home : "");
		if (!lf_online_client_set_trust_file(self->client, ca_expanded, error)) {
			g_clear_object(&self->client);
			return FALSE;
		}
	}
	self->estate = lf_online_estate_new(self->client);
	self->state_id = g_signal_connect(self->client, "state-changed", G_CALLBACK(on_state), self);
	self->notice_id = g_signal_connect(self->client, "notice", G_CALLBACK(on_notice), self);
	self->line_id = g_signal_connect(lf_online_client_get_presence(self->client), "chat-line",
	                                 G_CALLBACK(on_chat_line), self);
	lf_online_presence_set_link_resolver(lf_online_client_get_presence(self->client), resolve_link, self, NULL);
	if (self->peers == NULL)
		self->peers = lf_online_peers_new();
	self->party = lf_party_game_new(game, self->client);
	self->multibox = lf_multibox_game_new(game, self->client);
	self->command_id = g_signal_connect(self->client, "command-result",
	                                    G_CALLBACK(on_command_result), self);
	self->world = lf_world_game_new(self->client);
	self->market = lf_online_market_new(self->client);
	self->finder = lf_finder_game_new(self->client);
	/* the gaps unit G5: a ghost goes back into its corpse's instance */
	lf_world_game_set_finder(self->world, self->finder);
	self->pvp = lf_pvp_game_new(self->client);

	self->hooks = (LfHookBus *)g_object_ref(lf_game_get_hooks(game));
	self->update_id = lf_hook_bus_connect(self->hooks, LF_HOOK_POST_UPDATE, online_update, self,
	                                      NULL, LF_HOOK_PRIORITY_DEFAULT);
	self->draw_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DRAW_HUD, online_draw, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->body_draw_id = lf_hook_bus_connect(self->hooks, LF_HOOK_POST_DRAW, online_draw_bodies,
	                                         self, NULL, LF_HOOK_PRIORITY_DEFAULT);

	ui = lf_game_get_ui(game);
	if (ui != NULL) {
		lf_ui_online_window_set_client(ui, self->client, config);
		lf_ui_realty_window_set_estate(ui, self->estate);
		lf_ui_finder_window_set_finder(ui, lf_finder_game_get_finder(self->finder), finder_enter, self, NULL);
		lf_ui_pvp_window_set_client(ui, self->client);
	}
	session = lf_game_get_session(game);
	if (session != NULL) {
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, self->client);
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_ESTATE_KEY, self->estate);
	}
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
		if (self->body_draw_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->body_draw_id);
		self->update_id = 0;
		self->draw_id = 0;
		self->body_draw_id = 0;
	}
	unregister_commands(self);
	if (self->peers != NULL) {
		lf_online_peers_release_gpu(self->peers);
		lf_online_peers_clear(self->peers);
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
		lf_ui_realty_window_set_estate(ui, NULL);
		lf_ui_market_window_set_goods(ui, NULL);
		lf_ui_crafting_window_set_crafting(ui, NULL);
		lf_ui_finder_window_set_finder(ui, NULL, NULL, NULL, NULL);
		lf_ui_pvp_window_set_client(ui, NULL);
	}
	gathering_off(self);
	session = lf_game_get_session(game);
	if (session != NULL) {
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CLIENT_KEY, NULL);
		g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_ESTATE_KEY, NULL);
		if (self->goods != NULL &&
		    g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY) == self->goods)
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_GOODS_KEY, NULL);
		if (self->crafting != NULL &&
		    g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY) == self->crafting)
			g_object_set_data(G_OBJECT(session), LF_FEATURE_ONLINE_CRAFTING_KEY, NULL);
	}
	g_clear_object(&self->estate);
	g_clear_object(&self->crafting);
	g_clear_object(&self->goods);
	g_clear_pointer(&self->party, lf_party_game_free);
	g_clear_pointer(&self->multibox, lf_multibox_game_free);
	g_clear_pointer(&self->world, lf_world_game_free);
	g_clear_pointer(&self->finder, lf_finder_game_free);
	g_clear_pointer(&self->pvp, lf_pvp_game_free);
	if (self->client != NULL) {
		unbind_server_mods(self, session);
		g_signal_handler_disconnect(self->client, self->state_id);
		g_signal_handler_disconnect(self->client, self->notice_id);
		g_signal_handler_disconnect(lf_online_client_get_presence(self->client), self->line_id);
		g_signal_handler_disconnect(self->client, self->command_id);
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
	unregister_commands(self);
	g_clear_pointer(&self->peers, lf_online_peers_free);
	g_clear_pointer(&self->party, lf_party_game_free);
	g_clear_pointer(&self->multibox, lf_multibox_game_free);
	g_clear_pointer(&self->world, lf_world_game_free);
	gathering_off(self);
	g_clear_object(&self->crafting);
	g_clear_object(&self->goods);
	g_clear_object(&self->market);
	g_clear_object(&self->estate);
	g_clear_pointer(&self->finder, lf_finder_game_free);
	g_clear_pointer(&self->pvp, lf_pvp_game_free);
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
