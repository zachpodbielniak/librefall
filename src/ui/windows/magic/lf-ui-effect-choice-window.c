/*
 * lf-ui-effect-choice-window.c - the effect choice window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Four Daggerfall Unity effects open a window and wait for the player:
 * Create Item (DFU CreateItem's list picker), Dispel Magic (the spell
 * picker), Teleport (the anchor / teleport message box) and Identify
 * (the trade window in identify mode).  The simulation keeps that
 * choice on the live effect (lf_effects_find_choice(), U5.2b); this
 * window is its presentation, a list picker of the magic windows
 * (PICK00I0.IMG, no dimming) titled with the effect's name:
 *
 *   - lf_ui_effect_choice_poll() (called by the HUD's update) opens it
 *     when the player's effects wait and no window is open;
 *   - a row answers lf_effects_choose(effect, row); a refusal goes to
 *     the HUD;
 *   - a click beside the picker or closing the window any other way
 *     (Escape, a new game) answers -1, so a pending effect never
 *     reopens the window in a loop.
 *
 * The view state lives in w->choice_state (ChoiceState).  See
 * docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

/* the parts a click acts on */
enum {
	UI_ROW = 0,                     /* .. + LF_UI_MAGIC_PICKER_ROWS - 1 */
	UI_CANCEL = 20,
	UI_UP,
	UI_DOWN
};

/* the window's view state (w->choice_state) */
typedef struct {
	LfUiMagicPicker  picker;
	GWeakRef         effect;          /* LfEffect asked about */
	gchar           *key;             /* its key while the window shows */
	gboolean         answered;        /* the open window was answered */
} ChoiceState;

static void
choice_state_free(gpointer data)
{
	ChoiceState *state;

	state = (ChoiceState *)data;
	lf_ui_magic_picker_clear(&state->picker);
	g_weak_ref_clear(&state->effect);
	g_free(state->key);
	g_free(state);
}

static ChoiceState *
ui_state(LfUiWindows *w)
{
	return (ChoiceState *)w->choice_state;
}

/*
 * reload:
 * The labels of the pending choice of the player's oldest waiting
 * effect; the effect is remembered weakly (it may end while shown).
 */
static void
reload(
	LfUiWindows *w,
	ChoiceState *state
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autofree gchar *title = NULL;
	LfEffect *effect;
	guint count;
	guint i;

	g_weak_ref_set(&state->effect, NULL);
	g_clear_pointer(&state->key, g_free);
	state->answered = FALSE;
	effect = NULL;
	if (lf_ui_magic_context(w, &ctx) && ctx.effects != NULL)
		effect = lf_effects_find_choice(ctx.effects);
	/* the display name is ours; the picker keeps a copy */
	if (effect != NULL)
		title = lf_effect_get_display_name(effect);
	lf_ui_magic_picker_open(&state->picker, 0, title);
	if (effect == NULL)
		return;
	g_weak_ref_set(&state->effect, effect);
	state->key = g_strdup(lf_effect_get_key(effect));
	count = lf_effects_get_choice_count(effect);
	for (i = 0; i < count; i++) {
		g_autofree gchar *label = NULL;

		label = lf_effects_get_choice_label(effect, i);
		lf_ui_magic_list_add(&state->picker.list, label, FALSE);
	}
}

static void
refresh(LfUiWindows *w)
{
	ChoiceState *state;

	state = ui_state(w);
	if (state == NULL)
		return;
	lf_ui_magic_picker_show(w, &state->picker);
}

/*
 * answer:
 * Marks the window answered, closes it, then answers the effect: the
 * effect's work (teleporting, building an item) runs with the window
 * gone.  A refusal is posted to the HUD.
 */
static void
answer(
	LfUiWindows *w,
	ChoiceState *state,
	gint         index
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfEffect) effect = NULL;
	g_autoptr(GError) error = NULL;

	effect = (LfEffect *)g_weak_ref_get(&state->effect);
	state->answered = TRUE;
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE);
	if (effect == NULL)
		return;
	if (lf_effects_choose(effect, index, &error) || index < 0)
		return;
	if (lf_ui_magic_context(w, &ctx)) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_sentence(error != NULL ? error->message : "Nothing happens");
		lf_ui_magic_post(&ctx, text);
	}
}

static void
choice_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	ChoiceState *state;
	gint index;

	(void)args;
	state = ui_state(w);
	if (state == NULL)
		return;
	if (id >= UI_ROW && id < UI_ROW + LF_UI_MAGIC_PICKER_ROWS) {
		index = lf_ui_magic_list_row_index(&state->picker.list, id - UI_ROW);
		if (index >= 0) {
			answer(w, state, index);
			return;
		}
	} else if (id == UI_UP) {
		lf_ui_magic_list_scroll(&state->picker.list, -1);
	} else if (id == UI_DOWN) {
		lf_ui_magic_list_scroll(&state->picker.list, 1);
	} else if (id == UI_CANCEL) {
		answer(w, state, -1);
		return;
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE))
		refresh(w);
}

/* OnShow: the pending choice now */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	ChoiceState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL) {
		reload(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * OnHide: a window closed without an answer (Escape, a new game, a
 * script) cancels the choice, as DFU's picker cancel does
 */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	ChoiceState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL) {
		g_autoptr(LfEffect) effect = NULL;

		effect = (LfEffect *)g_weak_ref_get(&state->effect);
		if (!state->answered && effect != NULL &&
		    lf_effects_get_choice_count(effect) > 0)
			lf_effects_choose(effect, -1, NULL);
		g_weak_ref_set(&state->effect, NULL);
		g_clear_pointer(&state->key, g_free);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * lf_ui_effect_choice_poll:
 * The HUD's update: open the window for a pending choice of the
 * player's effects while nothing else is open.
 */
void
lf_ui_effect_choice_poll(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };

	if (ui_state(w) == NULL || lf_ui_windows_any_open(w->ui))
		return;
	if (!lf_ui_magic_context(w, &ctx) || ctx.effects == NULL)
		return;
	if (lf_entity_is_dead(LF_ENTITY(ctx.player)) || lf_effects_find_choice(ctx.effects) == NULL)
		return;
	lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE);
}

/*
 * lf_ui_effect_choice_window_create:
 * EffectChoiceWindow (not dimmed) > EffectChoiceWindowPanel (320x200)
 * > EffectChoiceWindowPicker (always open while the window shows).
 */
LfUiFrame *
lf_ui_effect_choice_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	ChoiceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_EFFECT_CHOICE_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_EFFECT_CHOICE_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(ChoiceState, 1);
	lf_ui_magic_picker_init(&state->picker, "EffectChoiceWindowPicker");
	g_weak_ref_init(&state->effect, NULL);
	lf_ui_win_set_state(&w->choice_state, &w->choice_state_free, state, choice_state_free);

	/* the world shows around the picker, as with the use magic item one */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_EFFECT_CHOICE_WINDOW_NAME, 0.0f, &panel, &local);
	lf_ui_magic_picker_build(w, panel, &state->picker, choice_action, UI_ROW, UI_CANCEL, UI_UP,
	                         &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_EFFECT_CHOICE_WINDOW_NAME);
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

const gchar *
lf_ui_effect_choice_window_get_effect_key(LfUiManager *ui)
{
	LfUiWindows *w;
	ChoiceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE))
		return NULL;
	state = ui_state(w);
	return state != NULL ? state->key : NULL;
}
