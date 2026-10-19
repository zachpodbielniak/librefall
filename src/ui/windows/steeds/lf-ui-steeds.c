/*
 * lf-ui-steeds.c - the merchant yard's window and the holdings window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/windows.org).  Two plain windows of our
 * own (no classic art): a dark panel, a title, a list of rows (the
 * shared list widget of lf-ui-magic-private.h), a note line and buttons.
 * Every rule is LfSteeds'; the windows only show and forward.  The view
 * state lives on the UI manager (object data "lf-ui-steeds").
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

#define STATE_KEY   "lf-ui-steeds"

/* the panel: 280 x 168 at (20, 16) of the 320 x 200 canvas */
#define BACK_X      (20.0f)
#define BACK_Y      (16.0f)
#define BACK_W      (280.0f)
#define BACK_H      (168.0f)
#define ROW_H       (11.0f)
#define YARD_ROWS   (9)
#define HOLD_ROWS   (8)

enum {
	YD_TAKE,
	YD_EXIT,
	YD_UP,
	YD_DOWN,
	HD_TAB_STEEDS,
	HD_TAB_CARGO,
	HD_RIDE,
	HD_PARK,
	HD_CARAVAN,
	HD_EXIT,
	HD_UP,
	HD_DOWN,
	YD_ROW = 100,
	HD_ROW = 200
};

typedef struct {
	GWeakRef         session;
	LfUiManager     *ui;           /* weak: the manager owns us */
	LfSteedYardKind  yard;
	GPtrArray       *offers;       /* LfSteedOffer *, of the open yard */
	LfUiMagicList    yard_list;
	gchar           *note;
	gboolean         cargo_tab;
	GArray          *hold_ids;     /* guint per Steeds-tab row */
	LfUiMagicList    hold_list;
	gulong           changed_id;
	gulong           yard_id;
	GWeakRef         steeds;
} SteedsUi;

static void
steeds_ui_free(gpointer data)
{
	SteedsUi *state;
	LfSteeds *steeds;

	state = (SteedsUi *)data;
	steeds = (LfSteeds *)g_weak_ref_get(&state->steeds);
	if (steeds != NULL) {
		g_clear_signal_handler(&state->changed_id, steeds);
		g_clear_signal_handler(&state->yard_id, steeds);
		g_object_unref(steeds);
	}
	g_weak_ref_clear(&state->steeds);
	g_weak_ref_clear(&state->session);
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	g_clear_pointer(&state->hold_ids, g_array_unref);
	g_free(state->note);
	lf_ui_magic_list_clear(&state->yard_list);
	lf_ui_magic_list_clear(&state->hold_list);
	g_free(state);
}

