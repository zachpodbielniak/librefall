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
 * labels.  The trade window is DFU's: DaggerfallTradeWindow derives from
 * DaggerfallInventoryWindow, so it lies over INVE00I0.IMG with the paper
 * doll, the accessories, the tabs and the two four-row item lists of
 * icons (ItemListScroller), the cost panel SHOP00I0.IMG over the doll's
 * top, and the mode's action buttons (INVE08I0 buy, INVE10I0 sell,
 * INVE12I0 repair, INVE14I0 identify: wagon, info, select, steal, the
 * mode's action, clear) beside the lists.  Select mode moves an item
 * between the lists, info mode shows it; the action button asks for
 * confirmation with the price and runs the LfShop call.  Every rule is
 * LfShop's (lf-shop.c); a refusal shows its reason.  Without the art
 * the same frames carry labels (the item rows their item names).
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
#include "ui/windows/gear/lf-ui-gear-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

/* --- the services popup --- */

#define SERVICES_ART         "classic:GNRC01I0.IMG"
#define SERVICES_REPAIR_ART  "classic:REPR01I0.IMG"

/* the yellow of the words painted into GNRC01I0 ("TALK") */
#define ART_LABEL_R (212.0f / 255.0f)
#define ART_LABEL_G (203.0f / 255.0f)
#define ART_LABEL_B (0.0f)
#define SERVICES_Y           (50.0f)
#define SERVICES_W           (130.0f)
#define SERVICES_H           (42.0f)
#define SERVICES_REPAIR_H    (51.0f)

enum {
	SV_TALK,
	SV_SELL,
	SV_REPAIR,
	SV_EXIT,
	SV_TRANSMOG,    /* M21 (U21.2): armourers, weapon smiths and tailors */
	SV_PRESS_PASS,  /* M23: the Daggerfall printer, on a bookseller */
	SV_NEXT_SHEET,
	SV_SIDE_NOTE,
	SV_ISSUE
};

