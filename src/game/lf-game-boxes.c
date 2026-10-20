/*
 * lf-game-boxes.c - a box client of a `--multibox` launch in the game
 *                   window: its slot, label, render scale, frame rate
 *                   cap, the /box command and the box key bindings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  With multibox.box = N (the launcher sets it), the
 * window connects an #LfBoxClient to the launcher's box controller and:
 *
 *   - titles itself `librefall-box-N - Name`, so a compositor (gowl,
 *     sway) can find it by title as well as by its pid;
 *   - follows its slot: without a compositor protocol it sizes (and,
 *     where the system allows, moves) its own window; it draws its 3D
 *     view at the slot's render scale and caps its frame rate (small
 *     background boxes cost less GPU);
 *   - draws its overlay label (box number and character name, the main
 *     box highlighted) with multibox.labels;
 *   - tells the controller its character's name and when its window
 *     gets the focus, raises itself when asked;
 *   - hands the key broadcast's switches (on / off, key groups, round
 *     robin, whether it is the source) to the session's #LfMultibox;
 *   - sends `/box ...` and the box-* key bindings (unbound by default) to
 *     the controller.  Without a box client, /box still reaches a
 *     running launch of multibox.group (lf_box_send_command()).
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <string.h>

#define BOX_SLASH_OWNER "boxes"
#define BOX_MAX_REPLY_LINES (12)

struct _LfGameBoxes {
	LfBoxClient   *client;        /* owned, nullable (not a box) */
	gulong         slot_id;
	gulong         broadcast_id;
	gulong         focus_id;
	gulong         reply_id;
	gboolean       slot_dirty;
	gboolean       broadcast_dirty;
	gboolean       was_focused;
	gint           fps;           /* the cap applied, -1 before one */
	gint           vsync;         /* the swap interval applied: 1, 0, -1 before one */
	gchar         *title;
	LfMacroRunner *runner;        /* weak pointer: the /box command's */
	LfSession     *reply_session; /* weak pointer: where replies go */
	LfMultibox    *multibox;      /* weak pointer: the last one given the switches */
	LfMultiboxLink *link;         /* not a reference: its identity only */
};

static GrlWindow *
grl_window_of(LfGame *game)
{
	LrgWindow *window;

	if (game->window == NULL)
		return NULL;
	window = lrg_game_template_get_window(LRG_GAME_TEMPLATE(game->window));
	if (window == NULL || !LRG_IS_GRL_WINDOW(window))
		return NULL;
	return lrg_grl_window_get_grl_window(LRG_GRL_WINDOW(window));
}

/* --- the controller's messages --- */

static void
on_slot_changed(
	LfBoxClient *client,
	gpointer     user_data
){
	(void)client;
	((LfGameBoxes *)user_data)->slot_dirty = TRUE;
}

static void
on_broadcast_changed(
	LfBoxClient *client,
	gpointer     user_data
){
	(void)client;
	((LfGameBoxes *)user_data)->broadcast_dirty = TRUE;
}

static void
on_focus_requested(
	LfBoxClient *client,
	gpointer     user_data
){
	LfGame *game;
	GrlWindow *window;

	(void)client;
	game = LF_GAME(user_data);
	window = grl_window_of(game);
	/* raylib's focus request; compositors that refuse focus stealing
	 * (GNOME) mark the window urgent instead */
	if (window != NULL)
		grl_window_focus(window);
}

/* posts a controller's answer, line by line */
static void
post_reply(
	LfSession   *session,
	gboolean     ok,
	const gchar *text
){
	g_auto(GStrv) lines = NULL;
	guint i;

	if (session == NULL || text == NULL)
		return;
	lines = g_strsplit(text, "\n", -1);
	for (i = 0; lines[i] != NULL && i < BOX_MAX_REPLY_LINES; i++) {
		g_autofree gchar *line = NULL;

		if (lines[i][0] == '\0')
			continue;
		line = ok ? g_strdup(lines[i]) : g_strdup_printf("/box: %s", lines[i]);
		lf_session_post_message(session, line);
	}
}

static void
on_reply(
	LfBoxClient *client,
	guint        id,
	gboolean     ok,
	const gchar *text,
	gpointer     user_data
){
	LfGameBoxes *boxes;

	(void)client;
	(void)id;
	boxes = (LfGameBoxes *)user_data;
	post_reply(boxes->reply_session, ok, text);
}

/* --- set-up and shutdown --- */

