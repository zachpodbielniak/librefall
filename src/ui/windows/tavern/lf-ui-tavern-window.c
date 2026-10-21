/*
 * lf-ui-tavern-window.c - the tavern popup
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/UserInterfaceWindows/DaggerfallTavernWindow.cs (TVRN00I0.IMG,
 * 130x44, 50 down: Room, Talk, Food and drink, Exit; the days prompt,
 * the price question, the menu of eleven dishes).
 *
 * The days prompt is the shared text prompt, the price question and the
 * results the shared message box widget, the menu the shared list
 * picker (lf-ui-magic-private.h).  Every rule is LfEconomy's
 * (lf_economy_rent_room(), lf_economy_buy_food()).  The dish names are
 * plain English words, not game text.  With survival on (M13, U13.7)
 * the menu is the region's of data/tables/tavern-menus.yaml
 * (lf_survival_buy()).  The view state is
 * w->tavern_state (TavernState).  See docs/economy/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#define TAVERN_ART  "classic:TVRN00I0.IMG"
#define TAVERN_Y    (50.0f)
#define TAVERN_W    (130.0f)
#define TAVERN_H    (44.0f)

enum {
	TV_ROOM,
	TV_TALK,
	TV_FOOD,
	TV_EXIT,
	TV_PERFORM,     /* M23: singers, while guilds.bards is on */
	TV_JOIN,
	TV_REQUEST,
	TV_PROMPT_OK,
	TV_PROMPT_CANCEL,
	TV_POPUP_YES,
	TV_POPUP_NO,
	TV_PICK_CANCEL,
	TV_PICK_UP,
	TV_PICK_DOWN,
	TV_PICK_ROW = 100
};

/* the menu (DFU tavernMenu order, tavernFoodAndDrinkPrices) */
static const gchar *const dishes[] = {
	"Ale", "Beer", "Mead", "Wine", "Bread", "Broth", "Cheese", "Fowl", "Gruel", "Pie", "Stew"
};

/* what the popup asks */
enum {
	PENDING_NONE = -1,
	PENDING_RENT = 1
};

typedef struct {
	GWeakRef         npc;
	gint             key;
	gint             days;       /* the nights asked about */
	LfUiMagicPrompt  prompt;
	LfUiMagicPopup   popup;
	LfUiMagicPicker  picker;
	gchar           *menu;       /* M13 (U13.7): the survival menu shown, NULL classic */
} TavernState;

static void
tavern_state_free(gpointer data)
{
	TavernState *state;

	state = (TavernState *)data;
	g_weak_ref_clear(&state->npc);
	lf_ui_magic_prompt_clear(&state->prompt);
	lf_ui_magic_popup_clear(&state->popup);
	lf_ui_magic_picker_clear(&state->picker);
	g_free(state->menu);
	g_free(state);
}

static TavernState *
tavern_state(LfUiWindows *w)
{
	return (TavernState *)w->tavern_state;
}

static LfUiMagicPrompt *
tavern_prompt(LfUiWindows *w)
{
	TavernState *state;

	state = tavern_state(w);
	return state != NULL ? &state->prompt : NULL;
}

static LfEconomy *
session_economy(LfSession *session)
{
	return session != NULL ? lf_session_get_economy(session) : NULL;
}

static gboolean
bards_option(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	gboolean on;

	session = lf_ui_windows_get_session(w);
	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), "guilds-bards", &on, NULL);
	return on;
}

/* Perform, Join and Request stay on the tavern; membership is not required to sing */
static void
bard_action(
	LfUiWindows *w,
	gint         id
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfBards *bards;
	gboolean failed;

	session = lf_ui_windows_get_session(w);
	bards = session != NULL ? lf_bards_get_for_session(session) : NULL;
	if (bards == NULL || session == NULL)
		return;
	failed = FALSE;
	if (id == TV_PERFORM)
		failed = lf_bards_perform(bards, TRUE, 0, &error) == 0 && error != NULL;
	else if (id == TV_JOIN)
		failed = !lf_bards_join(bards, &error) && error != NULL;
	else
		failed = lf_bards_offer_job(bards, &error) == 0 && error != NULL;
	if (failed)
		lf_session_post_message(session, error->message);
}

