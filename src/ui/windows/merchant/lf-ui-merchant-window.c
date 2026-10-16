/*
 * lf-ui-merchant-window.c - the shopkeeper's services and the trade window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/UserInterfaceWindows/DaggerfallMerchantServicePopupWindow.cs
 * (GNRC01I0.IMG: talk, sell, exit), DaggerfallMerchantRepairPopupWindow.cs
 * (REPR01I0.IMG: repair, talk, sell, exit; armorers and weapon smiths)
 * and DaggerfallTradeWindow.cs (the four trade modes, the cost and gold
 * labels, the basket, the confirmation with the shopkeeper's offer, the
 * steal button, items left for repair shown with the shop's goods).
 *
 * The services popup lies over the classic art with invisible buttons;
 * without the art (the modern skin, no ARENA2) the buttons carry their
 * labels.  The trade window is built on the frame model's widgets: the
 * player's items on the left, the shop's goods (or what is given to the
 * shop) on the right, each a scrolling list (lf-ui-magic-private.h's
 * LfUiMagicList); a click moves an item between the lists; the action
 * button asks for confirmation with the price and runs the LfShop call.
 * Every rule is LfShop's (lf-shop.c); a refusal shows its reason.
 *
 * Also here, as presentation of the economy: the economy's
 * "trade-requested" signal (an open shop's shelves) opens the trade
 * window, its "shop-quality" signal (ui.shop-quality = popup) shows the
 * quality text in a message box.  View states: w->merchant_state
 * (MerchantState), w->trade_state (TradeState).  See
 * docs/economy/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

/* --- the services popup --- */

#define SERVICES_ART         "classic:GNRC01I0.IMG"
#define SERVICES_REPAIR_ART  "classic:REPR01I0.IMG"
#define SERVICES_Y           (50.0f)
#define SERVICES_W           (130.0f)
#define SERVICES_H           (42.0f)
#define SERVICES_REPAIR_H    (51.0f)

enum {
	SV_TALK,
	SV_SELL,
	SV_REPAIR,
	SV_EXIT
};

typedef struct {
	GWeakRef  npc;          /* the shopkeeper */
	gint      key;          /* the shop */
	gboolean  repair;       /* the repair variant (armorer, weapon smith) */
} MerchantState;

static void
merchant_state_free(gpointer data)
{
	MerchantState *state;

	state = (MerchantState *)data;
	g_weak_ref_clear(&state->npc);
	g_free(state);
}

/* --- the trade window --- */

#define TRADE_ROWS           (14)
#define TRADE_ROW_H          (9.0f)
#define TRADE_LIST_W         (138.0f)
#define TRADE_LEFT_X         (8.0f)
#define TRADE_RIGHT_X        (166.0f)
#define TRADE_LIST_Y         (28.0f)

enum {
	TR_LOCAL_ROW = 0,
	TR_REMOTE_ROW = 100,
	TR_LOCAL_UP = 200,
	TR_LOCAL_DOWN,
	TR_REMOTE_UP,
	TR_REMOTE_DOWN,
	TR_ACTION,
	TR_STEAL,
	TR_CLEAR,
	TR_EXIT,
	TR_POPUP_YES,
	TR_POPUP_NO
};

/* what the open question confirms */
enum {
	PENDING_NONE = -1,
	PENDING_TRADE = 1,
	PENDING_TAKE_BACK
};

typedef struct {
	LfTradeMode     mode;
	gint            key;
	GPtrArray      *basket;      /* LfItem (ref): chosen items */
	GPtrArray      *local;       /* LfItem (ref): the left list's items */
	GPtrArray      *remote;      /* LfItem (ref): the right list's items */
	LfUiMagicList   local_list;
	LfUiMagicList   remote_list;
	LfUiMagicPopup  popup;
	LfItem         *taking;      /* the repair asked about (ref), NULL none */
	gchar          *note;        /* the last refusal */
} TradeState;

static void
trade_state_free(gpointer data)
{
	TradeState *state;

	state = (TradeState *)data;
	g_clear_pointer(&state->basket, g_ptr_array_unref);
	g_clear_pointer(&state->local, g_ptr_array_unref);
	g_clear_pointer(&state->remote, g_ptr_array_unref);
	lf_ui_magic_list_clear(&state->local_list);
	lf_ui_magic_list_clear(&state->remote_list);
	lf_ui_magic_popup_clear(&state->popup);
	g_clear_object(&state->taking);
	g_free(state->note);
	g_free(state);
}

