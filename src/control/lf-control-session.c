/*
 * lf-control-session.c - the control layer's "control", "window" and "autoplay" commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  The game itself: pause and resume, the simulation
 * speed, a screenshot (windowed), quit, the instance's identity; the
 * window group a multibox layout drives (window.info, window.focus,
 * window.raise, window.geometry: LfControl::window-request first, so a
 * compositor-aware handler can do it, else the game's own GrlWindow
 * calls); and autoplay (start, stop, status, list).
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "game/lf-game-private.h"

#include <string.h>
#include <unistd.h>

#define CTL(user_data) LF_CONTROL(user_data)

/* ------------------------------------------------------------------ */
/* control                                                               */

static void
publish_control(
	LfControl   *self,
	const gchar *what,
	LfSession   *session
){
	g_autoptr(JsonNode) node = NULL;
	JsonObject *object;

	object = json_object_new();
	json_object_set_string_member(object, "what", what);
	if (session != NULL) {
		json_object_set_boolean_member(object, "paused", lf_session_get_paused(session));
		json_object_set_double_member(object, "time_scale", lf_session_get_time_scale(session));
	}
	node = lf_control_object_node(object);
	lf_control_publish(self, "control", node);
}

static JsonObject *
speed_json(LfSession *session)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_boolean_member(object, "paused", lf_session_get_paused(session));
	json_object_set_double_member(object, "time_scale", lf_session_get_time_scale(session));
	return object;
}

static void
cmd_pause(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;
	gboolean pause;

	session = lf_control_get_session(self);
	if (session == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: no game is running",
		                                  lrg_command_get_name(command));
		return;
	}
	pause = g_strcmp0(lrg_command_get_name(command), "pause") == 0;
	lf_session_set_paused(session, pause);
	publish_control(self, pause ? "paused" : "resumed", session);
	lrg_command_call_return_object(call, speed_json(session));
}

static void
cmd_time_scale(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;

	(void)command;
	session = lf_control_get_session(self);
	if (session == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "time-scale: no game is running");
		return;
	}
	if (lrg_command_call_has_param(call, "scale")) {
		lf_session_set_time_scale(session, lrg_command_call_get_double(call, "scale", 1.0));
		publish_control(self, "time-scale", session);
	}
	lrg_command_call_return_object(call, speed_json(session));
}

static void
cmd_screenshot(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfControlPending *pending;
	g_autofree gchar *path = NULL;
	LfGame *game;

	(void)command;
	game = lf_control_get_game(self);
	if (game == NULL || lf_control_is_headless(self)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED,
		                                  "screenshot: nothing is drawn in a headless game");
		return;
	}
	if (lrg_command_call_has_param(call, "path")) {
		path = g_strdup(lrg_command_call_get_string(call, "path"));
	} else {
		g_autofree gchar *dir = g_build_filename(g_get_user_data_dir(), "librefall", "screenshots", NULL);
		g_autoptr(GDateTime) now = g_date_time_new_now_local();
		g_autofree gchar *stamp = g_date_time_format(now, "control-%Y%m%d-%H%M%S.png");

		g_mkdir_with_parents(dir, 0700);
		path = g_build_filename(dir, stamp, NULL);
	}
	if (!g_path_is_absolute(path)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
		                                  "screenshot: the path must be absolute");
		return;
	}
	lf_game_request_screenshot(game, path);
	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_SCREENSHOT, call, 0.0);
	pending->path = g_steal_pointer(&path);
	lf_control_add_pending(self, pending);
}