static void
place_bard_button(
	LfUiFrame *button,
	gfloat     y,
	gboolean   show
){
	if (button == NULL)
		return;
	lf_ui_frame_clear_all_points(button);
	lf_ui_frame_set_point(button, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, y);
	lf_ui_frame_set_size(button, TAVERN_W, 10.0f);
	if (show)
		lf_ui_frame_show(button);
	else
		lf_ui_frame_hide(button);
}

static void
tavern_refresh(LfUiWindows *w)
{
	TavernState *state;
	gboolean classic;
	guint width;
	guint height;

	state = tavern_state(w);
	if (state == NULL)
		return;
	classic = lf_ui_win_image_size(w, TAVERN_ART, &width, &height);
	if (!classic) {
		LfUiFrame *art;

		art = lf_ui_win_get(w, "TavernWindowArt", LF_TYPE_UI_TEXTURE);
		if (art != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(art), 0.15f, 0.12f, 0.1f, 0.95f);
	}
	lf_ui_magic_set_button_text(w, "TavernWindowRoom", classic ? NULL : "Rent a room");
	lf_ui_magic_set_button_text(w, "TavernWindowTalk", classic ? NULL : "Talk");
	lf_ui_magic_set_button_text(w, "TavernWindowFood", classic ? NULL : "Food and drink");
	lf_ui_magic_set_button_text(w, "TavernWindowExit", classic ? NULL : "Exit");
	{
		gboolean singers;
		gfloat y;

		singers = bards_option(w);
		y = TAVERN_Y + TAVERN_H + 4.0f;
		place_bard_button(lf_ui_win_get(w, "TavernWindowPerform", LF_TYPE_UI_BUTTON), y, singers);
		place_bard_button(lf_ui_win_get(w, "TavernWindowJoin", LF_TYPE_UI_BUTTON), y + 12.0f, singers);
		place_bard_button(lf_ui_win_get(w, "TavernWindowRequest", LF_TYPE_UI_BUTTON), y + 24.0f, singers);
	}
	lf_ui_magic_prompt_show(w, &state->prompt);
	lf_ui_magic_picker_show(w, &state->picker);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* RoomButton_OnMouseClick: how many days (more days for a rented room) */
static void
ask_days(
	LfUiWindows *w,
	TavernState *state
){
	g_autoptr(LfSession) session = NULL;
	LfEconomy *economy;

	session = lf_ui_windows_get_session(w);
	economy = session_economy(session);
	lf_ui_magic_prompt_open(w, &state->prompt,
	                        economy != NULL && lf_economy_has_room(economy, state->key) ?
	                        "Stay how many more days?" : "Stay how many days?", "1");
}

/* InputMessageBox_OnGotUserInput: the price question */
static void
days_given(
	LfUiWindows *w,
	TavernState *state
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *question = NULL;
	const gchar *typed;
	LfEconomy *economy;
	gint64 days;
	gint price;

	typed = lf_ui_magic_prompt_text(&state->prompt);
	days = typed != NULL ? g_ascii_strtoll(typed, NULL, 10) : 0;
	lf_ui_magic_prompt_close(w, &state->prompt);
	if (days < 1 || days > 999)
		return;
	session = lf_ui_windows_get_session(w);
	economy = session_economy(session);
	if (economy == NULL)
		return;
	state->days = (gint)days;
	price = lf_economy_get_room_price(economy, state->key, state->days);
	question = g_strdup_printf("A room for %d day%s costs %d gold. Agreed?", state->days,
	                           state->days == 1 ? "" : "s", price);
	lf_ui_magic_popup_question(&state->popup, question, "Yes", "No", PENDING_RENT);
}

static void
rent(
	LfUiWindows *w,
	TavernState *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfEconomy *economy;

	session = lf_ui_windows_get_session(w);
	economy = session_economy(session);
	if (economy == NULL)
		return;
	if (!lf_economy_rent_room(economy, state->key, state->days, &error))
		lf_ui_magic_popup_message(&state->popup, error->message, PENDING_NONE);
	else
		lf_ui_magic_popup_message(&state->popup, "Your room is ready.", PENDING_NONE);
}

/* the session's survival while it runs, else NULL */
static LfSurvival *
session_survival(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfSurvival *survival;

	session = lf_ui_windows_get_session(w);
	survival = session != NULL ? lf_survival_get_for_session(session) : NULL;
	return survival != NULL && lf_survival_is_enabled(survival) ? survival : NULL;
}

/*
 * DoFoodAndDrink: the menu with the prices.  With survival on (M13,
 * U13.7) the region's menu of data/tables/tavern-menus.yaml instead:
 * dishes eaten at the table, provisions for the pack.
 */
static void
open_menu(
	LfUiWindows *w,
	TavernState *state
){
	g_autoptr(GArray) prices = NULL;
	LfSurvival *survival;
	guint i;

	g_clear_pointer(&state->menu, g_free);
	survival = session_survival(w);
	if (survival != NULL) {
		g_auto(GStrv) rows = NULL;

		state->menu = g_strdup(lf_survival_get_local_menu_id(survival));
		rows = lf_survival_get_menu_rows(survival, state->menu);
		lf_ui_magic_picker_open(&state->picker, 1, "Food and drink");
		for (i = 0; rows != NULL && rows[i] != NULL; i++)
			lf_ui_magic_list_add(&state->picker.list, rows[i], FALSE);
		return;
	}
	prices = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "tavern/food-prices");
	lf_ui_magic_picker_open(&state->picker, 1, "Food and drink");
	for (i = 0; i < G_N_ELEMENTS(dishes); i++) {
		g_autofree gchar *label = NULL;

		label = g_strdup_printf("%s (%d)", dishes[i], i < prices->len ? g_array_index(prices, gint, i) : 0);
		lf_ui_magic_list_add(&state->picker.list, label, FALSE);
	}
}

