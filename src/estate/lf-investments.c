/*
 * lf-investments.c - term deposits, caravan ventures, trade company
 *   shares, regional bonds and stakes in a town's shops
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  Offers are drawn per region per month; outcomes per
 * investment per week or month, from the estate's seed, so a game's
 * investments go the same way in every run.  Gold goes to and comes
 * from the region's bank account.  See docs/economy/investments.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"
#include "economy/lf-economy-private.h"

#include <string.h>

#define INVESTMENTS_STATE_VERSION (1u)
#define INVESTMENT_TYPE "(usiiisiiiiiuui)"

/* what lf_estate_market_hash() rolls (its third key) */
#define ROLL_VENTURE       (0x4000u)
#define ROLL_VENTURE_FATE  (0x4100u)
#define ROLL_SHARE_START   (0x4200u)
#define ROLL_SHARE_SWING   (0x4201u)
#define ROLL_BOND_DEFAULT  (0x4300u)
#define ROLL_STAKE         (0x4400u)
#define ROLL_STAKE_PICK    (0x4401u)

/* the weeks a share price walks back */
#define SHARE_WALK_WEEKS (52u)

G_DEFINE_ENUM_TYPE(LfInvestmentKind, lf_investment_kind,
	G_DEFINE_ENUM_VALUE(LF_INVESTMENT_KIND_DEPOSIT, "deposit"),
	G_DEFINE_ENUM_VALUE(LF_INVESTMENT_KIND_VENTURE, "venture"),
	G_DEFINE_ENUM_VALUE(LF_INVESTMENT_KIND_COMPANY, "company"),
	G_DEFINE_ENUM_VALUE(LF_INVESTMENT_KIND_BOND, "bond"),
	G_DEFINE_ENUM_VALUE(LF_INVESTMENT_KIND_STAKE, "stake"))

G_DEFINE_BOXED_TYPE(LfInvestmentOffer, lf_investment_offer, lf_investment_offer_ref, lf_investment_offer_unref)
G_DEFINE_BOXED_TYPE(LfInvestment, lf_investment, lf_investment_ref, lf_investment_unref)

struct _LfInvestments {
	GObject     parent_instance;

	LfEstate   *estate;       /* weak: the estate owns us */
	GPtrArray  *all;          /* LfInvestment *, owned */
	guint       next_id;
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfInvestments, lf_investments, G_TYPE_OBJECT)

/* our own words for ventures */
static const gchar * const goods[] = {
	"Wool", "Salt", "Timber", "Wine", "Iron", "Spice", "Cloth", "Grain", "Furs", "Glassware"
};

static const gchar * const roads[] = {
	"along the coast road", "over the hill passes", "to the river towns", "down the south road",
	"to the capital", "across the moors"
};

/* --- boxed records --- */

static LfInvestmentOffer *
offer_new(void)
{
	LfInvestmentOffer *self;

	self = g_new0(LfInvestmentOffer, 1);
	self->ref_count = 1;
	return self;
}

LfInvestmentOffer *
lf_investment_offer_ref(LfInvestmentOffer *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_investment_offer_unref(LfInvestmentOffer *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self);
	}
}

static LfInvestment *
investment_new(void)
{
	LfInvestment *self;

	self = g_new0(LfInvestment, 1);
	self->ref_count = 1;
	return self;
}

LfInvestment *
lf_investment_ref(LfInvestment *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_investment_unref(LfInvestment *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->owner);
		g_free(self->name);
		g_free(self);
	}
}

/* --- the object --- */

static void
lf_investments_finalize(GObject *object)
{
	g_ptr_array_unref(LF_INVESTMENTS(object)->all);
	G_OBJECT_CLASS(lf_investments_parent_class)->finalize(object);
}

