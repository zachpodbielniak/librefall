/*
 * lf-business.c - businesses in the player's buildings: staff, prices,
 *   stock, accounts, the weekly result and its events
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  The demand model (lf_business_simulate_week()) is a
 * pure function of the business, the week and the estate's seed; the
 * week's run applies it: stock sold, the till, wages and upkeep paid
 * (from the till, then the region's bank account), the events, the
 * ledger, then the wholesale restock.  See docs/economy/business.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"

#include <string.h>

#define BUSINESSES_STATE_VERSION (1u)

#define STAFF_TYPE    "(usiiiu)"
#define WEEK_TYPE     "(uiiiiiiis)"
#define BUSINESS_TYPE "(usus" "iiiiiiiii" "uuuu" WEEK_TYPE "a" STAFF_TYPE ")"

/* what lf_estate_market_hash() rolls (its third key) */
#define ROLL_SWING      (0x3000u)
#define ROLL_THEFT      (0x3100u)
#define ROLL_THEFT_SIZE (0x3101u)
#define ROLL_INSPECTION (0x3200u)
#define ROLL_BOOKS      (0x3201u)
#define ROLL_RIVAL      (0x3300u)
#define ROLL_CANDIDATE  (0x3400u)

G_DEFINE_ENUM_TYPE(LfStaffRole, lf_staff_role,
	G_DEFINE_ENUM_VALUE(LF_STAFF_ROLE_CLERK, "clerk"),
	G_DEFINE_ENUM_VALUE(LF_STAFF_ROLE_ARTISAN, "artisan"),
	G_DEFINE_ENUM_VALUE(LF_STAFF_ROLE_GUARD, "guard"),
	G_DEFINE_ENUM_VALUE(LF_STAFF_ROLE_ACCOUNTANT, "accountant"))

G_DEFINE_BOXED_TYPE(LfStaffMember, lf_staff_member, lf_staff_member_ref, lf_staff_member_unref)
G_DEFINE_BOXED_TYPE(LfBusiness, lf_business, lf_business_ref, lf_business_unref)

struct _LfBusinesses {
	GObject      parent_instance;

	LfEstate    *estate;        /* weak: the estate owns us */
	GPtrArray   *all;           /* LfBusiness *, owned */
	guint        next_id;
	guint        next_staff;
	GPtrArray   *sources;       /* LfStockSource *, owned; "wholesale" first */
	LfWholesaleStock *wholesale; /* borrowed from @sources */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfBusinesses, lf_businesses, G_TYPE_OBJECT)

/* --- boxed records --- */

static LfStaffMember *
staff_new(void)
{
	LfStaffMember *self;

	self = g_new0(LfStaffMember, 1);
	self->ref_count = 1;
	return self;
}

LfStaffMember *
lf_staff_member_new(void)
{
	return staff_new();
}

LfStaffMember *
lf_staff_member_ref(LfStaffMember *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_staff_member_unref(LfStaffMember *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self);
	}
}

static LfBusiness *
business_new(void)
{
	LfBusiness *self;

	self = g_new0(LfBusiness, 1);
	self->ref_count = 1;
	self->price_level = 100;
	self->stock_quality = 50;
	self->reputation = 50;
	self->staff = g_ptr_array_new_with_free_func((GDestroyNotify)lf_staff_member_unref);
	return self;
}

LfBusiness *
lf_business_new(void)
{
	return business_new();
}

LfBusiness *
lf_business_ref(LfBusiness *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_business_unref(LfBusiness *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->owner);
		g_free(self->name);
		g_ptr_array_unref(self->staff);
		g_free(self);
	}
}

/* --- the object --- */

static void
lf_businesses_finalize(GObject *object)
{
	LfBusinesses *self;

	self = LF_BUSINESSES(object);
	g_ptr_array_unref(self->all);
	g_ptr_array_unref(self->sources);
	G_OBJECT_CLASS(lf_businesses_parent_class)->finalize(object);
}

