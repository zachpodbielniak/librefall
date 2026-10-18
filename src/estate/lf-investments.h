/*
 * lf-investments.h - term deposits, caravan ventures, trade company
 *   shares, regional bonds and stakes in a town's shops
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  The bank of a region offers investments each month:
 * term deposits that grow with interest, stakes in caravan ventures
 * (risk and return rolled per venture), shares in the region's trade
 * company (a price that walks every week with the region's market),
 * bonds of the region's treasury (coupons, and a default chance tied to
 * war, plague and famine) and stakes in the town's shops (weekly
 * dividends).  Outcomes are seeded per investment per period.  Off by
 * default (invest.enabled).  Saved as the section "estate-investments"
 * (version 1).  See docs/economy/investments.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INVESTMENTS_H
#define LF_INVESTMENTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "estate/lf-estate.h"

G_BEGIN_DECLS

/**
 * LF_INVESTMENTS_SAVE_SECTION:
 * The save section of the investments (version 1).
 */
#define LF_INVESTMENTS_SAVE_SECTION "estate-investments"

/**
 * LfInvestmentKind:
 * @LF_INVESTMENT_KIND_DEPOSIT: a term deposit: interest every month,
 *   paid out at maturity (early withdrawal forfeits the interest)
 * @LF_INVESTMENT_KIND_VENTURE: a stake in a caravan venture: at its end
 *   it comes home with a return, or is lost
 * @LF_INVESTMENT_KIND_COMPANY: shares in a region's trade company: the
 *   price walks weekly; sold at any time
 * @LF_INVESTMENT_KIND_BOND: a bond of a region's treasury: monthly
 *   coupons, the principal at maturity, a default chance each month
 * @LF_INVESTMENT_KIND_STAKE: a stake in a town's shop: weekly dividends
 *   (or losses), sold back at any time
 *
 * Nicks "deposit", "venture", "company", "bond", "stake".
 */
typedef enum {
	LF_INVESTMENT_KIND_DEPOSIT,
	LF_INVESTMENT_KIND_VENTURE,
	LF_INVESTMENT_KIND_COMPANY,
	LF_INVESTMENT_KIND_BOND,
	LF_INVESTMENT_KIND_STAKE
} LfInvestmentKind;

GType lf_investment_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INVESTMENT_KIND (lf_investment_kind_get_type())

/**
 * LfInvestmentOffer:
 * @kind: what it is
 * @key: what it is in (a venture's or company's number, a shop's
 *   building key, a deposit's or bond's term in months)
 * @region: the region
 * @name: its name ("Wool caravan to Sentinel", "Bond of the treasury")
 * @months: its term (0 for none)
 * @rate: per mille a month (deposits, bonds), the expected return in
 *   percent (ventures), 0 otherwise
 * @risk: percent
 * @unit_price: a share's price (companies), else 0
 * @minimum: the least gold accepted
 *
 * Something the bank offers this month.  Reference counted.
 */
typedef struct {
	/*< private >*/
	gint              ref_count;
	/*< public >*/
	LfInvestmentKind  kind;
	gint              key;
	gint              region;
	gchar            *name;
	gint              months;
	gint              rate;
	gint              risk;
	gint              unit_price;
	gint              minimum;
} LfInvestmentOffer;

GType lf_investment_offer_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INVESTMENT_OFFER (lf_investment_offer_get_type())

/**
 * lf_investment_offer_ref:
 * @self: an offer
 *
 * Returns: (transfer full): @self
 */
LfInvestmentOffer *
lf_investment_offer_ref(LfInvestmentOffer *self);

/**
 * lf_investment_offer_unref:
 * @self: (transfer full): an offer
 */
void
lf_investment_offer_unref(LfInvestmentOffer *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfInvestmentOffer, lf_investment_offer_unref)

/**
 * LfInvestment:
 * @id: its id, from 1
 * @owner: the owner id (%LF_ESTATE_PLAYER offline)
 * @kind: what it is
 * @key: the offer's key
 * @region: the region
 * @name: its name
 * @principal: the gold put in
 * @value: what it is worth now
 * @units: shares held (companies), else 0
 * @rate: per mille a month, or the expected return in percent
 * @risk: percent
 * @opened: the classic minute it was made
 * @matures: the classic minute it ends (0 for none)
 * @earned: gold it paid out so far (interest, coupons, dividends)
 *
 * One investment of the player.  Reference counted; borrowed records.
 */
typedef struct {
	/*< private >*/
	gint              ref_count;
	/*< public >*/
	guint             id;
	gchar            *owner;
	LfInvestmentKind  kind;
	gint              key;
	gint              region;
	gchar            *name;
	gint              principal;
	gint              value;
	gint              units;
	gint              rate;
	gint              risk;
	guint32           opened;
	guint32           matures;
	gint              earned;
} LfInvestment;

GType lf_investment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INVESTMENT (lf_investment_get_type())

/**
 * lf_investment_ref:
 * @self: an investment
 *
 * Returns: (transfer full): @self
 */
LfInvestment *
lf_investment_ref(LfInvestment *self);

/**
 * lf_investment_unref:
 * @self: (transfer full): an investment
 */
void
lf_investment_unref(LfInvestment *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfInvestment, lf_investment_unref)

#define LF_TYPE_INVESTMENTS (lf_investments_get_type())

