/*
 * lf-script-api-economy.c - lf.economy.*: banks, shops, taverns and training
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.5 (m6-economy) owns it.
 * Refusals of the game (gold, a closed shop, a loan already open) are
 * script errors carrying the reason; scripts that want to try use
 * pcall.  Regions default to the player's region; building keys are the
 * packed keys of the current town (building() is the one the player is
 * in); item uids are the strings lf.items.uid() returns.
 *
 *   balance([region]) -> int         gold in a region's bank
 *   deposit(amount[, region]) -> bool, withdraw(amount[, region]) -> bool
 *   letter(amount[, region]) -> bool        a letter of credit
 *   deposit_letters([region]) -> bool       every letter into the account
 *   loan(amount[, region]) -> bool, repay(amount[, region]) -> bool
 *   loan_amount([region]) -> int, max_loan([region]) -> int
 *   buy_house([key]) -> bool, sell_house() -> bool, owns_house([region]) -> bool
 *   buy_ship([kind]) -> bool, sell_ship() -> bool, owns_ship() -> bool
 *   building() -> int                the key of the building the player is in
 *   stock_count(key) -> int          goods on sale (stocked on first look)
 *   stock_uid(key, index) -> uid     the good at a zero-based index
 *   buy(key, uid) -> bool            buys one good of the stock
 *   good_group(key, uid) -> string   a good's LfItemGroup nick (M7)
 *   good_count(key, uid) -> int      copies in a good's stack (M7)
 *   steal(key, uid) -> bool          shoplifts one good (M7): true when
 *                                    the shopkeeper saw it (the good
 *                                    stays, a witnessed theft), false
 *                                    when it is the player's
 *   sell(key, uid) -> bool, repair(key, uid) -> bool, identify(key, uid) -> bool
 *   collect(key) -> int              finished repairs handed back
 *   price(key, uid[, mode]) -> int   a trade price (LfTradeMode nick, "buy")
 *   open(key) -> bool                the shop trades now
 *   rent_room(building_key, days) -> bool, has_room(key) -> bool
 *   buy_food(key[, dish]) -> bool    0 ale .. 10 stew
 *   training_price(skill) -> int     (LfSkill nick)
 *   train(skill[, faction]) -> bool
 *   price_adjustment([region]) -> int    per mille
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"
#include "economy/lf-economy-private.h"

/* the region argument at @index, the player's region without one */
static gboolean
region_arg(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *region,
	GError       **error
){
	*region = lf_script_m6_player_region(session);
	if (n_args > index && !lf_script_m6_require_int(name, args, index, region, error))
		return FALSE;
	return TRUE;
}

static LfBank *
bank_of(LfSession *session)
{
	return lf_economy_get_bank(lf_session_get_economy(session));
}

/* the shop of key argument 0, or LF_ERROR_NOT_FOUND */
static LfShop *
shop_arg(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	GError       **error
){
	LfShop *shop;
	gint key;

	if (!lf_script_m6_require_int(name, args, 0, &key, error))
		return NULL;
	shop = lf_economy_get_shop(lf_session_get_economy(session), key);
	if (shop == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: building %d does not trade", name, key);
	return shop;
}

/* the player's item of uid argument @index, or LF_ERROR_NOT_FOUND */
static LfItem *
player_item_arg(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	guint64 uid;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	player = lf_economy_player(session);
	item = player != NULL ? lf_item_collection_find(lf_entity_get_items(player), uid) : NULL;
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the player carries no item %"
		            G_GUINT64_FORMAT, name, uid);
	return item;
}

