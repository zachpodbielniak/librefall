/*
 * lf-ui-captain.c - the harbourmaster's window, the cabin's locker and
 * the ship-cabin action
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org).  A plain window of our own (no
 * classic art), built like the harbour window: a dark panel, a title,
 * the lines in the shared list widget, a note, Take and Exit.  Every
 * rule is LfCaptain's; the window shows and forwards.  The view state
 * lives on the UI manager (object data "lf-ui-captain").
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

#define STATE_KEY   "lf-ui-captain"

#define BACK_X      (12.0f)
#define BACK_Y      (12.0f)
#define BACK_W      (296.0f)
#define BACK_H      (176.0f)
#define ROW_H       (11.0f)
#define ROWS        (10)

enum {
	HB_TAKE,
	HB_EXIT,
	HB_UP,
	HB_DOWN,
	HB_ROW = 100
};

typedef struct {
	GWeakRef      session;
	GWeakRef      captain;
	LfUiManager  *ui;           /* weak: the manager owns us */
	gchar        *harbour;      /* the open window's harbour id */
	GPtrArray    *offers;       /* LfCaptainOffer * */
	LfUiMagicList list;
	gchar        *note;
	gulong        changed_id;
	gulong        board_id;
	gulong        locker_id;
} CaptainUi;

static void
captain_ui_free(gpointer data)
{
	CaptainUi *state;
	LfCaptain *captain;

	state = (CaptainUi *)data;
	captain = (LfCaptain *)g_weak_ref_get(&state->captain);
	if (captain != NULL) {
		g_clear_signal_handler(&state->changed_id, captain);
		g_clear_signal_handler(&state->board_id, captain);
		g_clear_signal_handler(&state->locker_id, captain);
		g_object_unref(captain);
	}
	g_weak_ref_clear(&state->captain);
	g_weak_ref_clear(&state->session);
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	g_free(state->harbour);
	g_free(state->note);
	lf_ui_magic_list_clear(&state->list);
	g_free(state);
}

static CaptainUi *
state_of(LfUiManager *ui)
{
	return (CaptainUi *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

static void
set_note(
	CaptainUi   *state,
	const gchar *text
){
	g_free(state->note);
	state->note = g_strdup(text);
}

static void
post(
	CaptainUi   *state,
	const gchar *text
){
	g_autoptr(LfSession) session = NULL;

	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session != NULL && text != NULL)
		lf_session_post_message(session, text);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfCaptain) captain = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *gold = NULL;
	LfHarbour *harbour;
	CaptainUi *state;
	gint selected;
	guint i;

	state = state_of(w->ui);
	if (state == NULL)
		return;
	captain = (LfCaptain *)g_weak_ref_get(&state->captain);
	session = (LfSession *)g_weak_ref_get(&state->session);
	selected = state->list.selected;
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	state->offers = captain != NULL ? lf_captain_get_offers(captain, state->harbour) :
	                g_ptr_array_new_with_free_func((GDestroyNotify)lf_captain_offer_unref);
	lf_ui_magic_list_reset(&state->list);
	for (i = 0; i < state->offers->len; i++) {
		LfCaptainOffer *offer;

		offer = (LfCaptainOffer *)g_ptr_array_index(state->offers, i);
		lf_ui_magic_list_add(&state->list, offer->label, !offer->available);
	}
	if (state->offers->len == 0)
		lf_ui_magic_list_add(&state->list, "The harbourmaster has nothing for you.", TRUE);
	lf_ui_magic_list_select(&state->list, selected < (gint)state->offers->len ? selected : -1);
	lf_ui_magic_list_show(w, &state->list);

	harbour = captain != NULL && state->harbour != NULL && lf_captain_get_sea(captain) != NULL ?
	          lf_sea_find_harbour(lf_captain_get_sea(captain), state->harbour) : NULL;
	title = g_strdup_printf("Harbourmaster%s%s", harbour != NULL ? " of " : "", harbour != NULL ? harbour->name : "");
	lf_ui_win_set_text(w, "HarbourmasterWindowTitle", title);
	gold = g_strdup_printf("Gold %d", session != NULL && lf_session_get_player(session) != NULL ?
	                       lf_economy_gold_amount(session) : 0);
	lf_ui_win_set_text(w, "HarbourmasterWindowGold", gold);
	lf_ui_win_set_text(w, "HarbourmasterWindowNote", state->note != NULL ? state->note : "Choose a line, then Take.");
	lf_ui_magic_set_button_text(w, "HarbourmasterWindowTake", "Take");
	lf_ui_magic_set_button_text(w, "HarbourmasterWindowExit", "Exit");
}

