/*
 * lf-ui-keybind-window.c - the key binding catalogue window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  Our own layout on the 320x200 panel:
 *
 *   KeyBindWindow > KeyBindWindowPanel
 *     > ...Back, ...Title, ...Close
 *     > ...Previous, ...Group, ...Next      the group shown
 *     > ...Row<N> (+Back, Label)            an action (a click selects)
 *       ...Row<N>Key1, ...Row<N>Key2        its keys (a click waits for a
 *                                           key)
 *     > ...Up, ...Down, ...Unbind, ...QuickBind
 *     > ...Status                           what is waited for, results
 *     > ...Question (+Replace Swap Keep Cancel)
 *                                           a key another action holds
 *   KeyBindWindowQuick (+Text, Replace ...)  the same question in
 *                                           quick-bind mode, above the bars
 *
 * In quick-bind mode the panel and the dim layer hide, the bars show
 * above the window with a hint, and the key the game hands over binds
 * the button under the pointer.  The state lives on the manager.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/actionbar/lf-ui-actionbar-private.h"

#include <libregnum.h>
#include <string.h>

#define KB_STATE_KEY  "lf-ui-keybind-window"
#define LIST_X        (6.0f)
#define LIST_Y        (26.0f)
#define ROW_H         (10.0f)
#define LABEL_W       (150.0f)
#define KEY_W         (66.0f)

enum {
	ACT_ROW = 0,          /* + row */
	ACT_KEY1 = 100,       /* + row */
	ACT_KEY2 = 200,       /* + row */
	ACT_PREVIOUS = 300,
	ACT_NEXT,
	ACT_UP,
	ACT_DOWN,
	ACT_UNBIND,
	ACT_QUICK,
	ACT_REPLACE,
	ACT_SWAP,
	ACT_KEEP,
	ACT_CANCEL,
	ACT_CLOSE
};

typedef struct {
	gchar   **groups;
	guint     group;
	guint     first;
	gchar   **actions;      /* the group's */
	gint      selected;     /* an index of actions, -1 none */
	gboolean  capturing;
	gchar    *capture_action;
	guint     capture_slot;
	gboolean  quick;
	gboolean  asking;
	gchar    *pending_action;
	guint     pending_slot;
	gchar    *pending_key;
	gchar    *status;
} KeyState;

static void
key_state_free(gpointer data)
{
	KeyState *state;

	state = (KeyState *)data;
	g_strfreev(state->groups);
	g_strfreev(state->actions);
	g_free(state->capture_action);
	g_free(state->pending_action);
	g_free(state->pending_key);
	g_free(state->status);
	g_free(state);
}

static KeyState *
key_state(LfUiManager *ui)
{
	return (KeyState *)g_object_get_data(G_OBJECT(ui), KB_STATE_KEY);
}

static LfKeyBindings *
bindings_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_key_bindings_get_for_session(session) : NULL;
}

static void
set_status(
	KeyState    *state,
	const gchar *status
){
	g_free(state->status);
	state->status = g_strdup(status);
}

/* the actions of the group shown, again (mods come and go) */
static void
reload(
	LfUiWindows *w,
	KeyState    *state
){
	LfKeyBindings *bindings;

	bindings = bindings_of(w);
	if (bindings == NULL)
		return;
	g_strfreev(state->groups);
	state->groups = lf_key_bindings_get_groups(bindings);
	if (state->group >= g_strv_length(state->groups))
		state->group = 0;
	g_strfreev(state->actions);
	state->actions = lf_key_bindings_get_actions(bindings, state->groups[state->group]);
	if (state->selected >= (gint)g_strv_length(state->actions))
		state->selected = -1;
	if (state->first >= g_strv_length(state->actions))
		state->first = 0;
}

