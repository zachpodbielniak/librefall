/*
 * lf-bank.c - accounts, letters of credit, loans, houses and ships
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/DaggerfallBankManager.cs (accounts per region, DepositGold,
 * WithdrawGold, DepositAll_LOC, Withdraw_LOC with its commission,
 * BorrowLoan, RepayLoan, PurchaseHouse, SellHouse, PurchaseShip,
 * SellShip, GetHousePrice), Game/LoanChecker.cs (reminders and
 * defaults), FormulaHelper.CalculateMaxBankLoan and
 * CalculateBankLoanRepayment, and the button rules of
 * Game/UserInterfaceWindows/DaggerfallBankingWindow.cs (a defaulted or
 * open loan refuses another, one house per region, ships only in port
 * towns).
 *
 * Purchases draw on the purse (gold pieces, then letters of credit) and
 * then on the region's account, as DFU's DeductGoldAmount followed by
 * the account.  A house remembers its town and its price; selling a
 * deed returns 85 % of the price to the account.  Owning a ship sets
 * the travel lane's flag (lf_travel_set_owns_ship()).  Numbers are in
 * data/tables/shops.yaml ("bank").  See docs/economy/banks.org.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"

#include <string.h>

/* one region's account */
typedef struct {
	gint      gold;
	gint      loan;
	guint32   due;        /* classic minute, 0 without a loan */
	gboolean  defaulted;
	gboolean  has_house;
	gint      house_key;
	gint      house_price;
	gint      house_map_x;
	gint      house_map_y;
	gchar    *house_town;
} Account;

struct _LfBank {
	GObject  parent_instance;

	Account  accounts[LF_REGION_COUNT];
	gint     ship;         /* LfBankShip-like: -1 none, 0 small, 1 large */
	guint32  last_check;   /* classic minute of the last loan check, 0 none */
};

G_DEFINE_FINAL_TYPE(LfBank, lf_bank, G_TYPE_OBJECT)

static void
clear_accounts(LfBank *self)
{
	guint i;

	for (i = 0; i < LF_REGION_COUNT; i++) {
		g_clear_pointer(&self->accounts[i].house_town, g_free);
		memset(&self->accounts[i], 0, sizeof(Account));
	}
	self->ship = -1;
	self->last_check = 0;
}

static void
lf_bank_finalize(GObject *object)
{
	clear_accounts(LF_BANK(object));
	G_OBJECT_CLASS(lf_bank_parent_class)->finalize(object);
}

static void
lf_bank_class_init(LfBankClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_bank_finalize;
}

static void
lf_bank_init(LfBank *self)
{
	self->ship = -1;
}

LfBank *
lf_bank_new(void)
{
	return (LfBank *)g_object_new(LF_TYPE_BANK, NULL);
}

void
lf_bank_reset(LfBank *self)
{
	g_return_if_fail(LF_IS_BANK(self));

	clear_accounts(self);
}

/* the account of @region, NULL outside 0 .. LF_REGION_COUNT - 1 */
static Account *
account(
	LfBank *self,
	gint    region
){
	if (region < 0 || region >= LF_REGION_COUNT)
		return NULL;
	return &self->accounts[region];
}

static gboolean refuse(GError **error, const gchar *message);

/*
 * account_can_add:
 * @amount fits in the account without wrapping past G_MAXINT.  A
 * negative amount does not.
 */
static gboolean
account_can_add(
	const Account *a,
	gint           amount
){
	return amount >= 0 && (gint64)a->gold <= (gint64)G_MAXINT - (gint64)amount;
}

/* credits @amount, or refuses when the account would wrap */
static gboolean
account_add(
	Account *a,
	gint     amount,
	GError **error
){
	if (!account_can_add(a, amount))
		return refuse(error, "The account cannot hold that much gold.");
	a->gold += amount;
	return TRUE;
}

/* M13 (U13.5): the estate's payments into and out of an account */
gboolean
lf_bank_add_balance(
	LfBank *self,
	gint    region,
	gint    amount
){
	Account *a;
	gint64 gold;

	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	a = account(self, region);
	if (a == NULL)
		return FALSE;
	gold = (gint64)a->gold + amount;
	if (gold < 0 || gold > G_MAXINT)
		return FALSE;
	a->gold = (gint)gold;
	return TRUE;
}

