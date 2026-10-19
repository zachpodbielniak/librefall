/*
 * lf-business.h - businesses in the player's buildings: staff, prices,
 *   stock, accounts, the weekly result and its events
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  A business runs in an owned property: it has a kind
 * (shop, tavern, smithy, caravan company, alchemist, bank branch),
 * hired staff with skills and wages, a price level, stock from stock
 * sources (lf-stock-source.h) and a till.  Every week a demand model
 * (the kind, the town's size, the region's market and conditions, the
 * price level, reputation, staff, rivals) gives its customers, sales,
 * costs and the profit or loss booked in the ledger; theft, inspections
 * and rivals happen.  The week is seeded per business per week, so it is
 * the same in every run of a game.  Off by default (business.enabled).
 * Saved as the section "estate-businesses" (version 1).  See
 * docs/economy/business.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BUSINESS_H
#define LF_BUSINESS_H

#include <glib-object.h>

#include "lf-types.h"
#include "estate/lf-estate.h"
#include "estate/lf-stock-source.h"

G_BEGIN_DECLS

/**
 * LF_BUSINESSES_SAVE_SECTION:
 * The save section of the businesses (version 1; named after the estate so it loads after it: sections load in name order).
 */
#define LF_BUSINESSES_SAVE_SECTION "estate-businesses"

/**
 * LfStaffRole:
 * @LF_STAFF_ROLE_CLERK: serves customers (`clerk-capacity` a week,
 *   more with skill)
 * @LF_STAFF_ROLE_ARTISAN: makes the goods better (cook, smith,
 *   alchemist, teamster): their skill raises demand
 * @LF_STAFF_ROLE_GUARD: keeps thieves out (`guard-theft`)
 * @LF_STAFF_ROLE_ACCOUNTANT: keeps the books: no inspection fines, a
 *   little off the wages
 *
 * What a hire does.  Nicks "clerk", "artisan", "guard", "accountant".
 */
typedef enum {
	LF_STAFF_ROLE_CLERK,
	LF_STAFF_ROLE_ARTISAN,
	LF_STAFF_ROLE_GUARD,
	LF_STAFF_ROLE_ACCOUNTANT
} LfStaffRole;

GType lf_staff_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STAFF_ROLE (lf_staff_role_get_type())

/**
 * LfStaffMember:
 * @id: the hire's id, from 1 (a candidate's is 0)
 * @name: their name
 * @role: what they do
 * @skill: 1 .. 100
 * @wage: a week's wage
 * @hired: the classic minute they were hired (0 for a candidate)
 *
 * One member of staff, or a candidate.  Reference counted; borrowed
 * records.
 */
typedef struct {
	/*< private >*/
	gint         ref_count;
	/*< public >*/
	guint        id;
	gchar       *name;
	LfStaffRole  role;
	gint         skill;
	gint         wage;
	guint32      hired;
} LfStaffMember;

GType lf_staff_member_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STAFF_MEMBER (lf_staff_member_get_type())

/**
 * lf_staff_member_new:
 *
 * An empty record (M18: the online businesses build their staff with it).
 *
 * Returns: (transfer full): a member of staff with id 0
 */
LfStaffMember *
lf_staff_member_new(void);

/**
 * lf_staff_member_ref:
 * @self: a hire
 *
 * Returns: (transfer full): @self
 */
LfStaffMember *
lf_staff_member_ref(LfStaffMember *self);

/**
 * lf_staff_member_unref:
 * @self: (transfer full): a hire
 */
void
lf_staff_member_unref(LfStaffMember *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfStaffMember, lf_staff_member_unref)

/**
 * LfBusinessWeek:
 * @week: the week (classic day / 7)
 * @customers: customers who came
 * @sales: customers served (staff and stock allowing)
 * @revenue: gold taken
 * @wages: gold paid to staff
 * @upkeep: the building's upkeep
 * @losses: thefts and fines
 * @profit: revenue less wages, upkeep and losses (stock bought is booked
 *   when bought)
 * @events: the week's events, comma-separated nicks ("theft",
 *   "inspection", "fine", "rival"), "" for none
 *
 * One week of a business, as lf_business_simulate_week() computes it.
 */
