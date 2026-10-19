/*
 * lf-ui-bank-window.c - the banking window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/UserInterfaceWindows/DaggerfallBankingWindow.cs (BANK00I0.IMG,
 * 225x181, its label and button rectangles: the account, the purse, the
 * loan and its due date; deposit and withdraw gold, deposit and
 * withdraw letters of credit, repay and borrow, buy and sell a house,
 * buy and sell a ship, exit) and DaggerfallBankPurchasePopUp.cs (the
 * houses for sale and the two ships with their prices).
 *
 * The amount box of the classic window is the shared text prompt
 * (lf-ui-magic-private.h); the houses and ships are picked from the
 * shared list picker; results and refusals show in the shared message
 * box widget.  Every rule is LfBank's (lf-bank.c).  Without the art the
 * buttons carry their labels.  The view state is w->bank_state
 * (BankState).  See docs/economy/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "economy/lf-economy-private.h"

#include <stdlib.h>
#include <string.h>

#define BANK_ART    "classic:BANK00I0.IMG"
#define BANK_W      (225.0f)
#define BANK_H      (181.0f)
#define BANK_DIGITS (9)

enum {
	BK_DEPOSIT_GOLD,
	BK_WITHDRAW_GOLD,
	BK_DEPOSIT_LOC,
	BK_WITHDRAW_LOC,
	BK_REPAY,
	BK_BORROW,
	BK_BUY_HOUSE,
	BK_SELL_HOUSE,
	BK_BUY_SHIP,
	BK_SELL_SHIP,
	BK_EXIT,
	BK_PROMPT_OK,
	BK_PROMPT_CANCEL,
	BK_POPUP_YES,
	BK_POPUP_NO,
	BK_PICK_CANCEL,
	BK_PICK_UP,
	BK_PICK_DOWN,
	BK_VAULT,              /* the gaps unit (G4) */
	BK_PICK_ROW = 100
};

/* what a picker picks */
enum {
	PICK_HOUSE = 1,
	PICK_SHIP,
	PICK_VAULT,            /* the gaps unit (G4): the vault ("Put in..." first) */
	PICK_PACK              /* the gaps unit (G4): what may go into the vault */
};

typedef struct {
	gint               region;
	LfBankTransaction  pending;     /* the transaction the prompt or popup asks for */
	gboolean           asking;      /* a question about @pending is open */
	GArray            *houses;      /* gint keys of the houses offered */
	LfUiMagicPrompt    prompt;
	LfUiMagicPopup     popup;
	LfUiMagicPicker    picker;
	/* the gaps unit (G4): the vault page; the items behind the picker's
	 * rows (an LfItem, or NULL for a row without one) and, online, the
	 * realm ids the rows stand for */
	GPtrArray         *vault_rows;  /* LfItem* or NULL, one per list entry */
	GArray            *vault_ids;   /* guint64 per list entry (online) */
	gboolean           vault_put;   /* the vault's first row is "Put in..." */
	LfOnlineWorld     *world;       /* weak: the realm's, while the page is online */
	gulong             world_id;
} BankState;

static void
bank_state_free(gpointer data)
{
	BankState *state;

	state = (BankState *)data;
	if (state->world != NULL) {
		g_signal_handler_disconnect(state->world, state->world_id);
		g_object_remove_weak_pointer(G_OBJECT(state->world), (gpointer *)&state->world);
	}
	g_clear_pointer(&state->vault_rows, g_ptr_array_unref);
	g_clear_pointer(&state->vault_ids, g_array_unref);
	g_clear_pointer(&state->houses, g_array_unref);
	lf_ui_magic_prompt_clear(&state->prompt);
	lf_ui_magic_popup_clear(&state->popup);
	lf_ui_magic_picker_clear(&state->picker);
	g_free(state);
}

static BankState *
bank_state(LfUiWindows *w)
{
	return (BankState *)w->bank_state;
}

static LfUiMagicPrompt *
bank_prompt(LfUiWindows *w)
{
	BankState *state;

	state = bank_state(w);
	return state != NULL ? &state->prompt : NULL;
}

static LfBank *
session_bank(LfSession *session)
{
	LfEconomy *economy;

	economy = session != NULL ? lf_session_get_economy(session) : NULL;
	return economy != NULL ? lf_economy_get_bank(economy) : NULL;
}