static TradeState *
trade_state(LfUiWindows *w)
{
	return (TradeState *)w->trade_state;
}

static MerchantState *
merchant_state(LfUiWindows *w)
{
	return (MerchantState *)w->merchant_state;
}

/* ========================================================================= */
/* the trade window                                                          */
/* ========================================================================= */

/* the session's shop of the window, or NULL */
static LfShop *
trade_shop(
	LfSession  *session,
	TradeState *state
){
	LfEconomy *economy;

	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	return economy != NULL ? lf_economy_get_shop(economy, state->key) : NULL;
}

static gboolean
in_basket(
	TradeState *state,
	LfItem     *item
){
	guint i;

	for (i = 0; i < state->basket->len; i++)
		if (g_ptr_array_index(state->basket, i) == item)
			return TRUE;
	return FALSE;
}

/* the label of an item row: the stack, the name, a damaged item's condition */
static gchar *
item_label(LfItem *item)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *count = NULL;
	gint stack;

	name = lf_item_get_name(item);
	stack = lf_item_get_stack_count(item);
	count = stack > 1 ? g_strdup_printf("%d ", stack) : g_strdup("");
	if (lf_item_get_max_condition(item) > 0 &&
	    lf_item_get_condition(item) < lf_item_get_max_condition(item))
		return g_strdup_printf("%s%s (%d%%)", count, name != NULL ? name : "?",
		                       100 * lf_item_get_condition(item) / lf_item_get_max_condition(item));
	return g_strdup_printf("%s%s", count, name != NULL ? name : "?");
}

/* whether the player's item fits the mode's left list (FilterLocalItems) */
static gboolean
local_fits(
	TradeState *state,
	LfShop     *shop,
	LfEntity   *player,
	LfItem     *item
){
	if (lf_equip_table_get_slot(lf_entity_get_equipment(player), item) != LF_EQUIP_SLOT_NONE)
		return FALSE;
	switch (state->mode) {
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
		return shop != NULL && lf_shop_accepts(shop, item);
	case LF_TRADE_MODE_REPAIR:
		return lf_item_get_condition(item) < lf_item_get_max_condition(item);
	case LF_TRADE_MODE_IDENTIFY:
		return !lf_item_is_identified(item);
	case LF_TRADE_MODE_BUY:
	default:
		return FALSE;
	}
}

/*
 * fill_lists:
 * Buy: the shop's goods on the right, the basket on the left.  Sell,
 * repair, identify: the player's fitting items on the left, the basket
 * on the right (repairs in progress at this shop follow the basket).
 */
static void
fill_lists(
	LfUiWindows *w,
	TradeState  *state
){
	g_autoptr(LfSession) session = NULL;
	LfEntity *player;
	LfShop *shop;
	guint i;

	g_ptr_array_set_size(state->local, 0);
	g_ptr_array_set_size(state->remote, 0);
	lf_ui_magic_list_reset(&state->local_list);
	lf_ui_magic_list_reset(&state->remote_list);
	session = lf_ui_windows_get_session(w);
	player = lf_economy_player(session);
	shop = trade_shop(session, state);
	if (player == NULL || shop == NULL)
		return;

	if (state->mode == LF_TRADE_MODE_BUY) {
		LfItemCollection *stock;

		stock = lf_shop_get_stock(shop, session);
		for (i = 0; i < lf_item_collection_get_count(stock); i++) {
			LfItem *item;

			item = lf_item_collection_get_item(stock, i);
			if (!in_basket(state, item))
				g_ptr_array_add(state->remote, g_object_ref(item));
		}
		for (i = 0; i < state->basket->len; i++)
			g_ptr_array_add(state->local, g_object_ref(g_ptr_array_index(state->basket, i)));
	} else {
		LfItemCollection *items;

		items = lf_entity_get_items(player);
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			LfItem *item;

			item = lf_item_collection_get_item(items, i);
			if (!in_basket(state, item) && local_fits(state, shop, player, item))
				g_ptr_array_add(state->local, g_object_ref(item));
		}
		for (i = 0; i < state->basket->len; i++)
			g_ptr_array_add(state->remote, g_object_ref(g_ptr_array_index(state->basket, i)));
		if (state->mode == LF_TRADE_MODE_REPAIR) {
			g_autoptr(GPtrArray) repairs = NULL;

			repairs = lf_shop_get_repairs(shop);
			for (i = 0; i < repairs->len; i++)
				g_ptr_array_add(state->remote, g_object_ref(g_ptr_array_index(repairs, i)));
		}
	}

	/* --- the row labels --- */
	for (i = 0; i < state->local->len; i++) {
		g_autofree gchar *label = NULL;

		label = item_label(LF_ITEM(g_ptr_array_index(state->local, i)));
		lf_ui_magic_list_add(&state->local_list, label, FALSE);
	}
	for (i = 0; i < state->remote->len; i++) {
		g_autofree gchar *label = NULL;
		LfItem *item;
		guint32 due;

		item = LF_ITEM(g_ptr_array_index(state->remote, i));
		due = state->mode == LF_TRADE_MODE_REPAIR ? lf_shop_get_repair_due(shop, item) : 0;
		if (due != 0) {
			g_autofree gchar *name = NULL;
			guint32 now;

			name = lf_item_get_name(item);
			now = lf_economy_now(session);
			if (due <= now)
				label = g_strdup_printf("%s (repaired)", name);
			else
				label = g_strdup_printf("%s (%u h)", name, (due - now + 59) / 60);
		} else {
			label = item_label(item);
		}
		lf_ui_magic_list_add(&state->remote_list, label, due != 0);
	}
}