static gint
bank_int(
	const gchar *key,
	gint         fallback
){
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("bank/%s", key);
	return lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, path, fallback);
}

static gboolean
refuse(
	GError      **error,
	const gchar  *message
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, message);
	return FALSE;
}

/* --- queries --- */

gint
lf_bank_get_balance(
	LfBank *self,
	gint    region
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), 0);

	a = account(self, region);
	return a != NULL ? a->gold : 0;
}

gint
lf_bank_get_loan(
	LfBank  *self,
	gint     region,
	guint32 *due
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), 0);

	a = account(self, region);
	if (due != NULL)
		*due = a != NULL ? a->due : 0;
	return a != NULL ? a->loan : 0;
}

gboolean
lf_bank_has_defaulted(
	LfBank *self,
	gint    region
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	a = account(self, region);
	return a != NULL && a->defaulted;
}

/* CalculateMaxBankLoan: the player's level times 50 000 */
gint
lf_bank_get_max_loan(
	LfBank    *self,
	LfSession *session,
	gint       region
){
	LfEntity *player;
	gint per_level;

	g_return_val_if_fail(LF_IS_BANK(self), 0);

	(void)region;
	player = lf_economy_player(session);
	/* G9: Roleplay and Realism's loan size, economy.loan-per-level (the
	 * classic 50 000 by default; 0 would lend nothing, so it reads as
	 * the table's) */
	per_level = bank_int("loan-max-per-level", 50000);
	if (session != NULL && lf_session_get_config(session) != NULL) {
		gint option;

		option = 0;
		g_object_get(lf_session_get_config(session), "economy-loan-per-level", &option, NULL);
		if (option > 0)
			per_level = option;
	}
	return (player != NULL ? MAX(lf_entity_get_level(player), 1) : 1) * per_level;
}

gboolean
lf_bank_owns_house(
	LfBank *self,
	gint    region
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	a = account(self, region);
	return a != NULL && a->has_house;
}

gint
lf_bank_get_house_key(
	LfBank *self,
	gint    region
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), LF_BUILDING_KEY_NONE);

	a = account(self, region);
	return a != NULL && a->has_house ? a->house_key : LF_BUILDING_KEY_NONE;
}

const gchar *
lf_bank_get_house_town(
	LfBank *self,
	gint    region
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), NULL);

	a = account(self, region);
	return a != NULL && a->has_house ? a->house_town : NULL;
}

gboolean
lf_bank_owns_ship(LfBank *self)
{
	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	return self->ship >= 0;
}

gint
lf_bank_get_ship(LfBank *self)
{
	g_return_val_if_fail(LF_IS_BANK(self), -1);

	return self->ship;
}

/* shipPrices of a ship type, 0 for none */
static gint
ship_price(gint ship)
{
	g_autoptr(GArray) prices = NULL;

	prices = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "bank/ship-prices");
	if (ship < 0 || (guint)ship >= prices->len)
		return 0;
	return g_array_index(prices, gint, ship);
}

gint
lf_bank_get_ship_price(gint ship)
{
	return ship_price(ship);
}

/* deedSellMult */
static gint
sell_price(gint price)
{
	return (gint)((gint64)price * bank_int("deed-sell-percent", 85) / 100);
}

/*
 * lf_bank_get_house_price:
 * GetHousePrice: the radius of the building's exterior model (its first
 * exterior model record, as DFU's BuildingSummary.ModelID) times 1280.
 * The building must stand in the player's current town.
 */