/* "Morning Star" from the month's nick */
static gchar *
month_name(gint month)
{
	const gchar *nick;
	gchar *name;
	gboolean upper;
	guint i;

	nick = lf_enum_to_nick(LF_TYPE_WORLD_MONTH, month);
	if (nick == NULL)
		return g_strdup_printf("month %d", month + 1);
	name = g_strdup(nick);
	upper = TRUE;
	for (i = 0; name[i] != '\0'; i++) {
		if (name[i] == '-') {
			name[i] = ' ';
			upper = TRUE;
		} else if (upper) {
			name[i] = g_ascii_toupper(name[i]);
			upper = FALSE;
		}
	}
	return name;
}

/* GetLoanDueDateString: the day, month and year of a classic minute */
static gchar *
due_text(guint32 due)
{
	g_autoptr(LfWorldTime) clock = NULL;
	g_autofree gchar *month = NULL;

	if (due == 0)
		return NULL;
	clock = lf_world_time_new();
	lf_world_time_from_classic(clock, due);
	month = month_name(lf_world_time_get_month(clock));
	return g_strdup_printf("%d %s, 3E %d", lf_world_time_get_day(clock) + 1, month,
	                       lf_world_time_get_year(clock));
}

/* ------------------------------------------------------------------ */
/* The vault (the gaps unit, G4)                                      */

static void bank_refresh(LfUiWindows *w);

/* a row's item, or NULL for a row without one */
static void
row_item_free(gpointer data)
{
	if (data != NULL)
		g_object_unref(data);
}

/* the realm's world when the player plays online with an imported realm
 * character (the realm's vault), else NULL (the game's own) */
static LfOnlineWorld *
vault_world(LfUiWindows *w)
{
	g_autoptr(GVariant) character = NULL;
	LfOnlineClient *client;
	LfOnlineWorld *world;
	gboolean imported;

	client = lf_ui_online_window_get_client(w->ui);
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE)
		return NULL;
	world = lf_online_world_get_for_client(client);
	character = world != NULL ? lf_online_world_get_character(world) : NULL;
	if (character == NULL)
		return NULL;
	g_variant_get_child(character, 9, "b", &imported);
	return imported ? world : NULL;
}

/* whether the Vault button shows: the option on, or something in the
 * region's vault to take out, or the realm's vault online */
static gboolean
vault_shown(
	LfUiWindows *w,
	BankState   *state
){
	g_autoptr(LfSession) session = NULL;
	LfBankVault *vault;

	if (vault_world(w) != NULL)
		return TRUE;
	session = lf_ui_windows_get_session(w);
	vault = session != NULL ? lf_bank_vault_get_for_session(session) : NULL;
	return vault != NULL && (lf_bank_vault_is_enabled(vault) ||
	                         lf_bank_vault_get_count(vault, state->region) > 0);
}

/* an item rebuilt from a saved state with the session's templates */
static LfItem *
item_from_state(
	LfUiWindows *w,
	GVariant    *state
){
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	if (session == NULL || lf_session_get_item_templates(session) == NULL || state == NULL)
		return NULL;
	return lf_item_new_from_state(lf_session_get_item_templates(session), state, NULL);
}

/* one picker entry with the item (or NULL) and realm id behind it */
static void
vault_row(
	BankState   *state,
	const gchar *label,
	LfItem      *item,
	guint64      id
){
	lf_ui_magic_list_add(&state->picker.list, label, FALSE);
	g_ptr_array_add(state->vault_rows, item != NULL ? g_object_ref(item) : NULL);
	g_array_append_val(state->vault_ids, id);
}

static gchar *
item_label(LfItem *item)
{
	g_autofree gchar *name = lf_item_get_name(item);

	return lf_item_get_stack_count(item) > 1 ? g_strdup_printf("%s (%d)", name, lf_item_get_stack_count(item))
	                                          : g_strdup(name);
}