/* the window's title: librefall-box-N - the character (or the game) */
static void
apply_title(
	LfGame      *game,
	LfGameBoxes *boxes
){
	g_autofree gchar *title = NULL;
	GrlWindow *window;
	const gchar *name;

	name = game->session != NULL ? lf_session_get_player_name(game->session) : NULL;
	title = g_strdup_printf("%s%u - %s", LF_BOX_TITLE_PREFIX, lf_box_client_get_box(boxes->client),
	                        name != NULL && *name != '\0' ? name : "librefall");
	if (g_strcmp0(title, boxes->title) == 0)
		return;
	window = grl_window_of(game);
	if (window == NULL)
		return;
	grl_window_set_title(window, title);
	g_free(boxes->title);
	boxes->title = g_steal_pointer(&title);
}

void
lf_game_setup_boxes(LfGame *game)
{
	g_autofree gchar *group = NULL;
	g_autoptr(GError) error = NULL;
	LfGameBoxes *boxes;
	gint box;

	g_return_if_fail(LF_IS_GAME(game));
	if (game->boxes != NULL || game->config == NULL)
		return;
	boxes = g_new0(LfGameBoxes, 1);
	boxes->fps = -1;
	boxes->vsync = -1;
	game->boxes = boxes;

	box = 0;
	g_object_get(game->config, "multibox-box", &box, "multibox-group", &group, NULL);
	if (box <= 0)
		return;
	boxes->client = lf_box_client_new(group, (guint)box, NULL, &error);
	if (boxes->client == NULL) {
		g_message("multibox: box %d: %s", box, error->message);
		return;
	}
	boxes->slot_id = g_signal_connect(boxes->client, "slot-changed", G_CALLBACK(on_slot_changed), boxes);
	boxes->broadcast_id = g_signal_connect(boxes->client, "broadcast-changed",
	                                       G_CALLBACK(on_broadcast_changed), boxes);
	boxes->focus_id = g_signal_connect(boxes->client, "focus-requested", G_CALLBACK(on_focus_requested), game);
	boxes->reply_id = g_signal_connect(boxes->client, "reply", G_CALLBACK(on_reply), boxes);
	apply_title(game, boxes);
}

static void
forget_runner(LfGameBoxes *boxes)
{
	if (boxes->runner == NULL)
		return;
	lf_macro_runner_unregister_owner(boxes->runner, BOX_SLASH_OWNER);
	g_object_remove_weak_pointer(G_OBJECT(boxes->runner), (gpointer *)&boxes->runner);
	boxes->runner = NULL;
}

void
lf_game_shutdown_boxes(LfGame *game)
{
	LfGameBoxes *boxes;

	g_return_if_fail(LF_IS_GAME(game));
	boxes = game->boxes;
	if (boxes == NULL)
		return;
	forget_runner(boxes);
	if (boxes->reply_session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(boxes->reply_session), (gpointer *)&boxes->reply_session);
	if (boxes->multibox != NULL)
		g_object_remove_weak_pointer(G_OBJECT(boxes->multibox), (gpointer *)&boxes->multibox);
	if (boxes->client != NULL) {
		g_signal_handler_disconnect(boxes->client, boxes->slot_id);
		g_signal_handler_disconnect(boxes->client, boxes->broadcast_id);
		g_signal_handler_disconnect(boxes->client, boxes->focus_id);
		g_signal_handler_disconnect(boxes->client, boxes->reply_id);
	}
	g_clear_object(&boxes->client);
	g_free(boxes->title);
	g_free(boxes);
	game->boxes = NULL;
}

/* --- /box --- */

static gboolean
cmd_box(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfGame *game;
	LfGameBoxes *boxes;
	g_autofree gchar *group = NULL;
	g_autofree gchar *reply = NULL;

	(void)runner;
	(void)command;
	game = LF_GAME(user_data);
	boxes = game->boxes;
	if (boxes != NULL && boxes->client != NULL) {
		if (lf_box_client_send_command(boxes->client, argument) == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			                    "/box: the multibox launcher is not connected");
			return FALSE;
		}
		return TRUE;
	}
	/* not a box: a launch of this client's group may still be running */
	g_object_get(game->config, "multibox-group", &group, NULL);
	if (!lf_box_send_command(group, NULL, argument, &reply, error))
		return FALSE;
	post_reply(game->session, TRUE, reply);
	return TRUE;
}