typedef struct {
	guint  week;
	gint   customers;
	gint   sales;
	gint   revenue;
	gint   wages;
	gint   upkeep;
	gint   losses;
	gint   profit;
	gchar  events[64];
} LfBusinessWeek;

/**
 * LfBusiness:
 * @id: the business's id, from 1
 * @owner: the owner id (%LF_ESTATE_PLAYER offline)
 * @property: the property it runs in
 * @name: its name
 * @kind: what it does
 * @region: the region
 * @town_type: its town's size
 * @price_level: percent of the usual prices (50 .. 200)
 * @stock: units of goods in store
 * @stock_quality: their mean quality (1 .. 100)
 * @restock_target: units the weekly wholesale restock tops up to (0:
 *   none)
 * @till: gold in the till (the player collects it)
 * @reputation: 0 .. 100: satisfied customers raise it
 * @staff: (element-type LfStaffMember): the hires
 * @opened: the classic minute it opened
 * @rival_weeks: weeks a rival still draws customers away
 * @debt_weeks: weeks in a row it could not pay its costs
 * @weeks: weeks run
 * @last: the last week run
 *
 * One business.  Reference counted; borrowed records.
 */
typedef struct {
	/*< private >*/
	gint             ref_count;
	/*< public >*/
	guint            id;
	gchar           *owner;
	guint            property;
	gchar           *name;
	LfBusinessKind   kind;
	gint             region;
	LfLocationType   town_type;
	gint             price_level;
	gint             stock;
	gint             stock_quality;
	gint             restock_target;
	gint             till;
	gint             reputation;
	GPtrArray       *staff;
	guint32          opened;
	guint            rival_weeks;
	guint            debt_weeks;
	guint            weeks;
	LfBusinessWeek   last;
} LfBusiness;

GType lf_business_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BUSINESS (lf_business_get_type())

/**
 * lf_business_new:
 *
 * An empty business (price level 100, quality and reputation 50, no
 * staff) outside any #LfBusinesses: M18's realm server simulates its
 * players' businesses with lf_business_simulate_week() on records like
 * this.
 *
 * Returns: (transfer full): the business
 */
LfBusiness *
lf_business_new(void);

/**
 * lf_business_ref:
 * @self: a business
 *
 * Returns: (transfer full): @self
 */
LfBusiness *
lf_business_ref(LfBusiness *self);

/**
 * lf_business_unref:
 * @self: (transfer full): a business
 */
void
lf_business_unref(LfBusiness *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfBusiness, lf_business_unref)

#define LF_TYPE_BUSINESSES (lf_businesses_get_type())

G_DECLARE_FINAL_TYPE(LfBusinesses, lf_businesses, LF, BUSINESSES, GObject)

/**
 * LfBusinesses:
 *
 * The player's businesses, owned by the #LfEstate
 * (lf_estate_get_businesses()).  #LfBusinesses::changed after every
 * change.  Events (opened, closed, hired, fired, week, theft,
 * inspection, fine, rival, bankrupt, restocked, collected) go out on
 * %LF_HOOK_BUSINESS_EVENT; the week's customers pass through
 * %LF_HOOK_BUSINESS_DEMAND.
 */

/**
 * LfBusinesses::changed:
 * @businesses: the #LfBusinesses
 */

/**
 * lf_estate_get_businesses:
 * @self: an #LfEstate
 *
 * Returns: (transfer none): its businesses
 */
LfBusinesses *
lf_estate_get_businesses(LfEstate *self);

/**
 * lf_businesses_is_enabled:
 * @self: an #LfBusinesses
 *
 * Returns: %TRUE when business.enabled is on (always for a detached
 *   estate)
 */
gboolean
lf_businesses_is_enabled(LfBusinesses *self);