static void
lf_businesses_class_init(LfBusinessesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_businesses_finalize;

	/* LfBusinesses::changed (documented in the header) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_businesses_init(LfBusinesses *self)
{
	self->all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_business_unref);
	self->sources = g_ptr_array_new_with_free_func(g_object_unref);
	self->wholesale = lf_wholesale_stock_new();
	g_ptr_array_add(self->sources, self->wholesale);
	self->next_id = 1;
	self->next_staff = 1;
}

LfBusinesses *
lf_businesses_new(LfEstate *estate)
{
	LfBusinesses *self;

	self = (LfBusinesses *)g_object_new(LF_TYPE_BUSINESSES, NULL);
	self->estate = estate;
	return self;
}

static void
changed(LfBusinesses *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

gboolean
lf_businesses_is_enabled(LfBusinesses *self)
{
	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);
	return lf_estate_option(self->estate, "business-enabled", TRUE);
}

GPtrArray *
lf_businesses_get_all(LfBusinesses *self)
{
	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);
	return self->all;
}

LfBusiness *
lf_businesses_get(
	LfBusinesses *self,
	guint         id
){
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);

	for (i = 0; i < self->all->len; i++) {
		LfBusiness *b;

		b = (LfBusiness *)g_ptr_array_index(self->all, i);
		if (b->id == id)
			return b;
	}
	return NULL;
}

gint
lf_businesses_get_setup_cost(LfBusinessKind kind)
{
	return lf_estate_table_at("setup-cost", (guint)kind, 2000);
}

static gboolean
refuse(
	GError      **error,
	const gchar  *text
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, text);
	return FALSE;
}

/* the business @id, or NULL with LF_ERROR_NOT_FOUND */
static LfBusiness *
require(
	LfBusinesses  *self,
	guint          id,
	GError       **error
){
	LfBusiness *b;

	b = lf_businesses_get(self, id);
	if (b == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no business %u.", id);
	return b;
}

/* the word a business is named with */
static const gchar *
kind_word(LfBusinessKind kind)
{
	switch (kind) {
	case LF_BUSINESS_KIND_TAVERN:
		return "Tavern";
	case LF_BUSINESS_KIND_SMITHY:
		return "Smithy";
	case LF_BUSINESS_KIND_CARAVAN:
		return "Caravan Company";
	case LF_BUSINESS_KIND_ALCHEMIST:
		return "Apothecary";
	case LF_BUSINESS_KIND_BANK_BRANCH:
		return "Counting House";
	case LF_BUSINESS_KIND_SHOP:
	default:
		return "Trading Post";
	}
}

guint
lf_businesses_open(
	LfBusinesses    *self,
	guint            property,
	LfBusinessKind   kind,
	const gchar     *name,
	GError         **error
){
	g_autofree gchar *what = NULL;
	LfSession *session;
	LfProperty *p;
	LfBusiness *b;
	gint cost;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), 0);

	if (!lf_businesses_is_enabled(self)) {
		refuse(error, "Businesses are off (business.enabled).");
		return 0;
	}
	if ((gint)kind < 0 || kind > LF_BUSINESS_KIND_BANK_BRANCH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "There is no business kind %d.", (gint)kind);
		return 0;
	}
	p = lf_estate_get_property(self->estate, property);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no property %u.", property);
		return 0;
	}
	if (p->state != LF_PROPERTY_STATE_VACANT && p->state != LF_PROPERTY_STATE_HOME) {
		refuse(error, "A business needs a property of yours that is empty or your home.");
		return 0;
	}
	if (kind == LF_BUSINESS_KIND_BANK_BRANCH &&
	    (p->quality < 12 || (p->town_type != LF_LOCATION_TYPE_TOWN_CITY && p->town_type != LF_LOCATION_TYPE_TOWN_HAMLET))) {
		refuse(error, "A bank branch needs a fine building in a city or a large town.");
		return 0;
	}
	cost = lf_businesses_get_setup_cost(kind);
	if (!lf_estate_pay(self->estate, p->region, cost, TRUE, error))
		return 0;

	b = business_new();
	b->id = self->next_id++;
	b->owner = g_strdup(LF_ESTATE_PLAYER);
	b->property = property;
	session = lf_estate_get_session(self->estate);
	if (name != NULL && name[0] != '\0')
		b->name = g_strdup(name);
	else if (session != NULL && lf_session_get_player_name(session) != NULL)
		b->name = g_strdup_printf("%s's %s", lf_session_get_player_name(session), kind_word(kind));
	else
		b->name = g_strdup_printf("The %s %s", p->town != NULL ? p->town : "Town", kind_word(kind));
	b->kind = kind;
	b->region = p->region;
	b->town_type = p->town_type;
	b->opened = lf_estate_now(self->estate);
	g_ptr_array_add(self->all, b);
	lf_estate_set_business(self->estate, property, b->id);
	what = g_strdup_printf("Opened %s", b->name);
	lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_BUSINESS, b->id, what, -cost);
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "opened", b->id, cost, b->region, b->name);
	changed(self);
	return b->id;
}