/* the region's (or the realm's) vault in the picker */
static void
vault_list(
	LfUiWindows *w,
	BankState   *state
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *title = NULL;
	LfOnlineWorld *world;
	LfBankVault *vault;
	guint count;
	guint i;

	session = lf_ui_windows_get_session(w);
	world = vault_world(w);
	vault = session != NULL ? lf_bank_vault_get_for_session(session) : NULL;
	g_ptr_array_set_size(state->vault_rows, 0);
	g_array_set_size(state->vault_ids, 0);
	if (world != NULL) {
		g_autoptr(GVariant) items = lf_online_world_get_vault(world);

		count = items != NULL ? (guint)g_variant_n_children(items) : 0;
		title = g_strdup_printf("Your vault on the realm (%u of %d)", count, LF_WORLD_VAULT_SLOTS);
		lf_ui_magic_picker_open(&state->picker, PICK_VAULT, title);
		state->vault_put = count < LF_WORLD_VAULT_SLOTS;
		if (state->vault_put)
			vault_row(state, "Put an item in...", NULL, 0);
		for (i = 0; i < count; i++) {
			g_autoptr(GVariant) state_value = NULL;
			g_autoptr(GVariant) bytes = NULL;
			g_autoptr(LfItem) item = NULL;
			const gchar *name;
			guint64 id;

			g_variant_get_child(items, i, "(t&syu@ay)", &id, &name, NULL, NULL, &bytes);
			state_value = g_variant_ref_sink(g_variant_new_from_data(G_VARIANT_TYPE_VARDICT,
				g_variant_get_data(bytes), g_variant_get_size(bytes), FALSE,
				(GDestroyNotify)g_variant_unref, g_variant_ref(bytes)));
			item = item_from_state(w, state_value);
			vault_row(state, name, item, id);
		}
		return;
	}
	count = vault != NULL ? lf_bank_vault_get_count(vault, state->region) : 0;
	title = g_strdup_printf("Your vault here (%u of %d)", count, LF_BANK_VAULT_SLOTS);
	lf_ui_magic_picker_open(&state->picker, PICK_VAULT, title);
	state->vault_put = vault != NULL && lf_bank_vault_is_enabled(vault) && count < LF_BANK_VAULT_SLOTS;
	if (state->vault_put)
		vault_row(state, "Put an item in...", NULL, 0);
	for (i = 0; i < count; i++) {
		LfItem *item = lf_bank_vault_get_item(vault, state->region, i);
		g_autofree gchar *label = item_label(item);

		vault_row(state, label, item, i);
	}
}

/* what may go into the vault: the pack's (or the realm character's) items */
static void
vault_pack(
	LfUiWindows *w,
	BankState   *state
){
	g_autoptr(LfSession) session = NULL;
	LfOnlineWorld *world;
	LfPlayer *player;
	guint i;

	session = lf_ui_windows_get_session(w);
	world = vault_world(w);
	g_ptr_array_set_size(state->vault_rows, 0);
	g_array_set_size(state->vault_ids, 0);
	lf_ui_magic_picker_open(&state->picker, PICK_PACK, "Put which item in the vault?");
	if (world != NULL) {
		g_autoptr(GVariant) character = lf_online_world_get_character(world);
		g_autoptr(GVariant) items = NULL;
		GVariantIter iter;
		const gchar *name;
		guint64 id;
		gboolean worn;

		items = character != NULL ? g_variant_get_child_value(character, 10) : NULL;
		if (items == NULL)
			return;
		g_variant_iter_init(&iter, items);
		while (g_variant_iter_next(&iter, "(t&syub)", &id, &name, NULL, NULL, &worn))
			if (!worn)
				vault_row(state, name, NULL, id);
		return;
	}
	player = session != NULL ? lf_session_get_player(session) : NULL;
	for (i = 0; player != NULL && i < lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(player))); i++) {
		LfItem *item = lf_item_collection_get_item(lf_entity_get_items(LF_ENTITY(player)), i);
		g_autofree gchar *label = NULL;

		if (item == NULL || lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY ||
		    lf_equip_table_get_slot(lf_entity_get_equipment(LF_ENTITY(player)), item) != LF_EQUIP_SLOT_NONE)
			continue;
		label = item_label(item);
		vault_row(state, label, item, 0);
	}
}

/* the picker's visible rows show their items' tooltips (LF_TOOLTIP_SOURCE_BANK) */
static void
vault_bind_rows(
	LfUiWindows *w,
	BankState   *state
){
	gboolean vault;
	guint row;

	vault = state->picker.open && (state->picker.purpose == PICK_VAULT || state->picker.purpose == PICK_PACK);
	for (row = 0; row < LF_UI_MAGIC_PICKER_ROWS; row++) {
		g_autofree gchar *name = g_strdup_printf("%s%u", state->picker.list.prefix, row);
		LfUiFrame *frame;
		LfItem *item;
		gint index;

		frame = lf_ui_manager_get_frame(w->ui, name);
		if (frame == NULL)
			continue;
		index = vault ? lf_ui_magic_list_row_index(&state->picker.list, (gint)row) : -1;
		item = index >= 0 && (guint)index < state->vault_rows->len
		       ? (LfItem *)g_ptr_array_index(state->vault_rows, (guint)index) : NULL;
		if (item != NULL)
			lf_ui_item_tooltip_bind(frame, item, LF_TOOLTIP_SOURCE_BANK, NULL, -1);
		else
			lf_ui_item_tooltip_unbind(frame);
	}
}

