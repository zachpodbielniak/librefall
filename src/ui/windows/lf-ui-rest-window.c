/*
 * lf-ui-rest-window.c - the rest / loiter window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallRestWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's art:
 * REST00I0.IMG with the "rest for a while", "rest until healed" and
 * "loiter" buttons (DFU's rectangles), the counter panel REST01I0.IMG
 * (hours past, resting until healed) or REST02I0.IMG (hours remaining)
 * with the count and the stop button while #LfRest runs, over a black
 * screen.  "For a while" and "loiter" ask for the hours in a small
 * prompt (typed digits, or the - and + buttons; Enter or OK starts).
 *
 * Every rule is #LfRest's: the buttons call lf_rest_start() and
 * lf_rest_cancel(); a refusal (enemies near, a vetoing handler, hours
 * out of range) shows its message under the art.  Loitering longer than
 * `enhancements.loiter-limit-hours` is refused here as DFU's prompt
 * does (scripts calling lf_rest_start() get the request capped).  The
 * window closes when the rest ends (#LfRest::finished; the end message
 * goes to the HUD through the session), and closing it while resting
 * (Escape, the rest key) stops the rest.  Since the game holds the
 * simulation behind any open window, OnUpdate steps the session itself
 * while a rest runs (DFU's window ticks its rest the same way) and keeps
 * the counter current.
 *
 * The view state lives in w->rest_state (RestState).  See
 * docs/ui/windows.org and docs/entity/progression.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <stdlib.h>
#include <string.h>

#define REST_ART            "classic:REST00I0.IMG"
#define REST_PAST_ART       "classic:REST01I0.IMG"
#define REST_REMAINING_ART  "classic:REST02I0.IMG"
#define REST_PANEL_Y        (50.0f)
#define REST_MAIN_W         (150.0f)   /* until the skin reports the art's size */
#define REST_MAIN_H         (40.0f)
#define REST_COUNTER_W      (105.0f)
#define REST_COUNTER_H      (41.0f)
#define REST_PROMPT_W       (160.0f)
#define REST_PROMPT_H       (44.0f)
#define REST_DIGITS_MAX     (3)

/* the parts a click acts on */
enum {
	REST_FOR_HOURS,
	REST_UNTIL_HEALED,
	REST_LOITER,
	REST_STOP,
	REST_PROMPT_FOCUS,
	REST_PROMPT_MINUS,
	REST_PROMPT_PLUS,
	REST_PROMPT_OK,
	REST_PROMPT_CANCEL
};

/* which question the prompt asks */
typedef enum {
	REST_PROMPT_NONE,
	REST_PROMPT_HOURS,
	REST_PROMPT_LOITER_HOURS
} RestPrompt;

/* the window's view state (w->rest_state) */
typedef struct {
	RestPrompt  prompt;
	GString    *typed;         /* the hours being typed */
	gchar      *note;          /* the last refusal, NULL none */
	GWeakRef    rest;          /* for the finished connection */
	gulong      finished_id;
} RestState;

static void
rest_state_free(gpointer data)
{
	RestState *state;
	LfRest *rest;

	state = (RestState *)data;
	rest = (LfRest *)g_weak_ref_get(&state->rest);
	if (rest != NULL) {
		if (state->finished_id != 0)
			g_signal_handler_disconnect(rest, state->finished_id);
		g_object_unref(rest);
	}
	g_weak_ref_clear(&state->rest);
	g_string_free(state->typed, TRUE);
	g_free(state->note);
	g_free(state);
}

static RestState *
rest_state(LfUiWindows *w)
{
	return (RestState *)w->rest_state;
}

/* the session's rest, or NULL */
static LfRest *
session_rest(LfSession *session)
{
	return session != NULL ? lf_session_get_rest(session) : NULL;
}

/* sizes a part to its art when the skin knows the art */
static void
fit_art(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
){
	LfUiFrame *frame;
	guint width;
	guint height;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame != NULL && lf_ui_win_image_size(w, source, &width, &height) && width > 0 &&
	    height > 0)
		lf_ui_frame_set_size(frame, (gfloat)width, (gfloat)height);
}

/*
 * refresh:
 * DFU ShowStatus: the selection art, or the counter with its art and
 * number; the prompt and the note.
 */