static const gchar *
mode_title(LfTradeMode mode)
{
	switch (mode) {
	case LF_TRADE_MODE_BUY:
		return "Buy";
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
		return "Sell";
	case LF_TRADE_MODE_REPAIR:
		return "Repair";
	case LF_TRADE_MODE_IDENTIFY:
		return "Identify";
	default:
		return "Trade";
	}
}

/* the price of the basket (the repairs in progress cost nothing more) */
static gint
basket_price(
	LfSession  *session,
	TradeState *state
){
	LfShop *shop;

	shop = trade_shop(session, state);
	if (shop == NULL || state->basket->len == 0)
		return 0;
	return lf_trade_get_total_price(session, state->basket, state->mode,
	                                lf_shop_get_quality(shop), lf_shop_get_guild_faction(shop));
}

static void
trade_refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *gold = NULL;
	g_autofree gchar *cost = NULL;
	g_autofree gchar *title = NULL;
	TradeState *state;
	LfShop *shop;

	state = trade_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);
	fill_lists(w, state);
	lf_ui_magic_list_show(w, &state->local_list);
	lf_ui_magic_list_show(w, &state->remote_list);

	title = g_strdup_printf("%s%s%s", mode_title(state->mode),
	                        shop != NULL && lf_shop_get_building(shop)->name != NULL ? " - " : "",
	                        shop != NULL && lf_shop_get_building(shop)->name != NULL ?
	                        lf_shop_get_building(shop)->name : "");
	lf_ui_win_set_text(w, "TradeWindowTitle", title);
	lf_ui_win_set_text(w, "TradeWindowLocalTitle",
	                   state->mode == LF_TRADE_MODE_BUY ? "Your basket" : "Your items");
	lf_ui_win_set_text(w, "TradeWindowRemoteTitle",
	                   state->mode == LF_TRADE_MODE_BUY ? "The shop's goods" : "For the shop");
	gold = g_strdup_printf("Gold: %d", lf_economy_gold_amount(session));
	cost = g_strdup_printf("Cost: %d", basket_price(session, state));
	lf_ui_win_set_text(w, "TradeWindowGold", gold);
	lf_ui_win_set_text(w, "TradeWindowCost", cost);
	lf_ui_magic_set_button_text(w, "TradeWindowAction", mode_title(state->mode));
	lf_ui_win_set_shown(w, "TradeWindowSteal", state->mode == LF_TRADE_MODE_BUY);
	lf_ui_win_set_text(w, "TradeWindowNote", state->note);
	lf_ui_magic_popup_show(w, &state->popup);
}

static void
set_note(
	TradeState  *state,
	const gchar *text
){
	g_free(state->note);
	state->note = g_strdup(text);
}

/*
 * ShowTradePopup: the shopkeeper's offer from TEXT.RSC (records 260 ..
 * 265 by how the price compares with the cost) with the price, or our
 * own sentence without the data; not enough gold is a message.
 */
