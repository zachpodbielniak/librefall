/*
 * lf-ui-sea.c - the harbour window: a shipyard's and a crew hall's offers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/harbours.org).  A plain window of our own (no
 * classic art), built like the steeds' yard window: a dark panel, a
 * title, the offers in the shared list widget, a note line, Take and
 * Exit.  Every rule is LfSea's; the window shows and forwards.  The view
 * state lives on the UI manager (object data "lf-ui-sea").
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

#define STATE_KEY   "lf-ui-sea"

#define BACK_X      (20.0f)
#define BACK_Y      (16.0f)
#define BACK_W      (280.0f)
#define BACK_H      (168.0f)
#define ROW_H       (11.0f)
#define ROWS        (9)

enum {
	HB_TAKE,
	HB_EXIT,
	HB_UP,
	HB_DOWN,
	HB_ROW = 100
};

typedef struct {
	GWeakRef      session;
	GWeakRef      sea;
	LfUiManager  *ui;           /* weak: the manager owns us */
	gchar        *harbour;      /* the open window's harbour id */
	LfSeaService  service;
	GPtrArray    *offers;       /* LfSeaOffer * */
	LfUiMagicList list;
	gchar        *note;
	gulong        changed_id;
	gulong        service_id;
} SeaUi;

static void
sea_ui_free(gpointer data)
{
	SeaUi *state;
	LfSea *sea;

	state = (SeaUi *)data;
	sea = (LfSea *)g_weak_ref_get(&state->sea);
	if (sea != NULL) {
		g_clear_signal_handler(&state->changed_id, sea);
		g_clear_signal_handler(&state->service_id, sea);
		g_object_unref(sea);
	}
	g_weak_ref_clear(&state->sea);
	g_weak_ref_clear(&state->session);
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	g_free(state->harbour);
	g_free(state->note);
	lf_ui_magic_list_clear(&state->list);
	g_free(state);
}

static SeaUi *
state_of(LfUiManager *ui)
{
	return (SeaUi *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

static void
set_note(
	SeaUi       *state,
	const gchar *text
){
	g_free(state->note);
	state->note = g_strdup(text);
}

static void
post(
	SeaUi       *state,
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
	g_autoptr(LfSea) sea = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *gold = NULL;
	LfHarbour *harbour;
	SeaUi *state;
	gint selected;
	guint i;

	state = state_of(w->ui);
	if (state == NULL)
		return;
	sea = (LfSea *)g_weak_ref_get(&state->sea);
	session = (LfSession *)g_weak_ref_get(&state->session);
	selected = state->list.selected;
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	state->offers = sea != NULL ? lf_sea_get_offers(sea, state->harbour, state->service) :
	                g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_offer_unref);
	lf_ui_magic_list_reset(&state->list);
	for (i = 0; i < state->offers->len; i++) {
		LfSeaOffer *offer;

		offer = (LfSeaOffer *)g_ptr_array_index(state->offers, i);
		lf_ui_magic_list_add(&state->list, offer->label, !offer->available);
	}
	if (state->offers->len == 0)
		lf_ui_magic_list_add(&state->list, state->service == LF_SEA_SERVICE_CREW_HALL ?
		                     "None of your ships lies here." : "Nothing is offered here.", TRUE);
	lf_ui_magic_list_select(&state->list, selected < (gint)state->offers->len ? selected : -1);
	lf_ui_magic_list_show(w, &state->list);

	harbour = sea != NULL && state->harbour != NULL ? lf_sea_find_harbour(sea, state->harbour) : NULL;
	title = g_strdup_printf("%s%s%s", state->service == LF_SEA_SERVICE_SHIPYARD ? "Shipyard" : "Crew hall",
	                        harbour != NULL ? " of " : "", harbour != NULL ? harbour->name : "");
	lf_ui_win_set_text(w, "HarbourWindowTitle", title);
	gold = g_strdup_printf("Gold %d", session != NULL && lf_session_get_player(session) != NULL ?
	                       lf_economy_gold_amount(session) : 0);
	lf_ui_win_set_text(w, "HarbourWindowGold", gold);
	lf_ui_win_set_text(w, "HarbourWindowNote", state->note != NULL ? state->note : "Choose a line, then Take.");
	lf_ui_magic_set_button_text(w, "HarbourWindowTake", "Take");
	lf_ui_magic_set_button_text(w, "HarbourWindowExit", "Exit");
}

static gboolean
take(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(LfSea) sea = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *done = NULL;
	g_autofree gchar *label = NULL;
	SeaUi *state;

	state = state_of(w->ui);
	sea = state != NULL ? (LfSea *)g_weak_ref_get(&state->sea) : NULL;
	if (sea == NULL || state->offers == NULL || state->list.selected < 0 ||
	    (guint)state->list.selected >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no offer is chosen");
		return FALSE;
	}
	label = g_strdup(((LfSeaOffer *)g_ptr_array_index(state->offers, (guint)state->list.selected))->label);
	if (!lf_sea_take_offer(sea, state->harbour, state->service, (guint)state->list.selected, &local)) {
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
	SeaUi *state;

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
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HARBOUR);
		return;
	}
	refresh(w);
}