/* M21 (U21.1): a gamepad key reads as the connected family's glyph ("Cross", "L1 + Square") while a pad is connected */
static void
key_text(
	LfUiManager   *ui,
	LfKeyBindings *bindings,
	const gchar   *action,
	guint          slot,
	gboolean       waiting,
	gchar        **out
){
	const gchar * const *keys;

	keys = lf_key_bindings_get_keys(bindings, action);
	if (waiting)
		*out = g_strdup("...");
	else if (keys != NULL && g_strv_length((gchar **)keys) > slot)
		*out = lf_controller_ui_key_text(ui, keys[slot]);
	else
		*out = g_strdup("-");
}

static void
refresh(LfUiWindows *w)
{
	LfKeyBindings *bindings;
	KeyState *state;
	guint count;
	guint i;

	state = key_state(w->ui);
	bindings = bindings_of(w);
	if (state == NULL || bindings == NULL)
		return;
	reload(w, state);
	count = g_strv_length(state->actions);
	lf_ui_win_set_text(w, "KeyBindWindowTitle", LF_N("Key bindings"));
	lf_ui_win_set_text(w, "KeyBindWindowGroup",
	                   lf_key_bindings_get_group_label(bindings, state->groups[state->group]));
	for (i = 0; i < LF_UI_KEYBIND_WINDOW_ROWS; i++) {
		g_autofree gchar *label = g_strdup_printf("KeyBindWindowRow%uLabel", i);
		g_autofree gchar *back = g_strdup_printf("KeyBindWindowRow%uBack", i);
		g_autofree gchar *key1 = g_strdup_printf("KeyBindWindowRow%uKey1", i);
		g_autofree gchar *key2 = g_strdup_printf("KeyBindWindowRow%uKey2", i);
		guint index;

		index = state->first + i;
		lf_ui_win_set_shown(w, key1, index < count);
		lf_ui_win_set_shown(w, key2, index < count);
		lf_ui_win_set_shown(w, back, index < count && (gint)index == state->selected);
		if (index >= count) {
			lf_ui_win_set_text(w, label, NULL);
			continue;
		}
		lf_ui_win_set_text(w, label, lf_key_bindings_get_label(bindings, state->actions[index]));
		{
			g_autofree gchar *first = NULL;
			g_autofree gchar *second = NULL;
			LfUiFrame *frame;
			gboolean waiting;

			waiting = state->capturing && g_strcmp0(state->capture_action, state->actions[index]) == 0;
			key_text(w->ui, bindings, state->actions[index], 0, waiting && state->capture_slot == 0, &first);
			key_text(w->ui, bindings, state->actions[index], 1, waiting && state->capture_slot == 1, &second);
			frame = lf_ui_win_get(w, key1, LF_TYPE_UI_BUTTON);
			if (frame != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(frame), first);
			frame = lf_ui_win_get(w, key2, LF_TYPE_UI_BUTTON);
			if (frame != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(frame), second);
		}
	}
	lf_ui_win_set_text(w, "KeyBindWindowStatus", state->status);

	/* --- the question, in the panel or above the bars --- */
	lf_ui_win_set_shown(w, "KeyBindWindowQuestion", state->asking && !state->quick);
	lf_ui_win_set_shown(w, "KeyBindWindowQuick", state->asking && state->quick);
	lf_ui_win_set_text(w, "KeyBindWindowQuickText", state->asking ? state->status : NULL);

	/* --- quick-bind mode: the bars instead of the panel --- */
	lf_ui_win_set_shown(w, "KeyBindWindowPanel", !state->quick);
	lf_ui_win_set_shown(w, "KeyBindWindowDim", !state->quick);
	lf_ui_action_bars_set_raised(w->ui, state->quick);
	lf_ui_action_bars_set_hint(w->ui, state->quick && !state->asking
	                               ? LF_N("Quick bind: point at a button and press a key. Delete clears, Escape ends.")
	                               : NULL);
}

static void
end_question(KeyState *state)
{
	state->asking = FALSE;
	g_clear_pointer(&state->pending_action, g_free);
	g_clear_pointer(&state->pending_key, g_free);
}