static void
lf_investments_class_init(LfInvestmentsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_investments_finalize;

	/* LfInvestments::changed (documented in the header) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_investments_init(LfInvestments *self)
{
	self->all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_investment_unref);
	self->next_id = 1;
}

LfInvestments *
lf_investments_new(LfEstate *estate)
{
	LfInvestments *self;

	self = (LfInvestments *)g_object_new(LF_TYPE_INVESTMENTS, NULL);
	self->estate = estate;
	return self;
}

static void
changed(LfInvestments *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

gboolean
lf_investments_is_enabled(LfInvestments *self)
{
	g_return_val_if_fail(LF_IS_INVESTMENTS(self), FALSE);
	return lf_estate_option(self->estate, "invest-enabled", TRUE);
}

GPtrArray *
lf_investments_get_all(LfInvestments *self)
{
	g_return_val_if_fail(LF_IS_INVESTMENTS(self), NULL);
	return self->all;
}

LfInvestment *
lf_investments_get(
	LfInvestments *self,
	guint          id
){
	guint i;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), NULL);

	for (i = 0; i < self->all->len; i++) {
		LfInvestment *inv;

		inv = (LfInvestment *)g_ptr_array_index(self->all, i);
		if (inv->id == id)
			return inv;
	}
	return NULL;
}

static guint32
now(LfInvestments *self)
{
	return lf_estate_now(self->estate);
}

static guint
month_of(guint32 minute)
{
	return minute / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_MONTH;
}

/* --- share prices --- */

gint
lf_investments_get_share_price(
	LfInvestments *self,
	gint           region,
	guint          week
){
	guint64 seed;
	gint64 price;
	gint swing;
	gint lo;
	gint hi;
	guint w;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), 1);

	seed = lf_estate_get_seed(self->estate);
	lf_estate_market_table_range("share-price", &lo, &hi, 40, 160);
	swing = MAX(lf_estate_market_table_int("share-swing", 60), 0);
	price = (gint64)lf_estate_market_roll(seed, (guint64)(guint)region, 0, ROLL_SHARE_START, lo, hi) * 1000;
	/* the last weeks' walk: each week's swing plus a tenth of the region's
	 * market away from 1000 (prosperity lifts, war sinks) */
	for (w = week >= SHARE_WALK_WEEKS ? week - SHARE_WALK_WEEKS + 1 : 0; w <= week; w++) {
		gint step;
		gint index;

		index = lf_estate_get_index(self->estate, region, w * LF_ESTATE_DAYS_PER_WEEK / LF_ESTATE_DAYS_PER_MONTH);
		step = lf_estate_market_roll(seed, (guint64)(guint)region, w, ROLL_SHARE_SWING, -swing, swing) +
		       (index - 1000) / 10;
		price = price * (1000 + step) / 1000;
		price = MAX(price, 1000);
	}
	return (gint)MIN(price / 1000, G_MAXINT);
}

/* --- offers --- */

/* the default chance of a region's bond this month, percent */
static gint
bond_risk(
	LfInvestments     *self,
	LfRegionCondition  conditions
){
	gint risk;

	(void)self;
	risk = 0;
	if (conditions & LF_REGION_CONDITION_WAR)
		risk += lf_estate_table_at("bond-default", 0, 5);
	if (conditions & LF_REGION_CONDITION_PLAGUE)
		risk += lf_estate_table_at("bond-default", 1, 2);
	if (conditions & LF_REGION_CONDITION_FAMINE)
		risk += lf_estate_table_at("bond-default", 2, 2);
	return risk;
}