static gboolean
take(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(LfCaptain) captain = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *done = NULL;
	g_autofree gchar *label = NULL;
	CaptainUi *state;

	state = state_of(w->ui);
	captain = state != NULL ? (LfCaptain *)g_weak_ref_get(&state->captain) : NULL;
	if (captain == NULL || state->offers == NULL || state->list.selected < 0 ||
	    (guint)state->list.selected >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no line is chosen");
		return FALSE;
	}
	label = g_strdup(((LfCaptainOffer *)g_ptr_array_index(state->offers, (guint)state->list.selected))->label);
	if (!lf_captain_take_offer(captain, state->harbour, (guint)state->list.selected, &local)) {
		set_note(state, local->message);
		g_propagate_error(error, g_steal_pointer(&local));
		refresh(w);
		return FALSE;
	}
	done = g_strdup_printf("Done: %s.", label);
	set_note(state, done);
	refresh(w);
	return TRUE;
}

static void
action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	CaptainUi *state;

	(void)args;
	state = state_of(w->ui);
	if (state == NULL)
		return;
	if (id >= HB_ROW && id < HB_ROW + ROWS) {
		lf_ui_magic_list_select(&state->list, lf_ui_magic_list_row_index(&state->list, id - HB_ROW));
		set_note(state, NULL);
	} else if (id == HB_UP || id == HB_DOWN) {
		lf_ui_magic_list_scroll(&state->list, id == HB_UP ? -1 : 1);
	} else if (id == HB_TAKE) {
		(void)take(w, NULL);
		return;
	} else if (id == HB_EXIT) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HARBOURMASTER);
		return;
	}
	refresh(w);
}

static void
on_changed(
	LfCaptain *captain,
	gpointer   user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)captain;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER))
		refresh(w);
}

static void
on_board_activated(
	LfCaptain   *captain,
	const gchar *harbour,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;

	(void)captain;
	if (!lf_ui_harbourmaster_window_open(LF_UI_MANAGER(user_data), harbour, &error))
		g_debug("captain: harbourmaster window: %s", error->message);
}

static void
on_locker_opened(
	LfCaptain *captain,
	guint      ship,
	gpointer   user_data
){
	LfContainer *locker;

	locker = lf_captain_get_locker(captain, ship);
	if (locker != NULL && !lf_ui_windows_open_loot(LF_UI_MANAGER(user_data), locker))
		g_debug("captain: the locker's window did not open");
}