static SteedsUi *
state_of(LfUiManager *ui)
{
	return (SteedsUi *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

/* the session's steeds (new reference), or NULL */
static LfSteeds *
steeds_of(SteedsUi *state)
{
	return (LfSteeds *)g_weak_ref_get(&state->steeds);
}

static void
set_note(
	SteedsUi    *state,
	const gchar *text
){
	g_free(state->note);
	state->note = g_strdup(text);
}

static void
post(
	SteedsUi    *state,
	const gchar *text
){
	g_autoptr(LfSession) session = NULL;

	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session != NULL && text != NULL)
		lf_session_post_message(session, text);
}

/* ------------------------------------------------------------------ */
/* The yard window                                                     */
/* ------------------------------------------------------------------ */

static void
yard_refresh(LfUiWindows *w)
{
	g_autoptr(LfSteeds) steeds = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *place = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *gold = NULL;
	SteedsUi *state;
	gint selected;
	guint i;

	state = state_of(w->ui);
	if (state == NULL)
		return;
	steeds = steeds_of(state);
	session = (LfSession *)g_weak_ref_get(&state->session);
	selected = state->yard_list.selected;
	g_clear_pointer(&state->offers, g_ptr_array_unref);
	state->offers = steeds != NULL ? lf_steeds_get_offers(steeds, state->yard) :
	                g_ptr_array_new_with_free_func((GDestroyNotify)lf_steed_offer_unref);
	lf_ui_magic_list_reset(&state->yard_list);
	for (i = 0; i < state->offers->len; i++) {
		LfSteedOffer *offer;

		offer = (LfSteedOffer *)g_ptr_array_index(state->offers, i);
		lf_ui_magic_list_add(&state->yard_list, offer->label, !offer->available);
	}
	lf_ui_magic_list_select(&state->yard_list,
	                        selected < (gint)state->offers->len ? selected : -1);
	lf_ui_magic_list_show(w, &state->yard_list);

	if (session != NULL && lf_session_get_world(session) != NULL &&
	    lf_world_get_location(lf_session_get_world(session)) != NULL)
		place = g_strdup(lf_location_get_name(lf_world_get_location(lf_session_get_world(session))));
	title = g_strdup_printf("%s%s%s", state->yard == LF_STEED_YARD_STABLE ? "Stable" : "Wagon yard",
	                        place != NULL ? " of " : "", place != NULL ? place : "");
	lf_ui_win_set_text(w, "SteedYardWindowTitle", title);
	gold = g_strdup_printf("Gold %d", session != NULL ? lf_economy_gold_amount(session) : 0);
	lf_ui_win_set_text(w, "SteedYardWindowGold", gold);
	lf_ui_win_set_text(w, "SteedYardWindowNote", state->note != NULL ? state->note :
	                   "Choose a line, then Take.");
	lf_ui_magic_set_button_text(w, "SteedYardWindowTake", "Take");
	lf_ui_magic_set_button_text(w, "SteedYardWindowExit", "Exit");
}

/* takes the selected offer; the note says how it went */
static gboolean
yard_take(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(LfSteeds) steeds = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *done = NULL;
	SteedsUi *state;
	LfSteedOffer *offer;

	state = state_of(w->ui);
	steeds = state != NULL ? steeds_of(state) : NULL;
	if (steeds == NULL || state->offers == NULL || state->yard_list.selected < 0 ||
	    (guint)state->yard_list.selected >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no offer is chosen");
		return FALSE;
	}
	offer = lf_steed_offer_ref((LfSteedOffer *)g_ptr_array_index(state->offers,
	                                                              (guint)state->yard_list.selected));
	if (!lf_steeds_take_offer(steeds, offer, &local)) {
		set_note(state, local->message);
		g_propagate_error(error, g_steal_pointer(&local));
		lf_steed_offer_unref(offer);
		yard_refresh(w);
		return FALSE;
	}
	done = g_strdup_printf("Done: %s.", offer->label);
	set_note(state, done);
	lf_steed_offer_unref(offer);
	yard_refresh(w);
	return TRUE;
}

static void
yard_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	SteedsUi *state;

	(void)args;
	state = state_of(w->ui);
	if (state == NULL)
		return;
	if (id >= YD_ROW && id < YD_ROW + YARD_ROWS) {
		lf_ui_magic_list_select(&state->yard_list, lf_ui_magic_list_row_index(&state->yard_list, id - YD_ROW));
		set_note(state, NULL);
	} else if (id == YD_UP || id == YD_DOWN) {
		lf_ui_magic_list_scroll(&state->yard_list, id == YD_UP ? -1 : 1);
	} else if (id == YD_TAKE) {
		(void)yard_take(w, NULL);
		return;
	} else if (id == YD_EXIT) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_STEED_YARD);
		return;
	}
	yard_refresh(w);
}

/* ------------------------------------------------------------------ */
/* The holdings window                                                 */
/* ------------------------------------------------------------------ */

/* "where" of a steed, for a row */
static gchar *
where_text(const LfSteed *steed)
{
	switch (steed->state) {
	case LF_STEED_STATE_RIDDEN:
		return g_strdup("ridden");
	case LF_STEED_STATE_FOLLOWING:
		return g_strdup("following");
	case LF_STEED_STATE_STABLED:
		return g_strdup_printf("stabled in %s", steed->place != NULL ? steed->place : "a town");
	case LF_STEED_STATE_PARKED:
	default:
		return steed->map_x >= 0 ? g_strdup_printf("parked at %d,%d", steed->map_x, steed->map_y) :
		       g_strdup("parked");
	}
}

/* the Steeds tab's rows, the ids beside them */
static void
fill_steeds(
	SteedsUi *state,
	LfSteeds *steeds
){
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	list = lf_steeds_list(steeds);
	for (i = 0; i < list->len; i++) {
		g_autofree gchar *where = NULL;
		g_autofree gchar *line = NULL;
		LfSteed *steed;
		gboolean active;

		steed = (LfSteed *)g_ptr_array_index(list, i);
		where = where_text(steed);
		active = steed->id == lf_steeds_get_active(steeds, steed->kind);
		if (steed->kind == LF_STEED_KIND_HORSE)
			line = g_strdup_printf("%s%s, %s horse, %s", active ? "* " : "", steed->name,
			                       lf_horse_coat_get_name(steed->coat), where);
		else
			line = g_strdup_printf("%s%s, %s", active ? "* " : "", steed->name, where);
		lf_ui_magic_list_add(&state->hold_list, line, steed->state == LF_STEED_STATE_STABLED);
		g_array_append_val(state->hold_ids, steed->id);
	}
	if (list->len == 0)
		lf_ui_magic_list_add(&state->hold_list, "You own no horse or wagon.", TRUE);
}

