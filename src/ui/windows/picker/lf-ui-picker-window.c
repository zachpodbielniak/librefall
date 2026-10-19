/*
 * lf-ui-picker-window.c - a list to pick one row from, with buttons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G7.  A 320x200 panel: the title, eleven rows (a scrolled
 * list), the status or typed line, and up to four buttons.  The window is
 * built the first time it opens, on the windows state the game installed,
 * so it needs no line in lf_ui_windows_install().  What it shows and what
 * the buttons do belong to the caller (lf_ui_picker_show()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define PICKER_STATE_KEY "lf-ui-picker-window"

#define TITLE_Y   (7.0f)
#define ROW_TOP   (20.0f)
#define ROW_H     (12.0f)
#define ROW_X     (8.0f)
#define ROW_W     (292.0f)
#define LINE_Y    (156.0f)
#define BUTTON_Y  (183.0f)
#define BUTTON_H  (10.0f)
#define TEXT_MAX  (96)

enum {
	ACT_ROW = 0,
	ACT_BUTTON = 100,
	ACT_UP = 200,
	ACT_DOWN
};

typedef struct {
	gchar          *title;
	GPtrArray      *rows;       /* gchar * */
	gint            selected;
	guint           scroll;
	GPtrArray      *buttons;    /* gchar * */
	LfUiPickerFunc  func;
	gpointer        user_data;
	GDestroyNotify  destroy;
	gboolean        answered;   /* a button ended it: the close is no news */
	gboolean        editing;
	gboolean        follow;     /* the next refresh scrolls the selected row into view */
	gchar          *prompt;
	GString        *draft;
	gchar          *status;
} PickerState;

static void
state_reset(PickerState *state)
{
	g_clear_pointer(&state->title, g_free);
	g_ptr_array_set_size(state->rows, 0);
	g_ptr_array_set_size(state->buttons, 0);
	if (state->destroy != NULL)
		state->destroy(state->user_data);
	state->func = NULL;
	state->user_data = NULL;
	state->destroy = NULL;
	state->selected = -1;
	state->scroll = 0;
	state->answered = FALSE;
	state->editing = FALSE;
	g_clear_pointer(&state->prompt, g_free);
	g_string_truncate(state->draft, 0);
	g_clear_pointer(&state->status, g_free);
}

static void
state_free(gpointer data)
{
	PickerState *state;

	state = (PickerState *)data;
	state_reset(state);
	g_ptr_array_unref(state->rows);
	g_ptr_array_unref(state->buttons);
	g_string_free(state->draft, TRUE);
	g_free(state);
}

static PickerState *
picker_state(LfUiManager *ui)
{
	return (PickerState *)g_object_get_data(G_OBJECT(ui), PICKER_STATE_KEY);
}

/* --- refresh --- */

