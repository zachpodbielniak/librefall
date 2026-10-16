/*
 * lf-ui-player-history-window.c - the character's backstory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity's
 * Game/UserInterfaceWindows/DaggerfallPlayerHistoryWindow.cs (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): LGBK00I0.IMG,
 * FONT0003, LayoutPage's 21 lines from (20, 25) one glyph height apart,
 * MoveNextPage / MovePreviousPage by whole pages, the next (208, 188,
 * 14, 8), previous (181, 188, 14, 8) and exit (277, 187, 32, 10)
 * buttons, the book sound on page turns, the first page again on exit.
 *
 * The lines are the session's LfPlayerHistory, word wrapped to the
 * page (DFU's lines are short enough already; a mod's may not be).  The
 * view state lives on the manager as object data.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#define HISTORY_STATE_KEY "lf-ui-player-history"
#define HISTORY_ART       "classic:LGBK00I0.IMG"
#define HISTORY_FONT      "FONT0003.FNT"
#define HISTORY_X         (20.0f)
#define HISTORY_Y         (25.0f)
#define HISTORY_W         (280.0f)
/* FONT0003's glyph height without a skin to measure */
#define HISTORY_LINE_H    (7.0f)

enum {
	HISTORY_NEXT,
	HISTORY_PREVIOUS,
	HISTORY_EXIT
};

typedef struct {
	GPtrArray *lines;   /* gchar *, wrapped */
	guint      first;   /* pageStartLine */
} HistoryState;

static void
history_state_free(gpointer data)
{
	HistoryState *state;

	state = (HistoryState *)data;
	g_ptr_array_unref(state->lines);
	g_free(state);
}

static HistoryState *
history_state(LfUiManager *ui)
{
	return (HistoryState *)g_object_get_data(G_OBJECT(ui), HISTORY_STATE_KEY);
}

static gfloat
line_height(LfUiWindows *w)
{
	LfUiSkin *skin;
	gfloat height;

	skin = lf_ui_manager_get_skin(w->ui);
	if (skin != NULL && lf_ui_skin_measure_text(skin, HISTORY_FONT, "Ag", NULL, &height) &&
	    height >= 4.0f)
		return height;
	return HISTORY_LINE_H;
}

/* the session's backstory, wrapped to the page */
static void
reload(
	LfUiWindows  *w,
	HistoryState *state
){
	g_autoptr(LfSession) session = NULL;
	LfPlayerHistory *history;
	const gchar * const *lines;
	guint i;

	g_ptr_array_set_size(state->lines, 0);
	state->first = 0;
	session = lf_ui_windows_get_session(w);
	history = session != NULL ? lf_player_history_get_for_session(session) : NULL;
	lines = history != NULL ? lf_player_history_get_lines(history) : NULL;
	for (i = 0; lines != NULL && lines[i] != NULL; i++) {
		g_autofree gchar *wrapped = NULL;
		g_auto(GStrv) pieces = NULL;
		guint p;

		wrapped = lf_ui_win_wrap(w, lines[i], HISTORY_W);
		pieces = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
		for (p = 0; pieces[p] != NULL; p++)
			g_ptr_array_add(state->lines, g_strdup(pieces[p]));
	}
	if (state->lines->len == 0)
		g_ptr_array_add(state->lines,
		                g_strdup("This character was not made through the questions of a biography."));
}

static void
refresh(LfUiWindows *w)
{
	HistoryState *state;
	gfloat height;
	guint i;

	state = history_state(w->ui);
	if (state == NULL)
		return;
	height = line_height(w);
	for (i = 0; i < LF_UI_PLAYER_HISTORY_LINES; i++) {
		LfUiFrame *frame;
		guint index;

		frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "PlayerHistoryWindowLine%u", i);
		if (frame == NULL)
			continue;
		index = state->first + i;
		lf_ui_win_place(frame, HISTORY_X, HISTORY_Y + (gfloat)i * height, HISTORY_W, height);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame),
		                           index < state->lines->len
		                           ? (const gchar *)g_ptr_array_index(state->lines, index) : NULL);
	}
}