static void
ask_trade(
	LfUiWindows *w,
	TradeState  *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfMacroTable) context = NULL;
	g_autofree gchar *offer = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *amount = NULL;
	LfShop *shop;
	gint price;
	gint cost;
	gint offset;
	guint i;

	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);
	if (shop == NULL || state->basket->len == 0) {
		lf_ui_magic_popup_message(&state->popup, "Choose something first.", PENDING_NONE);
		return;
	}
	price = basket_price(session, state);
	if (state->mode != LF_TRADE_MODE_SELL && state->mode != LF_TRADE_MODE_SELL_MAGIC &&
	    lf_economy_gold_amount(session) < price) {
		text = lf_economy_text(session, LF_ECONOMY_TEXT_NOT_ENOUGH_GOLD, NULL);
		lf_ui_magic_popup_message(&state->popup, text != NULL ? text : "You do not have enough gold.",
		                          PENDING_NONE);
		return;
	}

	/* the offer's record: the price against the plain shop cost */
	cost = 0;
	for (i = 0; i < state->basket->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(state->basket, i));
		cost += lf_economy_calculate_cost(session, lf_item_get_value(item), lf_shop_get_quality(shop)) *
		        MAX(lf_item_get_stack_count(item), 1);
	}
	offset = 0;
	if (cost >> 1 <= price)
		offset = cost - (cost >> 2) <= price ? 2 : 1;
	if (state->mode == LF_TRADE_MODE_SELL || state->mode == LF_TRADE_MODE_SELL_MAGIC)
		offset += 3;
	amount = g_strdup_printf("%d", price);
	context = lf_macro_table_new(NULL);
	lf_macro_table_set(context, "%a", amount);
	if (state->mode != LF_TRADE_MODE_IDENTIFY && state->mode != LF_TRADE_MODE_REPAIR)
		offer = lf_economy_text(session, LF_ECONOMY_TEXT_TRADE_OFFER + offset, LF_MACRO_CONTEXT(context));
	if (offer == NULL)
		offer = g_strdup_printf("%s for %d gold?", mode_title(state->mode), price);
	lf_ui_magic_popup_question(&state->popup, offer, "Yes", "No", PENDING_TRADE);
}

/* ConfirmTrade_OnButtonClick: the LfShop call of the mode */
static void
do_trade(
	LfUiWindows *w,
	TradeState  *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfShop *shop;
	gboolean ok;
	guint i;

	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);
	if (session == NULL || shop == NULL)
		return;
	ok = TRUE;
	switch (state->mode) {
	case LF_TRADE_MODE_BUY:
		ok = lf_shop_buy(shop, session, state->basket, &error);
		break;
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
		ok = lf_shop_sell(shop, session, state->basket, &error);
		break;
	case LF_TRADE_MODE_REPAIR:
		for (i = 0; ok && i < state->basket->len; i++)
			ok = lf_shop_repair(shop, session, LF_ITEM(g_ptr_array_index(state->basket, i)), &error);
		break;
	case LF_TRADE_MODE_IDENTIFY:
		for (i = 0; ok && i < state->basket->len; i++)
			ok = lf_shop_identify(shop, session, LF_ITEM(g_ptr_array_index(state->basket, i)), &error);
		break;
	default:
		break;
	}
	if (!ok) {
		lf_ui_magic_popup_message(&state->popup, error->message, PENDING_NONE);
		return;
	}
	g_ptr_array_set_size(state->basket, 0);
	set_note(state, NULL);
}

/* DoSteal: the basket, unpaid */
static void
do_steal(
	LfUiWindows *w,
	TradeState  *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfShop *shop;
	gboolean caught;

	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);
	if (session == NULL || shop == NULL || state->mode != LF_TRADE_MODE_BUY)
		return;
	if (state->basket->len == 0) {
		lf_ui_magic_popup_message(&state->popup, "Choose something first.", PENDING_NONE);
		return;
	}
	if (!lf_shop_steal(shop, session, state->basket, &caught, &error)) {
		lf_ui_magic_popup_message(&state->popup, error->message, PENDING_NONE);
		return;
	}
	g_ptr_array_set_size(state->basket, 0);
	lf_session_post_message(session, caught ? "You are caught stealing!" : "You steal the goods.");
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TRADE);
}