gint
lf_bank_get_house_price(
	LfBank    *self,
	LfSession *session,
	gint       key
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfRmbModelRecord *models;
	LfLocation *location;
	LfBlocksFile *blocks;
	LfWorld *world;
	LfMesh *mesh;
	const gchar *name;
	guint block_x;
	guint block_y;
	guint record;
	guint n_models;
	guint index;

	g_return_val_if_fail(LF_IS_BANK(self), 0);

	world = session != NULL ? lf_session_get_world(session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	blocks = world != NULL ? lf_world_get_blocks(world) : NULL;
	if (location == NULL || blocks == NULL || key == LF_BUILDING_KEY_NONE)
		return 0;
	lf_building_directory_split_key(key, &block_x, &block_y, &record);
	name = lf_location_get_block_name(location, block_x, block_y);
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index))
		return 0;
	block = lf_blocks_file_get_rmb(blocks, index, &error);
	if (block == NULL)
		return 0;
	models = lf_rmb_block_get_models(block, record, LF_RMB_BLOCK_PART_EXTERIOR, &n_models);
	if (models == NULL || n_models == 0)
		return 0;
	mesh = lf_assets_get_mesh(lf_session_get_assets(session), models[0].model_id_num, &error);
	if (mesh == NULL)
		return 0;
	/* the original model's size: a replacement look never changes a price */
	return (gint)(lf_mesh_get_radius(lf_mesh_get_original(mesh)) *
	              (gfloat)bank_int("house-price-per-radius", 1280));
}

/*
 * lf_bank_get_houses_for_sale:
 * The town's houses for sale: the building directory's, then the
 * economy's own records of buildings the directory does not know.
 */
GPtrArray *
lf_bank_get_houses_for_sale(
	LfBank    *self,
	LfSession *session
){
	LfBuildingDirectory *buildings;
	LfEconomy *economy;
	GPtrArray *out;

	g_return_val_if_fail(LF_IS_BANK(self), NULL);

	out = g_ptr_array_new();
	if (session == NULL)
		return out;
	buildings = lf_session_get_buildings(session);
	if (buildings != NULL) {
		g_autoptr(GPtrArray) found = NULL;
		guint i;

		found = lf_building_directory_find_by_type(buildings, LF_BUILDING_TYPE_HOUSE_FOR_SALE);
		for (i = 0; found != NULL && i < found->len; i++)
			g_ptr_array_add(out, g_ptr_array_index(found, i));
	}
	economy = lf_session_get_economy(session);
	if (economy != NULL) {
		g_autoptr(GPtrArray) known = NULL;
		guint i;

		known = lf_economy_get_buildings(economy);
		for (i = 0; i < known->len; i++) {
			LfBuildingInfo *info;

			info = (LfBuildingInfo *)g_ptr_array_index(known, i);
			if (info->building_type == LF_BUILDING_TYPE_HOUSE_FOR_SALE)
				g_ptr_array_add(out, info);
		}
	}
	return out;
}

/* --- paying for purchases: the purse first, then the account --- */

static void
pay_from_purse_and_account(
	LfSession *session,
	Account   *a,
	gint       price
){
	gint rest;

	rest = lf_economy_deduct_gold(session, price);
	a->gold -= rest;
}

/* --- transactions --- */

static gboolean
deposit_gold(
	Account    *a,
	LfSession  *session,
	gint        amount,
	GError    **error
){
	LfEntity *player;

	player = lf_economy_player(session);
	if (player == NULL || amount > lf_entity_get_gold(player))
		return refuse(error, "You do not have that much gold.");
	if (!account_add(a, amount, error))
		return FALSE;
	lf_entity_set_gold(player, lf_entity_get_gold(player) - amount);
	return TRUE;
}

static gboolean
withdraw_gold(
	Account    *a,
	LfSession  *session,
	gint        amount,
	GError    **error
){
	LfEntity *player;

	player = lf_economy_player(session);
	if (player == NULL)
		return refuse(error, "There is no one to hand the gold to.");
	if (amount > a->gold)
		return refuse(error, "Your account does not hold that much.");
	if (!lf_economy_can_carry(session, (gdouble)amount /
	                          (gdouble)MAX(lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE,
	                                                            "gold-pieces-per-kg", 400), 1)))
		return refuse(error, "You cannot carry that much gold.");
	/* G9: the purse (wallet.enabled) caps what the bank hands over */
	if (lf_combat_feel_get_for_session(session) != NULL &&
	    lf_combat_feel_get_wallet_room(lf_combat_feel_get_for_session(session)) >= 0 &&
	    amount > lf_combat_feel_get_wallet_room(lf_combat_feel_get_for_session(session))) {
		g_autofree gchar *message = NULL;

		message = g_strdup_printf("Your purse holds only %d more gold.",
		                          lf_combat_feel_get_wallet_room(lf_combat_feel_get_for_session(session)));
		return refuse(error, message);
	}
	/* the purse is a gint: a sum past G_MAXINT used to wrap, often to 0 */
	if ((gint64)lf_entity_get_gold(player) > (gint64)G_MAXINT - (gint64)amount)
		return refuse(error, "Your purse cannot hold that much gold.");
	a->gold -= amount;
	lf_entity_set_gold(player, (gint)((gint64)lf_entity_get_gold(player) + (gint64)amount));
	return TRUE;
}

