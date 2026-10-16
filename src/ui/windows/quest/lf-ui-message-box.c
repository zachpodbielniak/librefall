/*
 * lf-ui-message-box.c - the classic message box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's DaggerfallMessageBox (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop): centred text lines on a dark box
 * in the middle of the screen, up to four buttons under them, or "click
 * anywhere to close" without buttons.  Quest popups, letters, the quest
 * complete box, prompts (Yes / No) and offers all come here; boxes queue
 * and show one at a time, oldest first (DFU pushes one window per box).
 *
 *   MessageBoxWindow > MessageBoxWindowPanel (320 x 200)
 *     > MessageBoxWindowAnywhere   a panel-sized button: dismisses a box
 *                                  without buttons
 *     > MessageBoxWindowBox        the box (black, 85 %), sized to the text
 *       > MessageBoxWindowText     the lines, centred
 *       > MessageBoxWindowButton0 .. 3
 *
 * The queue lives in w->message_state (MessageState).  Escape (the
 * window closing any other way) dismisses the current box with -1 and
 * shows the next one.  See docs/quests/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

/* the most buttons a box has (DFU's message boxes use up to four) */
#define BOX_BUTTONS (4)

/* box geometry in native pixels */
#define BOX_WIDTH        (260.0f)
#define BOX_LINE_HEIGHT  (9.0f)
#define BOX_MARGIN       (8.0f)
#define BOX_BUTTON_W     (44.0f)
#define BOX_BUTTON_H     (11.0f)
#define BOX_BUTTON_GAP   (6.0f)
#define BOX_MAX_LINES    (18)

/* the parts a click acts on */
enum {
	UI_BUTTON = 0,          /* .. + BOX_BUTTONS - 1 */
	UI_ANYWHERE = 10
};

/* one queued box */
typedef struct {
	gchar              **lines;
	gchar              **buttons;
	LfUiMessageBoxFunc   func;
	gpointer             user_data;
	GDestroyNotify       destroy;
} Box;

/* the window's view state (w->message_state) */
typedef struct {
	GQueue   *queue;       /* Box, the head shows */
	gboolean  answering;   /* a button closes the window: no -1 */
} MessageState;

static void
box_free(Box *box)
{
	g_strfreev(box->lines);
	g_strfreev(box->buttons);
	if (box->destroy != NULL)
		box->destroy(box->user_data);
	g_free(box);
}

static void
message_state_free(gpointer data)
{
	MessageState *state;

	state = (MessageState *)data;
	g_queue_free_full(state->queue, (GDestroyNotify)box_free);
	g_free(state);
}

static MessageState *
ui_state(LfUiWindows *w)
{
	return (MessageState *)w->message_state;
}

/* a quest line without its "<ce>" centring tag (every line is centred) */
static gchar *
clean_line(const gchar *line)
{
	const gchar *start;

	start = line;
	while (g_str_has_prefix(start, "<ce>"))
		start += 4;
	return g_strdup(start);
}

/* the text of a box, wrapped to the box */
static gchar *
box_text(
	LfUiWindows *w,
	const Box   *box,
	guint       *n_lines
){
	g_autoptr(GString) text = NULL;
	g_auto(GStrv) wrapped = NULL;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; box->lines[i] != NULL; i++) {
		g_autofree gchar *clean = NULL;
		g_autofree gchar *wrapped_line = NULL;

		clean = clean_line(box->lines[i]);
		wrapped_line = lf_ui_win_wrap(w, clean, BOX_WIDTH - 2.0f * BOX_MARGIN);
		if (i > 0)
			g_string_append_c(text, '\n');
		g_string_append(text, wrapped_line != NULL ? wrapped_line : "");
	}
	wrapped = g_strsplit(text->str, "\n", -1);
	*n_lines = MIN(g_strv_length(wrapped), (guint)BOX_MAX_LINES);
	if (g_strv_length(wrapped) > BOX_MAX_LINES) {
		g_free(wrapped[BOX_MAX_LINES]);
		wrapped[BOX_MAX_LINES] = NULL;
	}
	return g_strjoinv("\n", wrapped);
}

