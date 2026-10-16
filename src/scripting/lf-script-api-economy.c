/*
 * lf-script-api-economy.c - lf.economy.*: banks, shops, taverns and training
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.5 (m6-economy) owns it and adds
 * functions as its subsystem grows.  Until U6.5 (m6-economy) lands, the C
 * functions are contract stubs (empty answers, or
 * LF_ERROR_NOT_IMPLEMENTED raised as script errors).
 *
 *   balance([region]) -> int         gold in a region's bank (default:
 *                                    the player's region)
 *   deposit(amount[, region]) -> bool, withdraw(amount[, region]) -> bool
 *   rent_room(building_key, days) -> bool
 *   training_price(skill) -> int     (LfSkill nick)
 *   train(skill[, faction]) -> bool
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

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
	if (session == NULL)
		return FALSE;
	region = lf_script_m6_player_region(session);
	if (n_args > 0 && !lf_script_m6_require_int("lf.economy.balance", args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_bank_get_balance(lf_economy_get_bank(lf_session_get_economy(session)), region));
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
	LfSession *session;
	gint amount;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.deposit", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	region = lf_script_m6_player_region(session);
	if (!lf_script_m6_require_int("lf.economy.deposit", args, 0, &amount, error) ||
	    (n_args > 1 && !lf_script_m6_require_int("lf.economy.deposit", args, 1, &region, error)))
		return FALSE;
	if (!lf_bank_transact(lf_economy_get_bank(lf_session_get_economy(session)), session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, region, amount, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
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
	LfSession *session;
	gint amount;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.economy.withdraw", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	region = lf_script_m6_player_region(session);
	if (!lf_script_m6_require_int("lf.economy.withdraw", args, 0, &amount, error) ||
	    (n_args > 1 && !lf_script_m6_require_int("lf.economy.withdraw", args, 1, &region, error)))
		return FALSE;
	if (!lf_bank_transact(lf_economy_get_bank(lf_session_get_economy(session)), session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, region, amount, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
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

const LfHostFunction lf_script_api_economy_functions[] = {
	{ "lf_economy_balance", host_economy_balance },
	{ "lf_economy_deposit", host_economy_deposit },
	{ "lf_economy_withdraw", host_economy_withdraw },
	{ "lf_economy_rent_room", host_economy_rent_room },
	{ "lf_economy_training_price", host_economy_training_price },
	{ "lf_economy_train", host_economy_train },
	{ NULL, NULL }
};