static void
attach_runner(
	LfGame      *game,
	LfGameBoxes *boxes
){
	LfMacroRunner *runner;
	g_autoptr(GError) error = NULL;

	if (game->session == NULL)
		return;
	if (boxes->reply_session != game->session) {
		if (boxes->reply_session != NULL)
			g_object_remove_weak_pointer(G_OBJECT(boxes->reply_session), (gpointer *)&boxes->reply_session);
		boxes->reply_session = game->session;
		g_object_add_weak_pointer(G_OBJECT(game->session), (gpointer *)&boxes->reply_session);
	}
	runner = lf_macro_runner_attach(game->session);
	if (runner == NULL || runner == boxes->runner)
		return;
	forget_runner(boxes);
	boxes->runner = runner;
	g_object_add_weak_pointer(G_OBJECT(runner), (gpointer *)&boxes->runner);
	if (!lf_macro_runner_register_command(runner, "box",
	                                      "/box main N|swap A B|focus N|next|previous|lineup|layout [NAME]|"
	                                      "broadcast on|off [GROUP]|round-robin on|off|label N TEXT|save|"
	                                      "restore|status - your multibox launch (librefall --multibox)",
	                                      BOX_SLASH_OWNER, cmd_box, game, NULL, &error))
		g_message("multibox: /box: %s", error->message);
}

/* --- the frame --- */

static void
apply_slot(
	LfGame      *game,
	LfGameBoxes *boxes
){
	GrlWindow *window;
	LfBoxRect frame;
	gint fps;
	gint capped;
	gboolean vsync;

	boxes->slot_dirty = FALSE;
	window = grl_window_of(game);
	if (window == NULL)
		return;
	/* no compositor protocol: the client sizes (and moves) itself; a
	 * Wayland compositor ignores the move */
	if (lf_box_client_get_places_itself(boxes->client) && lf_box_client_get_frame(boxes->client, &frame)) {
		grl_window_set_position(window, frame.x, frame.y);
		if (grl_window_get_width(window) != frame.width || grl_window_get_height(window) != frame.height)
			grl_window_set_size(window, frame.width, frame.height);
	}
	/* the slot's frame rate cap; none: the configured one */
	fps = lf_box_client_get_fps(boxes->client);
	capped = fps > 0;
	/* M22 integration: a capped box (not the main one) never waits on
	 * the compositor's frame callbacks: a box window the main box covers
	 * gets none (mutter and other compositors throttle hidden surfaces),
	 * and with vsync its swap blocked until it showed again, freezing
	 * that character's game (its realm log-in, its broadcast link's
	 * handshake); the cap paces it instead.  The main box keeps
	 * video.vsync. */
	g_object_get(game->config, "video-vsync", &vsync, NULL);
	vsync = vsync && !capped;
	if ((gint)vsync != boxes->vsync) {
		if (vsync)
			grl_window_set_state(window, GRL_FLAG_VSYNC_HINT);
		else
			grl_window_clear_state(window, GRL_FLAG_VSYNC_HINT);
		boxes->vsync = (gint)vsync;
	}
	if (fps <= 0) {
		g_object_get(game->config, "video-target-fps", &fps, NULL);
		if (fps <= 0 || fps > 240)
			fps = 240;
	}
	if (fps != boxes->fps) {
		grl_window_set_target_fps(window, fps);
		boxes->fps = fps;
	}
}

/* the key broadcast's switches to the session's multiboxing */
static void
apply_broadcast(
	LfGame      *game,
	LfGameBoxes *boxes
){
	LfMultibox *multibox;
	g_autofree gchar *groups = NULL;
	g_autoptr(GError) error = NULL;

	multibox = game->session != NULL ? lf_multibox_get_for_session(game->session) : NULL;
	if (multibox == NULL)
		return;
	/* a new multiboxing or a new link takes the switches again (setting
	 * a link switches the broadcast on) */
	if (!boxes->broadcast_dirty && multibox == boxes->multibox &&
	    lf_multibox_get_link(multibox) == boxes->link)
		return;
	if (multibox != boxes->multibox) {
		if (boxes->multibox != NULL)
			g_object_remove_weak_pointer(G_OBJECT(boxes->multibox), (gpointer *)&boxes->multibox);
		boxes->multibox = multibox;
		g_object_add_weak_pointer(G_OBJECT(multibox), (gpointer *)&boxes->multibox);
		g_object_get(game->config, "multibox-key-groups", &groups, NULL);
		if (!lf_multibox_set_key_groups(multibox, groups, &error))
			g_message("multibox: %s", error->message);
	}
	boxes->link = lf_multibox_get_link(multibox);
	boxes->broadcast_dirty = FALSE;
	(void)lf_box_client_apply_to_multibox(boxes->client, multibox);
}