/* the offers without a town's shops' names */
static GPtrArray *
offers(
	LfInvestments  *self,
	gint            region,
	const gint     *building_keys,
	const gchar   **shop_names,
	guint           n_keys,
	const gchar    *region_name
){
	LfRegionCondition conditions;
	GPtrArray *out;
	guint64 seed;
	guint month;
	guint week;
	gint lo;
	gint hi;
	guint i;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_investment_offer_unref);
	if (!lf_investments_is_enabled(self) || region < 0 || region >= LF_REGION_COUNT)
		return out;
	seed = lf_estate_get_seed(self->estate);
	month = month_of(now(self));
	week = now(self) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_WEEK;
	conditions = lf_estate_get_conditions(self->estate, region, month);

	/* --- term deposits --- */
	for (i = 0; i < 8; i++) {
		g_autofree gchar *row = g_strdup_printf("deposit-terms/%u", i);
		LfInvestmentOffer *o;
		gint months;

		months = lf_estate_table_at(row, 0, 0);
		if (months <= 0)
			break;
		o = offer_new();
		o->kind = LF_INVESTMENT_KIND_DEPOSIT;
		o->key = months;
		o->region = region;
		o->months = months;
		o->rate = lf_estate_table_at(row, 1, 5);
		o->minimum = lf_estate_market_table_int("deposit-min", 100);
		o->name = g_strdup_printf("Term deposit, %d months", months);
		g_ptr_array_add(out, o);
	}

	/* --- two caravan ventures --- */
	for (i = 0; i < 2; i++) {
		LfInvestmentOffer *o;
		guint64 key;
		gint risk_lo;
		gint risk_hi;

		key = (guint64)month * 4 + i;
		o = offer_new();
		o->kind = LF_INVESTMENT_KIND_VENTURE;
		o->key = (gint)(month * 4 + i);
		o->region = region;
		lf_estate_market_table_range("venture-months", &lo, &hi, 1, 2);
		o->months = lf_estate_market_roll(seed, (guint64)(guint)region, key, ROLL_VENTURE, lo, hi);
		lf_estate_market_table_range("venture-risk", &risk_lo, &risk_hi, 10, 55);
		o->risk = lf_estate_market_roll(seed, (guint64)(guint)region, key, ROLL_VENTURE + 1, risk_lo, risk_hi);
		if (conditions & (LF_REGION_CONDITION_WAR | LF_REGION_CONDITION_CRIME_WAVE))
			o->risk = MIN(95, o->risk + lf_estate_market_table_int("venture-danger", 15));
		/* the return grows with the risk */
		lf_estate_market_table_range("venture-return", &lo, &hi, 15, 70);
		o->rate = lo + (hi - lo) * (CLAMP(o->risk, risk_lo, risk_hi) - risk_lo) / MAX(risk_hi - risk_lo, 1);
		o->minimum = lf_estate_market_table_int("venture-min", 200);
		o->name = g_strdup_printf("%s caravan %s",
		                          goods[lf_estate_market_hash(seed, (guint64)(guint)region, key, ROLL_VENTURE + 2) %
		                                G_N_ELEMENTS(goods)],
		                          roads[lf_estate_market_hash(seed, (guint64)(guint)region, key, ROLL_VENTURE + 3) %
		                                G_N_ELEMENTS(roads)]);
		g_ptr_array_add(out, o);
	}

	/* --- the region's trade company --- */
	{
		LfInvestmentOffer *o;

		o = offer_new();
		o->kind = LF_INVESTMENT_KIND_COMPANY;
		o->key = region;
		o->region = region;
		o->risk = 20;
		o->unit_price = lf_investments_get_share_price(self, region, week);
		o->minimum = o->unit_price;
		o->name = region_name != NULL ? g_strdup_printf("Shares of the %s Trade Company", region_name)
		                              : g_strdup("Shares of the Trade Company");
		g_ptr_array_add(out, o);
	}

	/* --- a bond of the treasury --- */
	{
		LfInvestmentOffer *o;

		o = offer_new();
		o->kind = LF_INVESTMENT_KIND_BOND;
		lf_estate_market_table_range("bond-months", &lo, &hi, 6, 12);
		o->months = month % 2 == 0 ? lo : hi;
		o->key = o->months;
		o->region = region;
		lf_estate_market_table_range("bond-coupon", &lo, &hi, 6, 14);
		o->risk = bond_risk(self, conditions);
		/* a treasury at war pays more for its gold */
		o->rate = conditions & LF_REGION_CONDITION_WAR ? hi : lo + o->risk / 2;
		o->minimum = lf_estate_market_table_int("bond-min", 500);
		o->name = region_name != NULL ? g_strdup_printf("Bond of the %s treasury, %d months", region_name, o->months)
		                              : g_strdup_printf("Treasury bond, %d months", o->months);
		g_ptr_array_add(out, o);
	}

	/* --- stakes in up to two of the town's shops --- */
	for (i = 0; i < 2 && n_keys > 0; i++) {
		LfInvestmentOffer *o;
		guint pick;
		guint j;
		gboolean taken;

		pick = (guint)(lf_estate_market_hash(seed, (guint64)(guint)region, (guint64)month * 2 + i, ROLL_STAKE_PICK) %
		               n_keys);
		taken = FALSE;
		for (j = 0; j < out->len; j++) {
			LfInvestmentOffer *other;

			other = (LfInvestmentOffer *)g_ptr_array_index(out, j);
			if (other->kind == LF_INVESTMENT_KIND_STAKE && other->key == building_keys[pick])
				taken = TRUE;
		}
		if (taken)
			continue;
		o = offer_new();
		o->kind = LF_INVESTMENT_KIND_STAKE;
		o->key = building_keys[pick];
		o->region = region;
		lf_estate_market_table_range("stake-dividend", &lo, &hi, -15, 35);
		o->rate = (lo + hi) / 2;
		o->risk = 30;
		o->minimum = lf_estate_market_table_int("stake-min", 250);
		o->name = shop_names != NULL && shop_names[pick] != NULL
		          ? g_strdup_printf("A stake in %s", shop_names[pick])
		          : g_strdup("A stake in a shop of the town");
		g_ptr_array_add(out, o);
	}
	return out;
}