static void
on_sea_changed(
	LfSea    *sea,
	gpointer  user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)sea;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR))
		refresh(w);
}

static void
on_service_activated(
	LfSea        *sea,
	LfSeaService  service,
	const gchar  *harbour,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;

	(void)sea;
	if (!lf_ui_harbour_window_open(LF_UI_MANAGER(user_data), harbour, service, &error))
		g_debug("sea: harbour window: %s", error->message);
}

gboolean
lf_ui_sea_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	SeaUi *state;
	LfSea *sea;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (state_of(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_HARBOUR_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the harbour window is installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(SeaUi, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->sea, NULL);
	state->ui = ui;
	lf_ui_magic_list_init(&state->list, "HarbourWindowRow", ROWS);
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, sea_ui_free);

	/* --- root, panel, backdrop, title, then the parts --- */
	panel = NULL;
	back = NULL;
	root = lf_ui_win_make_root(w, LF_UI_HARBOUR_WINDOW_NAME, 0.4f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", "HarbourWindowBack", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_point(back, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, BACK_X, BACK_Y);
			lf_ui_frame_set_size(back, BACK_W, BACK_H);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.08f, 0.12f, 0.18f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, TRUE);
			lf_ui_magic_label(w, back, "HarbourWindowTitle", 8.0f, 5.0f, LF_UI_JUSTIFY_LEFT, &local);
			lf_ui_magic_label(w, back, "HarbourWindowGold", BACK_W - 8.0f, 5.0f, LF_UI_JUSTIFY_RIGHT, &local);
			lf_ui_magic_list_build(w, back, &state->list, 8.0f, 20.0f, BACK_W - 30.0f, ROW_H, action, HB_ROW,
			                       &local);
			lf_ui_magic_list_build_arrows(w, back, &state->list, BACK_W - 18.0f, 20.0f,
			                              20.0f + ROW_H * (ROWS - 1), 12.0f, ROW_H, action, HB_UP, HB_DOWN,
			                              &local);
			lf_ui_magic_label(w, back, "HarbourWindowNote", 8.0f, 124.0f, LF_UI_JUSTIFY_LEFT, &local);
			lf_ui_magic_button(w, back, "HarbourWindowTake", 8.0f, 148.0f, 70.0f, 12.0f, action, HB_TAKE,
			                   &local);
			lf_ui_magic_button(w, back, "HarbourWindowExit", BACK_W - 78.0f, 148.0f, 70.0f, 12.0f, action,
			                   HB_EXIT, &local);
		}
	}
	if (local != NULL || root == NULL || back == NULL) {
		LfUiFrame *partial;

		partial = lf_ui_manager_get_frame(ui, LF_UI_HARBOUR_WINDOW_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		g_object_set_data(G_OBJECT(ui), STATE_KEY, NULL);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the harbour window was not built");
		return FALSE;
	}

	/* --- the sea drives it --- */
	sea = lf_sea_get_for_session(session);
	if (sea != NULL) {
		g_weak_ref_set(&state->sea, sea);
		state->changed_id = g_signal_connect(sea, "changed", G_CALLBACK(on_sea_changed), ui);
		state->service_id = g_signal_connect(sea, "service-activated", G_CALLBACK(on_service_activated), ui);
	}
	return TRUE;
}