static void
cmd_quit(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;
	JsonObject *object;

	(void)command;
	session = lf_control_get_session(self);
	if (session == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "quit: no game is running");
		return;
	}
	/* save first when asked: a headless game has no menu to do it in */
	if (lrg_command_call_has_param(call, "save")) {
		GError *error = NULL;

		if (!lf_save_game_save(lf_session_get_save_game(session), lrg_command_call_get_string(call, "save"),
		                       LF_SAVE_KIND_MANUAL, NULL, &error)) {
			lf_control_fail(call, error);
			return;
		}
	}
	publish_control(self, "quitting", session);
	lf_session_request_quit(session, (gint)lrg_command_call_get_int(call, "code", 0));
	object = json_object_new();
	json_object_set_boolean_member(object, "quitting", TRUE);
	lrg_command_call_return_object(call, object);
}

static void
cmd_info(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;
	JsonObject *object;

	(void)command;
	object = json_object_new();
	json_object_set_string_member(object, "version", lf_get_version());
	json_object_set_int_member(object, "pid", (gint64)getpid());
	json_object_set_boolean_member(object, "headless", lf_control_is_headless(self));
	json_object_set_boolean_member(object, "windowed", lf_control_get_game(self) != NULL);
	if (lf_control_get_instance(self) != NULL)
		json_object_set_string_member(object, "instance", lf_control_get_instance(self));
	if (lf_control_get_socket_path(self) != NULL)
		json_object_set_string_member(object, "socket", lf_control_get_socket_path(self));
	session = lf_control_get_session(self);
	json_object_set_boolean_member(object, "game", session != NULL);
	if (session != NULL) {
		json_object_set_object_member(object, "speed", speed_json(session));
		if (lf_session_get_player_name(session) != NULL)
			json_object_set_string_member(object, "character", lf_session_get_player_name(session));
	}
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* brain (M24)                                                           */
/* ------------------------------------------------------------------ */

/* the brain's own commands: start [GOAL], stop, status, facts, decisions */
static void
cmd_brain(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *text = NULL;
	LfSession *session;
	JsonObject *object;
	const gchar *action;
	const gchar *goal;

	(void)command;
	session = lf_control_get_session(self);
	if (session == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "brain: no game is running");
		return;
	}
	action = lrg_command_call_get_string(call, "action");
	goal = lrg_command_call_get_string(call, "goal");
	line = g_strdup_printf("%s%s%s", action != NULL ? action : "status", goal != NULL ? " " : "",
	                       goal != NULL ? goal : "");
	text = lf_brain_run_command(lf_brain_ensure_for_session(session), line, &error);
	if (text == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_FAILED, "%s", error->message);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "text", text);
	json_object_set_string_member(object, "state",
		lf_enum_to_nick(LF_TYPE_BRAIN_STATE, (gint)lf_brain_get_state(lf_brain_ensure_for_session(session))));
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* window                                                                */

/* the game's GrlWindow, or NULL headless (and embedded) */
static GrlWindow *
grl_window_of(LfControl *self)
{
	LfGame *game = lf_control_get_game(self);
	LrgWindow *window;

	if (game == NULL || game->window == NULL)
		return NULL;
	window = lrg_game_template_get_window(LRG_GAME_TEMPLATE(game->window));
	if (window == NULL || !LRG_IS_GRL_WINDOW(window))
		return NULL;
	return lrg_grl_window_get_grl_window(LRG_GRL_WINDOW(window));
}

static JsonObject *
window_json(LfControl *self)
{
	JsonObject *object;
	GrlWindow *window;

	object = json_object_new();
	json_object_set_int_member(object, "pid", (gint64)getpid());
	if (lf_control_get_instance(self) != NULL)
		json_object_set_string_member(object, "instance", lf_control_get_instance(self));
	json_object_set_boolean_member(object, "headless", lf_control_is_headless(self));
	window = grl_window_of(self);
	json_object_set_boolean_member(object, "window", window != NULL);
	if (window != NULL) {
		g_autoptr(GrlVector2) position = grl_window_get_position(window);

		json_object_set_string_member(object, "title", grl_window_get_title(window) != NULL
		                                              ? grl_window_get_title(window) : "");
		json_object_set_int_member(object, "width", grl_window_get_width(window));
		json_object_set_int_member(object, "height", grl_window_get_height(window));
		if (position != NULL) {
			json_object_set_int_member(object, "x", (gint64)position->x);
			json_object_set_int_member(object, "y", (gint64)position->y);
		}
		json_object_set_boolean_member(object, "focused", grl_window_is_focused(window));
		json_object_set_boolean_member(object, "fullscreen", grl_window_is_fullscreen(window));
	}
	return object;
}