static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *count = NULL;
	g_autofree gchar *typed = NULL;
	RestState *state;
	LfRest *rest;
	gboolean resting;

	state = rest_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	rest = session_rest(session);
	resting = rest != NULL && lf_rest_is_resting(rest);

	fit_art(w, "RestWindowMain", REST_ART);
	lf_ui_win_set_shown(w, "RestWindowMain", !resting);
	lf_ui_win_set_shown(w, "RestWindowCounter", resting);
	if (resting) {
		gboolean healing;
		gint value;

		healing = lf_rest_get_mode(rest) == LF_REST_MODE_UNTIL_HEALED;
		lf_ui_win_set_source(w, "RestWindowCounter", healing ? REST_PAST_ART : REST_REMAINING_ART);
		fit_art(w, "RestWindowCounter", healing ? REST_PAST_ART : REST_REMAINING_ART);
		value = healing ? lf_rest_get_hours_passed(rest)
		                : lf_rest_get_hours_requested(rest) - lf_rest_get_hours_passed(rest);
		count = g_strdup_printf("%d", MAX(value, 0));
	}
	lf_ui_win_set_text(w, "RestWindowCounterText", count);

	lf_ui_win_set_shown(w, "RestWindowPrompt", !resting && state->prompt != REST_PROMPT_NONE);
	lf_ui_win_set_text(w, "RestWindowPromptLabel",
	                   state->prompt == REST_PROMPT_LOITER_HOURS ? LF_N("Loiter how many hours?")
	                                                             : LF_N("Rest how many hours?"));
	typed = g_strdup_printf("%s_", state->typed->str);
	lf_ui_win_set_text(w, "RestWindowPromptText", typed);
	lf_ui_win_set_text(w, "RestWindowNote", resting ? NULL : state->note);
}

/* remembers a refusal for the note line */
static void
set_note(
	RestState   *state,
	const gchar *text
){
	g_free(state->note);
	state->note = g_strdup(text);
}

/* lf_rest_start() with the refusal (without the "rest: " prefix) as the note */
static void
start_rest(
	LfUiWindows *w,
	LfRestMode   mode,
	gint         hours
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	RestState *state;
	LfRest *rest;
	const gchar *message;

	state = rest_state(w);
	session = lf_ui_windows_get_session(w);
	rest = session_rest(session);
	if (rest == NULL)
		return;
	if (!lf_rest_start(rest, session, mode, hours, &error)) {
		message = error->message;
		if (g_str_has_prefix(message, "rest: "))
			message += strlen("rest: ");
		set_note(state, message);
		return;
	}
	g_clear_pointer(&state->note, g_free);
	state->prompt = REST_PROMPT_NONE;
}

/* the typed hours, 0 when nothing (or nonsense) was typed */
static gint
typed_hours(RestState *state)
{
	if (state->typed->len == 0)
		return 0;
	return (gint)strtol(state->typed->str, NULL, 10);
}

/*
 * prompt_ok:
 * DFU TimedRestPrompt_OnGotUserInput / LoiterPrompt_OnGotUserInput: the
 * rest limit (99 hours) and the loiter limit refuse with a message.
 */
static void
prompt_ok(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	RestState *state;
	gint hours;
	gint limit;

	state = rest_state(w);
	session = lf_ui_windows_get_session(w);
	hours = typed_hours(state);
	if (state->prompt == REST_PROMPT_LOITER_HOURS) {
		limit = 3;
		if (session != NULL)
			g_object_get(lf_session_get_config(session), "enhancements-loiter-limit-hours",
			             &limit, NULL);
		if (hours > limit) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf(LF_TR("You cannot loiter for more than %d hours."), limit);
			set_note(state, text);
			return;
		}
		start_rest(w, LF_REST_MODE_LOITER, hours);
	} else {
		if (hours > LF_REST_MAX_HOURS) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf(LF_TR("You cannot rest for more than %d hours."), LF_REST_MAX_HOURS);
			set_note(state, text);
			return;
		}
		start_rest(w, LF_REST_MODE_FOR_HOURS, hours);
	}
}

/* opens the hours prompt with a starting value */
static void
open_prompt(
	RestState  *state,
	RestPrompt  prompt
){
	state->prompt = prompt;
	g_string_assign(state->typed, "1");
	g_clear_pointer(&state->note, g_free);
}