/* the Cargo tab: each wagon, then what it carries */
static void
fill_cargo(
	SteedsUi *state,
	LfSteeds *steeds
){
	g_autoptr(GPtrArray) list = NULL;
	guint zero;
	guint i;
	guint j;

	zero = 0;
	list = lf_steeds_list(steeds);
	for (i = 0; i < list->len; i++) {
		g_autofree gchar *head = NULL;
		LfItemCollection *cargo;
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(list, i);
		if (steed->kind != LF_STEED_KIND_WAGON)
			continue;
		cargo = lf_steeds_get_cargo(steeds, steed->id);
		head = g_strdup_printf("%s: %.1f of %.0f kg", steed->name,
		                       cargo != NULL ? lf_item_collection_get_weight(cargo) : 0.0,
		                       lf_wagon_size_get_capacity(steed->size));
		lf_ui_magic_list_add(&state->hold_list, head, FALSE);
		g_array_append_val(state->hold_ids, steed->id);
		for (j = 0; cargo != NULL && j < lf_item_collection_get_count(cargo); j++) {
			g_autofree gchar *line = NULL;
			g_autofree gchar *name = NULL;
			LfItem *item;

			item = lf_item_collection_get_item(cargo, j);
			name = lf_item_get_name(item);   /* (transfer full) */
			line = lf_item_get_stack_count(item) > 1 ?
			       g_strdup_printf("   %s x %d", name, lf_item_get_stack_count(item)) :
			       g_strdup_printf("   %s", name);
			lf_ui_magic_list_add(&state->hold_list, line, TRUE);
			g_array_append_val(state->hold_ids, steed->id);
		}
		if (cargo == NULL || lf_item_collection_get_count(cargo) == 0) {
			lf_ui_magic_list_add(&state->hold_list, "   (empty)", TRUE);
			g_array_append_val(state->hold_ids, steed->id);
		}
	}
	if (state->hold_ids->len == 0) {
		lf_ui_magic_list_add(&state->hold_list, "You own no wagon.", TRUE);
		g_array_append_val(state->hold_ids, zero);
	}
}

/* the chosen row's steed, 0 for none */
static guint
chosen_steed(SteedsUi *state)
{
	gint index;

	index = state->hold_list.selected;
	if (index < 0 || (guint)index >= state->hold_ids->len)
		return 0;
	return g_array_index(state->hold_ids, guint, (guint)index);
}

static void
holdings_refresh(LfUiWindows *w)
{
	g_autoptr(LfSteeds) steeds = NULL;
	g_autoptr(LfSteed) steed = NULL;
	g_autofree gchar *detail = NULL;
	SteedsUi *state;
	gint selected;

	state = state_of(w->ui);
	if (state == NULL)
		return;
	steeds = steeds_of(state);
	selected = state->hold_list.selected;
	lf_ui_magic_list_reset(&state->hold_list);
	g_array_set_size(state->hold_ids, 0);
	if (steeds != NULL) {
		if (state->cargo_tab)
			fill_cargo(state, steeds);
		else
			fill_steeds(state, steeds);
	}
	lf_ui_magic_list_select(&state->hold_list,
	                        selected < (gint)lf_ui_magic_list_count(&state->hold_list) ? selected : -1);
	lf_ui_magic_list_show(w, &state->hold_list);

	/* the chosen steed's needs */
	steed = steeds != NULL ? lf_steeds_get(steeds, chosen_steed(state)) : NULL;
	if (steed != NULL && steed->kind == LF_STEED_KIND_HORSE)
		detail = g_strdup_printf("%s: stamina %.0f, hunger %.0f, bond %.0f, pace %.0f%%", steed->name,
		                         steed->stamina, steed->hunger, steed->bond,
		                         lf_steed_get_speed_factor(steed) * 100.0);
	else if (steed != NULL)
		detail = g_strdup_printf("%s: condition %.0f%%, %.0f kg, mending %d gold", steed->name,
		                         steed->condition, lf_wagon_size_get_capacity(steed->size),
		                         lf_wagon_get_repair_cost(steed->size, steed->condition));
	lf_ui_win_set_text(w, "HoldingsWindowTitle", "Holdings");
	lf_ui_win_set_text(w, "HoldingsWindowDetail", detail != NULL ? detail :
	                   state->note != NULL ? state->note : "Choose a horse or wagon.");
	lf_ui_magic_set_button_text(w, "HoldingsWindowTabSteeds", state->cargo_tab ? "Steeds" : "[Steeds]");
	lf_ui_magic_set_button_text(w, "HoldingsWindowTabCargo", state->cargo_tab ? "[Cargo]" : "Cargo");
	lf_ui_magic_set_button_text(w, "HoldingsWindowRide", "Ride");
	lf_ui_magic_set_button_text(w, "HoldingsWindowPark",
	                            steed != NULL && steed->state == LF_STEED_STATE_PARKED ? "Follow" : "Park");
	lf_ui_magic_set_button_text(w, "HoldingsWindowCaravan", "Enter");
	lf_ui_magic_set_button_text(w, "HoldingsWindowExit", "Exit");
}