gboolean
lf_businesses_close(
	LfBusinesses  *self,
	guint          id,
	GError       **error
){
	g_autofree gchar *what = NULL;
	g_autofree gchar *name = NULL;
	LfBusiness *b;
	guint property;
	gint till;
	gint region;
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);

	b = require(self, id, error);
	if (b == NULL)
		return FALSE;
	till = b->till;
	region = b->region;
	property = b->property;
	name = g_strdup(b->name);
	if (till > 0 && lf_estate_deposit(self->estate, region, till)) {
		what = g_strdup_printf("The till of %s", name);
		lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_BUSINESS, id, what, till);
	}
	for (i = 0; i < self->all->len; i++)
		if (g_ptr_array_index(self->all, i) == (gpointer)b) {
			g_ptr_array_remove_index(self->all, i);
			break;
		}
	lf_estate_set_business(self->estate, property, 0);
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "closed", id, till, region, name);
	changed(self);
	return TRUE;
}

/* --- staff --- */

/* the week of the estate's clock */
static guint
week_now(LfBusinesses *self)
{
	return lf_estate_now(self->estate) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_WEEK;
}

static gboolean
has_staff_named(
	const LfBusiness *b,
	const gchar      *name
){
	guint i;

	for (i = 0; i < b->staff->len; i++)
		if (g_strcmp0(((LfStaffMember *)g_ptr_array_index(b->staff, i))->name, name) == 0)
			return TRUE;
	return FALSE;
}

GPtrArray *
lf_businesses_get_candidates(
	LfBusinesses *self,
	guint         id
){
	LfBusiness *b;
	GPtrArray *out;
	guint64 seed;
	guint week;
	gint n;
	gint lo;
	gint hi;
	gint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_staff_member_unref);
	b = lf_businesses_get(self, id);
	if (b == NULL)
		return out;
	seed = lf_estate_get_seed(self->estate);
	week = week_now(self);
	n = CLAMP(lf_estate_market_table_int("candidates", 3), 0, 12);
	lf_estate_market_table_range("staff-skill", &lo, &hi, 15, 85);
	for (i = 0; i < n; i++) {
		LfStaffMember *c;

		c = staff_new();
		c->name = lf_estate_make_name(seed, b->id, week, ROLL_CANDIDATE + (guint)i * 4);
		c->role = (LfStaffRole)lf_estate_market_roll(seed, b->id, week, ROLL_CANDIDATE + (guint)i * 4 + 1, 0, 3);
		c->skill = lf_estate_market_roll(seed, b->id, week, ROLL_CANDIDATE + (guint)i * 4 + 2, lo, hi);
		c->wage = lf_estate_market_table_int("wage-base", 12) +
		          c->skill * lf_estate_market_table_int("wage-per-skill", 4) / 10;
		/* someone already hired is no longer looking */
		if (has_staff_named(b, c->name))
			lf_staff_member_unref(c);
		else
			g_ptr_array_add(out, c);
	}
	return out;
}

guint
lf_businesses_hire(
	LfBusinesses  *self,
	guint          id,
	guint          candidate,
	GError       **error
){
	g_autoptr(GPtrArray) candidates = NULL;
	g_autofree gchar *text = NULL;
	LfStaffMember *hire;
	LfBusiness *b;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), 0);

	b = require(self, id, error);
	if (b == NULL)
		return 0;
	if ((gint)b->staff->len >= lf_estate_market_table_int("staff-max", 6)) {
		refuse(error, "There is no work for more staff.");
		return 0;
	}
	candidates = lf_businesses_get_candidates(self, id);
	if (candidate >= candidates->len) {
		refuse(error, "There is no such candidate.");
		return 0;
	}
	hire = lf_staff_member_ref((LfStaffMember *)g_ptr_array_index(candidates, candidate));
	hire->id = self->next_staff++;
	hire->hired = lf_estate_now(self->estate);
	g_ptr_array_add(b->staff, hire);
	text = g_strdup_printf("%s (%s, skill %d, %d gold a week)", hire->name,
	                       lf_enum_to_nick(LF_TYPE_STAFF_ROLE, hire->role), hire->skill, hire->wage);
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "hired", b->id, hire->wage, b->region, text);
	changed(self);
	return hire->id;
}

gboolean
lf_businesses_fire(
	LfBusinesses  *self,
	guint          id,
	guint          staff,
	GError       **error
){
	LfBusiness *b;
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);

	b = require(self, id, error);
	if (b == NULL)
		return FALSE;
	for (i = 0; i < b->staff->len; i++) {
		LfStaffMember *m;

		m = (LfStaffMember *)g_ptr_array_index(b->staff, i);
		if (m->id == staff) {
			lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "fired", b->id, 0, b->region, m->name);
			g_ptr_array_remove_index(b->staff, i);
			changed(self);
			return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No one with id %u works there.", staff);
	return FALSE;
}