typedef struct {
	GWeakRef  npc;          /* the shopkeeper */
	gint      key;          /* the shop */
	gboolean  repair;       /* the repair variant (armorer, weapon smith) */
	gboolean  transmog;     /* M21: this counter changes how things look */
	gboolean  printer;      /* M23: a bookseller while quests.courier is on */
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

/* DaggerfallInventoryWindow / DaggerfallTradeWindow art */
#define TRADE_BASE_ART       "INVE00I0.IMG"   /* the inventory layout */
#define TRADE_SELECTED_ART   "INVE01I0.IMG"   /* selected tab, info mode */
#define TRADE_BUY_ART        "INVE08I0.IMG"   /* the action buttons by mode */
#define TRADE_SELL_ART       "INVE10I0.IMG"
#define TRADE_SELL_GOLD_ART  "INVE11I0.IMG"   /* select mode, selected */
#define TRADE_REPAIR_ART     "INVE12I0.IMG"
#define TRADE_IDENTIFY_ART   "INVE14I0.IMG"
#define TRADE_COST_ART       "SHOP00I0.IMG"   /* the cost and gold panel */
#define TRADE_ARROWS_MORE    "INVE06I0.IMG"   /* green: more items that way */
#define TRADE_ARROWS_NONE    "INVE07I0.IMG"   /* red: nothing more */
#define TRADE_CONTAINER_CIF  "INVE16I0.CIF"

/* InventoryContainerImages records of INVE16I0.CIF */
#define TRADE_ICON_SHELVES   (4)
#define TRADE_ICON_MERCHANT  (6)
#define TRADE_ICON_ANVIL     (7)
#define TRADE_ICON_MAGIC     (8)
#define TRADE_ICON_BACKPACK  (9)

/* MiscItems.Spellbook: listed with the magic items */
#define TRADE_TEMPLATE_SPELLBOOK (132)

/* ItemListScroller, four item mode */
#define TRADE_LIST_W         (59.0f)
#define TRADE_LIST_H         (152.0f)
#define TRADE_ITEM_W         (50.0f)
#define TRADE_ITEM_H         (38.0f)
#define TRADE_ARROW_W        (9.0f)
#define TRADE_ARROW_H        (16.0f)
#define TRADE_ITEM_MARGIN    (1.0f)

/* the action button panel (actionButtonsPanelRect) */
#define TRADE_ACTIONS_X      (222.0f)
#define TRADE_ACTIONS_Y      (10.0f)
#define TRADE_ACTIONS_W      (39.0f)
#define TRADE_ACTIONS_H      (190.0f)

enum {
	TR_LOCAL_ROW = 0,       /* .. + LF_UI_WIN_LIST_SLOTS - 1 */
	TR_REMOTE_ROW = 100,    /* .. + LF_UI_WIN_LIST_SLOTS - 1 */
	TR_TAB = 300,           /* .. + LF_UI_WIN_TAB_COUNT - 1 */
	TR_LOCAL_UP = 200,
	TR_LOCAL_DOWN,
	TR_REMOTE_UP,
	TR_REMOTE_DOWN,
	TR_ACTION,
	TR_STEAL,
	TR_CLEAR,
	TR_EXIT,
	TR_WAGON,
	TR_INFO,
	TR_SELECT,
	TR_POPUP_YES,
	TR_POPUP_NO,
	TR_JUNK           /* M11: the junk filter fills the basket */
};

/* what the open question confirms */
enum {
	PENDING_NONE = -1,
	PENDING_TRADE = 1,
	PENDING_TAKE_BACK
};

typedef struct {
	const gchar *name;
	gfloat       x;
	gfloat       y;
	gfloat       w;
	gfloat       h;
	const gchar *label;     /* the button's text without the art */
} TradeRect;

/* the tabs (DaggerfallInventoryWindow rects), in LfUiWinTab order */
static const TradeRect trade_tabs[LF_UI_WIN_TAB_COUNT] = {
	{ "TradeWindowTabWeaponsArmor", 0.0f, 0.0f, 92.0f, 10.0f, "Weapons & Armor" },
	{ "TradeWindowTabMagicItems", 93.0f, 0.0f, 69.0f, 10.0f, "Magic Items" },
	{ "TradeWindowTabClothingMisc", 163.0f, 0.0f, 91.0f, 10.0f, "Clothing & Misc" },
	{ "TradeWindowTabIngredients", 255.0f, 0.0f, 65.0f, 10.0f, "Ingredients" }
};

/* DaggerfallTradeWindow's action buttons, inside the action panel */
static const TradeRect trade_wagon = { "TradeWindowWagon", 4.0f, 4.0f, 31.0f, 14.0f, "Wagon" };
static const TradeRect trade_info = { "TradeWindowInfo", 4.0f, 26.0f, 31.0f, 14.0f, "Info" };
static const TradeRect trade_select = { "TradeWindowSelect", 4.0f, 48.0f, 31.0f, 14.0f, "Select" };
static const TradeRect trade_steal = { "TradeWindowSteal", 4.0f, 102.0f, 31.0f, 14.0f, "Steal" };
/* M11: selling, with loot.tiers: every junk item into the basket */
static const TradeRect trade_junk = { "TradeWindowJunk", 4.0f, 80.0f, 31.0f, 14.0f, "Junk" };
static const TradeRect trade_mode_action = { "TradeWindowAction", 4.0f, 124.0f, 31.0f, 14.0f, NULL };
static const TradeRect trade_clear = { "TradeWindowClear", 4.0f, 146.0f, 31.0f, 14.0f, "Clear" };

/* on the window */
static const TradeRect trade_exit = { "TradeWindowExit", 222.0f, 178.0f, 39.0f, 22.0f, "Exit" };
static const TradeRect trade_cost_panel = { "TradeWindowCostPanel", 49.0f, 13.0f, 111.0f, 9.0f, NULL };
static const TradeRect trade_local_icon = { "TradeWindowLocalTarget", 165.0f, 12.0f, 55.0f, 34.0f, NULL };
static const TradeRect trade_remote_icon = { "TradeWindowRemoteTarget", 263.0f, 12.0f, 55.0f, 34.0f, NULL };
static const TradeRect trade_local_list = { "TradeWindowLocalList", 163.0f, 48.0f, TRADE_LIST_W, TRADE_LIST_H, NULL };
static const TradeRect trade_remote_list = { "TradeWindowRemoteList", 261.0f, 48.0f, TRADE_LIST_W, TRADE_LIST_H, NULL };

/* the cost panel's level above the window panel: above the paper
 * doll's layers, under the popup (LF_UI_MAGIC_LEVEL_POPUP) */
#define TRADE_COST_LEVEL     (10)

/* the paper doll (PaperDoll's rectangle) */
#define TRADE_DOLL_X         (49.0f)
#define TRADE_DOLL_Y         (13.0f)
#define TRADE_DOLL_W         (110.0f)
#define TRADE_DOLL_H         (184.0f)

typedef struct {
	LfTradeMode     mode;
	gint            key;
	LfUiWinTab      tab;         /* the local list's tab */
	gboolean        info_mode;   /* Info selected (else Select) */
	guint           local_scroll;
	guint           remote_scroll;
	GPtrArray      *basket;      /* LfItem (ref): chosen items */
	GPtrArray      *local;       /* LfItem (ref): the left list's items */
	GPtrArray      *remote;      /* LfItem (ref): the right list's items */
	LfUiMagicPopup  popup;
	LfItem         *taking;      /* the repair asked about (ref), NULL none */
} TradeState;

static void
trade_state_free(gpointer data)
{
	TradeState *state;

	state = (TradeState *)data;
	g_clear_pointer(&state->basket, g_ptr_array_unref);
	g_clear_pointer(&state->local, g_ptr_array_unref);
	g_clear_pointer(&state->remote, g_ptr_array_unref);
	lf_ui_magic_popup_clear(&state->popup);
	g_clear_object(&state->taking);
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

/* whether the classic art is there (else the buttons carry labels) */
static gboolean
trade_classic(LfUiWindows *w)
{
	guint width;
	guint height;

	return lf_ui_win_image_size(w, "classic:" TRADE_BASE_ART, &width, &height);
}

/* "classic:FILE#x,y,w,h": a cutout of an art at a rect */
static gchar *
trade_cutout(
	const gchar     *file,
	const TradeRect *rect,
	gfloat           dx,
	gfloat           dy
){
	return g_strdup_printf("classic:%s#%d,%d,%d,%d", file, (gint)(rect->x + dx), (gint)(rect->y + dy),
	                       (gint)rect->w, (gint)rect->h);
}

/*
 * select_junk:
 * M11 (U11.1): the junk filter.  Every junk item of the player's
 * (poor tier or marked, not locked, cursed or worn) that the shop buys
 * goes into the basket; Sell sells them at once.
 */
static void select_junk(LfUiWindows *w, TradeState *state);
static gint service_price(LfItem *item);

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

/* the label of an item without the art: the stack, the name, a damaged
 * item's condition */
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

/* the info popup's text (DFU's item info: name, weight, condition, value) */
static gchar *
item_info(LfItem *item)
{
	g_autofree gchar *name = NULL;
	GString *text;

	name = lf_item_get_name(item);
	text = g_string_new(name != NULL ? name : "?");
	g_string_append_printf(text, "\nWeight: %.2f kg", lf_item_get_weight(item));
	if (lf_item_get_max_condition(item) > 0)
		g_string_append_printf(text, "\nCondition: %d / %d", lf_item_get_condition(item),
		                       lf_item_get_max_condition(item));
	g_string_append_printf(text, "\nValue: %d", lf_item_get_value(item));
	return g_string_free(text, FALSE);
}

/*
 * item_tab:
 * DaggerfallInventoryWindow.AddLocalItem's tab of an item: enchanted
 * items and the spellbook are magic items, then weapons and armor,
 * ingredients, and everything else.
 */
static LfUiWinTab
item_tab(LfItem *item)
{
	LfItemGroup group;

	group = lf_item_get_group(item);
	if (lf_item_is_enchanted(item) || lf_item_get_template_index(item) == TRADE_TEMPLATE_SPELLBOOK)
		return LF_UI_WIN_TAB_MAGIC;
	if (group == LF_ITEM_GROUP_WEAPONS || group == LF_ITEM_GROUP_ARMOR)
		return LF_UI_WIN_TAB_WEAPONS_ARMOR;
	if (lf_ui_magic_item_is_ingredient(item))
		return LF_UI_WIN_TAB_INGREDIENTS;
	return LF_UI_WIN_TAB_CLOTHING_MISC;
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
 * The left list shows the selected tab's items (AddLocalItem); the
 * right list shows everything (FilterRemoteItems).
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
		for (i = 0; i < state->basket->len; i++) {
			LfItem *item;

			item = LF_ITEM(g_ptr_array_index(state->basket, i));
			if (item_tab(item) == state->tab)
				g_ptr_array_add(state->local, g_object_ref(item));
		}
		return;
	}

	{
		LfItemCollection *items;

		items = lf_entity_get_items(player);
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			LfItem *item;

			item = lf_item_collection_get_item(items, i);
			if (!in_basket(state, item) && item_tab(item) == state->tab &&
			    local_fits(state, shop, player, item))
				g_ptr_array_add(state->local, g_object_ref(item));
		}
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

/* LoadTextures: the action buttons' art of the mode */
static const gchar *
mode_art(LfTradeMode mode)
{
	switch (mode) {
	case LF_TRADE_MODE_BUY:
		return TRADE_BUY_ART;
	case LF_TRADE_MODE_REPAIR:
		return TRADE_REPAIR_ART;
	case LF_TRADE_MODE_IDENTIFY:
		return TRADE_IDENTIFY_ART;
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
	default:
		return TRADE_SELL_ART;
	}
}

/* UpdateRemoteTargetIcon: shelves, the merchant, the anvil or magic */
static gint
mode_container_icon(LfTradeMode mode)
{
	switch (mode) {
	case LF_TRADE_MODE_BUY:
		return TRADE_ICON_SHELVES;
	case LF_TRADE_MODE_REPAIR:
		return TRADE_ICON_ANVIL;
	case LF_TRADE_MODE_IDENTIFY:
		return TRADE_ICON_MAGIC;
	case LF_TRADE_MODE_SELL:
	case LF_TRADE_MODE_SELL_MAGIC:
	default:
		return TRADE_ICON_MERCHANT;
	}
}

/*
 * service_price:
 * CalculateCost floors a 0-value item at 1 gold. An airship token and
 * the printer's shelf pass are not goods: the feature charges its own
 * price, and boarding charges nothing. -1 means an ordinary item.
 */
static gint
service_price(LfItem *item)
{
	g_autofree gchar *name = NULL;

	name = lf_item_get_name(item);
	if (name == NULL)
		return -1;
	if (g_strcmp0(name, LF_AIRSHIP_TRADE_BUY) == 0)
		return LF_AIRSHIP_PRICE;
	if (g_strcmp0(name, LF_AIRSHIP_TRADE_CHARTER) == 0)
		return LF_AIRSHIP_CHARTER;
	if (g_strcmp0(name, LF_AIRSHIP_TRADE_BOARD) == 0)
		return 0;
	if (g_strcmp0(name, LF_COURIER_PASS_NAME) == 0 && lf_item_get_value(item) == 0)
		return LF_COURIER_PASS_PRICE;
	return -1;
}

/* the price of the basket (the repairs in progress cost nothing more) */
static gint
basket_price(
	LfSession  *session,
	TradeState *state
){
	LfShop *shop;
	gint service;

	shop = trade_shop(session, state);
	if (shop == NULL || state->basket->len == 0)
		return 0;
	/* one service token: the window asks for the feature's price */
	if (state->mode == LF_TRADE_MODE_BUY && state->basket->len == 1) {
		service = service_price(LF_ITEM(g_ptr_array_index(state->basket, 0)));
		if (service >= 0)
			return service;
	}
	return lf_trade_get_total_price(session, state->basket, state->mode,
	                                lf_shop_get_quality(shop), lf_shop_get_guild_faction(shop));
}

/*
 * show_list:
 * ItemListScroller.UpdateItemsDisplay: four rows of icons with the stack
 * count, a repair's time over it (RepairItemLabelTextHandler), green or
 * red arrows; without the art each row carries the item's label.
 */
static void
show_list(
	LfUiWindows *w,
	LfSession   *session,
	TradeState  *state,
	gboolean     remote,
	gboolean     classic
){
	const gchar *side;
	GPtrArray *items;
	LfShop *shop;
	guint *scroll;
	guint count;
	guint i;
	gboolean more_up;
	gboolean more_down;
	gboolean enhanced;
	guint visible;

	side = remote ? "Remote" : "Local";
	items = remote ? state->remote : state->local;
	scroll = remote ? &state->remote_scroll : &state->local_scroll;
	shop = trade_shop(session, state);
	count = items->len;
	/* M7: sixteen buttons with ui.enhanced-item-lists, with the art of
	 * the classic skin only (the modern rows are the items' labels) */
	enhanced = classic && lf_ui_win_list_enhanced(w);
	visible = lf_ui_win_list_visible(enhanced);
	lf_ui_win_list_clamp(enhanced, count, scroll);

	for (i = 0; i < LF_UI_WIN_LIST_SLOTS; i++) {
		g_autofree gchar *row = NULL;
		g_autofree gchar *icon_name = NULL;
		g_autofree gchar *count_name = NULL;
		g_autofree gchar *note_name = NULL;
		g_autofree gchar *back_name = NULL;
		g_autofree gchar *source = NULL;
		g_autofree gchar *stack = NULL;
		g_autofree gchar *note = NULL;
		g_autofree gchar *label = NULL;
		LfUiFrame *button;
		LfUiFrame *icon;
		LfUiFrame *back;
		LfItem *item;
		guint32 due;
		gfloat icon_w;
		gfloat icon_h;
		gfloat sx;
		gfloat sy;
		gfloat sw;
		gfloat sh;

		row = g_strdup_printf("TradeWindow%s%u", side, i);
		icon_name = g_strdup_printf("TradeWindow%sItemIcon%u", side, i);
		count_name = g_strdup_printf("TradeWindow%sItemCount%u", side, i);
		note_name = g_strdup_printf("TradeWindow%sItemNote%u", side, i);
		back_name = g_strdup_printf("TradeWindow%sItemBack%u", side, i);
		button = lf_ui_win_get(w, row, LF_TYPE_UI_BUTTON);
		icon = lf_ui_win_get(w, icon_name, LF_TYPE_UI_TEXTURE);
		back = lf_ui_win_get(w, back_name, LF_TYPE_UI_TEXTURE);

		/* the slot's place in this layout; slots past it are hidden */
		lf_ui_win_list_slot_rect(enhanced, i, TRADE_ARROW_W, &sx, &sy, &sw, &sh);
		if (button != NULL) {
			lf_ui_win_place(button, sx, sy, sw, sh);
			if (i < visible)
				lf_ui_frame_show(button);
			else
				lf_ui_frame_hide(button);
		}
		if (back != NULL) {
			lf_ui_win_place(back, sx, sy, sw, sh);
			if (enhanced)
				lf_ui_frame_show(back);
			else
				lf_ui_frame_hide(back);
		}
		if (i >= visible)
			continue;
		item = *scroll + i < count ? LF_ITEM(g_ptr_array_index(items, *scroll + i)) : NULL;
		lf_ui_gear_border_show(w, row, item);
		if (item == NULL) {
			if (button != NULL) {
				lf_ui_button_set_enabled(LF_UI_BUTTON(button), FALSE);
				lf_ui_magic_set_button_text(w, row, NULL);
				lf_ui_item_tooltip_unbind(button);
			}
			if (icon != NULL)
				lf_ui_frame_hide(icon);
			lf_ui_win_set_text(w, count_name, NULL);
			lf_ui_win_set_text(w, note_name, NULL);
			continue;
		}
		if (button != NULL)
			lf_ui_button_set_enabled(LF_UI_BUTTON(button), TRUE);

		/* M21 (U21.3): the WoW style tooltip, with the price this trade will use */
		if (button != NULL) {
			gboolean selling;
			gboolean buying;
			gint tip_price;

			selling = !remote && (state->mode == LF_TRADE_MODE_SELL || state->mode == LF_TRADE_MODE_SELL_MAGIC);
			buying = remote && state->mode == LF_TRADE_MODE_BUY;
			tip_price = buying ? service_price(item) : -1;
			if (tip_price < 0 && shop != NULL)
				tip_price = lf_trade_get_price(session, item, state->mode,
				                               lf_shop_get_quality(shop),
				                               lf_shop_get_guild_faction(shop));
			if ((selling || buying) && shop != NULL)
				lf_ui_item_tooltip_bind(button, item,
				                        buying ? LF_TOOLTIP_SOURCE_SHOP_BUY : LF_TOOLTIP_SOURCE_SHOP_SELL,
				                        buying ? "Buy Price" : "Sell Price",
				                        tip_price);
			else
				lf_ui_item_tooltip_bind(button, item,
				                        remote ? LF_TOOLTIP_SOURCE_SHOP_BUY : LF_TOOLTIP_SOURCE_SHOP_SELL,
				                        NULL, -1);
		}

		/* the repair's time: hours left or done */
		due = remote && state->mode == LF_TRADE_MODE_REPAIR && shop != NULL ?
		      lf_shop_get_repair_due(shop, item) : 0;
		if (due != 0) {
			guint32 now;

			now = lf_economy_now(session);
			note = due <= now ? g_strdup("Repaired") : g_strdup_printf("%u h", (due - now + 59) / 60);
		}

		if (classic) {
			source = lf_ui_magic_item_icon_fit(w, item, sw - 2.0f * TRADE_ITEM_MARGIN,
			                                   sh - 2.0f * TRADE_ITEM_MARGIN, &icon_w, &icon_h);
			if (icon != NULL) {
				lf_ui_frame_set_size(icon, icon_w, icon_h);
				if (g_strcmp0(lf_ui_texture_get_source(LF_UI_TEXTURE(icon)), source) != 0)
					lf_ui_texture_set_source(LF_UI_TEXTURE(icon), source);
				lf_ui_frame_show(icon);
			}
			if (lf_item_get_stack_count(item) > 1)
				stack = g_strdup_printf("%d", lf_item_get_stack_count(item));
			lf_ui_magic_set_button_text(w, row, NULL);
			lf_ui_win_set_text(w, note_name, note);
		} else {
			/* no art: the row is the item's label */
			if (icon != NULL)
				lf_ui_frame_hide(icon);
			if (note != NULL) {
				g_autofree gchar *name = NULL;

				name = lf_item_get_name(item);
				label = g_strdup_printf("%s (%s)", name != NULL ? name : "?", note);
			} else {
				label = item_label(item);
			}
			lf_ui_magic_set_button_text(w, row, label);
			lf_ui_win_set_text(w, note_name, NULL);
		}
		lf_ui_win_set_text(w, count_name, stack);
	}

	/* the arrows: green while more items lie that way */
	more_up = *scroll > 0;
	more_down = *scroll + visible < count;
	{
		g_autofree gchar *up = NULL;
		g_autofree gchar *down = NULL;
		g_autofree gchar *up_name = NULL;
		g_autofree gchar *down_name = NULL;
		g_autofree gchar *up_button = NULL;
		g_autofree gchar *down_button = NULL;

		up = g_strdup_printf("classic:%s#0,0,9,16", more_up ? TRADE_ARROWS_MORE : TRADE_ARROWS_NONE);
		down = g_strdup_printf("classic:%s#0,136,9,16", more_down ? TRADE_ARROWS_MORE : TRADE_ARROWS_NONE);
		up_name = g_strdup_printf("TradeWindow%sUpArrow", side);
		down_name = g_strdup_printf("TradeWindow%sDownArrow", side);
		up_button = g_strdup_printf("TradeWindow%sUp", side);
		down_button = g_strdup_printf("TradeWindow%sDown", side);
		lf_ui_win_set_source(w, up_name, classic ? up : NULL);
		lf_ui_win_set_source(w, down_name, classic ? down : NULL);
		lf_ui_magic_set_button_text(w, up_button, classic ? NULL : "^");
		lf_ui_magic_set_button_text(w, down_button, classic ? NULL : "v");
	}
}

/* UpdateAccessoryItemsDisplay: the equipped jewellery and such, shown */
static void
show_accessories(
	LfUiWindows *w,
	LfEntity    *player,
	gboolean     classic
){
	LfEquipTable *equip;
	guint i;

	equip = player != NULL ? lf_entity_get_equipment(player) : NULL;
	for (i = 0; i < LF_UI_WIN_ACCESSORIES; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;
		LfUiFrame *icon;
		LfItem *item;
		gfloat icon_w;
		gfloat icon_h;

		name = g_strdup_printf("TradeWindowAccessoryIcon%u", i);
		icon = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
		if (icon == NULL)
			continue;
		item = equip != NULL ? lf_equip_table_get_item(equip, (LfEquipSlot)i) : NULL;
		if (item == NULL || !classic) {
			lf_ui_frame_hide(icon);
			continue;
		}
		source = lf_ui_magic_item_icon_fit(w, item, 19.0f, 18.0f, &icon_w, &icon_h);
		lf_ui_frame_set_size(icon, icon_w, icon_h);
		lf_ui_texture_set_source(LF_UI_TEXTURE(icon), source);
		lf_ui_frame_show(icon);
	}
}

/* sets a button's text without the art, and its normal texture */
static void
art_button_show(
	LfUiWindows     *w,
	const TradeRect *rect,
	gboolean         classic,
	const gchar     *texture,
	const gchar     *label
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, rect->name, LF_TYPE_UI_BUTTON);
	if (button == NULL)
		return;
	lf_ui_button_set_normal_texture(LF_UI_BUTTON(button), classic ? texture : NULL);
	lf_ui_magic_set_button_text(w, rect->name, classic ? NULL : label);
}

static void
trade_refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	TradeState *state;
	LfEntity *player;
	gboolean classic;
	guint i;

	state = trade_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_economy_player(session) : NULL;
	classic = trade_classic(w);
	fill_lists(w, state);

	/* --- the art: the inventory layout, the mode's buttons, the cost
	 * panel; a plain panel without it --- */
	if (classic) {
		lf_ui_win_set_source(w, "TradeWindowBackground", "classic:" TRADE_BASE_ART);
	} else {
		LfUiFrame *background;

		/* a solid colour clears the source (lf_ui_texture_set_color) */
		background = lf_ui_win_get(w, "TradeWindowBackground", LF_TYPE_UI_TEXTURE);
		if (background != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(background), 0.12f, 0.1f, 0.08f, 0.95f);
	}
	{
		g_autofree gchar *actions = NULL;
		g_autofree gchar *cost_art = NULL;

		actions = g_strdup_printf("classic:%s", mode_art(state->mode));
		cost_art = g_strdup("classic:" TRADE_COST_ART);
		lf_ui_win_set_source(w, "TradeWindowActions", classic ? actions : NULL);
		lf_ui_win_set_source(w, trade_cost_panel.name, classic ? cost_art : NULL);
	}

	/* --- tabs and the info / select mode: the selected ones lit --- */
	for (i = 0; i < LF_UI_WIN_TAB_COUNT; i++) {
		g_autofree gchar *lit = NULL;

		if ((LfUiWinTab)i == state->tab)
			lit = trade_cutout(TRADE_SELECTED_ART, &trade_tabs[i], 0.0f, 0.0f);
		art_button_show(w, &trade_tabs[i], classic, lit, trade_tabs[i].label);
	}
	{
		g_autofree gchar *info_lit = NULL;
		g_autofree gchar *select_lit = NULL;

		/* infoSelected is INVE01I0 at the inventory's info rect (the
		 * action panel lies at 222,10); selectSelected is INVE11I0's */
		if (state->info_mode)
			info_lit = trade_cutout(TRADE_SELECTED_ART, &trade_info, TRADE_ACTIONS_X, TRADE_ACTIONS_Y);
		else
			select_lit = trade_cutout(TRADE_SELL_GOLD_ART, &trade_select, 0.0f, 0.0f);
		art_button_show(w, &trade_info, classic, info_lit, trade_info.label);
		art_button_show(w, &trade_select, classic, select_lit, trade_select.label);
	}
	art_button_show(w, &trade_wagon, classic, NULL, trade_wagon.label);
	art_button_show(w, &trade_steal, classic, NULL, trade_steal.label);
	art_button_show(w, &trade_mode_action, classic, NULL, mode_title(state->mode));
	art_button_show(w, &trade_clear, classic, NULL, trade_clear.label);
	art_button_show(w, &trade_exit, classic, NULL, trade_exit.label);
	lf_ui_win_set_shown(w, trade_steal.name, state->mode == LF_TRADE_MODE_BUY);
	lf_ui_win_set_shown(w, trade_junk.name,
	                    (state->mode == LF_TRADE_MODE_SELL || state->mode == LF_TRADE_MODE_SELL_MAGIC) &&
	                    lf_ui_gear_tiers_on(w));

	/* --- cost and gold (SHOP00I0 has the words; numbers only over it) --- */
	{
		g_autofree gchar *gold = NULL;
		g_autofree gchar *cost = NULL;
		gint gold_amount;
		gint price;

		gold_amount = lf_economy_gold_amount(session);
		price = basket_price(session, state);
		gold = classic ? g_strdup_printf("%d", gold_amount) : g_strdup_printf("Gold: %d", gold_amount);
		cost = classic ? g_strdup_printf("%d", price) : g_strdup_printf("Cost: %d", price);
		lf_ui_win_set_text(w, "TradeWindowGold", gold);
		lf_ui_win_set_text(w, "TradeWindowCost", cost);
	}

	/* --- the target icons: the backpack with the carried weight, the
	 * mode's container --- */
	{
		g_autofree gchar *backpack = NULL;
		g_autofree gchar *container = NULL;
		g_autofree gchar *weight = NULL;
		g_autofree gchar *shop_name = NULL;
		LfShop *shop;

		backpack = g_strdup_printf("cif:%s/%d/0", TRADE_CONTAINER_CIF, TRADE_ICON_BACKPACK);
		container = g_strdup_printf("cif:%s/%d/0", TRADE_CONTAINER_CIF, mode_container_icon(state->mode));
		lf_ui_win_set_source(w, "TradeWindowLocalTargetArt", classic ? backpack : NULL);
		lf_ui_win_set_source(w, "TradeWindowRemoteTargetArt", classic ? container : NULL);
		if (session != NULL && lf_session_get_player(session) != NULL && player != NULL) {
			gdouble carried;
			gint limit;
			guint b;

			/* GetCarriedWeight: the basket weighs too */
			carried = lf_player_get_encumbrance(lf_session_get_player(session));
			if (state->mode == LF_TRADE_MODE_BUY)
				for (b = 0; b < state->basket->len; b++)
					carried += lf_item_get_weight(LF_ITEM(g_ptr_array_index(state->basket, b))) *
					           (gdouble)MAX(lf_item_get_stack_count(LF_ITEM(g_ptr_array_index(state->basket, b))), 1);
			limit = (gint)floor((gdouble)lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH) * 1.5);
			if (fmod(carried, 1.0) == 0.0)
				weight = g_strdup_printf("%.0f / %d", carried, limit);
			else
				weight = g_strdup_printf("%.2f / %d", carried, limit);
		}
		lf_ui_win_set_text(w, "TradeWindowLocalTargetLabel", weight);
		/* without the art the remote target names the trade */
		shop = trade_shop(session, state);
		if (!classic)
			shop_name = g_strdup_printf("%s%s%s", mode_title(state->mode),
			                            shop != NULL && lf_shop_get_building(shop)->name != NULL ? ": " : "",
			                            shop != NULL && lf_shop_get_building(shop)->name != NULL ?
			                            lf_shop_get_building(shop)->name : "");
		lf_ui_win_set_text(w, "TradeWindowRemoteTargetLabel", shop_name);
	}

	/* --- the lists, the doll, the accessories, the popup --- */
	show_list(w, session, state, FALSE, classic);
	show_list(w, session, state, TRUE, classic);
	if (session != NULL && lf_session_get_player(session) != NULL && player != NULL)
		lf_ui_win_doll_refresh(w, "TradeWindowDoll", session, lf_session_get_player(session),
		                       lf_entity_get_equipment(player), NULL, NULL);
	lf_ui_win_set_shown(w, "TradeWindowPaperDoll", classic);
	show_accessories(w, player, classic);
	lf_ui_magic_popup_show(w, &state->popup);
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

