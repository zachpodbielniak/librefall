/*
 * lf-bank.h - accounts, letters of credit, loans, houses and ships
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.5 (m6-economy), porting Daggerfall
 * Unity's DaggerfallBankManager (bank accounts per region, letters of
 * credit, loans and their due dates and defaults, houses and ships for
 * sale) and DaggerfallBankingWindow's rules (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/economy/banks.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BANK_H
#define LF_BANK_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_BANK (lf_bank_get_type())

G_DECLARE_FINAL_TYPE(LfBank, lf_bank, LF, BANK, GObject)

/**
 * LfBank:
 *
 * The player's money in the banks of every region: a gold balance and a
 * loan (amount and due date) per region, the house owned in a region,
 * the ship owned.  #LfEconomy owns it; saved with the economy.
 */

/**
 * lf_bank_new:
 *
 * Returns: (transfer full): empty accounts
 */
LfBank *
lf_bank_new(void);

/**
 * lf_bank_get_balance:
 * @self: an #LfBank
 * @region: a region index
 *
 * Returns: the gold in the region's bank
 */
gint
lf_bank_get_balance(
	LfBank *self,
	gint    region
);

/**
 * lf_bank_get_loan:
 * @self: an #LfBank
 * @region: a region index
 * @due: (out) (optional): the classic game minute the loan is due
 *
 * Returns: the amount owed in the region, 0 without a loan
 */
gint
lf_bank_get_loan(
	LfBank  *self,
	gint     region,
	guint32 *due
);

/**
 * lf_bank_get_max_loan:
 * @self: an #LfBank
 * @session: the session (the player's level, the region's reputation)
 * @region: a region index
 *
 * Returns: the largest loan the region's bank grants now
 */
gint
lf_bank_get_max_loan(
	LfBank    *self,
	LfSession *session,
	gint       region
);

/**
 * lf_bank_transact:
 * @self: an #LfBank
 * @session: the session (the player's gold, letters of credit, clock)
 * @transaction: what to do
 * @region: the region of the bank
 * @amount: gold (deposits, withdrawals, letters of credit, loans,
 *   repayments); for %LF_BANK_TRANSACTION_BUY_HOUSE the building key of
 *   the house for sale (0 or less: the first one), for
 *   %LF_BANK_TRANSACTION_BUY_SHIP the ship (1 the large ship, anything
 *   else the small one); ignored for the other transactions
 * @error: return location for a #GError
 *
 * Daggerfall Unity's MakeTransaction with the banking window's rules:
 * deposits and withdrawals of gold (the purse's weight limits a
 * withdrawal), all letters of credit deposited at once, a letter of
 * credit of 100 gold or more written with a 1 % commission, one loan per
 * region (100 gold up to lf_bank_get_max_loan(), repaid with 10 %
 * interest within a year; none after a default), repayments from the
 * purse then the account, one house per region among the town's houses
 * for sale (lf_bank_get_houses_for_sale()), one ship bought in a port
 * town; deeds sell back for 85 %.  Purchases draw on the purse, then the
 * account.  Owning a ship sets the travel's ship flag.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED with the reason
 *   (not enough gold, a loan already open, no house for sale)
 */
gboolean
lf_bank_transact(
	LfBank             *self,
	LfSession          *session,
	LfBankTransaction   transaction,
	gint                region,
	gint                amount,
	GError            **error
);

/**
 * lf_bank_owns_house:
 * @self: an #LfBank
 * @region: a region index
 *
 * Returns: %TRUE when the player owns a house in the region
 */
gboolean
lf_bank_owns_house(
	LfBank *self,
	gint    region
);

/**
 * lf_bank_owns_ship:
 * @self: an #LfBank
 *
 * Returns: %TRUE when the player owns a ship (fast travel uses it)
 */
gboolean
lf_bank_owns_ship(LfBank *self);

/**
 * lf_bank_has_defaulted:
 * @self: an #LfBank
 * @region: a region index
 *
 * Returns: %TRUE when a loan of the region defaulted (the bank lends
 *   nothing more there)
 */
gboolean
lf_bank_has_defaulted(
	LfBank *self,
	gint    region
);

/**
 * lf_bank_get_house_key:
 * @self: an #LfBank
 * @region: a region index
 *
 * Returns: the packed building key of the player's house in the region,
 *   %LF_BUILDING_KEY_NONE without one
 */
gint
lf_bank_get_house_key(
	LfBank *self,
	gint    region
);

/**
 * lf_bank_get_house_town:
 * @self: an #LfBank
 * @region: a region index
 *
 * Returns: (nullable): the name of the town of the player's house in the
 *   region
 */
const gchar *
lf_bank_get_house_town(
	LfBank *self,
	gint    region
);

/**
 * lf_bank_get_house_price:
 * @self: an #LfBank
 * @session: the session (the current town, its blocks and models)
 * @key: a packed building key of the current town
 *
 * Daggerfall Unity's GetHousePrice: the radius of the building's
 * exterior model times 1280.
 *
 * Returns: the price, 0 when the building or its model is unknown
 */
gint
lf_bank_get_house_price(
	LfBank    *self,
	LfSession *session,
	gint       key
);

/**
 * lf_bank_get_houses_for_sale:
 * @self: an #LfBank
 * @session: (nullable): the session
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   current town's houses for sale (borrowed records of the building
 *   directory and of lf_economy_add_building())
 */
GPtrArray *
lf_bank_get_houses_for_sale(
	LfBank    *self,
	LfSession *session
);

/**
 * lf_bank_get_ship:
 * @self: an #LfBank
 *
 * Returns: the ship owned: 0 the small ship, 1 the large one, -1 none
 */
gint
lf_bank_get_ship(LfBank *self);

/**
 * lf_bank_get_ship_price:
 * @ship: 0 the small ship, 1 the large one
 *
 * Returns: the price of the ship, 0 for none
 */
gint
lf_bank_get_ship_price(gint ship);

/**
 * lf_bank_sync_travel:
 * @self: an #LfBank
 * @session: (nullable): the session
 *
 * Sets the travel's ship flag (lf_travel_set_owns_ship()) from the
 * bank; the economy calls it after loading a game.
 */
void
lf_bank_sync_travel(
	LfBank    *self,
	LfSession *session
);

/**
 * lf_bank_check_loans:
 * @self: an #LfBank
 * @session: the session
 *
 * Overdue loans become %LF_CRIME_LOAN_DEFAULT through the crime system
 * (Daggerfall Unity takes the region's legal reputation).
 *
 * Returns: the number of loans that defaulted now
 */
guint
lf_bank_check_loans(
	LfBank    *self,
	LfSession *session
);

G_END_DECLS

#endif /* LF_BANK_H */