/* the realm told the vault (or the character) anew: the page follows */
static void
on_world_changed(
	LfOnlineWorld *world,
	guint          opcode,
	gpointer       user_data
){
	LfUiWindows *w;
	BankState *state;

	(void)world;
	w = (LfUiWindows *)user_data;
	state = bank_state(w);
	if (state == NULL || !state->picker.open || !lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_BANK) ||
	    (opcode != LF_ONLINE_OPCODE_VAULT && opcode != LF_ONLINE_OPCODE_CHARACTER))
		return;
	if (state->picker.purpose == PICK_VAULT)
		vault_list(w, state);
	else if (state->picker.purpose == PICK_PACK)
		vault_pack(w, state);
	bank_refresh(w);
}

/* opens the vault page; online, follows the realm's answers */
static void
vault_open(
	LfUiWindows *w,
	BankState   *state
){
	LfOnlineWorld *world;

	world = vault_world(w);
	if (world != NULL && world != state->world) {
		if (state->world != NULL) {
			g_signal_handler_disconnect(state->world, state->world_id);
			g_object_remove_weak_pointer(G_OBJECT(state->world), (gpointer *)&state->world);
		}
		state->world = world;
		g_object_add_weak_pointer(G_OBJECT(world), (gpointer *)&state->world);
		state->world_id = g_signal_connect(world, "changed", G_CALLBACK(on_world_changed), w);
	}
	if (world != NULL)
		lf_online_world_request(world, LF_WORLD_ACTION_VAULT_LIST, 0, NULL, 0);
	vault_list(w, state);
}

/* a row of the vault page picked */
static void
vault_pick(
	LfUiWindows *w,
	BankState   *state,
	gint         purpose,
	gint         index
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfOnlineWorld *world;
	LfBankVault *vault;
	LfPlayer *player;
	guint64 id;

	if (index < 0 || (guint)index >= state->vault_ids->len)
		return;
	session = lf_ui_windows_get_session(w);
	world = vault_world(w);
	vault = session != NULL ? lf_bank_vault_get_for_session(session) : NULL;
	player = session != NULL ? lf_session_get_player(session) : NULL;
	id = g_array_index(state->vault_ids, guint64, (guint)index);
	if (purpose == PICK_VAULT && index == 0 && state->vault_put) {
		vault_pack(w, state);
		return;
	}
	if (world != NULL) {
		/* the realm moves it and tells the vault again */
		if (!lf_online_world_vault_move(world, purpose == PICK_PACK, id))
			lf_ui_magic_popup_message(&state->popup, "You are not online.", -1);
		vault_list(w, state);
		return;
	}
	if (vault == NULL || player == NULL)
		return;
	if (purpose == PICK_PACK) {
		LfItem *item = (LfItem *)g_ptr_array_index(state->vault_rows, (guint)index);

		if (item == NULL || !lf_bank_vault_deposit(vault, state->region, LF_ENTITY(player), item, &error))
			lf_ui_magic_popup_message(&state->popup, error != NULL ? error->message : "Nothing to put in.", -1);
	} else if (!lf_bank_vault_withdraw(vault, state->region, (guint)id, LF_ENTITY(player), &error)) {
		lf_ui_magic_popup_message(&state->popup, error->message, -1);
	}
	vault_list(w, state);
}