/* one bank transaction with an amount and an optional region */
static gboolean
bank_amount(
	const gchar        *name,
	LfBankTransaction   transaction,
	guint               n_args,
	const GValue       *args,
	GValue             *return_value,
	gpointer            user_data,
	GError            **error
){
	LfSession *session;
	gint amount;
	gint region;

	session = lf_script_m6_session(user_data, name, n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int(name, args, 0, &amount, error) ||
	    !region_arg(name, session, args, n_args, 1, &region, error))
		return FALSE;
	if (!lf_bank_transact(bank_of(session), session, transaction, region, amount, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_balance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.balance", n_args, 0, 1, error);
	if (session == NULL || !region_arg("lf.economy.balance", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_bank_get_balance(bank_of(session), region));
	return TRUE;
}

static gboolean
host_economy_deposit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_amount("lf.economy.deposit", LF_BANK_TRANSACTION_DEPOSIT_GOLD, n_args, args,
	                   return_value, user_data, error);
}

static gboolean
host_economy_withdraw(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_amount("lf.economy.withdraw", LF_BANK_TRANSACTION_WITHDRAW_GOLD, n_args, args,
	                   return_value, user_data, error);
}

static gboolean
host_economy_letter(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_amount("lf.economy.letter", LF_BANK_TRANSACTION_WITHDRAW_LOC, n_args, args,
	                   return_value, user_data, error);
}

static gboolean
host_economy_loan(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_amount("lf.economy.loan", LF_BANK_TRANSACTION_LOAN, n_args, args, return_value,
	                   user_data, error);
}

static gboolean
host_economy_repay(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_amount("lf.economy.repay", LF_BANK_TRANSACTION_REPAY_LOAN, n_args, args,
	                   return_value, user_data, error);
}

/* a bank transaction without an amount: the argument (if any) at 0 */
static gboolean
bank_plain(
	const gchar        *name,
	LfBankTransaction   transaction,
	gboolean            region_argument,
	guint               n_args,
	const GValue       *args,
	GValue             *return_value,
	gpointer            user_data,
	GError            **error
){
	LfSession *session;
	gint region;
	gint amount;

	session = lf_script_m6_session(user_data, name, n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	region = lf_script_m6_player_region(session);
	amount = 0;
	if (n_args > 0 && !lf_script_m6_require_int(name, args, 0, region_argument ? &region : &amount,
	                                            error))
		return FALSE;
	if (!lf_bank_transact(bank_of(session), session, transaction, region, amount, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_deposit_letters(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_plain("lf.economy.deposit_letters", LF_BANK_TRANSACTION_DEPOSIT_LOC, TRUE, n_args,
	                  args, return_value, user_data, error);
}

static gboolean
host_economy_buy_house(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_plain("lf.economy.buy_house", LF_BANK_TRANSACTION_BUY_HOUSE, FALSE, n_args, args,
	                  return_value, user_data, error);
}

static gboolean
host_economy_sell_house(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_plain("lf.economy.sell_house", LF_BANK_TRANSACTION_SELL_HOUSE, TRUE, n_args, args,
	                  return_value, user_data, error);
}

static gboolean
host_economy_buy_ship(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_plain("lf.economy.buy_ship", LF_BANK_TRANSACTION_BUY_SHIP, FALSE, n_args, args,
	                  return_value, user_data, error);
}

static gboolean
host_economy_sell_ship(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return bank_plain("lf.economy.sell_ship", LF_BANK_TRANSACTION_SELL_SHIP, TRUE, n_args, args,
	                  return_value, user_data, error);
}

static gboolean
host_economy_loan_amount(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.loan_amount", n_args, 0, 1, error);
	if (session == NULL ||
	    !region_arg("lf.economy.loan_amount", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_bank_get_loan(bank_of(session), region, NULL));
	return TRUE;
}

static gboolean
host_economy_max_loan(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.max_loan", n_args, 0, 1, error);
	if (session == NULL || !region_arg("lf.economy.max_loan", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_bank_get_max_loan(bank_of(session), session, region));
	return TRUE;
}

static gboolean
host_economy_owns_house(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.owns_house", n_args, 0, 1, error);
	if (session == NULL ||
	    !region_arg("lf.economy.owns_house", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_bank_owns_house(bank_of(session), region));
	return TRUE;
}

static gboolean
host_economy_owns_ship(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.economy.owns_ship", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_bank_owns_ship(bank_of(session)));
	return TRUE;
}

static gboolean
host_economy_building(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.economy.building", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_economy_current_building_key(session));
	return TRUE;
}

static gboolean
host_economy_stock_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.stock_count", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.stock_count", session, args, error);
	if (shop == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_item_collection_get_count(lf_shop_get_stock(shop, session)));
	return TRUE;
}

static gboolean
host_economy_stock_uid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemCollection *stock;
	LfSession *session;
	LfShop *shop;
	gint index;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.stock_uid", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.stock_uid", session, args, error);
	if (shop == NULL || !lf_script_m6_require_int("lf.economy.stock_uid", args, 1, &index, error))
		return FALSE;
	stock = lf_shop_get_stock(shop, session);
	if (index < 0 || (guint)index >= lf_item_collection_get_count(stock)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.economy.stock_uid: no good %d", index);
		return FALSE;
	}
	lf_script_return_load_id(return_value, lf_item_get_uid(lf_item_collection_get_item(stock, (guint)index)));
	return TRUE;
}

static gboolean
host_economy_buy(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) basket = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	guint64 uid;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.buy", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.buy", session, args, error);
	if (shop == NULL || !lf_script_require_load_id("lf.economy.buy", args, 1, &uid, error))
		return FALSE;
	item = lf_item_collection_find(lf_shop_get_stock(shop, session), uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.economy.buy: no good %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, item);
	if (!lf_shop_buy(shop, session, basket, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * lf.economy.good_group(key, uid) -> nick
 * The LfItemGroup nick ("books", "weapons", ...) of a good on the
 * shelves, so a script can pick the books of a book dealer.
 */
static gboolean
host_economy_good_group(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	guint64 uid;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.good_group", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.good_group", session, args, error);
	if (shop == NULL || !lf_script_require_load_id("lf.economy.good_group", args, 1, &uid, error))
		return FALSE;
	item = lf_item_collection_find(lf_shop_get_stock(shop, session), uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.economy.good_group: no good %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_ITEM_GROUP,
	                                                      (gint)lf_item_get_group(item)));
	return TRUE;
}

/*
 * lf.economy.good_count(key, uid) -> int
 * The stack count of a good on the shelves: price() is the whole
 * stack's, so a script divides by this for one copy.
 */
static gboolean
host_economy_good_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	guint64 uid;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.good_count", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.good_count", session, args, error);
	if (shop == NULL || !lf_script_require_load_id("lf.economy.good_count", args, 1, &uid, error))
		return FALSE;
	item = lf_item_collection_find(lf_shop_get_stock(shop, session), uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.economy.good_count: no good %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	lf_script_return_int(return_value, (gint64)MAX(lf_item_get_stack_count(item), 1));
	return TRUE;
}

/*
 * lf.economy.steal(key, uid) -> caught
 * DFU DaggerfallTradeWindow.DoSteal through lf_shop_steal(): the shop's
 * quality, the good's weight and Pickpocket decide whether the keeper
 * sees it.  Errors: no such shop or good, a closed shop (as the trade
 * window, which only opens while the shop trades).
 */
static gboolean
host_economy_steal(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) basket = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	guint64 uid;
	gboolean caught;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.steal", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.steal", session, args, error);
	if (shop == NULL || !lf_script_require_load_id("lf.economy.steal", args, 1, &uid, error))
		return FALSE;
	if (!lf_shop_is_open(shop, session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.economy.steal: the shop is closed");
		return FALSE;
	}
	item = lf_item_collection_find(lf_shop_get_stock(shop, session), uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.economy.steal: no good %" G_GUINT64_FORMAT,
		            uid);
		return FALSE;
	}
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, item);
	caught = FALSE;
	if (!lf_shop_steal(shop, session, basket, &caught, error))
		return FALSE;
	lf_script_return_boolean(return_value, caught);
	return TRUE;
}