/* binds, or asks when the key is taken */
static void
try_bind(
	LfUiWindows       *w,
	KeyState          *state,
	const gchar       *action,
	guint              slot,
	const gchar       *key,
	LfBindingConflict  policy
){
	g_auto(GStrv) conflicts = NULL;
	g_autoptr(GError) error = NULL;
	LfKeyBindings *bindings;

	bindings = bindings_of(w);
	if (bindings == NULL)
		return;
	if (lf_key_bindings_bind(bindings, action, slot, key, policy, &conflicts, &error)) {
		g_autofree gchar *note = NULL;

		note = g_strdup_printf("%s: %s.", lf_key_bindings_get_label(bindings, action), key);
		set_status(state, note);
		end_question(state);
		return;
	}
	if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_ALLOWED) && conflicts != NULL && conflicts[0] != NULL) {
		g_autofree gchar *question = NULL;

		question = g_strdup_printf(LF_TR("%s is bound to %s. Replace, swap, keep both or cancel?"), key,
		                           lf_key_bindings_get_label(bindings, conflicts[0]));
		state->asking = TRUE;
		g_free(state->pending_action);
		state->pending_action = g_strdup(action);
		state->pending_slot = slot;
		g_free(state->pending_key);
		state->pending_key = g_strdup(key);
		set_status(state, question);
		return;
	}
	set_status(state, error != NULL ? error->message : LF_N("That key cannot be bound."));
}

static void
set_quick(
	LfUiWindows *w,
	KeyState    *state,
	gboolean     on
){
	state->quick = on;
	state->capturing = FALSE;
	end_question(state);
	set_status(state, on ? NULL : LF_N("Quick bind ended."));
	refresh(w);
}

static void
keybind_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfKeyBindings *bindings;
	KeyState *state;
	guint count;

	(void)args;
	state = key_state(w->ui);
	bindings = bindings_of(w);
	if (state == NULL || bindings == NULL)
		return;
	reload(w, state);
	count = g_strv_length(state->actions);

	/* the question waits for its answer */
	if (state->asking && id != ACT_REPLACE && id != ACT_SWAP && id != ACT_KEEP && id != ACT_CANCEL &&
	    id != ACT_CLOSE)
		return;

	if (id >= ACT_ROW && id < ACT_ROW + LF_UI_KEYBIND_WINDOW_ROWS) {
		if (state->first + (guint)id < count)
			state->selected = (gint)(state->first + (guint)id);
	} else if ((id >= ACT_KEY1 && id < ACT_KEY1 + LF_UI_KEYBIND_WINDOW_ROWS) ||
	           (id >= ACT_KEY2 && id < ACT_KEY2 + LF_UI_KEYBIND_WINDOW_ROWS)) {
		guint row;

		row = (guint)(id % 100);
		if (state->first + row < count) {
			g_autofree gchar *note = NULL;

			state->selected = (gint)(state->first + row);
			state->capturing = TRUE;
			g_free(state->capture_action);
			state->capture_action = g_strdup(state->actions[state->first + row]);
			state->capture_slot = id >= ACT_KEY2 ? 1 : 0;
			note = g_strdup_printf(LF_TR("Press a key for %s (Escape cancels)."),
			                       lf_key_bindings_get_label(bindings, state->capture_action));
			set_status(state, note);
		}
	} else {
		switch (id) {
		case ACT_PREVIOUS:
		case ACT_NEXT: {
			guint groups;

			groups = g_strv_length(state->groups);
			state->group = id == ACT_NEXT ? (state->group + 1) % groups : (state->group + groups - 1) % groups;
			state->first = 0;
			state->selected = -1;
			break;
		}
		case ACT_UP:
			state->first = state->first >= LF_UI_KEYBIND_WINDOW_ROWS ? state->first - LF_UI_KEYBIND_WINDOW_ROWS : 0;
			break;
		case ACT_DOWN:
			if (state->first + LF_UI_KEYBIND_WINDOW_ROWS < count)
				state->first += LF_UI_KEYBIND_WINDOW_ROWS;
			break;
		case ACT_UNBIND:
			if (state->selected >= 0 && lf_key_bindings_unbind(bindings, state->actions[state->selected], NULL))
				set_status(state, LF_N("Unbound."));
			break;
		case ACT_QUICK:
			set_quick(w, state, TRUE);
			return;
		case ACT_REPLACE:
		case ACT_SWAP:
		case ACT_KEEP:
			if (state->asking) {
				g_autofree gchar *action = g_strdup(state->pending_action);
				g_autofree gchar *key = g_strdup(state->pending_key);

				try_bind(w, state, action, state->pending_slot, key,
				         id == ACT_REPLACE ? LF_BINDING_CONFLICT_REPLACE
				                           : id == ACT_SWAP ? LF_BINDING_CONFLICT_SWAP
				                                            : LF_BINDING_CONFLICT_KEEP);
			}
			state->capturing = FALSE;
			break;
		case ACT_CANCEL:
			end_question(state);
			state->capturing = FALSE;
			set_status(state, NULL);
			break;
		case ACT_CLOSE:
		default:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_KEYBINDINGS);
			return;
		}
	}
	refresh(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	KeyState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = key_state(w->ui);
	if (state != NULL) {
		state->capturing = FALSE;
		end_question(state);
		set_status(state, NULL);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	KeyState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = key_state(w->ui);
	if (state != NULL) {
		state->quick = FALSE;
		state->capturing = FALSE;
		end_question(state);
	}
	lf_ui_action_bars_set_raised(w->ui, FALSE);
	lf_ui_action_bars_set_hint(w->ui, NULL);
	lf_ui_windows_state_unref(w);
}

/* --- the keys the game hands over --- */

gboolean
lf_ui_keybind_window_is_capturing(LfUiManager *ui)
{
	KeyState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	state = key_state(ui);
	return state != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_KEYBINDINGS) &&
	       (state->capturing || state->quick || state->asking);
}