/*
 * row_clicked:
 * Info mode shows the item; select mode moves it between the lists (a
 * repair in progress is taken back).  A good put into the basket shows
 * its tab, so the basket on the left never hides what was just chosen.
 */
static void
row_clicked(
	LfUiWindows *w,
	TradeState  *state,
	gboolean     remote,
	gint         row
){
	g_autoptr(LfSession) session = NULL;
	GPtrArray *items;
	LfItem *item;
	LfShop *shop;
	guint index;

	items = remote ? state->remote : state->local;
	index = (remote ? state->remote_scroll : state->local_scroll) + (guint)row;
	if (row < 0 || index >= items->len)
		return;
	item = LF_ITEM(g_ptr_array_index(items, index));
	session = lf_ui_windows_get_session(w);
	shop = trade_shop(session, state);

	/* --- info --- */
	if (state->info_mode) {
		g_autofree gchar *info = NULL;

		info = item_info(item);
		lf_ui_magic_popup_message(&state->popup, info, PENDING_NONE);
		return;
	}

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
	if (in_basket(state, item)) {
		g_ptr_array_remove(state->basket, item);
	} else {
		g_ptr_array_add(state->basket, g_object_ref(item));
		if (state->mode == LF_TRADE_MODE_BUY && item_tab(item) != state->tab) {
			state->tab = item_tab(item);
			state->local_scroll = 0;
		}
	}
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
	} else if (id >= TR_LOCAL_ROW && id < TR_LOCAL_ROW + LF_UI_WIN_LIST_SLOTS) {
		row_clicked(w, state, FALSE, id - TR_LOCAL_ROW);
	} else if (id >= TR_REMOTE_ROW && id < TR_REMOTE_ROW + LF_UI_WIN_LIST_SLOTS) {
		row_clicked(w, state, TRUE, id - TR_REMOTE_ROW);
	} else if (id >= TR_TAB && id < TR_TAB + LF_UI_WIN_TAB_COUNT) {
		state->tab = (LfUiWinTab)(id - TR_TAB);
		state->local_scroll = 0;
	} else {
		switch (id) {
		case TR_LOCAL_UP:
		case TR_LOCAL_DOWN:
			/* a row: one item, or two in the enhanced lists (M7) */
			lf_ui_win_list_scroll(trade_classic(w) && lf_ui_win_list_enhanced(w),
			                      id == TR_LOCAL_DOWN, &state->local_scroll);
			break;
		case TR_REMOTE_UP:
		case TR_REMOTE_DOWN:
			lf_ui_win_list_scroll(trade_classic(w) && lf_ui_win_list_enhanced(w),
			                      id == TR_REMOTE_DOWN, &state->remote_scroll);
			break;
		case TR_INFO:
			state->info_mode = TRUE;
			break;
		case TR_SELECT:
			state->info_mode = FALSE;
			break;
		case TR_WAGON:
			/* the wagon (bought at a general store) is not carried yet */
			lf_ui_magic_popup_message(&state->popup, "You have no wagon.", PENDING_NONE);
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
		case TR_JUNK:
			select_junk(w, state);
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

/* an invisible button over the art at @rect of @parent */
/* --- M11: the junk filter --- */

static void
select_junk(
	LfUiWindows *w,
	TradeState  *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) junk = NULL;
	LfEntity *player;
	LfShop *shop;
	LfGear *gear;
	guint added;
	guint i;

	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_economy_player(session) : NULL;
	gear = session != NULL ? lf_gear_get_for_session(session) : NULL;
	shop = trade_shop(session, state);
	if (player == NULL || gear == NULL || shop == NULL)
		return;
	junk = lf_gear_collect_junk(gear, player);
	added = 0;
	for (i = 0; i < junk->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(junk, i));
		if (in_basket(state, item) || !lf_shop_accepts(shop, item))
			continue;
		g_ptr_array_add(state->basket, g_object_ref(item));
		added++;
	}
	if (added == 0)
		lf_ui_magic_popup_message(&state->popup, "You carry no junk this shop buys.", PENDING_NONE);
}