static void
history_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	HistoryState *state;

	(void)args;
	switch (id) {
	case HISTORY_NEXT:
		lf_ui_player_history_window_turn(w->ui, 1);
		break;
	case HISTORY_PREVIOUS:
		lf_ui_player_history_window_turn(w->ui, -1);
		break;
	case HISTORY_EXIT:
	default:
		/* ExitButton_OnMouseClick: back to the first page */
		state = history_state(w->ui);
		if (state != NULL)
			state->first = 0;
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PLAYER_HISTORY);
		break;
	}
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	HistoryState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	state = history_state(w->ui);
	if (state == NULL)
		return;
	reload(w, state);
	refresh(w);
}

static void
make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, history_action, id);
}

LfUiFrame *
lf_ui_player_history_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	HistoryState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_PLAYER_HISTORY_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_PLAYER_HISTORY_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(HistoryState, 1);
	state->lines = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(ui), HISTORY_STATE_KEY, state, history_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_PLAYER_HISTORY_WINDOW_NAME, 0.6f, &panel, &local);
	child = lf_ui_win_make(w, "Texture", "PlayerHistoryWindowArt", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), HISTORY_ART);
	}
	for (i = 0; i < LF_UI_PLAYER_HISTORY_LINES && local == NULL; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("PlayerHistoryWindowLine%u", i);
		child = lf_ui_win_make(w, "FontString", name, panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, HISTORY_X, HISTORY_Y + (gfloat)i * HISTORY_LINE_H, HISTORY_W,
			                HISTORY_LINE_H);
			lf_ui_font_string_set_font(LF_UI_FONT_STRING(child), HISTORY_FONT);
		}
	}
	make_button(w, panel, "PlayerHistoryWindowNext", 208.0f, 188.0f, 14.0f, 8.0f, HISTORY_NEXT,
	            &local);
	make_button(w, panel, "PlayerHistoryWindowPrevious", 181.0f, 188.0f, 14.0f, 8.0f,
	            HISTORY_PREVIOUS, &local);
	make_button(w, panel, "PlayerHistoryWindowExit", 277.0f, 187.0f, 32.0f, 10.0f, HISTORY_EXIT,
	            &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_PLAYER_HISTORY_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), HISTORY_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

gboolean
lf_ui_player_history_window_open(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || history_state(ui) == NULL)
		return FALSE;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PLAYER_HISTORY))
		return FALSE;
	session = lf_ui_windows_get_session(w);
	if (session != NULL)
		lf_session_play_sound(session, lf_sound_clip_from_name("open-book"), NULL, 1.0f);
	return TRUE;
}

gboolean
lf_ui_player_history_window_turn(
	LfUiManager *ui,
	gint         pages
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	HistoryState *state;
	gint first;
	gint last_page_start;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = history_state(ui);
	if (w == NULL || state == NULL || state->lines->len == 0)
		return FALSE;
	last_page_start = (gint)(((state->lines->len - 1) / LF_UI_PLAYER_HISTORY_LINES) *
	                         LF_UI_PLAYER_HISTORY_LINES);
	first = (gint)state->first + pages * LF_UI_PLAYER_HISTORY_LINES;
	first = CLAMP(first, 0, last_page_start);
	if ((guint)first == state->first)
		return FALSE;
	state->first = (guint)first;
	refresh(w);
	session = lf_ui_windows_get_session(w);
	if (session != NULL)
		lf_session_play_sound(session, lf_sound_clip_from_name("open-book"), NULL, 1.0f);
	return TRUE;
}

guint
lf_ui_player_history_window_get_page(
	LfUiManager *ui,
	guint       *out_count
){
	HistoryState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = history_state(ui);
	if (out_count != NULL)
		*out_count = state != NULL && state->lines->len > 0
		             ? (state->lines->len + LF_UI_PLAYER_HISTORY_LINES - 1) /
		               LF_UI_PLAYER_HISTORY_LINES : 0;
	return state != NULL ? state->first / LF_UI_PLAYER_HISTORY_LINES : 0;
}