/* a row click: an item changes sides (a repair in progress is taken back) */
static void
row_clicked(
	LfUiWindows *w,
	TradeState  *state,
	gboolean     remote,
	gint         row
){
	g_autoptr(LfSession) session = NULL;
	LfUiMagicList *list;
	GPtrArray *items;
	LfItem *item;
	LfShop *shop;
	gint index;

	list = remote ? &state->remote_list : &state->local_list;
	items = remote ? state->remote : state->local;
	index = lf_ui_magic_list_row_index(list, row);
	if (index < 0 || (guint)index >= items->len)
		return;
	item = LF_ITEM(g_ptr_array_index(items, index));
	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);

	/* --- a repair in progress: take it back --- */
	if (remote && state->mode == LF_TRADE_MODE_REPAIR && shop != NULL &&
	    lf_shop_get_repair_due(shop, item) != 0) {
		g_set_object(&state->taking, item);
		if (lf_shop_get_repair_due(shop, item) <= lf_economy_now(session)) {
			g_autoptr(GError) error = NULL;

			lf_shop_take_back(shop, session, item, &error);
			g_clear_object(&state->taking);
		} else {
			lf_ui_magic_popup_question(&state->popup, "The repair is not finished. Take it back anyway?",
			                           "Yes", "No", PENDING_TAKE_BACK);
		}
		return;
	}

	/* --- the basket --- */
	if (in_basket(state, item))
		g_ptr_array_remove(state->basket, item);
	else
		g_ptr_array_add(state->basket, g_object_ref(item));
}

static void
trade_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	TradeState *state;

	(void)args;
	state = trade_state(w);
	if (state == NULL)
		return;

	/* the popup is modal */
	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == TR_POPUP_YES || id == TR_POPUP_NO) {
			gint pending;

			pending = state->popup.pending;
			lf_ui_magic_popup_close(&state->popup);
			if (id == TR_POPUP_YES && pending == PENDING_TRADE) {
				do_trade(w, state);
			} else if (id == TR_POPUP_YES && pending == PENDING_TAKE_BACK && state->taking != NULL) {
				g_autoptr(LfSession) session = NULL;
				g_autoptr(GError) error = NULL;
				LfShop *shop;

				session = lf_ui_windows_get_session(w);
				shop = trade_shop(session, state);
				if (shop != NULL)
					lf_shop_take_back(shop, session, state->taking, &error);
			}
			g_clear_object(&state->taking);
		}
	} else if (id >= TR_LOCAL_ROW && id < TR_LOCAL_ROW + TRADE_ROWS) {
		row_clicked(w, state, FALSE, id - TR_LOCAL_ROW);
	} else if (id >= TR_REMOTE_ROW && id < TR_REMOTE_ROW + TRADE_ROWS) {
		row_clicked(w, state, TRUE, id - TR_REMOTE_ROW);
	} else {
		switch (id) {
		case TR_LOCAL_UP:
			lf_ui_magic_list_scroll(&state->local_list, -1);
			break;
		case TR_LOCAL_DOWN:
			lf_ui_magic_list_scroll(&state->local_list, 1);
			break;
		case TR_REMOTE_UP:
			lf_ui_magic_list_scroll(&state->remote_list, -1);
			break;
		case TR_REMOTE_DOWN:
			lf_ui_magic_list_scroll(&state->remote_list, 1);
			break;
		case TR_ACTION:
			ask_trade(w, state);
			break;
		case TR_STEAL:
			do_steal(w, state);
			break;
		case TR_CLEAR:
			g_ptr_array_set_size(state->basket, 0);
			break;
		case TR_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TRADE);
			return;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_TRADE))
		trade_refresh(w);
}

static void
trade_on_show(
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
	if (trade_state(w) != NULL)
		trade_refresh(w);
	lf_ui_windows_state_unref(w);
}

/* closing gives the basket back: nothing changed hands */
static void
trade_on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TradeState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = trade_state(w);
	if (state != NULL) {
		g_ptr_array_set_size(state->basket, 0);
		lf_ui_magic_popup_close(&state->popup);
		g_clear_object(&state->taking);
		set_note(state, NULL);
	}
	lf_ui_windows_state_unref(w);
}

/* the economy's shelves: an open shop's goods in the trade window */
static void
on_trade_requested(
	LfEconomy   *economy,
	LfTradeMode  mode,
	gint         key,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;

	(void)economy;
	if (!lf_ui_trade_window_open(LF_UI_MANAGER(user_data), mode, key, &error))
		g_debug("windows: trade: %s", error->message);
}

