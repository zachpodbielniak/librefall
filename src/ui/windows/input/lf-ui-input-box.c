/*
 * lf-ui-input-box.c - the stand-alone text input box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallInputMessageBox
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): a label, a text
 * field taking the typed characters, Enter accepting and Escape
 * cancelling.  The frames and the key handling are the shared text
 * prompt of the M5 windows (lf-ui-magic-private.h); this file gives it
 * a window of its own and a callback.
 *
 * The answer runs after the box closed, so a receiver may open another
 * window (or the box again).  Whatever closes the box without an answer
 * (Escape through the windows' routing, a script) answers NULL from the
 * root's OnHide.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

#define INPUT_STATE_KEY "lf-ui-input-box"

enum {
	INPUT_OK,
	INPUT_CANCEL
};

typedef struct {
	LfUiMagicPrompt   prompt;
	LfUiInputBoxFunc  func;
	gpointer          user_data;
	GDestroyNotify    destroy;
	gboolean          pending;    /* an answer is owed */
} InputState;

static void
input_state_free(gpointer data)
{
	InputState *state;

	state = (InputState *)data;
	if (state->destroy != NULL)
		state->destroy(state->user_data);
	lf_ui_magic_prompt_clear(&state->prompt);
	g_free(state);
}

static InputState *
input_state(LfUiManager *ui)
{
	return (InputState *)g_object_get_data(G_OBJECT(ui), INPUT_STATE_KEY);
}

static LfUiMagicPrompt *
input_prompt(LfUiWindows *w)
{
	InputState *state;

	state = input_state(w->ui);
	return state != NULL ? &state->prompt : NULL;
}

/*
 * answer:
 * Takes the receiver out of the state first (it may open the box
 * again), closes the window, then answers and frees the receiver's
 * data.
 */
static void
answer(
	LfUiManager *ui,
	gboolean     accepted
){
	InputState *state;
	LfUiInputBoxFunc func;
	gpointer user_data;
	GDestroyNotify destroy;
	g_autofree gchar *text = NULL;

	state = input_state(ui);
	if (state == NULL || !state->pending)
		return;
	state->pending = FALSE;
	func = state->func;
	user_data = state->user_data;
	destroy = state->destroy;
	state->func = NULL;
	state->user_data = NULL;
	state->destroy = NULL;
	if (accepted)
		text = g_strdup(lf_ui_magic_prompt_text(&state->prompt));
	if (lf_ui_windows_state_peek(ui) != NULL) {
		lf_ui_magic_prompt_close(lf_ui_windows_state_peek(ui), &state->prompt);
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_INPUT_BOX);
	}
	if (func != NULL)
		func(ui, text, user_data);
	if (destroy != NULL)
		destroy(user_data);
	/* M16: a password leaves no copy behind */
	if (state->prompt.secret) {
		if (text != NULL)
			memset(text, 0, strlen(text));
		if (state->prompt.typed != NULL && state->prompt.typed->len > 0) {
			memset(state->prompt.typed->str, 0, state->prompt.typed->len);
			g_string_truncate(state->prompt.typed, 0);
		}
		state->prompt.secret = FALSE;
	}
}

static void
input_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	answer(w->ui, id == INPUT_OK);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	answer(((LfUiWindows *)user_data)->ui, FALSE);
}

LfUiFrame *
lf_ui_input_box_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_INPUT_BOX_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_INPUT_BOX_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(InputState, 1);
	lf_ui_magic_prompt_init(&state->prompt, "InputBox", LF_UI_INPUT_BOX_MAX_CHARS);
	g_object_set_data_full(G_OBJECT(ui), INPUT_STATE_KEY, state, input_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_INPUT_BOX_NAME, 0.0f, &panel, &local);
	lf_ui_magic_prompt_build(w, panel, &state->prompt, input_prompt, input_action, INPUT_OK,
	                         INPUT_CANCEL, &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_INPUT_BOX_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), INPUT_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_magic_prompt_show(w, &state->prompt);
	return root;
}

gboolean
lf_ui_input_box_open(
	LfUiManager      *ui,
	const gchar      *label,
	const gchar      *text,
	guint             max_chars,
	LfUiInputBoxFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	LfUiWindows *w;
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(label != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = input_state(ui);
	if (w == NULL || state == NULL) {
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	/* a box already waiting answers NULL first */
	answer(ui, FALSE);
	state->prompt.max_chars = max_chars > 0 ? max_chars : LF_UI_INPUT_BOX_MAX_CHARS;
	state->prompt.secret = FALSE;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INPUT_BOX)) {
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	state->func = func;
	state->user_data = user_data;
	state->destroy = destroy;
	state->pending = TRUE;
	lf_ui_magic_prompt_open(w, &state->prompt, label, text != NULL ? text : "");
	lf_ui_magic_prompt_show(w, &state->prompt);
	return TRUE;
}

const gchar *
lf_ui_input_box_get_text(LfUiManager *ui)
{
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = input_state(ui);
	if (state == NULL || !state->pending)
		return NULL;
	return state->prompt.typed != NULL ? state->prompt.typed->str : "";
}

gboolean
lf_ui_input_box_submit(LfUiManager *ui)
{
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = input_state(ui);
	if (state == NULL || !state->pending)
		return FALSE;
	answer(ui, TRUE);
	return TRUE;
}

gboolean
lf_ui_input_box_cancel(LfUiManager *ui)
{
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = input_state(ui);
	if (state == NULL || !state->pending)
		return FALSE;
	answer(ui, FALSE);
	return TRUE;
}

gboolean
lf_ui_input_box_set_secret(
	LfUiManager *ui,
	gboolean     secret
){
	LfUiWindows *w;
	InputState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = input_state(ui);
	if (w == NULL || state == NULL || !state->pending)
		return FALSE;
	state->prompt.secret = secret;
	lf_ui_magic_prompt_show(w, &state->prompt);
	return TRUE;
}