/* the window commands: a handler first (gowl layouts), then the game's own */
static void
cmd_window(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	const gchar *name;
	const gchar *action;
	GrlWindow *window;

	name = lrg_command_get_name(command);
	action = g_str_has_prefix(name, "window.") ? name + strlen("window.") : name;
	if (lf_control_emit_window_request(self, action, call)) {
		if (!lrg_command_call_is_done(call))
			lrg_command_call_return_object(call, window_json(self));
		return;
	}
	if (strcmp(action, "info") == 0) {
		lrg_command_call_return_object(call, window_json(self));
		return;
	}
	window = grl_window_of(self);
	if (window == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "%s: the game has no window%s", name,
		                                  lf_control_is_headless(self) ? " (headless)" : "");
		return;
	}
	if (strcmp(action, "focus") == 0 || strcmp(action, "raise") == 0) {
		/* Wayland compositors may refuse; a layout handler does it there */
		if (grl_window_is_minimized(window))
			grl_window_restore(window);
		grl_window_focus(window);
	} else if (strcmp(action, "geometry") == 0) {
		if (lrg_command_call_has_param(call, "width") && lrg_command_call_has_param(call, "height"))
			grl_window_set_size(window, (gint)lrg_command_call_get_int(call, "width", 960),
			                    (gint)lrg_command_call_get_int(call, "height", 540));
		if (lrg_command_call_has_param(call, "x") && lrg_command_call_has_param(call, "y"))
			grl_window_set_position(window, (gint)lrg_command_call_get_int(call, "x", 0),
			                        (gint)lrg_command_call_get_int(call, "y", 0));
	} else if (strcmp(action, "title") == 0) {
		if (lrg_command_call_has_param(call, "title"))
			grl_window_set_title(window, lrg_command_call_get_string(call, "title"));
	}
	lrg_command_call_return_object(call, window_json(self));
}

/* ------------------------------------------------------------------ */
/* autoplay                                                              */

static JsonNode *
autoplay_node(LfAutoplay *autoplay)
{
	g_autoptr(GVariant) state = lf_autoplay_describe(autoplay);

	return json_gvariant_serialize(state);
}

static void
cmd_autoplay_start(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autoptr(GVariant) options = NULL;
	GVariantBuilder builder;
	GError *error = NULL;
	LfSession *session;
	LfAutoplay *autoplay;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	if (lrg_command_call_has_param(call, "leader"))
		g_variant_builder_add(&builder, "{sv}", "leader",
		                      g_variant_new_string(lrg_command_call_get_string(call, "leader")));
	if (lrg_command_call_has_param(call, "radius"))
		g_variant_builder_add(&builder, "{sv}", "radius",
		                      g_variant_new_double(lrg_command_call_get_double(call, "radius", 40.0)));
	if (lrg_command_call_has_param(call, "rest-below"))
		g_variant_builder_add(&builder, "{sv}", "rest-below",
		                      g_variant_new_int32((gint32)lrg_command_call_get_int(call, "rest-below", 40)));
	if (lrg_command_call_has_param(call, "max-minutes"))
		g_variant_builder_add(&builder, "{sv}", "max-minutes",
		                      g_variant_new_int32((gint32)lrg_command_call_get_int(call, "max-minutes", 0)));
	options = g_variant_ref_sink(g_variant_builder_end(&builder));
	autoplay = lf_autoplay_ensure_for_session(session);
	lf_autoplay_set_mod_host(autoplay, lf_control_ensure_mod_host(self));
	if (!lf_autoplay_start(autoplay, lrg_command_call_get_string(call, "behaviour"), options, &error)) {
		lf_control_fail(call, error);
		return;
	}
	lrg_command_call_return_value(call, autoplay_node(autoplay));
}