/* a labelled text button */
static LfUiFrame *
text_button(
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
	LfUiFrame *button;

	button = lf_ui_magic_button(w, parent, name, x, y, width, 10.0f, trade_action, id, error);
	if (button != NULL)
		lf_ui_magic_set_button_text(w, name, text);
	return button;
}

/*
 * lf_ui_trade_window_create:
 * TradeWindow (dimmed) > TradeWindowPanel (320x200) > TradeWindowBackground
 * with the title, the two lists (TradeWindowLocal<n>, TradeWindowRemote<n>
 * and their arrows), the gold and cost labels, the Action, Steal, Clear
 * and Exit buttons, the note line and the popup.
 */
LfUiFrame *
lf_ui_trade_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *background;
	TradeState *state;
	LfEconomy *economy;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TRADE_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_TRADE_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(TradeState, 1);
	state->key = LF_BUILDING_KEY_NONE;
	state->basket = g_ptr_array_new_with_free_func(g_object_unref);
	state->local = g_ptr_array_new_with_free_func(g_object_unref);
	state->remote = g_ptr_array_new_with_free_func(g_object_unref);
	lf_ui_magic_list_init(&state->local_list, "TradeWindowLocal", TRADE_ROWS);
	lf_ui_magic_list_init(&state->remote_list, "TradeWindowRemote", TRADE_ROWS);
	lf_ui_magic_popup_init(&state->popup, "TradeWindow");
	lf_ui_win_set_state(&w->trade_state, &w->trade_state_free, state, trade_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TRADE_WINDOW_NAME, 0.5f, &panel, &local);
	background = NULL;
	if (panel != NULL)
		background = lf_ui_magic_texture(w, panel, "TradeWindowBackground", 0.0f, 0.0f,
		                                 LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, NULL, &local);
	if (background != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(background), 0.12f, 0.1f, 0.08f, 0.95f);

	lf_ui_magic_label(w, background, "TradeWindowTitle", 160.0f, 4.0f, LF_UI_JUSTIFY_CENTER, &local);
	lf_ui_magic_label(w, background, "TradeWindowLocalTitle", TRADE_LEFT_X, 17.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, background, "TradeWindowRemoteTitle", TRADE_RIGHT_X, 17.0f,
	                  LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_list_build(w, background, &state->local_list, TRADE_LEFT_X, TRADE_LIST_Y,
	                       TRADE_LIST_W, TRADE_ROW_H, trade_action, TR_LOCAL_ROW, &local);
	lf_ui_magic_list_build(w, background, &state->remote_list, TRADE_RIGHT_X, TRADE_LIST_Y,
	                       TRADE_LIST_W, TRADE_ROW_H, trade_action, TR_REMOTE_ROW, &local);
	lf_ui_magic_list_build_arrows(w, background, &state->local_list, TRADE_LEFT_X + TRADE_LIST_W,
	                              TRADE_LIST_Y, TRADE_LIST_Y + TRADE_ROW_H * (TRADE_ROWS - 1),
	                              8.0f, TRADE_ROW_H, trade_action, TR_LOCAL_UP, TR_LOCAL_DOWN, &local);
	lf_ui_magic_list_build_arrows(w, background, &state->remote_list, TRADE_RIGHT_X + TRADE_LIST_W,
	                              TRADE_LIST_Y, TRADE_LIST_Y + TRADE_ROW_H * (TRADE_ROWS - 1),
	                              8.0f, TRADE_ROW_H, trade_action, TR_REMOTE_UP, TR_REMOTE_DOWN, &local);

	lf_ui_magic_label(w, background, "TradeWindowGold", TRADE_LEFT_X, 160.0f, LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, background, "TradeWindowCost", TRADE_RIGHT_X, 160.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	text_button(w, background, "TradeWindowAction", "Buy", 8.0f, 176.0f, 60.0f, TR_ACTION, &local);
	text_button(w, background, "TradeWindowSteal", "Steal", 76.0f, 176.0f, 60.0f, TR_STEAL, &local);
	text_button(w, background, "TradeWindowClear", "Clear", 166.0f, 176.0f, 60.0f, TR_CLEAR, &local);
	text_button(w, background, "TradeWindowExit", "Exit", 252.0f, 176.0f, 60.0f, TR_EXIT, &local);
	lf_ui_magic_label(w, background, "TradeWindowNote", 160.0f, 190.0f, LF_UI_JUSTIFY_CENTER, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, trade_action, TR_POPUP_YES, TR_POPUP_NO,
	                        TR_POPUP_NO, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TRADE_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, trade_on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, trade_on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);

	/* the economy's shelves open this window */
	economy = lf_session_get_economy(session);
	if (economy != NULL)
		g_signal_connect_object(economy, "trade-requested", G_CALLBACK(on_trade_requested), ui,
		                        (GConnectFlags)0);
	return root;
}

/*
 * lf_ui_trade_window_open:
 * The shop of @building_key in @mode; a building that does not trade
 * (or buy in the sell modes) is refused.
 */
gboolean
lf_ui_trade_window_open(
	LfUiManager  *ui,
	LfTradeMode   mode,
	gint          building_key,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	TradeState *state;
	LfEconomy *economy;
	LfShop *shop;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? trade_state(w) : NULL;
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_trade_window_open: the window is not installed");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	shop = economy != NULL ? lf_economy_get_shop(economy, building_key) : NULL;
	if (shop == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That building does not trade.");
		return FALSE;
	}
	state->mode = mode;
	state->key = building_key;
	g_ptr_array_set_size(state->basket, 0);
	state->local_list.scroll = 0;
	state->local_list.selected = -1;
	state->remote_list.scroll = 0;
	state->remote_list.selected = -1;
	set_note(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRADE)) {
		trade_refresh(w);
		return TRUE;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TRADE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_trade_window_open: the window is not installed");
		return FALSE;
	}
	trade_refresh(w);
	return TRUE;
}