gboolean
lf_businesses_set_price_level(
	LfBusinesses *self,
	guint         id,
	gint          percent
){
	LfBusiness *b;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);

	b = lf_businesses_get(self, id);
	if (b == NULL)
		return FALSE;
	b->price_level = CLAMP(percent, 50, 200);
	changed(self);
	return TRUE;
}

gboolean
lf_businesses_set_restock_target(
	LfBusinesses *self,
	guint         id,
	gint          units
){
	LfBusiness *b;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);

	b = lf_businesses_get(self, id);
	if (b == NULL)
		return FALSE;
	b->restock_target = CLAMP(units, 0, 100000);
	changed(self);
	return TRUE;
}

/* --- stock --- */

gboolean
lf_businesses_add_stock_source(
	LfBusinesses  *self,
	LfStockSource *source
){
	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);
	g_return_val_if_fail(LF_IS_STOCK_SOURCE(source), FALSE);

	if (lf_businesses_get_stock_source(self, lf_stock_source_get_name(source)) != NULL)
		return FALSE;
	g_ptr_array_add(self->sources, g_object_ref(source));
	return TRUE;
}

gboolean
lf_businesses_remove_stock_source(
	LfBusinesses *self,
	const gchar  *name
){
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);

	/* index 0 is wholesale: it stays */
	for (i = 1; i < self->sources->len; i++)
		if (g_strcmp0(lf_stock_source_get_name(LF_STOCK_SOURCE(g_ptr_array_index(self->sources, i))), name) == 0) {
			g_ptr_array_remove_index(self->sources, i);
			return TRUE;
		}
	return FALSE;
}

LfStockSource *
lf_businesses_get_stock_source(
	LfBusinesses *self,
	const gchar  *name
){
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);

	for (i = 0; i < self->sources->len; i++) {
		LfStockSource *source;

		source = LF_STOCK_SOURCE(g_ptr_array_index(self->sources, i));
		if (g_strcmp0(lf_stock_source_get_name(source), name) == 0)
			return source;
	}
	return NULL;
}

GStrv
lf_businesses_get_stock_source_names(LfBusinesses *self)
{
	GStrv names;
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);

	names = g_new0(gchar *, self->sources->len + 1);
	for (i = 0; i < self->sources->len; i++)
		names[i] = g_strdup(lf_stock_source_get_name(LF_STOCK_SOURCE(g_ptr_array_index(self->sources, i))));
	return names;
}

/* pays @amount for @b: the till, then (@use_purse) the purse, then the account */
static gboolean
pay_for(
	LfBusinesses  *self,
	LfBusiness    *b,
	gint           amount,
	gboolean       use_purse,
	GError       **error
){
	gint from_till;

	from_till = MIN(b->till, amount);
	if (!lf_estate_pay(self->estate, b->region, amount - from_till, use_purse, error))
		return FALSE;
	b->till -= from_till;
	return TRUE;
}

/* the restock itself; @use_purse for the player's own restocks */
static gint
restock(
	LfBusinesses  *self,
	LfBusiness    *b,
	const gchar   *source_name,
	gint           units,
	gboolean       use_purse,
	GError       **error
){
	g_autofree gchar *what = NULL;
	LfStockSource *source;
	gint available;
	gint unit_cost;
	gint quality;
	gint taken;
	gint64 cost;

	if (lf_estate_table_at("stock-per-sale", (guint)b->kind, 1) <= 0) {
		refuse(error, "A bank branch sells a service, not goods.");
		return 0;
	}
	source = lf_businesses_get_stock_source(self, source_name != NULL ? source_name : "wholesale");
	if (source == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no stock source \"%s\".", source_name);
		return 0;
	}
	if (LF_IS_WHOLESALE_STOCK(source))
		lf_wholesale_stock_set_index(LF_WHOLESALE_STOCK(source), lf_estate_index_now(self->estate, b->region));
	available = lf_stock_source_get_available(source, b->kind);
	units = MIN(units, available);
	if (units <= 0) {
		refuse(error, "That source has nothing to stock.");
		return 0;
	}
	/* the price is known before anything is handed over: the wholesale
	 * cost of the region (other sources report theirs as they hand over) */
	if (LF_IS_WHOLESALE_STOCK(source)) {
		gint64 funds;

		cost = (gint64)units * MAX(1, lf_estate_table_at("unit-cost", (guint)b->kind, 1) *
		                              lf_estate_index_now(self->estate, b->region) / 1000);
		funds = (gint64)b->till + lf_estate_account_balance(self->estate, b->region);
		if (use_purse)
			funds = (gint64)b->till + lf_estate_funds(self->estate, b->region);
		if (cost > funds) {
			refuse(error, "You cannot pay for that much stock.");
			return 0;
		}
	}
	taken = lf_stock_source_take(source, b->kind, units, &unit_cost, &quality);
	if (taken <= 0) {
		refuse(error, "That source has nothing to stock.");
		return 0;
	}
	cost = (gint64)taken * unit_cost;
	if (cost > 0 && !pay_for(self, b, (gint)MIN(cost, G_MAXINT), use_purse, error))
		return 0;
	/* the mean quality of old and new units */
	b->stock_quality = (gint)(((gint64)b->stock * b->stock_quality + (gint64)taken * quality) /
	                          MAX(b->stock + taken, 1));
	b->stock += taken;
	what = g_strdup_printf("Stock: %d units (%s)", taken, lf_stock_source_get_name(source));
	lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_BUSINESS, b->id, what, -(gint)MIN(cost, G_MAXINT));
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "restocked", b->id, taken, b->region,
	               lf_stock_source_get_name(source));
	return taken;
}