GPtrArray *
lf_investments_get_offers(
	LfInvestments *self,
	gint           region,
	const gint    *building_keys,
	guint          n_keys
){
	g_return_val_if_fail(LF_IS_INVESTMENTS(self), NULL);
	return offers(self, region, building_keys, NULL, building_keys != NULL ? n_keys : 0, NULL);
}

GPtrArray *
lf_investments_get_offers_here(LfInvestments *self)
{
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GPtrArray) names = NULL;
	LfBuildingDirectory *directory;
	LfLocation *location;
	LfSession *session;
	LfWorld *world;
	guint i;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), NULL);

	session = lf_estate_get_session(self->estate);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL)
		return g_ptr_array_new_with_free_func((GDestroyNotify)lf_investment_offer_unref);
	keys = g_array_new(FALSE, FALSE, sizeof(gint));
	names = g_ptr_array_new();
	directory = lf_session_get_buildings(session);
	for (i = 0; directory != NULL && i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		if (info == NULL || info->name == NULL ||
		    (info->building_type != LF_BUILDING_TYPE_TAVERN && !lf_economy_is_shop_type(info->building_type)))
			continue;
		g_array_append_val(keys, info->key);
		g_ptr_array_add(names, info->name);
	}
	return offers(self, (gint)lf_location_get_region_index(location), (const gint *)(gpointer)keys->data,
	              (const gchar **)names->pdata, keys->len, lf_location_get_region_name(location));
}

/* --- investing --- */

static gboolean
refuse(
	GError      **error,
	const gchar  *text
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, text);
	return FALSE;
}

guint
lf_investments_invest(
	LfInvestments            *self,
	const LfInvestmentOffer  *offer,
	gint                      amount,
	GError                  **error
){
	g_autofree gchar *what = NULL;
	LfInvestment *inv;
	gint units;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), 0);
	g_return_val_if_fail(offer != NULL, 0);

	if (!lf_investments_is_enabled(self)) {
		refuse(error, "Investments are off (invest.enabled).");
		return 0;
	}
	if (amount < offer->minimum || amount <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The bank takes no less than %d gold for that.",
		            offer->minimum);
		return 0;
	}
	units = 0;
	if (offer->kind == LF_INVESTMENT_KIND_COMPANY) {
		/* as many whole shares as the gold buys */
		units = amount / MAX(offer->unit_price, 1);
		amount = units * MAX(offer->unit_price, 1);
	}
	if (!lf_estate_pay(self->estate, offer->region, amount, TRUE, error))
		return 0;

	inv = investment_new();
	inv->id = self->next_id++;
	inv->owner = g_strdup(LF_ESTATE_PLAYER);
	inv->kind = offer->kind;
	inv->key = offer->key;
	inv->region = offer->region;
	inv->name = g_strdup(offer->name);
	inv->principal = amount;
	inv->value = amount;
	inv->units = units;
	inv->rate = offer->rate;
	inv->risk = offer->risk;
	inv->opened = now(self);
	if (offer->months > 0)
		inv->matures = inv->opened + (guint32)offer->months * LF_ESTATE_DAYS_PER_MONTH * LF_ESTATE_MINUTES_PER_DAY;
	g_ptr_array_add(self->all, inv);
	what = g_strdup_printf("Invested in %s", inv->name);
	lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_INVEST, inv->id, what, -amount);
	lf_estate_emit(self->estate, LF_HOOK_INVESTMENT_EVENT, "opened", inv->id, amount, inv->region, inv->name);
	changed(self);
	return inv->id;
}