/* DepositAll_LOC: every letter of credit into the account */
static gboolean
deposit_letters(
	Account    *a,
	LfSession  *session,
	GError    **error
){
	g_autoptr(GPtrArray) letters = NULL;
	LfItemCollection *items;
	LfEntity *player;
	guint i;

	player = lf_economy_player(session);
	if (player == NULL)
		return refuse(error, "There is no one to deposit for.");
	items = lf_entity_get_items(player);
	letters = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_economy_is_letter_of_credit(item))
			g_ptr_array_add(letters, g_object_ref(item));
	}
	/* refuse the whole deposit before moving a letter that would wrap */
	{
		gint64 next;

		next = a->gold;
		for (i = 0; i < letters->len; i++) {
			gint value;

			value = lf_item_get_value(LF_ITEM(g_ptr_array_index(letters, i)));
			if (value < 0 || next > (gint64)G_MAXINT - (gint64)value)
				return refuse(error, "The account cannot hold that much gold.");
			next += value;
		}
		a->gold = (gint)next;
	}
	for (i = 0; i < letters->len; i++) {
		LfItem *letter;

		letter = LF_ITEM(g_ptr_array_index(letters, i));
		lf_item_collection_remove(items, letter);
		lf_economy_inventory_changed(session, "bank", letter);
	}
	return TRUE;
}

/* Withdraw_LOC: at least 100 gold, a 1 % commission from the account */
static gboolean
withdraw_letter(
	Account    *a,
	LfSession  *session,
	gint        amount,
	GError    **error
){
	g_autoptr(LfItem) letter = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	gint total;

	player = lf_economy_player(session);
	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	if (player == NULL || templates == NULL)
		return refuse(error, "There is no one to write the letter for.");
	total = (gint)((gint64)amount * (100 + bank_int("letter-commission-percent", 1)) / 100);
	if (total > a->gold)
		return refuse(error, "Your account does not hold that much with the commission.");
	if (amount < bank_int("letter-minimum", 100))
		return refuse(error, "Letters of credit are written for 100 gold or more.");
	letter = lf_economy_new_letter_of_credit(templates, amount);
	if (letter == NULL)
		return refuse(error, "The bank has no letters of credit.");
	a->gold -= total;
	lf_item_collection_add(lf_entity_get_items(player), letter);
	lf_economy_inventory_changed(session, "bank", letter);
	return TRUE;
}

/* BorrowLoan with the window's checks */
static gboolean
borrow(
	LfBank     *self,
	Account    *a,
	LfSession  *session,
	gint        region,
	gint        amount,
	GError    **error
){
	gint interest;

	if (a->defaulted)
		return refuse(error, "You have defaulted on a loan here; the bank lends you nothing.");
	if (a->loan > 0)
		return refuse(error, "You already have a loan here.");
	if (amount < bank_int("loan-minimum", 100))
		return refuse(error, "The bank lends no less than 100 gold.");
	if (amount > lf_bank_get_max_loan(self, session, region))
		return refuse(error, "The bank will not lend you that much.");
	if (!account_can_add(a, amount))
		return refuse(error, "The account cannot hold that much gold.");
	interest = bank_int("loan-interest-percent", 10);
	a->loan += (gint)((gdouble)amount + (gdouble)amount * (gdouble)interest / 100.0);
	a->gold += amount;
	a->due = lf_economy_now(session) + (guint32)bank_int("loan-term-minutes", 518400);
	return TRUE;
}