/* ========================================================================= */
/* the services popup                                                        */
/* ========================================================================= */

/* shows the art of the variant, or the buttons' labels without it */
static void
services_refresh(LfUiWindows *w)
{
	MerchantState *state;
	const gchar *art;
	gboolean classic;
	guint width;
	guint height;

	state = merchant_state(w);
	if (state == NULL)
		return;
	art = state->repair ? SERVICES_REPAIR_ART : SERVICES_ART;
	lf_ui_win_set_source(w, "MerchantServicesWindowArt", art);
	classic = lf_ui_win_image_size(w, art, &width, &height);
	{
		LfUiFrame *frame;

		frame = lf_ui_win_get(w, "MerchantServicesWindowArt", LF_TYPE_UI_TEXTURE);
		if (frame != NULL) {
			lf_ui_frame_set_size(frame, SERVICES_W, state->repair ? SERVICES_REPAIR_H : SERVICES_H);
			if (!classic)
				lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.15f, 0.12f, 0.1f, 0.95f);
		}
	}

	/* DFU's rectangles: Talk/Sell, or Repair/Talk/Sell; Exit at the bottom */
	lf_ui_win_set_shown(w, "MerchantServicesWindowRepair", state->repair);
	{
		LfUiFrame *talk;
		LfUiFrame *sell;
		LfUiFrame *exit_button;

		talk = lf_ui_win_get(w, "MerchantServicesWindowTalk", LF_TYPE_UI_BUTTON);
		sell = lf_ui_win_get(w, "MerchantServicesWindowSell", LF_TYPE_UI_BUTTON);
		exit_button = lf_ui_win_get(w, "MerchantServicesWindowExit", LF_TYPE_UI_BUTTON);
		if (talk != NULL)
			lf_ui_win_place(talk, 5.0f, state->repair ? 14.0f : 5.0f, 120.0f, 7.0f);
		if (sell != NULL)
			lf_ui_win_place(sell, 5.0f, state->repair ? 23.0f : 14.0f, 120.0f, 7.0f);
		if (exit_button != NULL)
			lf_ui_win_place(exit_button, 44.0f, state->repair ? 33.0f : 24.0f, 43.0f, 15.0f);
	}
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowTalk", classic ? NULL : "Talk");
	/* GNRC01I0's second row is blank: DFU writes "Sell" over it (its
	 * serviceLabel); REPR01I0 has the word in its art */
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowSell", classic && state->repair ? NULL : "Sell");
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowRepair", classic ? NULL : "Repair");
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowExit", classic ? NULL : "Exit");
}