/* sea.enabled, or an error for the HUD */
static LfSea *
require_sea(
	SeaUi   *state,
	GError **error
){
	LfSea *sea;

	sea = (LfSea *)g_weak_ref_get(&state->sea);
	if (sea == NULL || !lf_sea_is_enabled(sea)) {
		g_clear_object(&sea);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Sailing is off (sea.enabled in the options).");
		return NULL;
	}
	return sea;
}

gboolean
lf_ui_harbour_window_open(
	LfUiManager   *ui,
	const gchar   *harbour,
	LfSeaService   service,
	GError       **error
){
	g_autoptr(LfSea) sea = NULL;
	LfHarbour *place;
	LfUiWindows *w;
	SeaUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbour window is not installed");
		return FALSE;
	}
	sea = require_sea(state, error);
	if (sea == NULL)
		return FALSE;
	place = NULL;
	if (harbour != NULL)
		place = lf_sea_find_harbour(sea, harbour);
	else
		(void)lf_sea_find_place(sea, 90.0, &place, NULL, NULL);
	if (place == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no harbour here.");
		return FALSE;
	}
	g_free(state->harbour);
	state->harbour = g_strdup(place->id);
	state->service = service;
	set_note(state, NULL);
	lf_ui_magic_list_select(&state->list, -1);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR) && !lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HARBOUR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbour window is not installed");
		return FALSE;
	}
	refresh(w);
	return TRUE;
}

gboolean
lf_ui_harbour_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
){
	LfUiWindows *w;
	SeaUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the harbour window is not open");
		return FALSE;
	}
	if (state->offers == NULL || index >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no offer %u", index);
		return FALSE;
	}
	lf_ui_magic_list_select(&state->list, (gint)index);
	return take(w, error);
}

gchar **
lf_ui_harbour_window_get_lines(LfUiManager *ui)
{
	GPtrArray *lines;
	SeaUi *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR))
		return NULL;
	lines = g_ptr_array_new();
	for (i = 0; i < lf_ui_magic_list_count(&state->list); i++)
		g_ptr_array_add(lines, g_strdup(lf_ui_magic_list_label(&state->list, i)));
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

gboolean
lf_ui_sea_handle_action(
	LfUiManager *ui,
	const gchar *action_name
){
	g_autoptr(LfSea) sea = NULL;
	g_autoptr(GError) error = NULL;
	SeaUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action_name != NULL, FALSE);

	state = state_of(ui);
	if (state == NULL || !g_str_has_prefix(action_name, "ship-") ||
	    (strcmp(action_name, "ship-helm") != 0 && strcmp(action_name, "ship-anchor") != 0 &&
	     strcmp(action_name, "ship-sail-raise") != 0 && strcmp(action_name, "ship-sail-lower") != 0))
		return FALSE;
	sea = require_sea(state, &error);
	if (sea == NULL) {
		post(state, error->message);
		return TRUE;
	}
	if (strcmp(action_name, "ship-helm") == 0) {
		gboolean ok;

		ok = lf_sea_get_helm_ship(sea) != 0 ? lf_sea_leave_helm(sea, &error) : lf_sea_board(sea, 0, &error);
		if (!ok)
			post(state, error->message);
		return TRUE;
	}
	if (lf_sea_get_helm_ship(sea) == 0) {
		post(state, "You are not at a helm.");
		return TRUE;
	}
	if (strcmp(action_name, "ship-anchor") == 0) {
		(void)lf_sea_set_anchor(sea, !lf_sea_get_anchor(sea));
	} else {
		LfShip *ship;

		ship = lf_sea_find_ship(sea, lf_sea_get_helm_ship(sea));
		if (ship == NULL || !lf_sea_set_sail(sea, ship->sail + (strcmp(action_name, "ship-sail-raise") == 0 ?
		                                                        0.25 : -0.25)))
			post(state, "She has no sails.");
	}
	return TRUE;
}