static void
refresh(LfUiWindows *w)
{
	PickerState *state;
	guint i;

	state = picker_state(w->ui);
	if (state == NULL)
		return;
	lf_ui_win_set_text(w, LF_UI_PICKER_WINDOW_NAME "Title", state->title != NULL ? state->title : "");
	if (state->selected >= (gint)state->rows->len)
		state->selected = (gint)state->rows->len - 1;
	if (state->scroll + LF_UI_PICKER_WINDOW_ROWS > state->rows->len)
		state->scroll = state->rows->len > LF_UI_PICKER_WINDOW_ROWS ? state->rows->len - LF_UI_PICKER_WINDOW_ROWS : 0;
	/* a new selection is brought into view (scrolling by hand is left alone) */
	if (state->follow) {
		state->follow = FALSE;
		if (state->selected >= 0 && (guint)state->selected < state->scroll)
			state->scroll = (guint)state->selected;
		if (state->selected >= 0 && (guint)state->selected >= state->scroll + LF_UI_PICKER_WINDOW_ROWS)
			state->scroll = (guint)state->selected + 1 - LF_UI_PICKER_WINDOW_ROWS;
	}
	for (i = 0; i < LF_UI_PICKER_WINDOW_ROWS; i++) {
		g_autofree gchar *row = g_strdup_printf("%sRow%u", LF_UI_PICKER_WINDOW_NAME, i);
		g_autofree gchar *text = g_strdup_printf("%sRow%uText", LF_UI_PICKER_WINDOW_NAME, i);
		g_autofree gchar *back = g_strdup_printf("%sRow%uBack", LF_UI_PICKER_WINDOW_NAME, i);
		guint index;

		index = state->scroll + i;
		lf_ui_win_set_shown(w, row, index < state->rows->len);
		if (index < state->rows->len)
			lf_ui_win_set_text(w, text, (const gchar *)g_ptr_array_index(state->rows, index));
		lf_ui_win_set_shown(w, back, index < state->rows->len && (gint)index == state->selected);
	}
	for (i = 0; i < LF_UI_PICKER_WINDOW_BUTTONS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sButton%u", LF_UI_PICKER_WINDOW_NAME, i);
		LfUiFrame *button;

		lf_ui_win_set_shown(w, name, i < state->buttons->len);
		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button != NULL && i < state->buttons->len)
			lf_ui_button_set_text(LF_UI_BUTTON(button), (const gchar *)g_ptr_array_index(state->buttons, i));
	}
	lf_ui_win_set_shown(w, LF_UI_PICKER_WINDOW_NAME "Up", state->scroll > 0);
	lf_ui_win_set_shown(w, LF_UI_PICKER_WINDOW_NAME "Down",
	                    state->scroll + LF_UI_PICKER_WINDOW_ROWS < state->rows->len);
	if (state->editing) {
		g_autofree gchar *line = g_strdup_printf("%s: %s_", state->prompt != NULL ? state->prompt : "",
		                                         state->draft->str);

		lf_ui_win_set_text(w, LF_UI_PICKER_WINDOW_NAME "Status", line);
	} else {
		lf_ui_win_set_text(w, LF_UI_PICKER_WINDOW_NAME "Status", state->status != NULL ? state->status : "");
	}
}

/* --- actions --- */

/* gives the keyboard back (a typed line ended) */
static void
stop_editing(
	LfUiWindows *w,
	PickerState *state
){
	LfUiFrame *root;

	state->editing = FALSE;
	g_string_truncate(state->draft, 0);
	root = lf_ui_manager_get_frame(w->ui, LF_UI_PICKER_WINDOW_NAME);
	if (root != NULL && lf_ui_manager_get_focus(w->ui) == root)
		lf_ui_manager_set_focus(w->ui, NULL);
}

/*
 * tell:
 * Gives the callback @button; a FALSE answer closes the window.  The
 * callback may reshape the picker (rows, a typed line), so the state is
 * looked at again afterwards.
 */
static void
tell(
	LfUiWindows *w,
	gint         button,
	const gchar *text
){
	PickerState *state;
	LfUiPickerFunc func;
	gpointer user_data;
	gboolean keep;

	state = picker_state(w->ui);
	if (state == NULL || state->func == NULL)
		return;
	func = state->func;
	user_data = state->user_data;
	keep = func(w->ui, state->selected, button, text, user_data);
	state = picker_state(w->ui);
	if (state == NULL)
		return;
	if (!keep) {
		state->answered = TRUE;
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PICKER);
		return;
	}
	refresh(w);
}

static void
picker_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	PickerState *state;

	(void)args;
	state = picker_state(w->ui);
	if (state == NULL)
		return;
	if (id >= ACT_DOWN) {
		state->scroll += LF_UI_PICKER_WINDOW_ROWS / 2;
		refresh(w);
		return;
	}
	if (id >= ACT_UP) {
		state->scroll = state->scroll > LF_UI_PICKER_WINDOW_ROWS / 2 ? state->scroll - LF_UI_PICKER_WINDOW_ROWS / 2 : 0;
		refresh(w);
		return;
	}
	if (id >= ACT_BUTTON) {
		/* any button leaves a typed line as it stands (not kept) */
		if (state->editing)
			stop_editing(w, state);
		tell(w, id - ACT_BUTTON, NULL);
		return;
	}
	if ((guint)id + state->scroll < state->rows->len)
		state->selected = (gint)(state->scroll + (guint)id);
	refresh(w);
}