/* lays out the head of the queue */
static void
refresh(LfUiWindows *w)
{
	MessageState *state;
	Box *box;
	g_autofree gchar *text = NULL;
	LfUiFrame *frame;
	guint n_lines;
	guint n_buttons;
	gfloat height;
	gfloat x;
	guint i;

	state = ui_state(w);
	if (state == NULL)
		return;
	box = (Box *)g_queue_peek_head(state->queue);
	if (box == NULL)
		return;
	text = box_text(w, box, &n_lines);
	n_buttons = box->buttons != NULL ? MIN(g_strv_length(box->buttons), (guint)BOX_BUTTONS) : 0;
	height = 2.0f * BOX_MARGIN + (gfloat)MAX(n_lines, 1u) * BOX_LINE_HEIGHT +
	         (n_buttons > 0 ? BOX_BUTTON_H + BOX_MARGIN : 0.0f);

	frame = lf_ui_win_get(w, "MessageBoxWindowBox", LF_TYPE_UI_FRAME);
	if (frame != NULL)
		lf_ui_frame_set_size(frame, BOX_WIDTH, height);
	lf_ui_win_set_text(w, "MessageBoxWindowText", text);

	x = (BOX_WIDTH - ((gfloat)n_buttons * BOX_BUTTON_W +
	                  (gfloat)(n_buttons > 0 ? n_buttons - 1 : 0) * BOX_BUTTON_GAP)) / 2.0f;
	for (i = 0; i < BOX_BUTTONS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("MessageBoxWindowButton%u", i);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (frame == NULL)
			continue;
		if (i >= n_buttons) {
			lf_ui_frame_hide(frame);
			continue;
		}
		lf_ui_win_place(frame, x + (gfloat)i * (BOX_BUTTON_W + BOX_BUTTON_GAP),
		                height - BOX_MARGIN - BOX_BUTTON_H, BOX_BUTTON_W, BOX_BUTTON_H);
		lf_ui_button_set_text(LF_UI_BUTTON(frame), box->buttons[i]);
		lf_ui_frame_show(frame);
	}
	/* a box without buttons closes on any click */
	lf_ui_win_set_shown(w, "MessageBoxWindowAnywhere", n_buttons == 0);
}

/* the head box answered with @button: tell its owner, show the next one */
static void
answer(
	LfUiWindows *w,
	gint         button
){
	MessageState *state;
	Box *box;

	state = ui_state(w);
	if (state == NULL)
		return;
	box = (Box *)g_queue_pop_head(state->queue);
	if (box != NULL && box->func != NULL)
		box->func(button, box->user_data);
	if (box != NULL)
		box_free(box);
	if (!g_queue_is_empty(state->queue)) {
		refresh(w);
		return;
	}
	state->answering = TRUE;
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MESSAGE_BOX);
	state->answering = FALSE;
}

static void
box_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	MessageState *state;
	Box *box;

	(void)args;
	state = ui_state(w);
	if (state == NULL)
		return;
	box = (Box *)g_queue_peek_head(state->queue);
	if (box == NULL) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MESSAGE_BOX);
		return;
	}
	if (id == UI_ANYWHERE)
		answer(w, -1);
	else if (id >= UI_BUTTON && id < UI_BUTTON + BOX_BUTTONS)
		answer(w, id - UI_BUTTON);
}