/* UpdateLabels */
static void
bank_refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *purse = NULL;
	g_autofree gchar *loan = NULL;
	g_autofree gchar *due_by = NULL;
	BankState *state;
	LfBank *bank;
	gboolean classic;
	guint width;
	guint height;
	guint32 due;

	state = bank_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	bank = session_bank(session);
	if (bank != NULL) {
		account = g_strdup_printf("%d", lf_bank_get_balance(bank, state->region));
		purse = g_strdup_printf("%d", lf_economy_gold_amount(session));
		loan = g_strdup_printf("%d", lf_bank_get_loan(bank, state->region, &due));
		due_by = due_text(due);
	}
	lf_ui_win_set_text(w, "BankWindowAccount", account);
	lf_ui_win_set_text(w, "BankWindowPurse", purse);
	lf_ui_win_set_text(w, "BankWindowLoan", loan);
	lf_ui_win_set_text(w, "BankWindowDue", due_by);

	/* the modern skin (no art) labels the buttons */
	classic = lf_ui_win_image_size(w, BANK_ART, &width, &height);
	lf_ui_magic_set_button_text(w, "BankWindowDepositGold", classic ? NULL : "Deposit");
	lf_ui_magic_set_button_text(w, "BankWindowWithdrawGold", classic ? NULL : "Withdraw");
	lf_ui_magic_set_button_text(w, "BankWindowDepositLoc", classic ? NULL : "Deposit");
	lf_ui_magic_set_button_text(w, "BankWindowWithdrawLoc", classic ? NULL : "Withdraw");
	lf_ui_magic_set_button_text(w, "BankWindowRepay", classic ? NULL : "Repay");
	lf_ui_magic_set_button_text(w, "BankWindowBorrow", classic ? NULL : "Borrow");
	lf_ui_magic_set_button_text(w, "BankWindowBuyHouse", classic ? NULL : "Buy");
	lf_ui_magic_set_button_text(w, "BankWindowSellHouse", classic ? NULL : "Sell");
	lf_ui_magic_set_button_text(w, "BankWindowBuyShip", classic ? NULL : "Buy");
	lf_ui_magic_set_button_text(w, "BankWindowSellShip", classic ? NULL : "Sell");
	lf_ui_magic_set_button_text(w, "BankWindowExit", classic ? NULL : "Exit");
	lf_ui_win_set_shown(w, "BankWindowLabels", !classic);

	lf_ui_magic_set_button_text(w, "BankWindowVault", "Vault");
	lf_ui_win_set_shown(w, "BankWindowVault", vault_shown(w, state));

	lf_ui_magic_prompt_show(w, &state->prompt);
	lf_ui_magic_picker_show(w, &state->picker);
	vault_bind_rows(w, state);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* MakeTransaction with the result (or the reason) in the popup */
static void
transact(
	LfUiWindows       *w,
	BankState         *state,
	LfBankTransaction  transaction,
	gint               amount,
	const gchar       *done
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfBank *bank;

	session = lf_ui_windows_get_session(w);
	bank = session_bank(session);
	if (bank == NULL)
		return;
	if (!lf_bank_transact(bank, session, transaction, state->region, amount, &error))
		lf_ui_magic_popup_message(&state->popup, error->message, -1);
	else if (done != NULL)
		lf_ui_magic_popup_message(&state->popup, done, -1);
}

/* an amount transaction: the prompt asks how much */
static void
ask_amount(
	LfUiWindows       *w,
	BankState         *state,
	LfBankTransaction  transaction,
	const gchar       *question
){
	state->pending = transaction;
	lf_ui_magic_prompt_open(w, &state->prompt, question, "");
}

static void
prompt_ok(
	LfUiWindows *w,
	BankState   *state
){
	const gchar *typed;
	gint64 amount;

	typed = lf_ui_magic_prompt_text(&state->prompt);
	amount = typed != NULL ? g_ascii_strtoll(typed, NULL, 10) : 0;
	lf_ui_magic_prompt_close(w, &state->prompt);
	if (amount < 1 || amount > G_MAXINT)
		return;
	transact(w, state, state->pending, (gint)amount, NULL);
}

/* BuyHouseButton_OnMouseClick and the purchase popup's house list */
static void
pick_house(
	LfUiWindows *w,
	BankState   *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) houses = NULL;
	LfBank *bank;
	guint i;

	session = lf_ui_windows_get_session(w);
	bank = session_bank(session);
	if (bank == NULL)
		return;
	if (lf_bank_owns_house(bank, state->region)) {
		lf_ui_magic_popup_message(&state->popup, "You already own a house in this region.", -1);
		return;
	}
	houses = lf_bank_get_houses_for_sale(bank, session);
	if (houses->len == 0) {
		lf_ui_magic_popup_message(&state->popup, "There are no houses for sale here.", -1);
		return;
	}
	g_array_set_size(state->houses, 0);
	lf_ui_magic_picker_open(&state->picker, PICK_HOUSE, "Houses for sale");
	for (i = 0; i < houses->len; i++) {
		g_autofree gchar *label = NULL;
		LfBuildingInfo *info;

		info = (LfBuildingInfo *)g_ptr_array_index(houses, i);
		label = g_strdup_printf("%s: %d gold", info->name != NULL ? info->name : "House",
		                        lf_bank_get_house_price(bank, session, info->key));
		lf_ui_magic_list_add(&state->picker.list, label, FALSE);
		g_array_append_val(state->houses, info->key);
	}
}