static void
rest_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	RestState *state;
	LfRest *rest;
	gint hours;

	(void)args;
	state = rest_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	rest = session_rest(session);

	/* the prompt is modal */
	if (state->prompt != REST_PROMPT_NONE && id < REST_PROMPT_FOCUS)
		return;

	switch (id) {
	case REST_FOR_HOURS:
		open_prompt(state, REST_PROMPT_HOURS);
		break;
	case REST_LOITER:
		open_prompt(state, REST_PROMPT_LOITER_HOURS);
		break;
	case REST_UNTIL_HEALED:
		start_rest(w, LF_REST_MODE_UNTIL_HEALED, 0);
		break;
	case REST_STOP:
		if (rest != NULL)
			lf_rest_cancel(rest);
		break;
	case REST_PROMPT_MINUS:
	case REST_PROMPT_PLUS:
		hours = typed_hours(state) + (id == REST_PROMPT_PLUS ? 1 : -1);
		hours = CLAMP(hours, 0, LF_REST_MAX_HOURS);
		g_string_printf(state->typed, "%d", hours);
		break;
	case REST_PROMPT_OK:
		prompt_ok(w);
		break;
	case REST_PROMPT_CANCEL:
		state->prompt = REST_PROMPT_NONE;
		break;
	case REST_PROMPT_FOCUS:
	default:
		break;
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_REST))
		refresh(w);
}

/*
 * prompt_on_key:
 * Typing the hours (the field is focused by a click): digits append,
 * Backspace deletes, Enter starts, Escape closes the prompt.
 */
static void
prompt_on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	RestState *state;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = rest_state(w);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (state == NULL || key == NULL || state->prompt == REST_PROMPT_NONE) {
		lf_ui_windows_state_unref(w);
		return;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		prompt_ok(w);
	} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
		state->prompt = REST_PROMPT_NONE;
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->typed->len > 0)
			g_string_truncate(state->typed, state->typed->len - 1);
	} else if (strlen(key) == 1 && g_ascii_isdigit(key[0]) &&
	           state->typed->len < REST_DIGITS_MAX) {
		if (state->typed->len == 1 && state->typed->str[0] == '0')
			g_string_truncate(state->typed, 0);
		g_string_append_c(state->typed, key[0]);
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_REST))
		refresh(w);
	lf_ui_windows_state_unref(w);
}

/* OnShow: the selection, no prompt, no note */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	RestState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = rest_state(w);
	if (state != NULL) {
		state->prompt = REST_PROMPT_NONE;
		g_string_truncate(state->typed, 0);
		g_clear_pointer(&state->note, g_free);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide: a window closed while resting stops the rest (DFU EndRest) */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfRest *rest;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	session = lf_ui_windows_get_session(w);
	rest = session_rest(session);
	if (rest != NULL && lf_rest_is_resting(rest))
		lf_rest_cancel(rest);
	lf_ui_windows_state_unref(w);
}

/*
 * on_update:
 * The game holds the simulation while any window is open (classic
 * Daggerfall pauses behind its windows), the rest window included; like
 * DFU's DaggerfallRestWindow.Update, the window itself then runs the
 * session while a rest is in progress, so the hours pass behind the
 * counter.  The counter follows.
 */
static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfRest *rest;
	gdouble delta;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	session = lf_ui_windows_get_session(w);
	rest = session_rest(session);
	delta = 0.0;
	if (args != NULL)
		delta = lf_hook_event_get_double(args, "delta",
		                                 lf_hook_event_get_double(args, "elapsed", 0.0));
	if (rest != NULL && lf_rest_is_resting(rest) && delta > 0.0 &&
	    lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_REST))
		lf_session_step(session, delta);
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_REST))
		refresh(w);
	lf_ui_windows_state_unref(w);
}

/* the rest ended: the window closes (RestFinishedPopup_OnClose's PopToHUD) */
static void
on_rest_finished(
	LfRest          *rest,
	LfRestEndReason  reason,
	gint             hours,
	gpointer         user_data
){
	LfUiWindows *w;

	(void)rest;
	(void)reason;
	(void)hours;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	if (w->installed)
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_REST);
	lf_ui_windows_state_unref(w);
}

/* an invisible button */
static LfUiFrame *
rest_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, rest_action, id);
	return button;
}

/* a labelled button of the prompt */
static void
prompt_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *button;
	LfUiFontString *label;

	button = rest_button(w, parent, name, x, y, width, 10.0f, id, error);
	if (button == NULL)
		return;
	lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (label != NULL) {
		lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
		lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
		                      0.0f, 0.0f);
	}
}