gboolean
lf_ui_keybind_window_key(
	LfUiManager *ui,
	const gchar *key
){
	LfUiWindows *w;
	KeyState *state;
	gboolean escape;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = key_state(ui);
	if (w == NULL || state == NULL || !lf_ui_keybind_window_is_capturing(ui))
		return FALSE;
	escape = g_ascii_strcasecmp(key, "Escape") == 0;

	if (state->asking) {
		/* the question takes its buttons; Escape is Cancel */
		if (escape) {
			end_question(state);
			state->capturing = FALSE;
			set_status(state, NULL);
			refresh(w);
		}
		return TRUE;
	}
	if (state->quick) {
		guint bar;
		guint index;

		if (escape) {
			set_quick(w, state, FALSE);
			return TRUE;
		}
		if (!lf_ui_action_bars_get_hover(ui, &bar, &index)) {
			set_status(state, LF_N("Point at an action bar button first."));
			refresh(w);
			return TRUE;
		}
		{
			g_autofree gchar *action = lf_action_bars_get_action_name(bar, index);

			if (g_ascii_strcasecmp(key, "Delete") == 0 || g_ascii_strcasecmp(key, "Backspace") == 0) {
				LfKeyBindings *bindings;

				bindings = bindings_of(w);
				if (bindings != NULL)
					lf_key_bindings_unbind(bindings, action, NULL);
				set_status(state, LF_N("Cleared."));
			} else {
				try_bind(w, state, action, 0, key, LF_BINDING_CONFLICT_REFUSE);
			}
		}
		refresh(w);
		return TRUE;
	}
	/* a key cell waits */
	if (escape) {
		state->capturing = FALSE;
		set_status(state, NULL);
	} else {
		g_autofree gchar *action = g_strdup(state->capture_action);

		state->capturing = FALSE;
		try_bind(w, state, action, state->capture_slot, key, LF_BINDING_CONFLICT_REFUSE);
	}
	refresh(w);
	return TRUE;
}

/* --- building --- */

static LfUiFrame *
button(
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
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 10.0f);
	if (text != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, keybind_action, id);
	return frame;
}

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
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
	LfUiJustify   justify,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), justify);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	/* levels are absolute: above the parent's backs and buttons */
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