static void
services_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	MerchantState *state;
	gboolean ok;

	(void)args;
	state = merchant_state(w);
	if (state == NULL)
		return;
	npc = (LfNpc *)g_weak_ref_get(&state->npc);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES);
	ok = TRUE;
	switch (id) {
	case SV_TALK:
		if (npc != NULL)
			ok = lf_ui_talk_window_open(w->ui, npc, &error);
		break;
	case SV_SELL:
		ok = lf_ui_trade_window_open(w->ui, LF_TRADE_MODE_SELL, state->key, &error);
		break;
	case SV_REPAIR:
		ok = lf_ui_trade_window_open(w->ui, LF_TRADE_MODE_REPAIR, state->key, &error);
		break;
	case SV_EXIT:
	default:
		break;
	}
	session = lf_ui_windows_get_session(w);
	if (!ok && error != NULL && session != NULL &&
	    !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED))
		lf_session_post_message(session, error->message);
}

/* PresentShopQuality's popup: the quality text in a message box */
static void
on_shop_quality(
	LfEconomy *economy,
	gint       key,
	gint       quality,
	gpointer   user_data
){
	g_auto(GStrv) lines = NULL;

	(void)key;
	lines = lf_economy_get_shop_quality_text(economy, quality);
	if (lines != NULL && lines[0] != NULL)
		lf_ui_message_box_show(LF_UI_MANAGER(user_data), (const gchar *const *)lines, NULL, NULL,
		                       NULL, NULL);
}

/*
 * lf_ui_merchant_services_create:
 * MerchantServicesWindow (clear) > MerchantServicesWindowPanel (320x200)
 * > MerchantServicesWindowArt (130x42 or 130x51, 50 down) with the
 * Repair, Talk, Sell and Exit buttons.
 */
LfUiFrame *
lf_ui_merchant_services_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *art;
	MerchantState *state;
	LfEconomy *economy;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_MERCHANT_SERVICES_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_MERCHANT_SERVICES_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(MerchantState, 1);
	g_weak_ref_init(&state->npc, NULL);
	state->key = LF_BUILDING_KEY_NONE;
	lf_ui_win_set_state(&w->merchant_state, &w->merchant_state_free, state, merchant_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MERCHANT_SERVICES_NAME, 0.0f, &panel, &local);
	art = NULL;
	if (panel != NULL)
		art = lf_ui_win_make(w, "Texture", "MerchantServicesWindowArt", panel, &local);
	if (art != NULL) {
		lf_ui_frame_set_point(art, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, SERVICES_Y);
		lf_ui_frame_set_size(art, SERVICES_W, SERVICES_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(art), SERVICES_ART);
		lf_ui_frame_set_mouse_enabled(art, TRUE);
	}
	lf_ui_magic_button(w, art, "MerchantServicesWindowRepair", 5.0f, 5.0f, 120.0f, 7.0f,
	                   services_action, SV_REPAIR, &local);
	lf_ui_magic_button(w, art, "MerchantServicesWindowTalk", 5.0f, 5.0f, 120.0f, 7.0f,
	                   services_action, SV_TALK, &local);
	lf_ui_magic_button(w, art, "MerchantServicesWindowSell", 5.0f, 14.0f, 120.0f, 7.0f,
	                   services_action, SV_SELL, &local);
	lf_ui_magic_button(w, art, "MerchantServicesWindowExit", 44.0f, 24.0f, 43.0f, 15.0f,
	                   services_action, SV_EXIT, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_MERCHANT_SERVICES_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	economy = lf_session_get_economy(session);
	if (economy != NULL)
		g_signal_connect_object(economy, "shop-quality", G_CALLBACK(on_shop_quality), ui,
		                        (GConnectFlags)0);
	services_refresh(w);
	return root;
}

/*
 * lf_ui_merchant_services_open:
 * The shopkeeper's popup; armorers and weapon smiths also repair.
 */
gboolean
lf_ui_merchant_services_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	const LfBuildingInfo *info;
	MerchantState *state;
	LfEconomy *economy;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? merchant_state(w) : NULL;
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_merchant_services_open: the window is not installed");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	g_weak_ref_set(&state->npc, npc);
	state->key = lf_economy_npc_building_key(session, npc);
	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	info = economy != NULL ? lf_economy_lookup_building(economy, state->key) : NULL;
	state->repair = info != NULL &&
	                lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "repair-types",
	                                          (gint)info->building_type);
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_merchant_services_open: the window is not installed");
		return FALSE;
	}
	services_refresh(w);
	return TRUE;
}