static void
holdings_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSteeds) steeds = NULL;
	g_autoptr(GError) error = NULL;
	SteedsUi *state;
	guint steed;

	(void)args;
	state = state_of(w->ui);
	if (state == NULL)
		return;
	steeds = steeds_of(state);
	steed = chosen_steed(state);
	if (id >= HD_ROW && id < HD_ROW + HOLD_ROWS) {
		lf_ui_magic_list_select(&state->hold_list, lf_ui_magic_list_row_index(&state->hold_list, id - HD_ROW));
	} else if (id == HD_UP || id == HD_DOWN) {
		lf_ui_magic_list_scroll(&state->hold_list, id == HD_UP ? -1 : 1);
	} else if (id == HD_TAB_STEEDS || id == HD_TAB_CARGO) {
		state->cargo_tab = id == HD_TAB_CARGO;
		lf_ui_magic_list_select(&state->hold_list, -1);
	} else if (id == HD_RIDE && steeds != NULL && steed != 0) {
		if (!lf_steeds_set_active(steeds, steed, &error))
			post(state, error->message);
	} else if (id == HD_PARK && steeds != NULL && steed != 0) {
		g_autoptr(LfSteed) chosen = NULL;

		chosen = lf_steeds_get(steeds, steed);
		if (chosen != NULL && chosen->state == LF_STEED_STATE_PARKED ?
		    !lf_steeds_follow(steeds, steed, &error) : !lf_steeds_park(steeds, steed, &error))
			post(state, error->message);
	} else if (id == HD_CARAVAN && steeds != NULL) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HOLDINGS);
		if (!lf_steeds_enter_caravan(steeds, &error))
			post(state, error->message);
		return;
	} else if (id == HD_EXIT) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HOLDINGS);
		return;
	}
	holdings_refresh(w);
}

/* ------------------------------------------------------------------ */
/* Building                                                            */
/* ------------------------------------------------------------------ */

/* the shared frame of both windows: root, panel, backdrop, title */
static LfUiFrame *
make_window(
	LfUiWindows  *w,
	const gchar  *name,
	LfUiFrame   **out_back,
	GError      **error
){
	g_autofree gchar *back_name = NULL;
	g_autofree gchar *title_name = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;

	panel = NULL;
	root = lf_ui_win_make_root(w, name, 0.4f, &panel, error);
	if (root == NULL || panel == NULL)
		return NULL;
	back_name = g_strdup_printf("%sBack", name);
	back = lf_ui_win_make(w, "Texture", back_name, panel, error);
	if (back == NULL)
		return NULL;
	lf_ui_frame_set_point(back, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, BACK_X, BACK_Y);
	lf_ui_frame_set_size(back, BACK_W, BACK_H);
	lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.16f, 0.12f, 0.08f, 0.95f);
	lf_ui_frame_set_mouse_enabled(back, TRUE);
	title_name = g_strdup_printf("%sTitle", name);
	lf_ui_magic_label(w, back, title_name, 8.0f, 5.0f, LF_UI_JUSTIFY_LEFT, error);
	*out_back = back;
	return root;
}

static void
on_steeds_changed(
	LfSteeds *steeds,
	gpointer  user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)steeds;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS))
		holdings_refresh(w);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD))
		yard_refresh(w);
}

static void
on_yard_activated(
	LfSteeds        *steeds,
	LfSteedYardKind  kind,
	gpointer         user_data
){
	g_autoptr(GError) error = NULL;

	(void)steeds;
	if (!lf_ui_steed_yard_window_open(LF_UI_MANAGER(user_data), kind, &error))
		g_debug("steeds: yard window: %s", error->message);
}