/* RepayLoan from the purse and the account (the purse first) */
static gboolean
repay(
	Account    *a,
	LfSession  *session,
	gint        amount,
	gboolean    account_only,
	GError    **error
){
	gint available;
	gint rest;

	if (a->loan <= 0)
		return refuse(error, "You have no loan here.");
	available = a->gold;
	if (!account_only)
		available = (gint)MIN((gint64)available + lf_economy_gold_amount(session), (gint64)G_MAXINT);
	if (amount > available)
		return refuse(error, "You do not have that much gold.");
	if (amount > a->loan)
		amount = a->loan;
	a->loan -= amount;
	rest = account_only ? amount : lf_economy_deduct_gold(session, amount);
	if (rest > 0)
		a->gold -= rest;
	if (a->loan <= 0) {
		a->loan = 0;
		a->due = 0;
	}
	return TRUE;
}

/* PurchaseHouse of a house for sale in the current town */
static gboolean
buy_house(
	LfBank     *self,
	Account    *a,
	LfSession  *session,
	gint        key,
	GError    **error
){
	g_autoptr(GPtrArray) houses = NULL;
	const LfBuildingInfo *house;
	LfLocation *location;
	LfWorld *world;
	gint price;
	gint map_x;
	gint map_y;
	guint i;

	if (a->has_house)
		return refuse(error, "You already own a house in this region.");
	houses = lf_bank_get_houses_for_sale(self, session);
	house = NULL;
	for (i = 0; i < houses->len; i++) {
		LfBuildingInfo *info;

		info = (LfBuildingInfo *)g_ptr_array_index(houses, i);
		if (key <= 0 || info->key == key) {
			house = info;
			break;
		}
	}
	if (house == NULL)
		return refuse(error, "There are no houses for sale here.");
	price = lf_bank_get_house_price(self, session, house->key);
	if (price <= 0)
		return refuse(error, "The bank cannot price that house.");
	if ((gint64)price > (gint64)lf_economy_gold_amount(session) + (gint64)a->gold)
		return refuse(error, "You do not have enough gold.");

	pay_from_purse_and_account(session, a, price);
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	map_x = -1;
	map_y = -1;
	if (world != NULL)
		lf_world_get_map_pixel(world, &map_x, &map_y);
	a->has_house = TRUE;
	a->house_key = house->key;
	a->house_price = price;
	a->house_map_x = map_x;
	a->house_map_y = map_y;
	g_free(a->house_town);
	a->house_town = g_strdup(location != NULL ? lf_location_get_name(location) : NULL);
	if (lf_session_get_buildings(session) != NULL)
		lf_building_directory_mark_discovered(lf_session_get_buildings(session), house->key);
	return TRUE;
}

static gboolean
sell_house(
	Account    *a,
	GError    **error
){
	if (!a->has_house)
		return refuse(error, "You own no house in this region.");
	if (!account_add(a, sell_price(a->house_price), error))
		return FALSE;
	a->has_house = FALSE;
	a->house_key = 0;
	a->house_price = 0;
	g_clear_pointer(&a->house_town, g_free);
	return TRUE;
}

/* the travel lane's ship flag follows the bank */
static void
sync_travel(
	LfBank    *self,
	LfSession *session
){
	LfTravel *travel;

	travel = session != NULL ? lf_session_get_travel(session) : NULL;
	if (travel != NULL)
		lf_travel_set_owns_ship(travel, self->ship >= 0);
}

void
lf_bank_sync_travel(
	LfBank    *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_BANK(self));

	sync_travel(self, session);
}

static gboolean
buy_ship(
	LfBank     *self,
	Account    *a,
	LfSession  *session,
	gint        ship,
	GError    **error
){
	LfWorld *world;
	LfLocation *location;
	gint price;

	if (self->ship >= 0)
		return refuse(error, "You already own a ship.");
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL || !lf_location_is_port_town(location))
		return refuse(error, "Ships are only sold in port towns.");
	if (ship != 1)
		ship = 0;
	price = ship_price(ship);
	if ((gint64)price > (gint64)lf_economy_gold_amount(session) + (gint64)a->gold)
		return refuse(error, "You do not have enough gold.");
	pay_from_purse_and_account(session, a, price);
	self->ship = ship;
	sync_travel(self, session);
	return TRUE;
}

static gboolean
sell_ship(
	LfBank     *self,
	Account    *a,
	LfSession  *session,
	GError    **error
){
	if (self->ship < 0)
		return refuse(error, "You own no ship.");
	if (!account_add(a, sell_price(ship_price(self->ship)), error))
		return FALSE;
	self->ship = -1;
	sync_travel(self, session);
	return TRUE;
}