static gboolean
host_economy_sell(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) basket = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.sell", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.sell", session, args, error);
	item = shop != NULL ? player_item_arg("lf.economy.sell", session, args, 1, error) : NULL;
	if (item == NULL)
		return FALSE;
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, item);
	if (!lf_shop_sell(shop, session, basket, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_repair(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;
	LfItem *item;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.repair", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.repair", session, args, error);
	item = shop != NULL ? player_item_arg("lf.economy.repair", session, args, 1, error) : NULL;
	if (item == NULL || !lf_shop_repair(shop, session, item, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_identify(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;
	LfItem *item;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.identify", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.identify", session, args, error);
	item = shop != NULL ? player_item_arg("lf.economy.identify", session, args, 1, error) : NULL;
	if (item == NULL || !lf_shop_identify(shop, session, item, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_collect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.collect", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.collect", session, args, error);
	if (shop == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_shop_collect_repairs(shop, session));
	return TRUE;
}

static gboolean
host_economy_price(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	guint64 uid;
	gint mode;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.price", n_args, 2, 3, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.price", session, args, error);
	if (shop == NULL || !lf_script_require_load_id("lf.economy.price", args, 1, &uid, error) ||
	    !lf_script_optional_nick("lf.economy.price", LF_TYPE_TRADE_MODE, args, n_args, 2,
	                             LF_TRADE_MODE_BUY, &mode, error))
		return FALSE;
	item = lf_item_collection_find(lf_shop_get_stock(shop, session), uid);
	if (item == NULL && lf_economy_player(session) != NULL)
		item = lf_item_collection_find(lf_entity_get_items(lf_economy_player(session)), uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.economy.price: no item %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	lf_script_return_int(return_value, lf_trade_get_price(session, item, (LfTradeMode)mode,
	                                                      lf_shop_get_quality(shop),
	                                                      lf_shop_get_guild_faction(shop)));
	return TRUE;
}

static gboolean
host_economy_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.open", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	shop = shop_arg("lf.economy.open", session, args, error);
	if (shop == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_shop_is_open(shop, session));
	return TRUE;
}

static gboolean
host_economy_rent_room(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;
	gint days;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.rent_room", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.economy.rent_room", args, 0, &key, error) ||
	    !lf_script_m6_require_int("lf.economy.rent_room", args, 1, &days, error))
		return FALSE;
	if (!lf_economy_rent_room(lf_session_get_economy(session), key, days, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_has_room(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.has_room", n_args, 1, 1, error);
	if (session == NULL || !lf_script_m6_require_int("lf.economy.has_room", args, 0, &key, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_economy_has_room(lf_session_get_economy(session), key));
	return TRUE;
}

static gboolean
host_economy_buy_food(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;
	gint dish;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.buy_food", n_args, 1, 2, error);
	if (session == NULL || !lf_script_m6_require_int("lf.economy.buy_food", args, 0, &key, error))
		return FALSE;
	dish = 0;
	if (n_args > 1 && !lf_script_m6_require_int("lf.economy.buy_food", args, 1, &dish, error))
		return FALSE;
	if (dish < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.economy.buy_food: no dish %d", dish);
		return FALSE;
	}
	if (!lf_economy_buy_food(lf_session_get_economy(session), key, (guint)dish, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_training_price(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint skill;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.training_price", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.economy.training_price", LF_TYPE_SKILL, args, n_args, 0, 0, &skill, error))
		return FALSE;
	lf_script_return_int(return_value, lf_economy_get_training_price(lf_session_get_economy(session), (LfSkill)skill));
	return TRUE;
}

static gboolean
host_economy_train(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint skill;
	gint faction;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.train", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	faction = 0;
	if (!lf_script_optional_nick("lf.economy.train", LF_TYPE_SKILL, args, n_args, 0, 0, &skill, error) ||
	    (n_args > 1 && !lf_script_m6_require_int("lf.economy.train", args, 1, &faction, error)))
		return FALSE;
	if (!lf_economy_train(lf_session_get_economy(session), (LfSkill)skill, faction, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_economy_price_adjustment(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.price_adjustment", n_args, 0, 1, error);
	if (session == NULL ||
	    !region_arg("lf.economy.price_adjustment", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_economy_get_price_adjustment(lf_session_get_economy(session), region));
	return TRUE;
}

const LfHostFunction lf_script_api_economy_functions[] = {
	{ "lf_economy_balance", host_economy_balance },
	{ "lf_economy_deposit", host_economy_deposit },
	{ "lf_economy_withdraw", host_economy_withdraw },
	{ "lf_economy_letter", host_economy_letter },
	{ "lf_economy_deposit_letters", host_economy_deposit_letters },
	{ "lf_economy_loan", host_economy_loan },
	{ "lf_economy_repay", host_economy_repay },
	{ "lf_economy_loan_amount", host_economy_loan_amount },
	{ "lf_economy_max_loan", host_economy_max_loan },
	{ "lf_economy_buy_house", host_economy_buy_house },
	{ "lf_economy_sell_house", host_economy_sell_house },
	{ "lf_economy_owns_house", host_economy_owns_house },
	{ "lf_economy_buy_ship", host_economy_buy_ship },
	{ "lf_economy_sell_ship", host_economy_sell_ship },
	{ "lf_economy_owns_ship", host_economy_owns_ship },
	{ "lf_economy_building", host_economy_building },
	{ "lf_economy_stock_count", host_economy_stock_count },
	{ "lf_economy_stock_uid", host_economy_stock_uid },
	{ "lf_economy_buy", host_economy_buy },
	{ "lf_economy_steal", host_economy_steal },
	{ "lf_economy_good_group", host_economy_good_group },
	{ "lf_economy_good_count", host_economy_good_count },
	{ "lf_economy_sell", host_economy_sell },
	{ "lf_economy_repair", host_economy_repair },
	{ "lf_economy_identify", host_economy_identify },
	{ "lf_economy_collect", host_economy_collect },
	{ "lf_economy_price", host_economy_price },
	{ "lf_economy_open", host_economy_open },
	{ "lf_economy_rent_room", host_economy_rent_room },
	{ "lf_economy_has_room", host_economy_has_room },
	{ "lf_economy_buy_food", host_economy_buy_food },
	{ "lf_economy_training_price", host_economy_training_price },
	{ "lf_economy_train", host_economy_train },
	{ "lf_economy_price_adjustment", host_economy_price_adjustment },
	{ NULL, NULL }
};