gint
lf_businesses_restock(
	LfBusinesses  *self,
	guint          id,
	const gchar   *source,
	gint           units,
	GError       **error
){
	LfBusiness *b;
	gint taken;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), 0);

	b = require(self, id, error);
	if (b == NULL)
		return 0;
	if (units <= 0) {
		refuse(error, "Stock at least one unit.");
		return 0;
	}
	taken = restock(self, b, source, units, TRUE, error);
	if (taken > 0)
		changed(self);
	return taken;
}

gint
lf_businesses_collect(
	LfBusinesses *self,
	guint         id
){
	g_autofree gchar *what = NULL;
	LfBusiness *b;
	gint till;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), 0);

	b = lf_businesses_get(self, id);
	if (b == NULL || b->till <= 0 || !lf_estate_deposit(self->estate, b->region, b->till))
		return 0;
	till = b->till;
	b->till = 0;
	what = g_strdup_printf("Collected the till of %s", b->name);
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "collected", b->id, till, b->region, what);
	changed(self);
	return till;
}

/* --- the week --- */

/* appends @nick to the week's events */
static void
add_event(
	LfBusinessWeek *week,
	const gchar    *nick
){
	if (week->events[0] != '\0')
		g_strlcat(week->events, ",", sizeof(week->events));
	g_strlcat(week->events, nick, sizeof(week->events));
}

static gint
count_role(
	const LfBusiness *b,
	LfStaffRole       role,
	gint             *skill_sum
){
	gint count;
	guint i;

	count = 0;
	if (skill_sum != NULL)
		*skill_sum = 0;
	for (i = 0; i < b->staff->len; i++) {
		LfStaffMember *m;

		m = (LfStaffMember *)g_ptr_array_index(b->staff, i);
		if (m->role != role)
			continue;
		count++;
		if (skill_sum != NULL)
			*skill_sum += m->skill;
	}
	return count;
}