/**
 * lf_businesses_get_all:
 * @self: an #LfBusinesses
 *
 * Returns: (transfer none) (element-type LfBusiness): the businesses,
 *   oldest first
 */
GPtrArray *
lf_businesses_get_all(LfBusinesses *self);

/**
 * lf_businesses_get:
 * @self: an #LfBusinesses
 * @id: a business id
 *
 * Returns: (transfer none) (nullable): the business
 */
LfBusiness *
lf_businesses_get(
	LfBusinesses *self,
	guint         id
);

/**
 * lf_businesses_get_setup_cost:
 * @kind: a business kind
 *
 * Returns: the gold it costs to open one (`setup-cost`)
 */
gint
lf_businesses_get_setup_cost(LfBusinessKind kind);

/**
 * lf_businesses_open:
 * @self: an #LfBusinesses
 * @property: an owned vacant or home property
 * @kind: what it does
 * @name: (nullable): its name, %NULL for one after the property
 * @error: return location for a #GError
 *
 * Opens a business: the setup cost is paid from the purse, then the
 * region's account.  A bank branch needs a city or hamlet and a building
 * of quality 12 or more.
 *
 * Returns: the business's id; 0 with %LF_ERROR_NOT_ALLOWED
 */
guint
lf_businesses_open(
	LfBusinesses    *self,
	guint            property,
	LfBusinessKind   kind,
	const gchar     *name,
	GError         **error
);

/**
 * lf_businesses_close:
 * @self: an #LfBusinesses
 * @id: a business
 * @error: return location for a #GError
 *
 * Closes it: the till goes to the region's account, the staff leave, the
 * property is vacant again.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_businesses_close(
	LfBusinesses  *self,
	guint          id,
	GError       **error
);

/**
 * lf_businesses_get_candidates:
 * @self: an #LfBusinesses
 * @id: a business
 *
 * The people looking for work there this week (`candidates` of them,
 * drawn per business per week; those hired this week are gone).
 *
 * Returns: (transfer container) (element-type LfStaffMember): the
 *   candidates
 */
GPtrArray *
lf_businesses_get_candidates(
	LfBusinesses *self,
	guint         id
);

/**
 * lf_businesses_hire:
 * @self: an #LfBusinesses
 * @id: a business
 * @candidate: the index of a candidate of lf_businesses_get_candidates()
 * @error: return location for a #GError
 *
 * Returns: the hire's id; 0 with %LF_ERROR_NOT_ALLOWED (`staff-max`, no
 *   such candidate)
 */
guint
lf_businesses_hire(
	LfBusinesses  *self,
	guint          id,
	guint          candidate,
	GError       **error
);

/**
 * lf_businesses_fire:
 * @self: an #LfBusinesses
 * @id: a business
 * @staff: a hire's id
 * @error: return location for a #GError
 *
 * Returns: %TRUE when they left
 */
gboolean
lf_businesses_fire(
	LfBusinesses  *self,
	guint          id,
	guint          staff,
	GError       **error
);

/**
 * lf_businesses_set_price_level:
 * @self: an #LfBusinesses
 * @id: a business
 * @percent: percent of the usual prices, clamped to 50 .. 200
 *
 * Returns: %TRUE when the business exists
 */
gboolean
lf_businesses_set_price_level(
	LfBusinesses *self,
	guint         id,
	gint          percent
);

/**
 * lf_businesses_set_restock_target:
 * @self: an #LfBusinesses
 * @id: a business
 * @units: units the weekly wholesale restock tops up to (0: none)
 *
 * Returns: %TRUE when the business exists
 */
gboolean
lf_businesses_set_restock_target(
	LfBusinesses *self,
	guint         id,
	gint          units
);

/**
 * lf_businesses_add_stock_source:
 * @self: an #LfBusinesses
 * @source: a stock source (its name must be new)
 *
 * Returns: %TRUE when added
 */