/*
 * lf_bank_transact:
 * DaggerfallBankManager.MakeTransaction.  For BUY_HOUSE @amount is the
 * building key of the house (0 or less: the first for sale); for
 * BUY_SHIP the ship (1 large, anything else small).
 */
gboolean
lf_bank_transact(
	LfBank             *self,
	LfSession          *session,
	LfBankTransaction   transaction,
	gint                region,
	gint                amount,
	GError            **error
){
	Account *a;

	g_return_val_if_fail(LF_IS_BANK(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	a = account(self, region);
	if (a == NULL)
		return refuse(error, "There is no bank here.");
	switch (transaction) {
	case LF_BANK_TRANSACTION_DEPOSIT_GOLD:
	case LF_BANK_TRANSACTION_WITHDRAW_GOLD:
	case LF_BANK_TRANSACTION_WITHDRAW_LOC:
	case LF_BANK_TRANSACTION_LOAN:
	case LF_BANK_TRANSACTION_REPAY_LOAN:
		if (amount < 1)
			return refuse(error, "Name an amount of gold.");
		break;
	default:
		break;
	}

	switch (transaction) {
	case LF_BANK_TRANSACTION_DEPOSIT_GOLD:
		return deposit_gold(a, session, amount, error);
	case LF_BANK_TRANSACTION_WITHDRAW_GOLD:
		return withdraw_gold(a, session, amount, error);
	case LF_BANK_TRANSACTION_DEPOSIT_LOC:
		return deposit_letters(a, session, error);
	case LF_BANK_TRANSACTION_WITHDRAW_LOC:
		return withdraw_letter(a, session, amount, error);
	case LF_BANK_TRANSACTION_LOAN:
		return borrow(self, a, session, region, amount, error);
	case LF_BANK_TRANSACTION_REPAY_LOAN:
		return repay(a, session, amount, FALSE, error);
	case LF_BANK_TRANSACTION_BUY_HOUSE:
		return buy_house(self, a, session, amount, error);
	case LF_BANK_TRANSACTION_SELL_HOUSE:
		return sell_house(a, error);
	case LF_BANK_TRANSACTION_BUY_SHIP:
		return buy_ship(self, a, session, amount, error);
	case LF_BANK_TRANSACTION_SELL_SHIP:
		return sell_ship(self, a, session, error);
	default:
		return refuse(error, "The bank does not do that.");
	}
}

/*
 * lf_bank_check_loans:
 * LoanChecker: an overdue loan is first paid off the region's account;
 * what stays unpaid defaults the loan once (the region's legal
 * reputation falls by the loan default loss through the crime system).
 * Loans not yet due remind the player 6, 3 and 1 months before.
 */
guint
lf_bank_check_loans(
	LfBank    *self,
	LfSession *session
){
	g_autoptr(GArray) reminders = NULL;
	guint32 now;
	guint defaulted;
	gint region;

	g_return_val_if_fail(LF_IS_BANK(self), 0);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);

	now = lf_economy_now(session);
	reminders = lf_economy_table_ints(LF_ECONOMY_SHOPS_TABLE, "bank/loan-reminder-months");
	defaulted = 0;
	for (region = 0; region < LF_REGION_COUNT; region++) {
		Account *a;

		a = &self->accounts[region];
		if (a->due == 0 || a->loan <= 0)
			continue;

		/* --- overdue: the account pays what it can, the rest defaults --- */
		if (a->due < now) {
			gint transfer;

			transfer = MIN(a->loan, a->gold);
			if (transfer > 0)
				repay(a, session, transfer, TRUE, NULL);
			if (a->loan <= 0 || a->defaulted)
				continue;
			a->defaulted = TRUE;
			defaulted++;
			if (session != NULL && lf_session_get_crime(session) != NULL)
				lf_crime_system_change_legal_reputation(lf_session_get_crime(session), region,
				                                        -bank_int("loan-default-reputation-loss", 10),
				                                        "loan-default");
			if (session != NULL)
				lf_session_post_message(session, "You have defaulted on a loan.");
			continue;
		}

		/* --- reminders as the months run out --- */
		if (self->last_check != 0 && session != NULL) {
			glong before;
			glong left;
			guint i;

			before = (glong)(a->due - MIN(self->last_check, a->due)) /
			         (glong)LF_ECONOMY_MINUTES_PER_MONTH;
			left = (glong)(a->due - now) / (glong)LF_ECONOMY_MINUTES_PER_MONTH;
			for (i = 0; i < reminders->len; i++) {
				glong month;

				month = (glong)g_array_index(reminders, gint, i);
				if (before >= month && left < month) {
					g_autofree gchar *text = NULL;

					text = g_strdup_printf("Your loan of %d gold is due in %ld month%s.",
					                       a->loan, left + 1, left == 0 ? "" : "s");
					lf_session_post_message(session, text);
					break;
				}
			}
		}
	}
	self->last_check = now;
	return defaulted;
}

/* --- state (part of the economy's section) --- */

GVariant *
lf_bank_save_state(LfBank *self)
{
	GVariantBuilder builder;
	GVariantBuilder accounts;
	guint i;

	g_return_val_if_fail(LF_IS_BANK(self), NULL);

	g_variant_builder_init(&accounts, G_VARIANT_TYPE("a(iiiubiiiis)"));
	for (i = 0; i < LF_REGION_COUNT; i++) {
		Account *a;

		a = &self->accounts[i];
		if (a->gold == 0 && a->loan == 0 && a->due == 0 && !a->defaulted && !a->has_house)
			continue;
		g_variant_builder_add(&accounts, "(iiiubiiiis)", (gint32)i, a->gold, a->loan, a->due,
		                      a->defaulted, a->has_house ? a->house_key : LF_BUILDING_KEY_NONE,
		                      a->house_price, a->house_map_x, a->house_map_y,
		                      a->house_town != NULL ? a->house_town : "");
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "accounts", g_variant_builder_end(&accounts));
	g_variant_builder_add(&builder, "{sv}", "ship", g_variant_new_int32(self->ship));
	g_variant_builder_add(&builder, "{sv}", "last-check", g_variant_new_uint32(self->last_check));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_bank_restore_state:
 * The accounts are checked before anything changes (regions in range,
 * no negative loans); an absent field keeps its empty default.
 */
gboolean
lf_bank_restore_state(
	LfBank    *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) accounts = NULL;
	GVariantIter iter;
	gint32 region;
	gint32 gold;
	gint32 loan;
	guint32 due;
	gboolean defaulted;
	gint32 house;
	gint32 price;
	gint32 map_x;
	gint32 map_y;
	const gchar *town;
	gint32 ship;
	guint32 last_check;

	g_return_val_if_fail(LF_IS_BANK(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bank: the state is not a{sv}");
		return FALSE;
	}
	accounts = g_variant_lookup_value(state, "accounts", G_VARIANT_TYPE("a(iiiubiiiis)"));
	if (accounts != NULL) {
		g_variant_iter_init(&iter, accounts);
		while (g_variant_iter_next(&iter, "(iiiubiiii&s)", &region, &gold, &loan, &due, &defaulted,
		                           &house, &price, &map_x, &map_y, &town)) {
			if (region < 0 || region >= LF_REGION_COUNT || loan < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "bank: a broken account (region %d)", region);
				return FALSE;
			}
		}
	}
	if (!g_variant_lookup(state, "ship", "i", &ship) || ship < -1 || ship > 1)
		ship = -1;
	if (!g_variant_lookup(state, "last-check", "u", &last_check))
		last_check = 0;

	/* --- commit --- */
	clear_accounts(self);
	if (accounts != NULL) {
		g_variant_iter_init(&iter, accounts);
		while (g_variant_iter_next(&iter, "(iiiubiiii&s)", &region, &gold, &loan, &due, &defaulted,
		                           &house, &price, &map_x, &map_y, &town)) {
			Account *a;

			a = &self->accounts[region];
			a->gold = gold;
			a->loan = loan;
			a->due = due;
			a->defaulted = defaulted;
			a->has_house = house != LF_BUILDING_KEY_NONE;
			a->house_key = house;
			a->house_price = price;
			a->house_map_x = map_x;
			a->house_map_y = map_y;
			a->house_town = town[0] != '\0' ? g_strdup(town) : NULL;
		}
	}
	self->ship = ship;
	self->last_check = last_check;
	return TRUE;
}