/* drops @inv (borrowed: freed) */
static void
remove_investment(
	LfInvestments *self,
	LfInvestment  *inv
){
	guint i;

	for (i = 0; i < self->all->len; i++)
		if (g_ptr_array_index(self->all, i) == (gpointer)inv) {
			g_ptr_array_remove_index(self->all, i);
			return;
		}
}

/* pays @amount out to the region's account, books it, emits @event */
static void
pay_out(
	LfInvestments *self,
	LfInvestment  *inv,
	const gchar   *event,
	const gchar   *what,
	gint           amount
){
	if (amount > 0 && lf_estate_deposit(self->estate, inv->region, amount))
		lf_estate_book(self->estate, LF_LEDGER_ACCOUNT_INVEST, inv->id, what, amount);
	lf_estate_emit(self->estate, LF_HOOK_INVESTMENT_EVENT, event, inv->id, amount, inv->region, inv->name);
}

gint
lf_investments_withdraw(
	LfInvestments  *self,
	guint           id,
	GError        **error
){
	g_autofree gchar *what = NULL;
	LfInvestment *inv;
	gint amount;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), -1);

	inv = lf_investments_get(self, id);
	if (inv == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no investment %u.", id);
		return -1;
	}
	switch (inv->kind) {
	case LF_INVESTMENT_KIND_DEPOSIT:
		/* the interest is forfeit */
		amount = inv->principal;
		break;
	case LF_INVESTMENT_KIND_VENTURE:
		refuse(error, "The caravan is on the road; its stake comes home with it.");
		return -1;
	case LF_INVESTMENT_KIND_BOND:
		amount = inv->principal * 9 / 10;
		break;
	case LF_INVESTMENT_KIND_COMPANY:
	case LF_INVESTMENT_KIND_STAKE:
	default:
		amount = inv->value;
		break;
	}
	what = g_strdup_printf("Withdrew %s", inv->name);
	pay_out(self, inv, "withdrawn", what, amount);
	remove_investment(self, inv);
	changed(self);
	return amount;
}

/* --- time --- */

static void
venture_home(
	LfInvestments *self,
	LfInvestment  *inv
){
	g_autofree gchar *what = NULL;
	guint64 seed;
	gint returned;

	seed = lf_estate_get_seed(self->estate);
	if (lf_estate_market_roll(seed, inv->id, inv->matures, ROLL_VENTURE_FATE, 0, 99) < inv->risk) {
		/* lost on the road: something is salvaged */
		returned = (gint)((gint64)inv->principal *
		                  lf_estate_market_roll(seed, inv->id, inv->matures, ROLL_VENTURE_FATE + 1, 0, 50) / 100);
		what = g_strdup_printf("Salvage of %s", inv->name);
		pay_out(self, inv, "lost", what, returned);
		lf_estate_message(self->estate, "A caravan you staked was lost on the road.");
	} else {
		/* home: the expected return, from half to one and a half of it */
		returned = (gint)((gint64)inv->principal *
		                  (100 + inv->rate * lf_estate_market_roll(seed, inv->id, inv->matures,
		                                                            ROLL_VENTURE_FATE + 2, 50, 150) / 100) / 100);
		what = g_strdup_printf("Return of %s", inv->name);
		pay_out(self, inv, "returned", what, returned);
		lf_estate_message(self->estate, "A caravan you staked came home with its goods sold.");
	}
	inv->earned = returned - inv->principal;
	remove_investment(self, inv);
}