static void
eat(
	LfUiWindows *w,
	TavernState *state,
	guint        dish
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfEconomy *economy;
	LfSurvival *survival;

	session = lf_ui_windows_get_session(w);
	survival = session_survival(w);
	if (state->menu != NULL && survival != NULL) {
		if (!lf_survival_buy(survival, state->menu, dish, NULL, &error))
			lf_ui_magic_popup_message(&state->popup, error->message, PENDING_NONE);
		return;
	}
	economy = session_economy(session);
	if (economy == NULL)
		return;
	if (!lf_economy_buy_food(economy, state->key, dish, &error))
		lf_ui_magic_popup_message(&state->popup, error->message, PENDING_NONE);
}

static void
tavern_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	TavernState *state;

	(void)args;
	state = tavern_state(w);
	if (state == NULL)
		return;
	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == TV_POPUP_YES || id == TV_POPUP_NO) {
			gint pending;

			pending = state->popup.pending;
			lf_ui_magic_popup_close(&state->popup);
			if (id == TV_POPUP_YES && pending == PENDING_RENT)
				rent(w, state);
		}
	} else if (state->prompt.open) {
		if (id == TV_PROMPT_OK)
			days_given(w, state);
		else if (id == TV_PROMPT_CANCEL)
			lf_ui_magic_prompt_close(w, &state->prompt);
	} else if (state->picker.open) {
		if (id >= TV_PICK_ROW && id < TV_PICK_ROW + LF_UI_MAGIC_PICKER_ROWS) {
			gint index;

			index = lf_ui_magic_list_row_index(&state->picker.list, id - TV_PICK_ROW);
			lf_ui_magic_picker_close(&state->picker);
			if (index >= 0)
				eat(w, state, (guint)index);
		} else if (id == TV_PICK_UP) {
			lf_ui_magic_list_scroll(&state->picker.list, -1);
		} else if (id == TV_PICK_DOWN) {
			lf_ui_magic_list_scroll(&state->picker.list, 1);
		} else if (id == TV_PICK_CANCEL) {
			lf_ui_magic_picker_close(&state->picker);
		}
	} else {
		switch (id) {
		case TV_ROOM:
			ask_days(w, state);
			break;
		case TV_FOOD:
			open_menu(w, state);
			break;
		case TV_TALK:
			{
				g_autoptr(LfNpc) npc = NULL;
				g_autoptr(GError) error = NULL;

				npc = (LfNpc *)g_weak_ref_get(&state->npc);
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TAVERN);
				if (npc != NULL && !lf_ui_talk_window_open(w->ui, npc, &error))
					g_debug("tavern: talk: %s", error->message);
			}
			return;
		case TV_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TAVERN);
			return;
		case TV_PERFORM:
		case TV_JOIN:
		case TV_REQUEST:
			bard_action(w, id);
			break;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_TAVERN))
		tavern_refresh(w);
}

