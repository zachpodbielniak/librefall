/*
 * lf-ledger.h - the player's accounts of properties, businesses and investments
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  Every gold piece the estate, a business or an
 * investment takes or pays is one entry: when, which account, which
 * holding (a property, business or investment id), what for and how
 * much.  The ledger window lists it; businesses keep their accounts in
 * it.  Saved with the estate (docs/economy/estate.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LEDGER_H
#define LF_LEDGER_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfLedgerAccount:
 * @LF_LEDGER_ACCOUNT_ESTATE: properties: purchases, sales, rent, upkeep,
 *   repairs, furniture
 * @LF_LEDGER_ACCOUNT_BUSINESS: businesses: sales, stock, wages, fines,
 *   thefts, the till
 * @LF_LEDGER_ACCOUNT_INVEST: investments: stakes, interest, returns,
 *   coupons, dividends, losses
 *
 * The three accounts of the ledger.  Nicks "estate", "business",
 * "invest".
 */
typedef enum {
	LF_LEDGER_ACCOUNT_ESTATE,
	LF_LEDGER_ACCOUNT_BUSINESS,
	LF_LEDGER_ACCOUNT_INVEST
} LfLedgerAccount;

GType lf_ledger_account_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LEDGER_ACCOUNT (lf_ledger_account_get_type())

/**
 * LfLedgerEntry:
 * @id: the entry's id, from 1
 * @minute: the classic minute it was booked
 * @account: its account
 * @source: the property, business or investment id (0: none)
 * @what: what it was ("Rent from Ilsa", "Wages")
 * @amount: gold: positive income, negative expense
 *
 * One line of the ledger.  Reference counted; the ledger's own records
 * are handed out borrowed.
 */
typedef struct {
	/*< private >*/
	gint             ref_count;
	/*< public >*/
	guint            id;
	guint32          minute;
	LfLedgerAccount  account;
	guint            source;
	gchar           *what;
	gint             amount;
} LfLedgerEntry;

GType lf_ledger_entry_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LEDGER_ENTRY (lf_ledger_entry_get_type())

/**
 * lf_ledger_entry_ref:
 * @self: an entry
 *
 * Returns: (transfer full): @self
 */
LfLedgerEntry *
lf_ledger_entry_ref(LfLedgerEntry *self);

/**
 * lf_ledger_entry_unref:
 * @self: (transfer full): an entry
 */
void
lf_ledger_entry_unref(LfLedgerEntry *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfLedgerEntry, lf_ledger_entry_unref)

#define LF_TYPE_LEDGER (lf_ledger_get_type())

G_DECLARE_FINAL_TYPE(LfLedger, lf_ledger, LF, LEDGER, GObject)

/**
 * LfLedger:
 *
 * The entries, oldest first, at most `ledger-max` of
 * data/tables/estate.yaml (the oldest are dropped; the running totals
 * keep counting them).  Signal #LfLedger::recorded after each entry.
 */

/**
 * LfLedger::recorded:
 * @ledger: the #LfLedger
 * @entry: the new #LfLedgerEntry
 */

/**
 * lf_ledger_new:
 *
 * Returns: (transfer full): an empty ledger
 */
LfLedger *
lf_ledger_new(void);

/**
 * lf_ledger_record:
 * @self: an #LfLedger
 * @minute: the classic minute
 * @account: the account
 * @source: the holding's id, 0 for none
 * @what: what the gold was for
 * @amount: positive income, negative expense
 *
 * Books one entry.
 *
 * Returns: the new entry's id
 */
guint
lf_ledger_record(
	LfLedger         *self,
	guint32           minute,
	LfLedgerAccount   account,
	guint             source,
	const gchar      *what,
	gint              amount
);

/**
 * lf_ledger_get_entries:
 * @self: an #LfLedger
 *
 * Returns: (transfer none) (element-type LfLedgerEntry): the entries,
 *   oldest first
 */
GPtrArray *
lf_ledger_get_entries(LfLedger *self);

/**
 * lf_ledger_get_entries_for:
 * @self: an #LfLedger
 * @account: an account
 * @source: a holding's id, 0 for every holding of @account
 *
 * Returns: (transfer container) (element-type LfLedgerEntry): the
 *   matching entries, newest first (borrowed records)
 */
GPtrArray *
lf_ledger_get_entries_for(
	LfLedger        *self,
	LfLedgerAccount  account,
	guint            source
);

/**
 * lf_ledger_sum:
 * @self: an #LfLedger
 * @account: an account
 * @source: a holding's id, 0 for every holding
 * @since: the first classic minute counted
 *
 * Returns: the sum of the kept entries of @account (and @source) booked
 *   at @since or later
 */
gint64
lf_ledger_sum(
	LfLedger        *self,
	LfLedgerAccount  account,
	guint            source,
	guint32          since
);

/**
 * lf_ledger_get_total:
 * @self: an #LfLedger
 * @account: an account
 *
 * Returns: every entry of @account ever booked, including the dropped
 *   ones
 */
gint64
lf_ledger_get_total(
	LfLedger        *self,
	LfLedgerAccount  account
);

/**
 * lf_ledger_clear:
 * @self: an #LfLedger
 *
 * No entries, totals 0 (a new game).
 */
void
lf_ledger_clear(LfLedger *self);

/**
 * lf_ledger_save_state:
 * @self: an #LfLedger
 *
 * Returns: (transfer full): `a{sv}` with "next-id" (u), "totals" (ax,
 *   one per account) and "entries" (a(uuiusi))
 */
GVariant *
lf_ledger_save_state(LfLedger *self);

/**
 * lf_ledger_restore_state:
 * @self: an #LfLedger
 * @state: a state from lf_ledger_save_state()
 * @error: return location for a #GError
 *
 * Checks everything first; on error the ledger is unchanged.
 *
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_ledger_restore_state(
	LfLedger  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_LEDGER_H */