void
lf_business_simulate_week(
	LfBusinesses     *self,
	const LfBusiness *b,
	guint             week,
	LfBusinessWeek   *out
){
	g_autoptr(LfHookEvent) event = NULL;
	LfRegionCondition conditions;
	LfProperty *property;
	guint64 seed;
	guint month;
	guint bit;
	guint kind;
	gint index;
	gint64 demand;
	gint64 customers;
	gint64 capacity;
	gint64 revenue;
	gint artisan_skill;
	gint clerk_skill;
	gint clerks;
	gint guards;
	gint per_sale;
	gint swing;
	gint chance;
	gint lo;
	gint hi;
	guint i;

	g_return_if_fail(LF_IS_BUSINESSES(self));
	g_return_if_fail(b != NULL && out != NULL);

	memset(out, 0, sizeof(LfBusinessWeek));
	out->week = week;
	seed = lf_estate_get_seed(self->estate);
	kind = (guint)b->kind;
	month = week * LF_ESTATE_DAYS_PER_WEEK / LF_ESTATE_DAYS_PER_MONTH;
	conditions = lf_estate_get_conditions(self->estate, b->region, month);
	index = lf_estate_get_index(self->estate, b->region, month);

	/* --- demand, per mille --- */
	demand = 1000 + (index - 1000) / 2;
	for (bit = 0; bit < LF_REGION_CONDITION_COUNT; bit++)
		if (conditions & (1u << bit)) {
			g_autofree gchar *row = g_strdup_printf("condition-demand/%u", bit);

			demand += lf_estate_table_at(row, kind, 0);
		}
	demand -= (gint64)lf_estate_market_table_int("price-elasticity", 9) * (b->price_level - 100);
	demand += (gint64)(CLAMP(b->reputation, 0, 100) - 50) * 4;
	count_role(b, LF_STAFF_ROLE_ARTISAN, &artisan_skill);
	demand += MIN(artisan_skill * 3, 300) + (CLAMP(b->stock_quality, 1, 100) - 50) * 2;
	if (b->rival_weeks > 0)
		demand -= lf_estate_market_table_int("rival-demand", 200);
	swing = MAX(lf_estate_market_table_int("demand-swing", 150), 0);
	demand += lf_estate_market_roll(seed, b->id, week, ROLL_SWING, -swing, swing);
	demand = MAX(demand, 0);
	customers = (gint64)lf_estate_table_at("customers", kind, 40) *
	            lf_estate_market_get_town_factor(b->town_type) / 1000 * demand / 1000;

	/* a mod's demand */
	event = lf_hook_event_new(LF_HOOK_BUSINESS_DEMAND);
	lf_hook_event_set_int(event, "business", b->id);
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, b->kind));
	lf_hook_event_set_int(event, "week", week);
	lf_hook_event_set_int(event, "region", b->region);
	out->customers = MAX(0, lf_estate_transform(self->estate, LF_HOOK_BUSINESS_DEMAND, event,
	                                            (gint)MIN(customers, G_MAXINT)));

	/* --- sales: staff and stock allowing --- */
	clerks = count_role(b, LF_STAFF_ROLE_CLERK, &clerk_skill);
	if (clerks == 0)
		capacity = lf_estate_market_table_int("owner-capacity", 15);
	else
		capacity = (gint64)lf_estate_market_table_int("clerk-capacity", 40) * (50 * clerks + clerk_skill) / 100;
	out->sales = (gint)MIN((gint64)out->customers, capacity);
	per_sale = lf_estate_table_at("stock-per-sale", kind, 1);
	if (per_sale > 0)
		out->sales = MIN(out->sales, b->stock / per_sale);
	revenue = (gint64)out->sales * lf_estate_table_at("unit-price", kind, 10) * b->price_level / 100 * index / 1000;
	out->revenue = (gint)MIN(revenue, G_MAXINT);

	/* --- costs --- */
	for (i = 0; i < b->staff->len; i++)
		out->wages += ((LfStaffMember *)g_ptr_array_index(b->staff, i))->wage;
	property = lf_estate_get_property(self->estate, b->property);
	out->upkeep = property != NULL ? lf_estate_get_upkeep(self->estate, property) : 0;

	/* --- events --- */
	guards = count_role(b, LF_STAFF_ROLE_GUARD, NULL);
	chance = lf_estate_market_table_int("theft-chance", 7) - guards * lf_estate_market_table_int("guard-theft", 4);
	if (conditions & LF_REGION_CONDITION_CRIME_WAVE)
		chance += 5;
	if (lf_estate_market_roll(seed, b->id, week, ROLL_THEFT, 0, 99) < chance) {
		lf_estate_market_table_range("theft-share", &lo, &hi, 100, 300);
		out->losses += (gint)(((gint64)b->till + out->revenue) *
		                      lf_estate_market_roll(seed, b->id, week, ROLL_THEFT_SIZE, lo, hi) / 1000);
		add_event(out, "theft");
	}
	if (lf_estate_market_roll(seed, b->id, week, ROLL_INSPECTION, 0, 99) <
	    lf_estate_market_table_int("inspection-chance", 6)) {
		gboolean fined;

		fined = b->price_level > lf_estate_market_table_int("inspection-price", 150) ||
		        (count_role(b, LF_STAFF_ROLE_ACCOUNTANT, NULL) == 0 &&
		         lf_estate_market_roll(seed, b->id, week, ROLL_BOOKS, 0, 99) < 50);
		add_event(out, fined ? "fine" : "inspection");
		if (fined)
			out->losses += lf_estate_market_table_int("inspection-fine", 200) *
			               lf_estate_market_get_town_factor(b->town_type) / 1000;
	}
	if (b->rival_weeks == 0 && lf_estate_market_roll(seed, b->id, week, ROLL_RIVAL, 0, 99) <
	    lf_estate_market_table_int("rival-chance", 5))
		add_event(out, "rival");

	out->profit = out->revenue - out->wages - out->upkeep - out->losses;
}

/* books a nonzero line of the week */
static void
book(
	LfBusinesses *self,
	LfBusiness   *b,
	const gchar  *what,
	gint          amount
){
	if (amount != 0)
		lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_BUSINESS, b->id, what, amount);
}