gboolean
lf_ui_steeds_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *yard;
	LfUiFrame *holdings;
	LfUiFrame *back;
	SteedsUi *state;
	LfSteeds *steeds;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (state_of(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_STEED_YARD_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the steeds' windows are installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(SteedsUi, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->steeds, NULL);
	state->ui = ui;
	state->hold_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	lf_ui_magic_list_init(&state->yard_list, "SteedYardWindowRow", YARD_ROWS);
	lf_ui_magic_list_init(&state->hold_list, "HoldingsWindowRow", HOLD_ROWS);
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, steeds_ui_free);

	/* --- the yard --- */
	back = NULL;
	yard = make_window(w, LF_UI_STEED_YARD_WINDOW_NAME, &back, &local);
	if (yard != NULL) {
		lf_ui_magic_label(w, back, "SteedYardWindowGold", BACK_W - 8.0f, 5.0f, LF_UI_JUSTIFY_RIGHT, &local);
		lf_ui_magic_list_build(w, back, &state->yard_list, 8.0f, 20.0f, BACK_W - 30.0f, ROW_H,
		                       yard_action, YD_ROW, &local);
		lf_ui_magic_list_build_arrows(w, back, &state->yard_list, BACK_W - 18.0f, 20.0f,
		                              20.0f + ROW_H * (YARD_ROWS - 1), 12.0f, ROW_H, yard_action,
		                              YD_UP, YD_DOWN, &local);
		lf_ui_magic_label(w, back, "SteedYardWindowNote", 8.0f, 124.0f, LF_UI_JUSTIFY_LEFT, &local);
		lf_ui_magic_button(w, back, "SteedYardWindowTake", 8.0f, 148.0f, 70.0f, 12.0f, yard_action,
		                   YD_TAKE, &local);
		lf_ui_magic_button(w, back, "SteedYardWindowExit", BACK_W - 78.0f, 148.0f, 70.0f, 12.0f,
		                   yard_action, YD_EXIT, &local);
	}

	/* --- the holdings --- */
	back = NULL;
	holdings = local == NULL ? make_window(w, LF_UI_HOLDINGS_WINDOW_NAME, &back, &local) : NULL;
	if (holdings != NULL) {
		lf_ui_magic_button(w, back, "HoldingsWindowTabSteeds", 120.0f, 3.0f, 60.0f, 11.0f,
		                   holdings_action, HD_TAB_STEEDS, &local);
		lf_ui_magic_button(w, back, "HoldingsWindowTabCargo", 190.0f, 3.0f, 60.0f, 11.0f,
		                   holdings_action, HD_TAB_CARGO, &local);
		lf_ui_magic_list_build(w, back, &state->hold_list, 8.0f, 20.0f, BACK_W - 30.0f, ROW_H,
		                       holdings_action, HD_ROW, &local);
		lf_ui_magic_list_build_arrows(w, back, &state->hold_list, BACK_W - 18.0f, 20.0f,
		                              20.0f + ROW_H * (HOLD_ROWS - 1), 12.0f, ROW_H, holdings_action,
		                              HD_UP, HD_DOWN, &local);
		lf_ui_magic_label(w, back, "HoldingsWindowDetail", 8.0f, 116.0f, LF_UI_JUSTIFY_LEFT, &local);
		lf_ui_magic_button(w, back, "HoldingsWindowRide", 8.0f, 148.0f, 60.0f, 12.0f, holdings_action,
		                   HD_RIDE, &local);
		lf_ui_magic_button(w, back, "HoldingsWindowPark", 76.0f, 148.0f, 60.0f, 12.0f, holdings_action,
		                   HD_PARK, &local);
		lf_ui_magic_button(w, back, "HoldingsWindowCaravan", 144.0f, 148.0f, 60.0f, 12.0f,
		                   holdings_action, HD_CARAVAN, &local);
		lf_ui_magic_button(w, back, "HoldingsWindowExit", BACK_W - 68.0f, 148.0f, 60.0f, 12.0f,
		                   holdings_action, HD_EXIT, &local);
	}

	if (local != NULL || yard == NULL || holdings == NULL) {
		LfUiFrame *partial;

		partial = lf_ui_manager_get_frame(ui, LF_UI_STEED_YARD_WINDOW_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		partial = lf_ui_manager_get_frame(ui, LF_UI_HOLDINGS_WINDOW_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		g_object_set_data(G_OBJECT(ui), STATE_KEY, NULL);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the steeds' windows were not built");
		return FALSE;
	}

	/* the steeds drive both */
	steeds = lf_steeds_get_for_session(session);
	if (steeds != NULL) {
		g_weak_ref_set(&state->steeds, steeds);
		state->changed_id = g_signal_connect(steeds, "changed", G_CALLBACK(on_steeds_changed), ui);
		state->yard_id = g_signal_connect(steeds, "yard-activated", G_CALLBACK(on_yard_activated), ui);
	}
	return TRUE;
}

/* steeds.enabled, or a message to the HUD */
static LfSteeds *
require_steeds(
	SteedsUi  *state,
	GError   **error
){
	LfSteeds *steeds;

	steeds = steeds_of(state);
	if (steeds == NULL || !lf_steeds_is_enabled(steeds)) {
		g_clear_object(&steeds);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Steeds are off (steeds.enabled in the options).");
		return NULL;
	}
	return steeds;
}

gboolean
lf_ui_steeds_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_autoptr(LfSteeds) steeds = NULL;
	g_autoptr(GError) error = NULL;
	SteedsUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	state = state_of(ui);
	if (state == NULL || (strcmp(action, "holdings") != 0 && strcmp(action, "call-steed") != 0))
		return FALSE;
	if (strcmp(action, "holdings") == 0) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HOLDINGS);
		else if (!lf_ui_holdings_window_open(ui, FALSE, &error))
			post(state, error->message);
		return TRUE;
	}
	steeds = require_steeds(state, &error);
	if (steeds == NULL) {
		post(state, error->message);
		return TRUE;
	}
	if (lf_steeds_call(steeds) > 0)
		post(state, "You whistle, and your steeds come.");
	else
		post(state, "You whistle, but nothing comes.");
	return TRUE;
}