static void
pick_ship(
	LfUiWindows *w,
	BankState   *state
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *small = NULL;
	g_autofree gchar *large = NULL;
	LfLocation *location;
	LfBank *bank;

	session = lf_ui_windows_get_session(w);
	bank = session_bank(session);
	if (bank == NULL)
		return;
	if (lf_bank_owns_ship(bank)) {
		lf_ui_magic_popup_message(&state->popup, "You already own a ship.", -1);
		return;
	}
	location = lf_session_get_world(session) != NULL ?
	           lf_world_get_location(lf_session_get_world(session)) : NULL;
	if (location == NULL || !lf_location_is_port_town(location)) {
		lf_ui_magic_popup_message(&state->popup, "Ships are only sold in port towns.", -1);
		return;
	}
	lf_ui_magic_picker_open(&state->picker, PICK_SHIP, "Ships for sale");
	small = g_strdup_printf("Small ship: %d gold", lf_bank_get_ship_price(0));
	large = g_strdup_printf("Large ship: %d gold", lf_bank_get_ship_price(1));
	lf_ui_magic_list_add(&state->picker.list, small, FALSE);
	lf_ui_magic_list_add(&state->picker.list, large, FALSE);
}

/* the sell offers and the letter deposit ask first */
static void
ask(
	BankState         *state,
	LfBankTransaction  transaction,
	const gchar       *question
){
	state->pending = transaction;
	state->asking = TRUE;
	lf_ui_magic_popup_question(&state->popup, question, "Yes", "No", (gint)transaction);
}

static void
bank_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	BankState *state;
	LfBank *bank;

	(void)args;
	state = bank_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	bank = session_bank(session);

	/* modal overlays: the popup, the prompt, the picker */
	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == BK_POPUP_YES || id == BK_POPUP_NO) {
			gboolean asked;

			asked = state->asking;
			state->asking = FALSE;
			lf_ui_magic_popup_close(&state->popup);
			if (asked && id == BK_POPUP_YES)
				transact(w, state, state->pending, 0, NULL);
		}
	} else if (state->prompt.open) {
		if (id == BK_PROMPT_OK)
			prompt_ok(w, state);
		else if (id == BK_PROMPT_CANCEL)
			lf_ui_magic_prompt_close(w, &state->prompt);
	} else if (state->picker.open) {
		if (id >= BK_PICK_ROW && id < BK_PICK_ROW + LF_UI_MAGIC_PICKER_ROWS) {
			gint index;
			gint purpose;

			index = lf_ui_magic_list_row_index(&state->picker.list, id - BK_PICK_ROW);
			purpose = state->picker.purpose;
			/* the gaps unit (G4): the vault page stays open */
			if (purpose == PICK_VAULT || purpose == PICK_PACK) {
				vault_pick(w, state, purpose, index);
				if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_BANK))
					bank_refresh(w);
				return;
			}
			lf_ui_magic_picker_close(&state->picker);
			if (index >= 0 && purpose == PICK_HOUSE && (guint)index < state->houses->len)
				transact(w, state, LF_BANK_TRANSACTION_BUY_HOUSE,
				         g_array_index(state->houses, gint, index), "The house is yours.");
			else if (index >= 0 && purpose == PICK_SHIP)
				transact(w, state, LF_BANK_TRANSACTION_BUY_SHIP, index, "The ship is yours.");
		} else if (id == BK_PICK_UP) {
			lf_ui_magic_list_scroll(&state->picker.list, -1);
		} else if (id == BK_PICK_DOWN) {
			lf_ui_magic_list_scroll(&state->picker.list, 1);
		} else if (id == BK_PICK_CANCEL) {
			/* back from the items to put in: the vault again */
			if (state->picker.purpose == PICK_PACK)
				vault_list(w, state);
			else
				lf_ui_magic_picker_close(&state->picker);
		}
	} else {
		switch (id) {
		case BK_DEPOSIT_GOLD:
			ask_amount(w, state, LF_BANK_TRANSACTION_DEPOSIT_GOLD, "Deposit how much gold?");
			break;
		case BK_WITHDRAW_GOLD:
			ask_amount(w, state, LF_BANK_TRANSACTION_WITHDRAW_GOLD, "Withdraw how much gold?");
			break;
		case BK_DEPOSIT_LOC:
			ask(state, LF_BANK_TRANSACTION_DEPOSIT_LOC, "Deposit all your letters of credit?");
			break;
		case BK_WITHDRAW_LOC:
			ask_amount(w, state, LF_BANK_TRANSACTION_WITHDRAW_LOC, "A letter of credit for how much?");
			break;
		case BK_REPAY:
			if (bank != NULL && lf_bank_get_loan(bank, state->region, NULL) > 0)
				ask_amount(w, state, LF_BANK_TRANSACTION_REPAY_LOAN, "Repay how much?");
			break;
		case BK_BORROW:
			if (bank != NULL && lf_bank_has_defaulted(bank, state->region)) {
				lf_ui_magic_popup_message(&state->popup,
				                          "You have defaulted on a loan here; the bank lends you nothing.", -1);
			} else if (bank != NULL && lf_bank_get_loan(bank, state->region, NULL) > 0) {
				lf_ui_magic_popup_message(&state->popup, "You already have a loan here.", -1);
			} else if (bank != NULL) {
				g_autofree gchar *question = NULL;

				question = g_strdup_printf("Borrow how much (at most %d)?",
				                           lf_bank_get_max_loan(bank, session, state->region));
				ask_amount(w, state, LF_BANK_TRANSACTION_LOAN, question);
			}
			break;
		case BK_BUY_HOUSE:
			pick_house(w, state);
			break;
		case BK_SELL_HOUSE:
			if (bank != NULL && lf_bank_owns_house(bank, state->region))
				ask(state, LF_BANK_TRANSACTION_SELL_HOUSE, "Sell your house to the bank?");
			break;
		case BK_BUY_SHIP:
			pick_ship(w, state);
			break;
		case BK_SELL_SHIP:
			if (bank != NULL && lf_bank_owns_ship(bank)) {
				g_autofree gchar *question = NULL;

				question = g_strdup_printf("Sell your ship to the bank for %d gold?",
				                           lf_bank_get_ship_price(lf_bank_get_ship(bank)) * 85 / 100);
				ask(state, LF_BANK_TRANSACTION_SELL_SHIP, question);
			}
			break;
		case BK_VAULT:
			if (vault_shown(w, state))
				vault_open(w, state);
			break;
		case BK_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_BANK);
			return;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_BANK))
		bank_refresh(w);
}