static LfUiFrame *
rect_button(
	LfUiWindows      *w,
	LfUiFrame        *parent,
	const TradeRect  *rect,
	gint              id,
	GError          **error
){
	return lf_ui_magic_button(w, parent, rect->name, rect->x, rect->y, rect->w, rect->h, trade_action,
	                          id, error);
}

/* a frame of @type at @rect of @parent */
static LfUiFrame *
rect_frame(
	LfUiWindows      *w,
	LfUiFrame        *parent,
	const gchar      *type,
	const TradeRect  *rect,
	GError          **error
){
	LfUiFrame *frame;

	if (parent == NULL)
		return NULL;
	frame = lf_ui_win_make(w, type, rect->name, parent, error);
	if (frame != NULL)
		lf_ui_win_place(frame, rect->x, rect->y, rect->w, rect->h);
	return frame;
}

/* ItemListScroller: arrows and four item buttons with icon, count, note */
static void
build_list(
	LfUiWindows      *w,
	LfUiFrame        *panel,
	const TradeRect  *rect,
	gboolean          remote,
	GError          **error
){
	const gchar *side;
	LfUiFrame *list;
	LfUiFrame *frame;
	LfUiFrame *child;
	guint i;

	side = remote ? "Remote" : "Local";
	list = rect_frame(w, panel, "Frame", rect, error);
	if (list == NULL)
		return;

	for (i = 0; i < 2; i++) {
		g_autofree gchar *button_name = NULL;
		g_autofree gchar *arrow_name = NULL;

		button_name = g_strdup_printf("TradeWindow%s%s", side, i == 0 ? "Up" : "Down");
		arrow_name = g_strdup_printf("TradeWindow%s%sArrow", side, i == 0 ? "Up" : "Down");
		frame = lf_ui_magic_button(w, list, button_name, 0.0f, i == 0 ? 0.0f : rect->h - TRADE_ARROW_H,
		                           TRADE_ARROW_W, TRADE_ARROW_H, trade_action,
		                           remote ? (i == 0 ? TR_REMOTE_UP : TR_REMOTE_DOWN)
		                                  : (i == 0 ? TR_LOCAL_UP : TR_LOCAL_DOWN), error);
		if (frame == NULL)
			return;
		child = lf_ui_win_make(w, "Texture", arrow_name, frame, error);
		if (child != NULL)
			lf_ui_frame_set_all_points(child, NULL);
	}

	/* M7: sixteen slots with their enhanced-mode backgrounds; the list
	 * shows and places them for the layout in use */
	for (i = 0; i < LF_UI_WIN_LIST_SLOTS; i++) {
		g_autofree gchar *row = NULL;
		g_autofree gchar *icon = NULL;
		g_autofree gchar *count = NULL;
		g_autofree gchar *note = NULL;
		g_autofree gchar *back = NULL;
		g_autofree gchar *back_source = NULL;

		row = g_strdup_printf("TradeWindow%s%u", side, i);
		icon = g_strdup_printf("TradeWindow%sItemIcon%u", side, i);
		count = g_strdup_printf("TradeWindow%sItemCount%u", side, i);
		note = g_strdup_printf("TradeWindow%sItemNote%u", side, i);
		back = g_strdup_printf("TradeWindow%sItemBack%u", side, i);
		child = lf_ui_win_make(w, "Texture", back, list, error);
		if (child == NULL)
			return;
		back_source = lf_ui_win_list_slot_back(i);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), back_source);
		lf_ui_frame_hide(child);
		frame = lf_ui_magic_button(w, list, row, TRADE_ARROW_W, TRADE_ITEM_H * (gfloat)i, TRADE_ITEM_W,
		                           TRADE_ITEM_H, trade_action,
		                           (remote ? TR_REMOTE_ROW : TR_LOCAL_ROW) + (gint)i, error);
		if (frame == NULL)
			return;
		/* M11: the slot's border in its item's tier colour */
		lf_ui_gear_border_build(w, row, frame, lf_ui_frame_get_level(frame) + 3, error);
		child = lf_ui_win_make(w, "Texture", icon, frame, error);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_frame_hide(child);
		}
		child = lf_ui_win_make(w, "FontString", count, frame, error);
		if (child != NULL)
			lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT,
			                      -2.0f, -1.0f);
		child = lf_ui_win_make(w, "FontString", note, frame, error);
		if (child != NULL)
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 1.0f, 1.0f);
	}
}