/* OnShow: the head box */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/*
 * OnHide: closed without an answer (Escape, a new game, a script):
 * the head box is dismissed and the next one shows
 */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MessageState *state;
	Box *box;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL && !state->answering) {
		box = (Box *)g_queue_pop_head(state->queue);
		if (box != NULL) {
			if (box->func != NULL)
				box->func(-1, box->user_data);
			box_free(box);
		}
		if (!g_queue_is_empty(state->queue))
			lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_MESSAGE_BOX);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * lf_ui_message_box_create:
 * The box over a 50 % dim (DFU's message boxes dim the screen).
 */
LfUiFrame *
lf_ui_message_box_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *anywhere;
	LfUiFrame *box;
	LfUiFrame *text;
	MessageState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_MESSAGE_BOX_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_MESSAGE_BOX_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(MessageState, 1);
	state->queue = g_queue_new();
	lf_ui_win_set_state(&w->message_state, &w->message_state_free, state, message_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MESSAGE_BOX_NAME, 0.5f, &panel, &local);
	anywhere = lf_ui_win_make(w, "Button", "MessageBoxWindowAnywhere", panel, &local);
	if (anywhere != NULL) {
		lf_ui_frame_set_all_points(anywhere, NULL);
		lf_ui_win_on_click(anywhere, w, box_action, UI_ANYWHERE);
	}
	box = lf_ui_win_make(w, "Texture", "MessageBoxWindowBox", panel, &local);
	if (box != NULL) {
		lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(box, BOX_WIDTH, 40.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.0f, 0.0f, 0.0f, 0.85f);
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 5);
	}
	text = lf_ui_win_make(w, "FontString", "MessageBoxWindowText", box, &local);
	if (text != NULL) {
		lf_ui_frame_set_point(text, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, BOX_MARGIN);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);
	}
	for (i = 0; i < BOX_BUTTONS; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *button;

		name = g_strdup_printf("MessageBoxWindowButton%u", i);
		button = lf_ui_win_make(w, "Button", name, box, &local);
		if (button == NULL)
			continue;
		lf_ui_win_place(button, 0.0f, 0.0f, BOX_BUTTON_W, BOX_BUTTON_H);
		lf_ui_win_on_click(button, w, box_action, UI_BUTTON + (gint)i);
		lf_ui_frame_hide(button);
	}
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_MESSAGE_BOX_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/*
 * lf_ui_message_box_show:
 * Queues the box; the window opens when it is the first.  Without the
 * window (a UI without the M6 roots) the box cannot show: @func hears
 * -1 at once, as a dismissed box.
 */
gboolean
lf_ui_message_box_show(
	LfUiManager        *ui,
	const gchar *const *lines,
	const gchar *const *buttons,
	LfUiMessageBoxFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
){
	LfUiWindows *w;
	MessageState *state;
	Box *box;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(lines != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	box = g_new0(Box, 1);
	box->lines = g_strdupv((gchar **)lines);
	box->buttons = buttons != NULL && buttons[0] != NULL ? g_strdupv((gchar **)buttons) : NULL;
	box->func = func;
	box->user_data = user_data;
	box->destroy = destroy;
	if (state == NULL) {
		if (func != NULL)
			func(-1, user_data);
		box_free(box);
		return FALSE;
	}
	g_queue_push_tail(state->queue, box);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX)) {
		if (g_queue_get_length(state->queue) == 1)
			refresh(w);
		return TRUE;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX)) {
		g_queue_pop_tail(state->queue);
		if (func != NULL)
			func(-1, user_data);
		box_free(box);
		return FALSE;
	}
	return TRUE;
}

guint
lf_ui_message_box_get_count(LfUiManager *ui)
{
	LfUiWindows *w;
	MessageState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	return state != NULL ? g_queue_get_length(state->queue) : 0;
}

gchar **
lf_ui_message_box_get_lines(LfUiManager *ui)
{
	LfUiWindows *w;
	MessageState *state;
	Box *box;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	box = state != NULL ? (Box *)g_queue_peek_head(state->queue) : NULL;
	return box != NULL ? g_strdupv(box->lines) : NULL;
}

gboolean
lf_ui_message_box_answer(
	LfUiManager *ui,
	gint         button
){
	LfUiWindows *w;
	MessageState *state;
	Box *box;
	guint n_buttons;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	box = state != NULL ? (Box *)g_queue_peek_head(state->queue) : NULL;
	if (box == NULL)
		return FALSE;
	n_buttons = box->buttons != NULL ? g_strv_length(box->buttons) : 0;
	if (button >= (gint)n_buttons || (button < 0 && button != -1))
		return FALSE;
	answer(w, button);
	return TRUE;
}