/* the window went away: the callback hears it unless a button ended it */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	PickerState *state;
	LfUiPickerFunc func;
	gpointer data;
	gboolean answered;
	gint row;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = picker_state(w->ui);
	if (state != NULL && state->func != NULL) {
		func = state->func;
		data = state->user_data;
		answered = state->answered;
		row = state->selected;
		stop_editing(w, state);
		/* the callback is told once and then forgotten: it may show another picker */
		state->func = NULL;
		if (!answered)
			func(w->ui, row, LF_UI_PICKER_CLOSED, NULL, data);
		state_reset(state);
	}
	lf_ui_windows_state_unref(w);
}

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

/* OnKeyDown of the root while a line is typed */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (key != NULL)
		lf_ui_picker_key(w->ui, key);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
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
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_win_on_click(frame, w, picker_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_PICKER_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_PICKER_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.09f, 0.07f, 0.06f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = label(w, panel, LF_UI_PICKER_WINDOW_NAME "Title", 8.0f, TITLE_Y, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (i = 0; i < LF_UI_PICKER_WINDOW_ROWS && local == NULL; i++) {
			g_autofree gchar *row = g_strdup_printf("%sRow%u", LF_UI_PICKER_WINDOW_NAME, i);
			g_autofree gchar *text = g_strdup_printf("%sRow%uText", LF_UI_PICKER_WINDOW_NAME, i);
			g_autofree gchar *back = g_strdup_printf("%sRow%uBack", LF_UI_PICKER_WINDOW_NAME, i);
			LfUiFrame *frame;

			frame = button(w, panel, row, ROW_X, ROW_TOP + ROW_H * (gfloat)i, ROW_W, ROW_H,
			               ACT_ROW + (gint)i, &local);
			if (frame == NULL)
				break;
			child = lf_ui_win_make(w, "Texture", back, frame, &local);
			if (child != NULL) {
				lf_ui_win_place(child, 0.0f, 0.0f, ROW_W, ROW_H);
				lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.45f, 0.35f, 0.15f, 0.65f);
				lf_ui_frame_set_mouse_enabled(child, FALSE);
				lf_ui_frame_hide(child);
			}
			label(w, frame, text, 3.0f, 2.0f, ROW_W - 6.0f, &local);
		}
		child = button(w, panel, LF_UI_PICKER_WINDOW_NAME "Up", 304.0f, ROW_TOP, 12.0f, 12.0f, ACT_UP, &local);
		if (child != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(child), "^");
		child = button(w, panel, LF_UI_PICKER_WINDOW_NAME "Down", 304.0f, ROW_TOP + ROW_H * 10.0f, 12.0f, 12.0f,
		               ACT_DOWN, &local);
		if (child != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(child), "v");
		child = label(w, panel, LF_UI_PICKER_WINDOW_NAME "Status", 8.0f, LINE_Y, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		for (i = 0; i < LF_UI_PICKER_WINDOW_BUTTONS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("%sButton%u", LF_UI_PICKER_WINDOW_NAME, i);

			button(w, panel, name, 8.0f + 76.0f * (gfloat)i, BUTTON_Y, 72.0f, BUTTON_H, ACT_BUTTON + (gint)i, &local);
		}
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_PICKER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the picker window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	return TRUE;
}

/* --- entry points --- */

static void
copy_strings(
	GPtrArray           *to,
	const gchar * const *from,
	guint                limit
){
	guint i;

	g_ptr_array_set_size(to, 0);
	for (i = 0; from != NULL && from[i] != NULL && i < limit; i++)
		g_ptr_array_add(to, g_strdup(from[i]));
}

gboolean
lf_ui_picker_show(
	LfUiManager         *ui,
	const gchar         *title,
	const gchar * const *rows,
	gint                 selected,
	const gchar * const *buttons,
	LfUiPickerFunc       func,
	gpointer             user_data,
	GDestroyNotify       destroy
){
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	PickerState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(rows != NULL, FALSE);
	g_return_val_if_fail(buttons != NULL, FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	if (lf_ui_manager_get_frame(ui, LF_UI_PICKER_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("picker window: %s", error->message);
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	state = picker_state(ui);
	if (state == NULL) {
		state = g_new0(PickerState, 1);
		state->rows = g_ptr_array_new_with_free_func(g_free);
		state->buttons = g_ptr_array_new_with_free_func(g_free);
		state->draft = g_string_new(NULL);
		state->selected = -1;
		g_object_set_data_full(G_OBJECT(ui), PICKER_STATE_KEY, state, state_free);
	}
	/* an open picker is closed first: its callback hears it */
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PICKER))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PICKER);
	state_reset(state);
	state->title = g_strdup(title != NULL ? title : "");
	copy_strings(state->rows, rows, G_MAXUINT);
	copy_strings(state->buttons, buttons, LF_UI_PICKER_WINDOW_BUTTONS);
	state->selected = selected >= 0 && (guint)selected < state->rows->len ? selected : -1;
	state->follow = TRUE;
	state->func = func;
	state->user_data = user_data;
	state->destroy = destroy;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PICKER)) {
		state_reset(state);
		return FALSE;
	}
	refresh(w);
	return TRUE;
}