/* a target icon: the art scaled into the rect, a label over it */
static void
build_target(
	LfUiWindows      *w,
	LfUiFrame        *panel,
	const TradeRect  *rect,
	GError          **error
){
	g_autofree gchar *art = NULL;
	g_autofree gchar *label = NULL;
	LfUiFrame *frame;
	LfUiFrame *child;

	frame = rect_frame(w, panel, "Frame", rect, error);
	if (frame == NULL)
		return;
	art = g_strdup_printf("%sArt", rect->name);
	label = g_strdup_printf("%sLabel", rect->name);
	child = lf_ui_win_make(w, "Texture", art, frame, error);
	if (child != NULL)
		lf_ui_frame_set_all_points(child, NULL);
	child = lf_ui_win_make(w, "FontString", label, frame, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 1.0f, 2.0f);
}

/* the paper doll and the accessory icons (shown, not clickable here) */
static void
build_doll(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *doll;
	guint i;

	if (panel == NULL)
		return;
	doll = lf_ui_win_make(w, "Frame", "TradeWindowPaperDoll", panel, error);
	if (doll == NULL)
		return;
	lf_ui_win_place(doll, TRADE_DOLL_X, TRADE_DOLL_Y, TRADE_DOLL_W, TRADE_DOLL_H);
	lf_ui_win_doll_build(w, "TradeWindowDoll", doll, error);

	/* SetupAccessoryElements: two columns of 21x20 slots, rows 31 apart */
	for (i = 0; i < LF_UI_WIN_ACCESSORIES; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *icon_name = NULL;
		LfUiFrame *slot;
		LfUiFrame *icon;

		name = g_strdup_printf("TradeWindowAccessory%u", i);
		icon_name = g_strdup_printf("TradeWindowAccessoryIcon%u", i);
		slot = lf_ui_win_make(w, "Frame", name, panel, error);
		if (slot == NULL)
			return;
		lf_ui_win_place(slot, (i % 2 == 0) ? 1.0f : 24.0f, 11.0f + 31.0f * (gfloat)(i / 2), 21.0f, 20.0f);
		icon = lf_ui_win_make(w, "Texture", icon_name, slot, error);
		if (icon != NULL) {
			lf_ui_frame_set_point(icon, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_frame_hide(icon);
		}
	}
}

/*
 * lf_ui_trade_window_create:
 * TradeWindow (dimmed) > TradeWindowPanel (320x200) >
 * TradeWindowBackground (INVE00I0.IMG) with the paper doll and the
 * accessories, the tabs, the cost panel (SHOP00I0.IMG: TradeWindowCost,
 * TradeWindowGold), the target icons, the two item lists
 * (TradeWindowLocal<n>, TradeWindowRemote<n> and their arrows), the
 * action panel (TradeWindowActions: the mode's INVE08/10/12/14I0.IMG
 * with Wagon, Info, Select, Steal, Action, Clear), Exit and the popup.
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
	LfUiFrame *actions;
	LfUiFrame *cost_panel;
	TradeState *state;
	LfEconomy *economy;
	guint i;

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
	lf_ui_magic_popup_init(&state->popup, "TradeWindow");
	lf_ui_win_set_state(&w->trade_state, &w->trade_state_free, state, trade_state_free);

	/* --- the background and the paper doll --- */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TRADE_WINDOW_NAME, 0.5f, &panel, &local);
	if (panel != NULL)
		lf_ui_magic_texture(w, panel, "TradeWindowBackground", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W,
		                    LF_UI_WIN_NATIVE_H, NULL, &local);
	build_doll(w, panel, &local);

	/* --- the tabs, the cost panel, the targets, the lists --- */
	for (i = 0; i < LF_UI_WIN_TAB_COUNT; i++)
		rect_button(w, panel, &trade_tabs[i], TR_TAB + (gint)i, &local);
	cost_panel = rect_frame(w, panel, "Texture", &trade_cost_panel, &local);
	/* over the doll's layers, which sit a level under their frame */
	if (cost_panel != NULL)
		lf_ui_frame_set_level(cost_panel, lf_ui_frame_get_level(panel) + TRADE_COST_LEVEL);
	lf_ui_magic_label(w, cost_panel, "TradeWindowCost", 28.0f, 2.0f, LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, cost_panel, "TradeWindowGold", 68.0f, 2.0f, LF_UI_JUSTIFY_LEFT, &local);
	build_target(w, panel, &trade_local_icon, &local);
	build_target(w, panel, &trade_remote_icon, &local);
	build_list(w, panel, &trade_local_list, FALSE, &local);
	build_list(w, panel, &trade_remote_list, TRUE, &local);

	/* --- the action panel and Exit --- */
	actions = NULL;
	if (panel != NULL)
		actions = lf_ui_magic_texture(w, panel, "TradeWindowActions", TRADE_ACTIONS_X, TRADE_ACTIONS_Y,
		                              TRADE_ACTIONS_W, TRADE_ACTIONS_H, NULL, &local);
	rect_button(w, actions, &trade_wagon, TR_WAGON, &local);
	rect_button(w, actions, &trade_info, TR_INFO, &local);
	rect_button(w, actions, &trade_select, TR_SELECT, &local);
	rect_button(w, actions, &trade_steal, TR_STEAL, &local);
	rect_button(w, actions, &trade_mode_action, TR_ACTION, &local);
	rect_button(w, actions, &trade_clear, TR_CLEAR, &local);
	rect_button(w, actions, &trade_junk, TR_JUNK, &local);
	rect_button(w, panel, &trade_exit, TR_EXIT, &local);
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
 * (or buy in the sell modes) is refused.  The window starts on the
 * weapons and armor tab (identify: magic items) in select mode.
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
	state->tab = mode == LF_TRADE_MODE_IDENTIFY ? LF_UI_WIN_TAB_MAGIC : LF_UI_WIN_TAB_WEAPONS_ARMOR;
	state->info_mode = FALSE;
	state->local_scroll = 0;
	state->remote_scroll = 0;
	g_ptr_array_set_size(state->basket, 0);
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