gboolean
lf_ui_steed_yard_window_open(
	LfUiManager      *ui,
	LfSteedYardKind   kind,
	GError          **error
){
	g_autoptr(LfSteeds) steeds = NULL;
	LfUiWindows *w;
	SteedsUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the yard window is not installed");
		return FALSE;
	}
	steeds = require_steeds(state, error);
	if (steeds == NULL)
		return FALSE;
	state->yard = kind;
	set_note(state, NULL);
	lf_ui_magic_list_select(&state->yard_list, -1);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD) &&
	    !lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_STEED_YARD)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the yard window is not installed");
		return FALSE;
	}
	yard_refresh(w);
	return TRUE;
}

gboolean
lf_ui_steed_yard_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
){
	LfUiWindows *w;
	SteedsUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the yard window is not open");
		return FALSE;
	}
	if (state->offers == NULL || index >= state->offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no offer %u", index);
		return FALSE;
	}
	lf_ui_magic_list_select(&state->yard_list, (gint)index);
	return yard_take(w, error);
}

guint
lf_ui_steed_yard_window_get_offer_count(LfUiManager *ui)
{
	SteedsUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = state_of(ui);
	if (state == NULL || state->offers == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD))
		return 0;
	return state->offers->len;
}

gboolean
lf_ui_holdings_window_open(
	LfUiManager  *ui,
	gboolean      cargo,
	GError      **error
){
	g_autoptr(LfSteeds) steeds = NULL;
	LfUiWindows *w;
	SteedsUi *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = state_of(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the holdings window is not installed");
		return FALSE;
	}
	steeds = require_steeds(state, error);
	if (steeds == NULL)
		return FALSE;
	state->cargo_tab = cargo;
	set_note(state, NULL);
	lf_ui_magic_list_select(&state->hold_list, -1);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS) &&
	    !lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HOLDINGS)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the holdings window is not installed");
		return FALSE;
	}
	/* the first steed is chosen, so its needs show at once */
	holdings_refresh(w);
	if (lf_ui_magic_list_count(&state->hold_list) > 0 && chosen_steed(state) == 0) {
		lf_ui_magic_list_select(&state->hold_list, 0);
		holdings_refresh(w);
	}
	return TRUE;
}

gchar **
lf_ui_holdings_window_get_lines(LfUiManager *ui)
{
	GPtrArray *lines;
	SteedsUi *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS))
		return NULL;
	lines = g_ptr_array_new();
	for (i = 0; i < lf_ui_magic_list_count(&state->hold_list); i++)
		g_ptr_array_add(lines, g_strdup(lf_ui_magic_list_label(&state->hold_list, i)));
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}