void
lf_investments_run_week(
	LfInvestments *self,
	guint          week
){
	g_autoptr(GPtrArray) ids = NULL;
	guint64 seed;
	guint i;

	g_return_if_fail(LF_IS_INVESTMENTS(self));

	seed = lf_estate_get_seed(self->estate);
	ids = g_ptr_array_new();
	for (i = 0; i < self->all->len; i++)
		g_ptr_array_add(ids, GUINT_TO_POINTER(((LfInvestment *)g_ptr_array_index(self->all, i))->id));
	for (i = 0; i < ids->len; i++) {
		LfInvestment *inv;

		inv = lf_investments_get(self, GPOINTER_TO_UINT(g_ptr_array_index(ids, i)));
		if (inv == NULL)
			continue;
		switch (inv->kind) {
		case LF_INVESTMENT_KIND_COMPANY:
			inv->value = inv->units * lf_investments_get_share_price(self, inv->region, week);
			break;
		case LF_INVESTMENT_KIND_STAKE: {
			gint lo;
			gint hi;
			gint64 dividend;

			lf_estate_market_table_range("stake-dividend", &lo, &hi, -15, 35);
			dividend = (gint64)inv->value *
			           lf_estate_market_roll(seed, inv->id, week, ROLL_STAKE, lo, hi) / 1000 *
			           lf_estate_index_now(self->estate, inv->region) / 1000;
			if (dividend > 0) {
				inv->earned += (gint)dividend;
				pay_out(self, inv, "dividend", "Dividend", (gint)dividend);
			} else if (dividend < 0) {
				/* a bad week takes from the stake's worth */
				inv->value = (gint)MAX(0, inv->value + dividend);
				lf_estate_emit(self->estate, LF_HOOK_INVESTMENT_EVENT, "loss", inv->id, (gint)dividend,
				               inv->region, inv->name);
			}
			break;
		}
		case LF_INVESTMENT_KIND_VENTURE:
			if (now(self) >= inv->matures)
				venture_home(self, inv);
			break;
		case LF_INVESTMENT_KIND_DEPOSIT:
		case LF_INVESTMENT_KIND_BOND:
		default:
			break;
		}
	}
	if (ids->len > 0)
		changed(self);
}

void
lf_investments_run_month(
	LfInvestments *self,
	guint          month
){
	g_autoptr(GPtrArray) ids = NULL;
	guint64 seed;
	guint i;

	g_return_if_fail(LF_IS_INVESTMENTS(self));

	seed = lf_estate_get_seed(self->estate);
	ids = g_ptr_array_new();
	for (i = 0; i < self->all->len; i++)
		g_ptr_array_add(ids, GUINT_TO_POINTER(((LfInvestment *)g_ptr_array_index(self->all, i))->id));
	for (i = 0; i < ids->len; i++) {
		LfInvestment *inv;

		inv = lf_investments_get(self, GPOINTER_TO_UINT(g_ptr_array_index(ids, i)));
		if (inv == NULL)
			continue;
		if (inv->kind == LF_INVESTMENT_KIND_DEPOSIT) {
			/* interest compounds into the deposit, paid at maturity */
			inv->value += (gint)((gint64)inv->value * inv->rate / 1000);
			lf_estate_emit(self->estate, LF_HOOK_INVESTMENT_EVENT, "interest", inv->id, inv->value - inv->principal,
			               inv->region, inv->name);
			if (now(self) >= inv->matures) {
				inv->earned = inv->value - inv->principal;
				pay_out(self, inv, "matured", "Deposit matured", inv->value);
				remove_investment(self, inv);
			}
		} else if (inv->kind == LF_INVESTMENT_KIND_BOND) {
			LfRegionCondition conditions;

			conditions = lf_estate_get_conditions(self->estate, inv->region, month);
			if (lf_estate_market_roll(seed, inv->id, month, ROLL_BOND_DEFAULT, 0, 99) < bond_risk(self, conditions)) {
				gint recovered;

				recovered = (gint)((gint64)inv->principal * lf_estate_market_table_int("bond-recovery", 400) / 1000);
				pay_out(self, inv, "defaulted", "A defaulted bond's recovery", recovered);
				lf_estate_message(self->estate, "A treasury defaulted on a bond of yours.");
				remove_investment(self, inv);
				continue;
			}
			{
				gint coupon;

				coupon = (gint)((gint64)inv->principal * inv->rate / 1000);
				inv->earned += coupon;
				pay_out(self, inv, "coupon", "Bond coupon", coupon);
			}
			if (now(self) >= inv->matures) {
				pay_out(self, inv, "matured", "Bond matured", inv->principal);
				remove_investment(self, inv);
			}
		}
	}
	if (ids->len > 0)
		changed(self);
}

