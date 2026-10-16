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
 * @amount: gold (deposits, withdrawals, loans, repayments); ignored for
 *   houses and ships
 * @error: return location for a #GError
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