gboolean
lf_businesses_add_stock_source(
	LfBusinesses  *self,
	LfStockSource *source
);

/**
 * lf_businesses_remove_stock_source:
 * @self: an #LfBusinesses
 * @name: a source's name ("wholesale" stays)
 *
 * Returns: %TRUE when removed
 */
gboolean
lf_businesses_remove_stock_source(
	LfBusinesses *self,
	const gchar  *name
);

/**
 * lf_businesses_get_stock_source:
 * @self: an #LfBusinesses
 * @name: a source's name
 *
 * Returns: (transfer none) (nullable): the source
 */
LfStockSource *
lf_businesses_get_stock_source(
	LfBusinesses *self,
	const gchar  *name
);

/**
 * lf_businesses_get_stock_source_names:
 * @self: an #LfBusinesses
 *
 * Returns: (transfer full): the sources' names, "wholesale" first
 */
GStrv
lf_businesses_get_stock_source_names(LfBusinesses *self);

/**
 * lf_businesses_restock:
 * @self: an #LfBusinesses
 * @id: a business
 * @source: (nullable): a source's name, %NULL for "wholesale"
 * @units: units wanted
 * @error: return location for a #GError
 *
 * Takes goods from a source; their cost is paid from the till, then the
 * purse, then the region's account, and booked.  The stock's quality
 * becomes the mean of old and new units.
 *
 * Returns: the units stocked; 0 with %LF_ERROR_NOT_ALLOWED (a bank
 *   branch, nothing available, gold) or %LF_ERROR_NOT_FOUND
 */
gint
lf_businesses_restock(
	LfBusinesses  *self,
	guint          id,
	const gchar   *source,
	gint           units,
	GError       **error
);

/**
 * lf_businesses_collect:
 * @self: an #LfBusinesses
 * @id: a business
 *
 * Moves the till into the region's bank account.
 *
 * Returns: the gold collected
 */
gint
lf_businesses_collect(
	LfBusinesses *self,
	guint         id
);

/**
 * lf_business_simulate_week:
 * @self: an #LfBusinesses
 * @business: a business
 * @week: the week
 * @out: (out caller-allocates): the week's result
 *
 * The demand model, without changing anything: customers from the
 * kind, the town, the region's index and conditions, the price level,
 * reputation, the artisans' skill, a rival, the weekly swing (seeded by
 * the business and the week) and %LF_HOOK_BUSINESS_DEMAND; sales capped
 * by staff and stock; revenue, wages, upkeep; the week's theft,
 * inspection and rival rolls.  Two calls give the same result.
 */
void
lf_business_simulate_week(
	LfBusinesses     *self,
	const LfBusiness *business,
	guint             week,
	LfBusinessWeek   *out
);

/**
 * lf_businesses_run_week:
 * @self: an #LfBusinesses
 * @week: the week
 *
 * Runs one week of every business: the simulation applied (stock sold,
 * the till, reputation, a rival, the ledger), the costs paid from the
 * till then the region's account (a business in debt `debt-weeks` weeks
 * closes), then the wholesale restock to the target.  The estate calls
 * it at each week boundary.
 */
void
lf_businesses_run_week(
	LfBusinesses *self,
	guint         week
);

/**
 * lf_businesses_save_state:
 * @self: an #LfBusinesses
 *
 * Returns: (transfer full): the section "estate-businesses"
 */
GVariant *
lf_businesses_save_state(LfBusinesses *self);

/**
 * lf_businesses_restore_state:
 * @self: an #LfBusinesses
 * @state: a state from lf_businesses_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error nothing changes
 */
gboolean
lf_businesses_restore_state(
	LfBusinesses  *self,
	GVariant      *state,
	GError       **error
);

/**
 * lf_businesses_reset:
 * @self: an #LfBusinesses
 *
 * No businesses (a new game); the stock sources stay.
 */
void
lf_businesses_reset(LfBusinesses *self);

G_END_DECLS

#endif /* LF_BUSINESS_H */