/* the four answers of the question under @parent at (@x, @y) */
static void
answers(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	static const struct {
		const gchar *suffix;
		const gchar *text;
		gint         id;
	} list[] = {
		{ LF_N("Replace"), LF_N("Replace"), ACT_REPLACE },
		{ LF_N("Swap"), LF_N("Swap"), ACT_SWAP },
		{ LF_N("Keep"), LF_N("Keep both"), ACT_KEEP },
		{ LF_N("Cancel"), LF_N("Cancel"), ACT_CANCEL }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(list); i++) {
		g_autofree gchar *name = g_strdup_printf("%s%s", prefix, list[i].suffix);

		button(w, parent, name, list[i].text, x + 54.0f * (gfloat)i, y, 50.0f, list[i].id, error);
	}
}

LfUiFrame *
lf_ui_keybind_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	KeyState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_KEYBIND_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_KEYBIND_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(KeyState, 1);
	state->selected = -1;
	state->groups = g_new0(gchar *, 1);
	state->actions = g_new0(gchar *, 1);
	g_object_set_data_full(G_OBJECT(ui), KB_STATE_KEY, state, key_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_KEYBIND_WINDOW_NAME, 0.5f, &panel, &local);
	fill(w, panel, "KeyBindWindowRim", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, 0.55f, 0.42f, 0.18f,
	     1.0f, &local);
	fill(w, panel, "KeyBindWindowBack", 1.0f, 1.0f, LF_UI_WIN_NATIVE_W - 2.0f, LF_UI_WIN_NATIVE_H - 2.0f, 0.12f,
	     0.09f, 0.07f, 0.97f, &local);
	child = lf_ui_win_make(w, "FontString", "KeyBindWindowTitle", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 3.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
	}
	button(w, panel, "KeyBindWindowClose", LF_N("Close"), 284.0f, 2.0f, 30.0f, ACT_CLOSE, &local);
	button(w, panel, "KeyBindWindowPrevious", "<", LIST_X, 14.0f, 14.0f, ACT_PREVIOUS, &local);
	child = label(w, panel, "KeyBindWindowGroup", LIST_X + 18.0f, 15.0f, 120.0f, LF_UI_JUSTIFY_CENTER, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.85f, 0.45f, 1.0f);
	button(w, panel, "KeyBindWindowNext", ">", LIST_X + 142.0f, 14.0f, 14.0f, ACT_NEXT, &local);
	label(w, panel, "KeyBindWindowKey1Caption", LIST_X + LABEL_W + 4.0f, 15.0f, KEY_W, LF_UI_JUSTIFY_CENTER, &local);
	lf_ui_win_set_text(w, "KeyBindWindowKey1Caption", LF_N("Key"));
	label(w, panel, "KeyBindWindowKey2Caption", LIST_X + LABEL_W + KEY_W + 8.0f, 15.0f, KEY_W,
	      LF_UI_JUSTIFY_CENTER, &local);
	lf_ui_win_set_text(w, "KeyBindWindowKey2Caption", LF_N("Second key"));

	for (i = 0; i < LF_UI_KEYBIND_WINDOW_ROWS && local == NULL; i++) {
		g_autofree gchar *name = g_strdup_printf("KeyBindWindowRow%u", i);
		g_autofree gchar *back = g_strdup_printf("KeyBindWindowRow%uBack", i);
		g_autofree gchar *text = g_strdup_printf("KeyBindWindowRow%uLabel", i);
		g_autofree gchar *key1 = g_strdup_printf("KeyBindWindowRow%uKey1", i);
		g_autofree gchar *key2 = g_strdup_printf("KeyBindWindowRow%uKey2", i);
		LfUiFrame *row;
		gfloat y;

		y = LIST_Y + ROW_H * (gfloat)i;
		row = button(w, panel, name, NULL, LIST_X, y, LABEL_W, ACT_ROW + (gint)i, &local);
		if (row == NULL)
			break;
		child = fill(w, row, back, 0.0f, 0.0f, LABEL_W, ROW_H, 0.45f, 0.35f, 0.15f, 0.55f, &local);
		if (child != NULL)
			lf_ui_frame_hide(child);
		label(w, row, text, 2.0f, 1.0f, LABEL_W - 4.0f, LF_UI_JUSTIFY_LEFT, &local);
		button(w, panel, key1, "-", LIST_X + LABEL_W + 4.0f, y, KEY_W, ACT_KEY1 + (gint)i, &local);
		button(w, panel, key2, "-", LIST_X + LABEL_W + KEY_W + 8.0f, y, KEY_W, ACT_KEY2 + (gint)i, &local);
	}
	button(w, panel, "KeyBindWindowUp", LF_N("Up"), LIST_X, 160.0f, 40.0f, ACT_UP, &local);
	button(w, panel, "KeyBindWindowDown", LF_N("Down"), LIST_X + 44.0f, 160.0f, 40.0f, ACT_DOWN, &local);
	button(w, panel, "KeyBindWindowUnbind", LF_N("Unbind"), LIST_X + 88.0f, 160.0f, 48.0f, ACT_UNBIND, &local);
	button(w, panel, "KeyBindWindowQuickBind", LF_N("Quick bind"), LIST_X + 140.0f, 160.0f, 64.0f, ACT_QUICK, &local);
	child = label(w, panel, "KeyBindWindowStatus", LIST_X, 173.0f, 308.0f, LF_UI_JUSTIFY_LEFT, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.85f, 0.4f, 1.0f);

	/* --- the question in the panel --- */
	child = lf_ui_win_make(w, "Frame", "KeyBindWindowQuestion", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, 0.0f, 184.0f, LF_UI_WIN_NATIVE_W, 12.0f);
		lf_ui_frame_hide(child);
		answers(w, child, "KeyBindWindow", LIST_X, 1.0f, &local);
	}

	/* --- the question above the bars (quick-bind mode) --- */
	child = lf_ui_win_make(w, "Frame", "KeyBindWindowQuick", root, &local);
	if (child != NULL) {
		/* the question names two actions: the whole native width */
		lf_ui_frame_set_size(child, 316.0f, 26.0f);
		lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 30);
		lf_ui_frame_hide(child);
		fill(w, child, "KeyBindWindowQuickBack", 0.0f, 0.0f, 316.0f, 26.0f, 0.1f, 0.08f, 0.05f, 0.95f, &local);
		label(w, child, "KeyBindWindowQuickText", 3.0f, 2.0f, 310.0f, LF_UI_JUSTIFY_CENTER, &local);
		answers(w, child, "KeyBindWindowQuick", 49.0f, 13.0f, &local);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_KEYBIND_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), KB_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/* --- script and test entry points --- */

gboolean
lf_ui_keybind_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	full = g_strdup_printf("%s%s", LF_UI_KEYBIND_WINDOW_NAME, part);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_keybind_window_show_group(
	LfUiManager *ui,
	const gchar *group
){
	LfUiWindows *w;
	KeyState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(group != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = key_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	reload(w, state);
	for (i = 0; state->groups[i] != NULL; i++) {
		if (strcmp(state->groups[i], group) == 0) {
			state->group = i;
			state->first = 0;
			state->selected = -1;
			refresh(w);
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *
lf_ui_keybind_window_get_status(LfUiManager *ui)
{
	KeyState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	state = key_state(ui);
	return state != NULL ? state->status : NULL;
}

gboolean
lf_ui_keybind_window_get_quick_bind(LfUiManager *ui)
{
	KeyState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	state = key_state(ui);
	return state != NULL && state->quick;
}

gboolean
lf_ui_keybind_window_set_quick_bind(
	LfUiManager *ui,
	gboolean     on
){
	LfUiWindows *w;
	KeyState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = key_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	if (on && !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_KEYBINDINGS) &&
	    !lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_KEYBINDINGS))
		return FALSE;
	set_quick(w, state, on);
	return TRUE;
}