static void
bank_on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	BankState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = bank_state(w);
	if (state != NULL) {
		lf_ui_magic_prompt_close(w, &state->prompt);
		lf_ui_magic_popup_close(&state->popup);
		lf_ui_magic_picker_close(&state->picker);
		state->asking = FALSE;
	}
	lf_ui_windows_state_unref(w);
}

static void
bank_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	lf_ui_magic_button(w, parent, name, x, y, width, height, bank_action, id, error);
}

/* the row captions of the modern skin (the art has them) */
static void
build_captions(
	LfUiWindows  *w,
	LfUiFrame    *art,
	GError      **error
){
	static const struct {
		const gchar *name;
		const gchar *text;
		gfloat       y;
	} rows[] = {
		{ "BankWindowCaptionAccount", "Account:", 14.0f },
		{ "BankWindowCaptionPurse", "Gold carried:", 24.0f },
		{ "BankWindowCaptionLoan", "Loan due:", 34.0f },
		{ "BankWindowCaptionDue", "Due by:", 44.0f },
		{ "BankWindowCaptionGold", "Gold", 58.0f },
		{ "BankWindowCaptionLetters", "Letters of credit", 76.0f },
		{ "BankWindowCaptionLoans", "Loans", 94.0f },
		{ "BankWindowCaptionHouse", "House", 112.0f },
		{ "BankWindowCaptionShip", "Ship", 130.0f },
	};
	LfUiFrame *labels;
	guint i;

	labels = lf_ui_win_make(w, "Frame", "BankWindowLabels", art, error);
	if (labels == NULL)
		return;
	lf_ui_frame_set_all_points(labels, NULL);
	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		LfUiFrame *label;

		label = lf_ui_magic_label(w, labels, rows[i].name, 8.0f, rows[i].y, LF_UI_JUSTIFY_LEFT, error);
		if (label != NULL)
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(label), rows[i].text);
	}
}

/*
 * lf_ui_bank_window_create:
 * BankWindow (dimmed) > BankWindowPanel (320x200) > BankWindowArt
 * (225x181, centred) with BankWindowAccount, BankWindowPurse,
 * BankWindowLoan, BankWindowDue and the ten transaction buttons and
 * BankWindowExit at DFU's rectangles; the prompt, picker and popup.
 */