/* the hours prompt (DaggerfallInputMessageBox) */
static void
build_prompt(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *child;
	LfUiFrame *field;

	box = lf_ui_win_make(w, "Texture", "RestWindowPrompt", panel, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 100.0f);
	lf_ui_frame_set_size(box, REST_PROMPT_W, REST_PROMPT_H);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.15f, 0.15f, 0.2f, 0.95f);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 10);
	lf_ui_frame_set_mouse_enabled(box, TRUE);
	lf_ui_frame_hide(box);

	child = lf_ui_win_make(w, "FontString", "RestWindowPromptLabel", box, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f, 4.0f);

	field = lf_ui_win_make(w, "Frame", "RestWindowPromptField", box, error);
	if (field != NULL) {
		lf_ui_win_place(field, 40.0f, 15.0f, 80.0f, 10.0f);
		lf_ui_frame_set_keyboard_enabled(field, TRUE);
		lf_ui_win_on_click(field, w, rest_action, REST_PROMPT_FOCUS);
		lf_ui_frame_set_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, prompt_on_key,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
	}
	child = lf_ui_win_make(w, "Texture", "RestWindowPromptFieldBackground", field, error);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.35f, 0.35f, 0.35f, 1.0f);
	}
	child = lf_ui_win_make(w, "FontString", "RestWindowPromptText", field, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT, 2.0f, 0.0f);

	prompt_button(w, box, "RestWindowPromptMinus", "-", 22.0f, 15.0f, 14.0f, REST_PROMPT_MINUS,
	              error);
	prompt_button(w, box, "RestWindowPromptPlus", "+", 124.0f, 15.0f, 14.0f, REST_PROMPT_PLUS,
	              error);
	prompt_button(w, box, "RestWindowPromptOk", "OK", 30.0f, 30.0f, 40.0f, REST_PROMPT_OK, error);
	prompt_button(w, box, "RestWindowPromptCancel", LF_N("Cancel"), 90.0f, 30.0f, 40.0f,
	              REST_PROMPT_CANCEL, error);
}

/*
 * lf_ui_rest_window_create:
 * RestWindow (black) > RestWindowPanel (320x200) > RestWindowMain (the
 * art, centred, 50 pixels down, with its three buttons), RestWindowCounter
 * (the counter art with RestWindowCounterText and RestWindowStop),
 * RestWindowPrompt and RestWindowNote.
 */
LfUiFrame *
lf_ui_rest_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *main_panel;
	LfUiFrame *counter;
	LfUiFrame *child;
	RestState *state;
	LfRest *rest;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_REST_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_REST_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	/* DFU hides the world while resting: a black backdrop */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_REST_WINDOW_NAME, 1.0f, &panel, &local);

	/* --- the selection --- */
	main_panel = lf_ui_win_make(w, "Texture", "RestWindowMain", panel, &local);
	if (main_panel != NULL) {
		lf_ui_frame_set_point(main_panel, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f,
		                      REST_PANEL_Y);
		lf_ui_frame_set_size(main_panel, REST_MAIN_W, REST_MAIN_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(main_panel), REST_ART);
	}
	rest_button(w, main_panel, "RestWindowForHours", 4.0f, 13.0f, 48.0f, 24.0f, REST_FOR_HOURS,
	            &local);
	rest_button(w, main_panel, "RestWindowUntilHealed", 53.0f, 13.0f, 48.0f, 24.0f,
	            REST_UNTIL_HEALED, &local);
	rest_button(w, main_panel, "RestWindowLoiter", 102.0f, 13.0f, 48.0f, 24.0f, REST_LOITER,
	            &local);

	/* --- the counter --- */
	counter = lf_ui_win_make(w, "Texture", "RestWindowCounter", panel, &local);
	if (counter != NULL) {
		lf_ui_frame_set_point(counter, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, REST_PANEL_Y);
		lf_ui_frame_set_size(counter, REST_COUNTER_W, REST_COUNTER_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(counter), REST_REMAINING_ART);
		lf_ui_frame_hide(counter);
	}
	child = lf_ui_win_make(w, "FontString", "RestWindowCounterText", counter, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT, 12.0f, 12.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
	rest_button(w, counter, "RestWindowStop", 33.0f, 26.0f, 40.0f, 10.0f, REST_STOP, &local);

	/* --- the prompt and the note --- */
	if (panel != NULL)
		build_prompt(w, panel, &local);
	child = lf_ui_win_make(w, "FontString", "RestWindowNote", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 150.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_REST_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the view state and the scripts --- */
	state = g_new0(RestState, 1);
	state->typed = g_string_new(NULL);
	g_weak_ref_init(&state->rest, NULL);
	lf_ui_win_set_state(&w->rest_state, &w->rest_state_free, state, rest_state_free);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	rest = lf_session_get_rest(session);
	if (rest != NULL) {
		g_weak_ref_set(&state->rest, rest);
		/* no reference on the windows state: the state's notify disconnects */
		state->finished_id = g_signal_connect(rest, "finished", G_CALLBACK(on_rest_finished), w);
	}
	refresh(w);
	return root;
}