/* one business's week; FALSE when it went bankrupt and closed */
static gboolean
run_one(
	LfBusinesses *self,
	LfBusiness   *b,
	guint         week
){
	g_autofree gchar *text = NULL;
	LfBusinessWeek result;
	gint per_sale;
	gint costs;

	lf_business_simulate_week(self, b, week, &result);
	per_sale = lf_estate_table_at("stock-per-sale", (guint)b->kind, 1);
	b->stock = MAX(0, b->stock - result.sales * per_sale);
	b->till += result.revenue;
	book(self, b, "Takings", result.revenue);
	book(self, b, "Wages", -result.wages);
	book(self, b, "Upkeep", -result.upkeep);
	book(self, b, strstr(result.events, "theft") != NULL ? "Thefts and fines" : "Fines", -result.losses);

	/* the costs: the till, then the account */
	costs = result.wages + result.upkeep + result.losses;
	if (pay_for(self, b, costs, FALSE, NULL)) {
		b->debt_weeks = 0;
	} else {
		/* what the till holds goes; the rest stays unpaid */
		b->till = 0;
		b->debt_weeks++;
		text = g_strdup_printf("%s cannot pay its costs.", b->name);
		lf_estate_message(self->estate, text);
	}

	/* --- reputation and rivals --- */
	if (result.customers > 0) {
		if (result.sales * 10 >= result.customers * 9)
			b->reputation = MIN(100, b->reputation + 2);
		else if (result.sales * 10 < result.customers * 6)
			b->reputation = MAX(0, b->reputation - 3);
	}
	if (b->price_level > 150)
		b->reputation = MAX(0, b->reputation - 2);
	if (strstr(result.events, "inspection") != NULL)
		b->reputation = MIN(100, b->reputation + 2);
	if (strstr(result.events, "rival") != NULL)
		b->rival_weeks = (guint)MAX(lf_estate_market_table_int("rival-weeks", 4), 1);
	else if (b->rival_weeks > 0)
		b->rival_weeks--;
	b->last = result;
	b->weeks++;

	/* --- the hooks --- */
	if (result.events[0] != '\0') {
		g_auto(GStrv) events = g_strsplit(result.events, ",", -1);
		guint i;

		for (i = 0; events[i] != NULL; i++)
			lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, events[i], b->id, result.losses, b->region,
			               b->name);
	}
	lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "week", b->id, result.profit, b->region, b->name);

	if (b->debt_weeks >= (guint)MAX(lf_estate_market_table_int("debt-weeks", 2), 1)) {
		g_free(text);
		text = g_strdup_printf("%s went bankrupt and closed.", b->name);
		lf_estate_emit(self->estate, LF_HOOK_BUSINESS_EVENT, "bankrupt", b->id, 0, b->region, text);
		lf_estate_message(self->estate, text);
		lf_businesses_close(self, b->id, NULL);
		return FALSE;
	}

	/* --- the weekly wholesale restock --- */
	if (b->restock_target > b->stock && per_sale > 0)
		restock(self, b, "wholesale", b->restock_target - b->stock, FALSE, NULL);
	return TRUE;
}

void
lf_businesses_run_week(
	LfBusinesses *self,
	guint         week
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	g_return_if_fail(LF_IS_BUSINESSES(self));

	/* by id: a business may close while the week runs */
	ids = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < self->all->len; i++)
		g_array_append_val(ids, ((LfBusiness *)g_ptr_array_index(self->all, i))->id);
	for (i = 0; i < ids->len; i++) {
		LfBusiness *b;

		b = lf_businesses_get(self, g_array_index(ids, guint, i));
		if (b != NULL)
			run_one(self, b, week);
	}
	if (ids->len > 0)
		changed(self);
}

/* --- state --- */