/* --- state --- */

GVariant *
lf_investments_save_state(LfInvestments *self)
{
	GVariantBuilder state;
	GVariantBuilder all;
	guint i;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), NULL);

	g_variant_builder_init(&all, G_VARIANT_TYPE("a" INVESTMENT_TYPE));
	for (i = 0; i < self->all->len; i++) {
		LfInvestment *v;

		v = (LfInvestment *)g_ptr_array_index(self->all, i);
		g_variant_builder_add(&all, INVESTMENT_TYPE, v->id, v->owner, (gint32)v->kind, v->key, v->region, v->name,
		                      v->principal, v->value, v->units, v->rate, v->risk, v->opened, v->matures, v->earned);
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "version", g_variant_new_uint32(INVESTMENTS_STATE_VERSION));
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "investments", g_variant_builder_end(&all));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_investments_restore_state(
	LfInvestments  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GPtrArray) all = NULL;
	GVariantIter iter;
	const gchar *owner;
	const gchar *name;
	gint32 kind;
	guint next_id;
	guint version;
	LfInvestment v;

	g_return_val_if_fail(LF_IS_INVESTMENTS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "investments: not an a{sv}");
		return FALSE;
	}
	if (g_variant_lookup(state, "version", "u", &version) && version > INVESTMENTS_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "investments: layout %u is newer than %u", version,
		            INVESTMENTS_STATE_VERSION);
		return FALSE;
	}
	list = g_variant_lookup_value(state, "investments", G_VARIANT_TYPE("a" INVESTMENT_TYPE));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "investments: no \"investments\"");
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-id", "u", &next_id))
		next_id = 1;
	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_investment_unref);
	memset(&v, 0, sizeof(v));
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(u&siii&siiiiiuui)", &v.id, &owner, &kind, &v.key, &v.region, &name,
	                           &v.principal, &v.value, &v.units, &v.rate, &v.risk, &v.opened, &v.matures,
	                           &v.earned)) {
		LfInvestment *inv;

		if (v.id == 0 || kind < 0 || kind > LF_INVESTMENT_KIND_STAKE || v.region < 0 ||
		    v.region >= LF_REGION_COUNT || v.principal < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "investments: investment %u is not valid", v.id);
			return FALSE;
		}
		inv = investment_new();
		memcpy((gchar *)inv + G_STRUCT_OFFSET(LfInvestment, id), (gchar *)&v + G_STRUCT_OFFSET(LfInvestment, id),
		       sizeof(LfInvestment) - G_STRUCT_OFFSET(LfInvestment, id));
		inv->owner = g_strdup(owner);
		inv->name = g_strdup(name);
		inv->kind = (LfInvestmentKind)kind;
		g_ptr_array_add(all, inv);
		next_id = MAX(next_id, v.id + 1);
	}
	g_ptr_array_unref(self->all);
	self->all = g_steal_pointer(&all);
	self->next_id = next_id;
	changed(self);
	return TRUE;
}

void
lf_investments_reset(LfInvestments *self)
{
	g_return_if_fail(LF_IS_INVESTMENTS(self));

	g_ptr_array_set_size(self->all, 0);
	self->next_id = 1;
	changed(self);
}