G_DECLARE_FINAL_TYPE(LfInvestments, lf_investments, LF, INVESTMENTS, GObject)

/**
 * LfInvestments:
 *
 * The player's investments, owned by the #LfEstate
 * (lf_estate_get_investments()).  #LfInvestments::changed after every
 * change.  Events (opened, interest, matured, withdrawn, returned,
 * lost, coupon, defaulted, dividend, sold) go out on
 * %LF_HOOK_INVESTMENT_EVENT; the ledger books their gold.
 */

/**
 * LfInvestments::changed:
 * @investments: the #LfInvestments
 */

/**
 * lf_estate_get_investments:
 * @self: an #LfEstate
 *
 * Returns: (transfer none): its investments
 */
LfInvestments *
lf_estate_get_investments(LfEstate *self);

/**
 * lf_investments_is_enabled:
 * @self: an #LfInvestments
 *
 * Returns: %TRUE when invest.enabled is on (always for a detached
 *   estate)
 */
gboolean
lf_investments_is_enabled(LfInvestments *self);

/**
 * lf_investments_get_offers:
 * @self: an #LfInvestments
 * @region: a region index
 * @building_keys: (array length=n_keys) (nullable): the shops of the
 *   current town (stakes are offered in them)
 * @n_keys: the number of @building_keys
 *
 * The month's offers of the region's bank: the deposit terms, two
 * ventures, the trade company, a bond, a stake in up to two shops.
 *
 * Returns: (transfer container) (element-type LfInvestmentOffer): the
 *   offers
 */
GPtrArray *
lf_investments_get_offers(
	LfInvestments *self,
	gint           region,
	const gint    *building_keys,
	guint          n_keys
);

/**
 * lf_investments_get_offers_here:
 * @self: an #LfInvestments
 *
 * lf_investments_get_offers() for the player's region and the shops of
 * the current town.
 *
 * Returns: (transfer container) (element-type LfInvestmentOffer): the
 *   offers, empty in the wilderness
 */
GPtrArray *
lf_investments_get_offers_here(LfInvestments *self);

/**
 * lf_investments_invest:
 * @self: an #LfInvestments
 * @offer: an offer
 * @amount: gold (at least the offer's minimum; shares buy as many as
 *   the gold pays for)
 * @error: return location for a #GError
 *
 * Pays from the purse, then the region's account.
 *
 * Returns: the investment's id; 0 with %LF_ERROR_NOT_ALLOWED
 */
guint
lf_investments_invest(
	LfInvestments            *self,
	const LfInvestmentOffer  *offer,
	gint                      amount,
	GError                  **error
);

/**
 * lf_investments_withdraw:
 * @self: an #LfInvestments
 * @id: an investment
 * @error: return location for a #GError
 *
 * Ends it early: a deposit returns its principal (the interest is
 * forfeit), shares and stakes are sold at their value, a bond is sold
 * at 90 % of its principal; a venture under way cannot be withdrawn.
 * The gold goes to the region's account.
 *
 * Returns: the gold paid out, -1 with an error
 */
gint
lf_investments_withdraw(
	LfInvestments  *self,
	guint           id,
	GError        **error
);

/**
 * lf_investments_get_all:
 * @self: an #LfInvestments
 *
 * Returns: (transfer none) (element-type LfInvestment): the open
 *   investments, oldest first
 */
GPtrArray *
lf_investments_get_all(LfInvestments *self);

/**
 * lf_investments_get:
 * @self: an #LfInvestments
 * @id: an investment id
 *
 * Returns: (transfer none) (nullable): the open investment
 */
LfInvestment *
lf_investments_get(
	LfInvestments *self,
	guint          id
);

/**
 * lf_investments_get_share_price:
 * @self: an #LfInvestments
 * @region: a region index
 * @week: a week (classic day / 7)
 *
 * The region trade company's share price that week: its start (seeded
 * per region) walked by every week's swing and the region's market
 * index.
 *
 * Returns: gold per share, at least 1
 */
gint
lf_investments_get_share_price(
	LfInvestments *self,
	gint           region,
	guint          week
);

/**
 * lf_investments_run_week:
 * @self: an #LfInvestments
 * @week: the week
 *
 * One week: share values follow the price, stakes pay their dividends
 * (or lose value), ventures that are due come home or are lost.
 */
void
lf_investments_run_week(
	LfInvestments *self,
	guint          week
);

/**
 * lf_investments_run_month:
 * @self: an #LfInvestments
 * @month: the month that began
 *
 * One month: deposits earn interest, bonds pay coupons or default,
 * deposits and bonds that are due pay out.
 */
void
lf_investments_run_month(
	LfInvestments *self,
	guint          month
);

/**
 * lf_investments_save_state:
 * @self: an #LfInvestments
 *
 * Returns: (transfer full): the section "estate-investments"
 */
GVariant *
lf_investments_save_state(LfInvestments *self);

/**
 * lf_investments_restore_state:
 * @self: an #LfInvestments
 * @state: a state from lf_investments_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error nothing changes
 */
gboolean
lf_investments_restore_state(
	LfInvestments  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_investments_reset:
 * @self: an #LfInvestments
 *
 * No investments (a new game).
 */
void
lf_investments_reset(LfInvestments *self);

G_END_DECLS

#endif /* LF_INVESTMENTS_H */