/* the box-* key bindings (unbound by default) */
static void
box_actions(
	LfGame      *game,
	LfGameBoxes *boxes
){
	guint i;

	if (game->input == NULL)
		return;
	for (i = 1; i <= LF_MULTIBOX_MAX_CLIENTS; i++) {
		g_autofree gchar *main_action = g_strdup_printf("box-main-%u", i);
		g_autofree gchar *focus_action = g_strdup_printf("box-focus-%u", i);

		if (lf_input_was_pressed(game->input, main_action)) {
			g_autofree gchar *line = g_strdup_printf("main %u", i);

			(void)lf_box_client_send_command(boxes->client, line);
		}
		if (lf_input_was_pressed(game->input, focus_action)) {
			g_autofree gchar *line = g_strdup_printf("focus %u", i);

			(void)lf_box_client_send_command(boxes->client, line);
		}
	}
	if (lf_input_was_pressed(game->input, "box-main-here")) {
		g_autofree gchar *line = g_strdup_printf("main %u", lf_box_client_get_box(boxes->client));

		(void)lf_box_client_send_command(boxes->client, line);
	}
	if (lf_input_was_pressed(game->input, "box-focus-next"))
		(void)lf_box_client_send_command(boxes->client, "next");
	if (lf_input_was_pressed(game->input, "box-focus-previous"))
		(void)lf_box_client_send_command(boxes->client, "previous");
	if (lf_input_was_pressed(game->input, "box-lineup"))
		(void)lf_box_client_send_command(boxes->client, "lineup");
}

void
lf_game_boxes_frame(LfGame *game)
{
	LfGameBoxes *boxes;
	GrlWindow *window;

	g_return_if_fail(LF_IS_GAME(game));
	boxes = game->boxes;
	if (boxes == NULL)
		return;
	/* /box is there for every client: a launch may run without it */
	attach_runner(game, boxes);
	if (boxes->client == NULL)
		return;

	lf_box_client_iterate(boxes->client);
	if (game->session != NULL)
		lf_box_client_set_name(boxes->client, lf_session_get_player_name(game->session));
	apply_title(game, boxes);
	if (boxes->slot_dirty)
		apply_slot(game, boxes);
	apply_broadcast(game, boxes);
	box_actions(game, boxes);

	/* the window got the focus: the controller hears (main follows focus) */
	window = grl_window_of(game);
	if (window != NULL) {
		gboolean focused;

		focused = grl_window_is_focused(window);
		if (focused && !boxes->was_focused)
			lf_box_client_report_focus(boxes->client);
		boxes->was_focused = focused;
	}
}

LfBoxClient *
lf_game_boxes_get_client(LfGame *game)
{
	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	return game->boxes != NULL ? game->boxes->client : NULL;
}

gdouble
lf_game_boxes_render_scale(LfGame *game)
{
	g_return_val_if_fail(LF_IS_GAME(game), 1.0);
	if (game->boxes == NULL || game->boxes->client == NULL || !lf_box_client_has_slot(game->boxes->client))
		return 1.0;
	return lf_box_client_get_scale(game->boxes->client);
}

void
lf_game_draw_ui_boxes(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor back = { 10, 12, 18, 170 };
	GrlColor ink = { 236, 236, 240, 255 };
	GrlColor main_ink = { 255, 214, 92, 255 };
	GrlColor main_back = { 70, 52, 10, 200 };
	LfGameBoxes *boxes;
	gboolean labels;
	const gchar *label;
	gboolean is_main;
	gint size;
	gint pad;
	gint text_width;

	g_return_if_fail(LF_IS_GAME(game));
	boxes = game->boxes;
	if (boxes == NULL || boxes->client == NULL || width <= 0 || height <= 0)
		return;
	labels = TRUE;
	g_object_get(game->config, "multibox-labels", &labels, NULL);
	if (!labels)
		return;
	label = lf_box_client_get_label(boxes->client);
	is_main = lf_box_client_is_main(boxes->client);
	/* a corner tag that stays readable in a small window */
	size = CLAMP(height / 28, 12, 28);
	pad = size / 3;
	text_width = grl_measure_text(label, size);
	grl_draw_rectangle(0, 0, text_width + pad * 2, size + pad * 2, is_main ? &main_back : &back);
	grl_draw_text(label, pad, pad, size, is_main ? &main_ink : &ink);
}