gboolean
lf_ui_captain_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	CaptainUi *state;
	LfCaptain *captain;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (state_of(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_HARBOURMASTER_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the harbourmaster window is installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(CaptainUi, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->captain, NULL);
	state->ui = ui;
	lf_ui_magic_list_init(&state->list, "HarbourmasterWindowRow", ROWS);
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, captain_ui_free);

	/* --- root, panel, backdrop, title, then the parts --- */
	panel = NULL;
	back = NULL;
	root = lf_ui_win_make_root(w, LF_UI_HARBOURMASTER_WINDOW_NAME, 0.4f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", "HarbourmasterWindowBack", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_point(back, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, BACK_X, BACK_Y);
			lf_ui_frame_set_size(back, BACK_W, BACK_H);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.14f, 0.11f, 0.07f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, TRUE);
			lf_ui_magic_label(w, back, "HarbourmasterWindowTitle", 8.0f, 5.0f, LF_UI_JUSTIFY_LEFT, &local);
			lf_ui_magic_label(w, back, "HarbourmasterWindowGold", BACK_W - 8.0f, 5.0f, LF_UI_JUSTIFY_RIGHT, &local);
			lf_ui_magic_list_build(w, back, &state->list, 8.0f, 20.0f, BACK_W - 30.0f, ROW_H, action, HB_ROW,
			                       &local);
			lf_ui_magic_list_build_arrows(w, back, &state->list, BACK_W - 18.0f, 20.0f,
			                              20.0f + ROW_H * (ROWS - 1), 12.0f, ROW_H, action, HB_UP, HB_DOWN,
			                              &local);
			lf_ui_magic_label(w, back, "HarbourmasterWindowNote", 8.0f, 134.0f, LF_UI_JUSTIFY_LEFT, &local);
			lf_ui_magic_button(w, back, "HarbourmasterWindowTake", 8.0f, 156.0f, 70.0f, 12.0f, action, HB_TAKE,
			                   &local);
			lf_ui_magic_button(w, back, "HarbourmasterWindowExit", BACK_W - 78.0f, 156.0f, 70.0f, 12.0f, action,
			                   HB_EXIT, &local);
		}
	}
	if (local != NULL || root == NULL || back == NULL) {
		LfUiFrame *partial;

		partial = lf_ui_manager_get_frame(ui, LF_UI_HARBOURMASTER_WINDOW_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		g_object_set_data(G_OBJECT(ui), STATE_KEY, NULL);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the harbourmaster window was not built");
		return FALSE;
	}

	/* --- the captain drives it --- */
	captain = lf_captain_get_for_session(session);
	if (captain != NULL) {
		g_weak_ref_set(&state->captain, captain);
		state->changed_id = g_signal_connect(captain, "changed", G_CALLBACK(on_changed), ui);
		state->board_id = g_signal_connect(captain, "board-activated", G_CALLBACK(on_board_activated), ui);
		state->locker_id = g_signal_connect(captain, "locker-opened", G_CALLBACK(on_locker_opened), ui);
	}
	return TRUE;
}

gboolean
lf_ui_harbourmaster_window_open(
	LfUiManager  *ui,
	const gchar  *harbour,
	GError      **error
){
	g_autoptr(LfCaptain) captain = NULL;
	LfHarbour *place;
	LfUiWindows *w;
	CaptainUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbourmaster window is not installed");
		return FALSE;
	}
	captain = (LfCaptain *)g_weak_ref_get(&state->captain);
	if (captain == NULL || !lf_captain_is_enabled(captain, "sea-captain")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Captain's Sea is off (sea.enabled and sea.captain in the options).");
		return FALSE;
	}
	place = harbour != NULL ? lf_captain_resolve_harbour(captain, harbour) : lf_captain_find_post(captain, 90.0);
	if (place == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no harbourmaster here.");
		return FALSE;
	}
	g_free(state->harbour);
	state->harbour = g_strdup(place->id);
	set_note(state, NULL);
	lf_ui_magic_list_select(&state->list, -1);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER) &&
	    !lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbourmaster window is not installed");
		return FALSE;
	}
	refresh(w);
	return TRUE;
}

gboolean
lf_ui_harbourmaster_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
){
	LfUiWindows *w;
	CaptainUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbourmaster window is not open");
		return FALSE;
	}
	if (state->offers == NULL || index >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no line %u", index);
		return FALSE;
	}
	lf_ui_magic_list_select(&state->list, (gint)index);
	return take(w, error);
}

gchar **
lf_ui_harbourmaster_window_get_lines(LfUiManager *ui)
{
	GPtrArray *lines;
	CaptainUi *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER))
		return NULL;
	lines = g_ptr_array_new();
	for (i = 0; i < lf_ui_magic_list_count(&state->list); i++)
		g_ptr_array_add(lines, g_strdup(lf_ui_magic_list_label(&state->list, i)));
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

gboolean
lf_ui_captain_handle_action(
	LfUiManager *ui,
	const gchar *action_name
){
	g_autoptr(LfCaptain) captain = NULL;
	g_autoptr(GError) error = NULL;
	CaptainUi *state;
	gboolean ok;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action_name != NULL, FALSE);

	state = state_of(ui);
	if (state == NULL || strcmp(action_name, "ship-cabin") != 0)
		return FALSE;
	captain = (LfCaptain *)g_weak_ref_get(&state->captain);
	if (captain == NULL) {
		post(state, "There is no sea here.");
		return TRUE;
	}
	ok = lf_captain_get_cabin_ship(captain) != 0 ? lf_captain_leave_cabin(captain, &error) :
	     lf_captain_enter_cabin(captain, &error);
	if (!ok)
		post(state, error->message);
	return TRUE;
}