static void
tavern_on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TavernState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = tavern_state(w);
	if (state != NULL) {
		lf_ui_magic_prompt_close(w, &state->prompt);
		lf_ui_magic_popup_close(&state->popup);
		lf_ui_magic_picker_close(&state->picker);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * lf_ui_tavern_window_create:
 * TavernWindow (clear) > TavernWindowPanel (320x200) > TavernWindowArt
 * (130x44, 50 down) with TavernWindowRoom, TavernWindowTalk,
 * TavernWindowFood and TavernWindowExit at DFU's rectangles; the
 * prompt, picker and popup.
 */
LfUiFrame *
lf_ui_tavern_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *art;
	TavernState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TAVERN_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_TAVERN_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(TavernState, 1);
	g_weak_ref_init(&state->npc, NULL);
	state->key = LF_BUILDING_KEY_NONE;
	lf_ui_magic_prompt_init(&state->prompt, "TavernWindow", 3);
	lf_ui_magic_popup_init(&state->popup, "TavernWindow");
	lf_ui_magic_picker_init(&state->picker, "TavernWindowMenu");
	lf_ui_win_set_state(&w->tavern_state, &w->tavern_state_free, state, tavern_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TAVERN_WINDOW_NAME, 0.0f, &panel, &local);
	art = NULL;
	if (panel != NULL)
		art = lf_ui_win_make(w, "Texture", "TavernWindowArt", panel, &local);
	if (art != NULL) {
		lf_ui_frame_set_point(art, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TAVERN_Y);
		lf_ui_frame_set_size(art, TAVERN_W, TAVERN_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(art), TAVERN_ART);
		lf_ui_frame_set_mouse_enabled(art, TRUE);
	}
	lf_ui_magic_button(w, art, "TavernWindowRoom", 5.0f, 5.0f, 120.0f, 7.0f, tavern_action, TV_ROOM,
	                   &local);
	lf_ui_magic_button(w, art, "TavernWindowTalk", 5.0f, 14.0f, 120.0f, 7.0f, tavern_action, TV_TALK,
	                   &local);
	lf_ui_magic_button(w, art, "TavernWindowFood", 5.0f, 23.0f, 120.0f, 7.0f, tavern_action, TV_FOOD,
	                   &local);
	lf_ui_magic_button(w, art, "TavernWindowExit", 5.0f, 32.0f, 120.0f, 7.0f, tavern_action, TV_EXIT,
	                   &local);
	/* M23: under the art, on the panel. Hidden until guilds.bards is on. */
	if (panel != NULL && local == NULL) {
		const gchar *names[] = {
			"TavernWindowPerform", "TavernWindowJoin", "TavernWindowRequest"
		};
		const gchar *labels[] = { "Perform", "Join", "Request" };
		gint ids[] = { TV_PERFORM, TV_JOIN, TV_REQUEST };
		guint n;

		for (n = 0; n < G_N_ELEMENTS(names) && local == NULL; n++) {
			LfUiFrame *button;

			button = lf_ui_win_make(w, "Button", names[n], panel, &local);
			if (button == NULL)
				continue;
			lf_ui_button_set_text(LF_UI_BUTTON(button), labels[n]);
			lf_ui_win_on_click(button, w, tavern_action, ids[n]);
			lf_ui_frame_hide(button);
		}
	}
	lf_ui_magic_prompt_build(w, panel, &state->prompt, tavern_prompt, tavern_action, TV_PROMPT_OK,
	                         TV_PROMPT_CANCEL, &local);
	lf_ui_magic_picker_build(w, panel, &state->picker, tavern_action, TV_PICK_ROW, TV_PICK_CANCEL,
	                         TV_PICK_UP, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, tavern_action, TV_POPUP_YES, TV_POPUP_NO,
	                        TV_POPUP_NO, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TAVERN_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, tavern_on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	tavern_refresh(w);
	return root;
}

/*
 * lf_ui_tavern_window_open:
 * The innkeeper's tavern: the person's building, else the one the
 * player stands in.
 */
gboolean
lf_ui_tavern_window_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	TavernState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? tavern_state(w) : NULL;
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_tavern_window_open: the window is not installed");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	g_weak_ref_set(&state->npc, npc);
	state->key = lf_economy_npc_building_key(session, npc);
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TAVERN)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_tavern_window_open: the window is not installed");
		return FALSE;
	}
	tavern_refresh(w);
	return TRUE;
}