void
lf_ui_picker_set_rows(
	LfUiManager         *ui,
	const gchar * const *rows,
	gint                 selected
){
	LfUiWindows *w;
	PickerState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(rows != NULL);

	w = lf_ui_windows_state_peek(ui);
	state = picker_state(ui);
	if (w == NULL || state == NULL || state->func == NULL)
		return;
	copy_strings(state->rows, rows, G_MAXUINT);
	state->selected = selected >= 0 && (guint)selected < state->rows->len ? selected : -1;
	state->follow = TRUE;
	refresh(w);
}

void
lf_ui_picker_edit(
	LfUiManager *ui,
	const gchar *prompt,
	const gchar *initial
){
	LfUiWindows *w;
	PickerState *state;
	LfUiFrame *root;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	state = picker_state(ui);
	if (w == NULL || state == NULL || state->func == NULL)
		return;
	g_free(state->prompt);
	state->prompt = g_strdup(prompt != NULL ? prompt : "");
	g_string_assign(state->draft, initial != NULL ? initial : "");
	state->editing = TRUE;
	root = lf_ui_manager_get_frame(ui, LF_UI_PICKER_WINDOW_NAME);
	if (root != NULL)
		lf_ui_manager_set_focus(ui, root);
	refresh(w);
}

void
lf_ui_picker_set_status(
	LfUiManager *ui,
	const gchar *text
){
	LfUiWindows *w;
	PickerState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	state = picker_state(ui);
	if (w == NULL || state == NULL)
		return;
	g_free(state->status);
	state->status = g_strdup(text);
	refresh(w);
}

gchar *
lf_ui_picker_get_row_text(
	LfUiManager *ui,
	guint        row
){
	PickerState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = picker_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PICKER) || row >= state->rows->len)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(state->rows, row));
}

gint
lf_ui_picker_get_selected(LfUiManager *ui)
{
	PickerState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), -1);

	state = picker_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PICKER))
		return -1;
	return state->selected;
}

gboolean
lf_ui_picker_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PICKER))
		return FALSE;
	full = g_strconcat(LF_UI_PICKER_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_picker_key(
	LfUiManager *ui,
	const gchar *key
){
	g_autofree gchar *line = NULL;
	LfUiWindows *w;
	PickerState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = picker_state(ui);
	if (w == NULL || state == NULL || !state->editing || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PICKER))
		return FALSE;
	if (g_ascii_strcasecmp(key, "Escape") == 0) {
		stop_editing(w, state);
	} else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		line = g_strdup(state->draft->str);
		stop_editing(w, state);
		tell(w, LF_UI_PICKER_EDITED, line);
		return TRUE;
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->draft->len > 0) {
			const gchar *last;

			last = g_utf8_find_prev_char(state->draft->str, state->draft->str + state->draft->len);
			g_string_truncate(state->draft, last != NULL ? (gsize)(last - state->draft->str) : 0);
		}
	} else if (g_ascii_strcasecmp(key, "Space") == 0) {
		g_string_append_c(state->draft, ' ');
	} else if (g_utf8_strlen(key, -1) == 1 && g_unichar_isprint(g_utf8_get_char(key))) {
		if (state->draft->len + strlen(key) <= TEXT_MAX)
			g_string_append(state->draft, key);
	}
	refresh(w);
	return TRUE;
}