LfUiFrame *
lf_ui_bank_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *art;
	BankState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_BANK_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_BANK_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(BankState, 1);
	state->region = -1;
	state->houses = g_array_new(FALSE, FALSE, sizeof(gint));
	state->vault_rows = g_ptr_array_new_with_free_func(row_item_free);
	state->vault_ids = g_array_new(FALSE, FALSE, sizeof(guint64));
	lf_ui_magic_prompt_init(&state->prompt, "BankWindow", BANK_DIGITS);
	lf_ui_magic_popup_init(&state->popup, "BankWindow");
	lf_ui_magic_picker_init(&state->picker, "BankWindowPicker");
	lf_ui_win_set_state(&w->bank_state, &w->bank_state_free, state, bank_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_BANK_WINDOW_NAME, 0.5f, &panel, &local);
	art = NULL;
	if (panel != NULL)
		art = lf_ui_win_make(w, "Texture", "BankWindowArt", panel, &local);
	if (art != NULL) {
		lf_ui_frame_set_point(art, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(art, BANK_W, BANK_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(art), BANK_ART);
		lf_ui_frame_set_mouse_enabled(art, TRUE);
	}
	build_captions(w, art, &local);
	lf_ui_magic_label(w, art, "BankWindowAccount", 150.0f, 14.0f, LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, art, "BankWindowPurse", 156.0f, 24.0f, LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, art, "BankWindowLoan", 96.0f, 34.0f, LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, art, "BankWindowDue", 71.0f, 44.0f, LF_UI_JUSTIFY_LEFT, &local);
	bank_button(w, art, "BankWindowDepositGold", 120.0f, 58.0f, 45.0f, 8.0f, BK_DEPOSIT_GOLD, &local);
	bank_button(w, art, "BankWindowWithdrawGold", 172.0f, 58.0f, 45.0f, 8.0f, BK_WITHDRAW_GOLD, &local);
	bank_button(w, art, "BankWindowDepositLoc", 120.0f, 76.0f, 45.0f, 8.0f, BK_DEPOSIT_LOC, &local);
	bank_button(w, art, "BankWindowWithdrawLoc", 172.0f, 76.0f, 45.0f, 8.0f, BK_WITHDRAW_LOC, &local);
	bank_button(w, art, "BankWindowRepay", 120.0f, 94.0f, 45.0f, 8.0f, BK_REPAY, &local);
	bank_button(w, art, "BankWindowBorrow", 172.0f, 94.0f, 45.0f, 8.0f, BK_BORROW, &local);
	bank_button(w, art, "BankWindowBuyHouse", 120.0f, 112.0f, 45.0f, 8.0f, BK_BUY_HOUSE, &local);
	bank_button(w, art, "BankWindowSellHouse", 172.0f, 112.0f, 45.0f, 8.0f, BK_SELL_HOUSE, &local);
	bank_button(w, art, "BankWindowBuyShip", 120.0f, 130.0f, 45.0f, 8.0f, BK_BUY_SHIP, &local);
	bank_button(w, art, "BankWindowSellShip", 172.0f, 130.0f, 45.0f, 8.0f, BK_SELL_SHIP, &local);
	bank_button(w, art, "BankWindowExit", 92.0f, 159.0f, 40.0f, 19.0f, BK_EXIT, &local);
	/* the gaps unit (G4): the vault page (shown with wallet.bank-vault) */
	bank_button(w, art, "BankWindowVault", 140.0f, 159.0f, 40.0f, 19.0f, BK_VAULT, &local);

	lf_ui_magic_prompt_build(w, panel, &state->prompt, bank_prompt, bank_action, BK_PROMPT_OK,
	                         BK_PROMPT_CANCEL, &local);
	lf_ui_magic_picker_build(w, panel, &state->picker, bank_action, BK_PICK_ROW, BK_PICK_CANCEL,
	                         BK_PICK_UP, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, bank_action, BK_POPUP_YES, BK_POPUP_NO,
	                        BK_POPUP_NO, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_BANK_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, bank_on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	bank_refresh(w);
	return root;
}

/*
 * lf_ui_bank_window_open:
 * The bank of @region (-1: the player's region, DFU's
 * PlayerGPS.CurrentRegionIndex).
 */
gboolean
lf_ui_bank_window_open(
	LfUiManager  *ui,
	gint          region,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	BankState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? bank_state(w) : NULL;
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_bank_window_open: the window is not installed");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	state->region = region >= 0 ? region : lf_economy_player_region(session);
	if (state->region < 0 || state->region >= LF_REGION_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no bank here.");
		return FALSE;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_BANK)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_bank_window_open: the window is not installed");
		return FALSE;
	}
	bank_refresh(w);
	return TRUE;
}