static gboolean
courier_option(LfSession *session)
{
	gboolean on;

	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), "quests-courier", &on, NULL);
	return on;
}

/* the printer's four buttons; the window stays open so several can be used */
static void
courier_action(
	LfUiWindows *w,
	gint         id
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfCourier *courier;
	guint64 uid;
	gint i;

	session = lf_ui_windows_get_session(w);
	courier = session != NULL ? lf_courier_get_for_session(session) : NULL;
	if (courier == NULL || session == NULL)
		return;
	if (id == SV_PRESS_PASS) {
		if (!lf_courier_sell_pass(courier, lf_courier_get_place(courier), &error) &&
		    error != NULL)
			lf_session_post_message(session, error->message);
		return;
	}
	if (id == SV_ISSUE) {
		text = lf_courier_compose_issue(courier);
		if (text != NULL)
			lf_session_post_message(session, text);
		return;
	}
	uid = 0;
	if (id == SV_NEXT_SHEET) {
		for (i = 0; i < LF_COURIER_MAIN_COUNT; i++) {
			g_clear_error(&error);
			uid = lf_courier_start_main(courier, i, &error);
			if (uid != 0)
				return;
		}
		if (error != NULL)
			lf_session_post_message(session, error->message);
		return;
	}
	for (i = 0; i < LF_COURIER_SIDE_COUNT; i++) {
		g_clear_error(&error);
		uid = lf_courier_start_side(courier, i, &error);
		if (uid != 0)
			return;
	}
	if (error != NULL)
		lf_session_post_message(session, error->message);
}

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
	/* M21 (U21.2): the appearance service, a button under the art */
	{
		LfUiFrame *button;

		button = lf_ui_win_get(w, "MerchantServicesWindowTransmog", LF_TYPE_UI_BUTTON);
		if (button != NULL) {
			lf_ui_frame_clear_all_points(button);
			lf_ui_frame_set_point(button, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f,
			                      SERVICES_Y + (state->repair ? SERVICES_REPAIR_H : SERVICES_H) + 4.0f);
			lf_ui_frame_set_size(button, SERVICES_W, 10.0f);
			if (state->transmog)
				lf_ui_frame_show(button);
			else
				lf_ui_frame_hide(button);
		}
	}
	/* M23: the printer, under the art (and under transmog when that shows) */
	{
		const gchar *names[] = {
			"MerchantServicesWindowPressPass",
			"MerchantServicesWindowNextSheet",
			"MerchantServicesWindowSideNote",
			"MerchantServicesWindowIssue"
		};
		gfloat y;
		guint n;

		y = SERVICES_Y + (state->repair ? SERVICES_REPAIR_H : SERVICES_H) + 4.0f;
		if (state->transmog)
			y += 14.0f;
		for (n = 0; n < G_N_ELEMENTS(names); n++) {
			LfUiFrame *button;

			button = lf_ui_win_get(w, names[n], LF_TYPE_UI_BUTTON);
			if (button == NULL)
				continue;
			lf_ui_frame_clear_all_points(button);
			lf_ui_frame_set_point(button, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, y);
			lf_ui_frame_set_size(button, SERVICES_W, 10.0f);
			y += 12.0f;
			if (state->printer)
				lf_ui_frame_show(button);
			else
				lf_ui_frame_hide(button);
		}
	}
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowTalk", classic ? NULL : "Talk");
	/* GNRC01I0's second row is blank: DFU writes "Sell" over it (its
	 * serviceLabel); REPR01I0 has the word in its art */
	lf_ui_magic_set_button_text(w, "MerchantServicesWindowSell",
	                            classic ? (state->repair ? NULL : "SELL") : "Sell");
	{
		LfUiFrame *sell;
		LfUiFontString *label;

		/* over the art: its capitals, its yellow and its pixel font (in
		 * every skin), so "SELL" reads as the painted "TALK" above it (M7
		 * polish); without the art the plain button label */
		sell = lf_ui_win_get(w, "MerchantServicesWindowSell", LF_TYPE_UI_BUTTON);
		label = sell != NULL ? lf_ui_button_get_font_string(LF_UI_BUTTON(sell)) : NULL;
		if (label != NULL && classic && !state->repair) {
			lf_ui_font_string_set_color(label, ART_LABEL_R, ART_LABEL_G, ART_LABEL_B, 1.0f);
			lf_ui_font_string_set_font(label, LF_UI_SKIN_ART_FONT);
		} else if (label != NULL) {
			lf_ui_font_string_set_font(label, NULL);
		}
	}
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
	/* the printer stays open: a pass, a sheet, a note and the issue */
	if (id == SV_PRESS_PASS || id == SV_NEXT_SHEET || id == SV_SIDE_NOTE || id == SV_ISSUE) {
		courier_action(w, id);
		if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES))
			services_refresh(w);
		return;
	}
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
	case SV_TRANSMOG:
		/* the counter is the service: no place check */
		lf_ui_transmog_open(w->ui, TRUE);
		break;
	case SV_EXIT:
	default:
		break;
	}
	session = lf_ui_windows_get_session(w);
	if (!ok && error != NULL && session != NULL)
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
	/* M21 (U21.2): "Change appearance", a plain button under the art, shown
	 * at armourers, weapon smiths and tailors while transmog.enabled holds */
	if (panel != NULL && local == NULL) {
		LfUiFrame *button;

		button = lf_ui_win_make(w, "Button", "MerchantServicesWindowTransmog", panel, &local);
		if (button != NULL) {
			lf_ui_button_set_text(LF_UI_BUTTON(button), LF_N("Change appearance"));
			lf_ui_win_on_click(button, w, services_action, SV_TRANSMOG);
			lf_ui_frame_hide(button);
		}
	}
	/* M23: bookseller printer. Hidden until quests.courier is on. */
	if (panel != NULL && local == NULL) {
		const gchar *names[] = {
			"MerchantServicesWindowPressPass",
			"MerchantServicesWindowNextSheet",
			"MerchantServicesWindowSideNote",
			"MerchantServicesWindowIssue"
		};
		const gchar *labels[] = {
			"Press pass",
			"Next sheet",
			"A side note",
			"The issue"
		};
		gint ids[] = { SV_PRESS_PASS, SV_NEXT_SHEET, SV_SIDE_NOTE, SV_ISSUE };
		guint n;

		for (n = 0; n < G_N_ELEMENTS(names) && local == NULL; n++) {
			LfUiFrame *button;

			button = lf_ui_win_make(w, "Button", names[n], panel, &local);
			if (button == NULL)
				continue;
			lf_ui_button_set_text(LF_UI_BUTTON(button), labels[n]);
			lf_ui_win_on_click(button, w, services_action, ids[n]);
			lf_ui_frame_hide(button);
		}
	}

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
	/* M21: tailors (clothing stores), armourers and weapon smiths change looks */
	state->transmog = info != NULL && session != NULL && lf_transmog_get_for_session(session) != NULL &&
	                  lf_transmog_is_enabled(lf_transmog_get_for_session(session)) &&
	                  (info->building_type == LF_BUILDING_TYPE_CLOTHING_STORE ||
	                   info->building_type == LF_BUILDING_TYPE_ARMORER ||
	                   info->building_type == LF_BUILDING_TYPE_WEAPON_SMITH);
	/* the city does not hide these; the sale itself refuses outside Daggerfall */
	state->printer = info != NULL && info->building_type == LF_BUILDING_TYPE_BOOKSELLER &&
	                 courier_option(session);
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_merchant_services_open: the window is not installed");
		return FALSE;
	}
	services_refresh(w);
	return TRUE;
}