GVariant *
lf_businesses_save_state(LfBusinesses *self)
{
	GVariantBuilder state;
	GVariantBuilder all;
	guint i;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), NULL);

	g_variant_builder_init(&all, G_VARIANT_TYPE("a" BUSINESS_TYPE));
	for (i = 0; i < self->all->len; i++) {
		GVariantBuilder staff;
		LfBusiness *b;
		guint j;

		b = (LfBusiness *)g_ptr_array_index(self->all, i);
		g_variant_builder_init(&staff, G_VARIANT_TYPE("a" STAFF_TYPE));
		for (j = 0; j < b->staff->len; j++) {
			LfStaffMember *m;

			m = (LfStaffMember *)g_ptr_array_index(b->staff, j);
			g_variant_builder_add(&staff, STAFF_TYPE, m->id, m->name, (gint32)m->role, m->skill, m->wage, m->hired);
		}
		g_variant_builder_add(&all, BUSINESS_TYPE, b->id, b->owner, b->property, b->name, (gint32)b->kind,
		                      b->region, (gint32)b->town_type, b->price_level, b->stock, b->stock_quality,
		                      b->restock_target, b->till, b->reputation, b->opened, b->rival_weeks,
		                      b->debt_weeks, b->weeks, b->last.week, b->last.customers, b->last.sales,
		                      b->last.revenue, b->last.wages, b->last.upkeep, b->last.losses, b->last.profit,
		                      b->last.events, &staff);
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "version", g_variant_new_uint32(BUSINESSES_STATE_VERSION));
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "next-staff", g_variant_new_uint32(self->next_staff));
	g_variant_builder_add(&state, "{sv}", "businesses", g_variant_builder_end(&all));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_businesses_restore_state(
	LfBusinesses  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GPtrArray) all = NULL;
	GVariantIter iter;
	GVariant *child;
	guint next_id;
	guint next_staff;
	guint version;

	g_return_val_if_fail(LF_IS_BUSINESSES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "businesses: not an a{sv}");
		return FALSE;
	}
	if (g_variant_lookup(state, "version", "u", &version) && version > BUSINESSES_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "businesses: layout %u is newer than %u", version,
		            BUSINESSES_STATE_VERSION);
		return FALSE;
	}
	list = g_variant_lookup_value(state, "businesses", G_VARIANT_TYPE("a" BUSINESS_TYPE));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "businesses: no \"businesses\"");
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-id", "u", &next_id))
		next_id = 1;
	if (!g_variant_lookup(state, "next-staff", "u", &next_staff))
		next_staff = 1;

	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_business_unref);
	g_variant_iter_init(&iter, list);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = child;
		g_autoptr(GVariantIter) staff = NULL;
		const gchar *owner;
		const gchar *name;
		const gchar *events;
		LfBusiness *b;
		gint32 kind;
		gint32 town_type;
		guint id;
		const gchar *staff_name;
		gint32 role;
		gint skill;
		gint wage;
		guint32 hired;

		b = business_new();
		g_variant_get(owned, "(u&su&s" "iiiiiiiii" "uuuu" "(uiiiiiii&s)" "a" STAFF_TYPE ")", &b->id, &owner,
		              &b->property, &name, &kind, &b->region, &town_type, &b->price_level, &b->stock,
		              &b->stock_quality, &b->restock_target, &b->till, &b->reputation, &b->opened,
		              &b->rival_weeks, &b->debt_weeks, &b->weeks, &b->last.week, &b->last.customers,
		              &b->last.sales, &b->last.revenue, &b->last.wages, &b->last.upkeep, &b->last.losses,
		              &b->last.profit, &events, &staff);
		b->owner = g_strdup(owner);
		b->name = g_strdup(name);
		b->kind = (LfBusinessKind)kind;
		b->town_type = (LfLocationType)town_type;
		g_strlcpy(b->last.events, events, sizeof(b->last.events));
		g_ptr_array_add(all, b);
		if (b->id == 0 || kind < 0 || kind > LF_BUSINESS_KIND_BANK_BRANCH || b->region < 0 ||
		    b->region >= LF_REGION_COUNT || lf_estate_get_property(self->estate, b->property) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "businesses: business %u is not valid", b->id);
			return FALSE;
		}
		while (g_variant_iter_next(staff, "(u&siiiu)", &id, &staff_name, &role, &skill, &wage, &hired)) {
			LfStaffMember *m;

			if (role < 0 || role > LF_STAFF_ROLE_ACCOUNTANT) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "businesses: staff %u is not valid", id);
				return FALSE;
			}
			m = staff_new();
			m->id = id;
			m->name = g_strdup(staff_name);
			m->role = (LfStaffRole)role;
			m->skill = skill;
			m->wage = wage;
			m->hired = hired;
			g_ptr_array_add(b->staff, m);
			next_staff = MAX(next_staff, id + 1);
		}
		next_id = MAX(next_id, b->id + 1);
	}

	g_ptr_array_unref(self->all);
	self->all = g_steal_pointer(&all);
	self->next_id = next_id;
	self->next_staff = next_staff;
	changed(self);
	return TRUE;
}

void
lf_businesses_reset(LfBusinesses *self)
{
	g_return_if_fail(LF_IS_BUSINESSES(self));

	g_ptr_array_set_size(self->all, 0);
	self->next_id = 1;
	self->next_staff = 1;
	changed(self);
}