static void
cmd_autoplay_stop(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfAutoplay *autoplay;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	autoplay = lf_autoplay_ensure_for_session(session);
	if (lf_autoplay_is_running(autoplay))
		lf_autoplay_stop(autoplay, "stopped");
	lrg_command_call_return_value(call, autoplay_node(autoplay));
}

static void
cmd_autoplay_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lrg_command_call_return_value(call, autoplay_node(lf_autoplay_ensure_for_session(session)));
}

static void
cmd_autoplay_list(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	const gchar * const *names;
	JsonArray *list;
	JsonObject *object;
	guint i;

	(void)command;
	(void)user_data;
	names = lf_autoplay_list_builtin();
	list = json_array_new();
	for (i = 0; names[i] != NULL; i++) {
		JsonObject *entry = json_object_new();

		json_object_set_string_member(entry, "name", names[i]);
		json_object_set_string_member(entry, "summary", lf_autoplay_describe_builtin(names[i]));
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "behaviours", list);
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* registration                                                          */

static LrgCommand *
add(
	LfControl         *self,
	const gchar       *name,
	const gchar       *group,
	const gchar       *summary,
	LrgCommandHandler  handler,
	const gchar       *example,
	LrgCommandFlags    flags
){
	LrgCommand *command;

	command = lrg_command_registry_add(lf_control_get_registry(self), name, group, summary, handler, self, NULL);
	lrg_command_set_flags(command, flags);
	if (example != NULL)
		lrg_command_set_example(command, example);
	return command;
}

void
lf_control_register_session(LfControl *self)
{
	LrgCommand *command;
	LrgCommandParam *param;
	g_autoptr(GString) behaviours = NULL;
	const gchar * const *names;
	guint i;

	/* --- control --- */
	add(self, "pause", "control", "Hold the simulation (the socket keeps answering)", cmd_pause, "pause",
	    LRG_COMMAND_FLAG_NONE);
	add(self, "resume", "control", "Let the simulation run again", cmd_pause, "resume", LRG_COMMAND_FLAG_NONE);
	command = add(self, "time-scale", "control", "Read or set the simulation speed (1: real time; 0.05 .. 64)",
	              cmd_time_scale, "time-scale 4", LRG_COMMAND_FLAG_NONE);
	param = lrg_command_add_param_full(command, "scale", LRG_COMMAND_PARAM_NUMBER, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "simulated seconds per real second");
	lrg_command_param_set_range(param, LF_SESSION_MIN_TIME_SCALE, LF_SESSION_MAX_TIME_SCALE);
	command = add(self, "screenshot", "control", "Capture the next drawn frame into a PNG (windowed only)",
	              cmd_screenshot, "screenshot /tmp/shot.png", LRG_COMMAND_FLAG_ASYNC);
	lrg_command_add_param_full(command, "path", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "an absolute .png path (default: the screenshots directory)");
	command = add(self, "quit", "control", "End the game (save into a slot first when given)", cmd_quit,
	              "quit save=agent-1", LRG_COMMAND_FLAG_DESTRUCTIVE);
	lrg_command_add_param_full(command, "save", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "a save slot to write first");
	param = lrg_command_add_param_full(command, "code", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "the exit status (0)");
	lrg_command_param_set_range(param, 0.0, 255.0);
	add(self, "info", "control", "The instance: version, pid, headless or windowed, socket, character",
	    cmd_info, "info", LRG_COMMAND_FLAG_READ_ONLY);

	/* --- the brain (M24, docs/brain/) --- */
	command = add(self, "brain", "control", "The brain, a decision model that plays: start [GOAL], stop, status, "
	              "facts, decisions", cmd_brain, "brain start guild:The Fighters Guild", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "action", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "start, stop, status (default), facts, decisions");
	lrg_command_add_param_full(command, "goal", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "with start: play, opening, guild:NAME, daedra:NAME, mainquest, ending:NAME");

	/* --- window (U22.3's multibox layouts implement them on gowl) --- */
	add(self, "window.info", "window", "The game's window: title, size, position, focus (none headless)",
	    cmd_window, "window info", LRG_COMMAND_FLAG_READ_ONLY);
	add(self, "window.focus", "window", "Give the game's window the keyboard (a layout manager may do it "
	    "through the compositor)", cmd_window, "window focus", LRG_COMMAND_FLAG_NONE);
	add(self, "window.raise", "window", "Bring the game's window to the front", cmd_window, "window raise",
	    LRG_COMMAND_FLAG_NONE);
	command = add(self, "window.geometry", "window", "Move and resize the game's window (Wayland: through a "
	              "layout manager)", cmd_window, "window geometry 0 1440 2560 1440", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "x", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE, "left, pixels");
	lrg_command_add_param_full(command, "y", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE, "top, pixels");
	lrg_command_add_param_full(command, "width", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE, "pixels");
	lrg_command_add_param_full(command, "height", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE, "pixels");
	command = add(self, "window.title", "window", "Set the window's title", cmd_window, "window title 'box 3'",
	              LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "title", LRG_COMMAND_PARAM_STRING,
	                           LRG_COMMAND_PARAM_FLAG_REQUIRED | LRG_COMMAND_PARAM_FLAG_REST, "the title");
	/* `librefallctl -i box-3 focus`: the short names */
	command = add(self, "focus", "window", "window.focus", cmd_window, NULL, LRG_COMMAND_FLAG_HIDDEN);
	command = add(self, "raise", "window", "window.raise", cmd_window, NULL, LRG_COMMAND_FLAG_HIDDEN);

	/* --- autoplay --- */
	behaviours = g_string_new("a built-in behaviour (");
	names = lf_autoplay_list_builtin();
	for (i = 0; names[i] != NULL; i++)
		g_string_append_printf(behaviours, "%s%s", i > 0 ? ", " : "", names[i]);
	g_string_append(behaviours, ") or a script's path");
	command = add(self, "autoplay.start", "autoplay", "Let the game play itself: a built-in behaviour or a "
	              "script", cmd_autoplay_start, "autoplay start grind", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "behaviour", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           behaviours->str);
	lrg_command_add_param_full(command, "leader", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "follow: whom (a name, 'party1', 'target')");
	param = lrg_command_add_param_full(command, "radius", LRG_COMMAND_PARAM_NUMBER, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "metres to hunt in (autoplay.radius)");
	lrg_command_param_set_range(param, 4.0, 500.0);
	param = lrg_command_add_param_full(command, "rest-below", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "rest when health falls below this percent (autoplay.rest-below)");
	lrg_command_param_set_range(param, 0.0, 100.0);
	param = lrg_command_add_param_full(command, "max-minutes", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "stop after this many game minutes (autoplay.max-minutes)");
	lrg_command_param_set_range(param, 0.0, 1.0e6);
	add(self, "autoplay.stop", "autoplay", "Stop autoplay and give the player back", cmd_autoplay_stop,
	    "autoplay stop", LRG_COMMAND_FLAG_NONE);
	add(self, "autoplay.status", "autoplay", "What autoplay does: state, behaviour, activity, kills, loot, "
	    "deaths, why it stopped", cmd_autoplay_status, "autoplay status", LRG_COMMAND_FLAG_READ_ONLY);
	add(self, "autoplay.list", "autoplay", "The built-in behaviours", cmd_autoplay_list, "autoplay list",
	    LRG_COMMAND_FLAG_READ_ONLY);
}
