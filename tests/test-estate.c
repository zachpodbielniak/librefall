/*
 * test-estate.c - real estate, businesses and investments (M13 U13.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of src/estate on the synthetic session world: the
 * market model (seeded drift, region conditions, values, renown), the
 * ledger, buying, selling, renting and their cash flows through the
 * purse and the bank, upkeep and repossession, tenants (rent, lateness,
 * damage, eviction) and their determinism, furniture and storage
 * chests, businesses (the weekly simulation's determinism, demand,
 * staff and wages, stock sources, accounts, events, bankruptcy),
 * investments (deposits, ventures, shares, bonds and their defaults,
 * stakes), the save sections' round trip and failure paths, the four
 * windows driven by clicks and the lf.estate / lf.business / lf.invest
 * script modules in a headless run.  Buildings come from
 * lf_tm6_add_building() in block (7, 7).
 */

#include <librefall.h>
#include <math.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"
#include "economy/lf-economy-private.h"
#include "estate/lf-estate-private.h"
#include "save/lf-save-migrations-private.h"

#define DAY  (LF_ESTATE_MINUTES_PER_DAY)
#define WEEK (LF_ESTATE_MINUTES_PER_DAY * LF_ESTATE_DAYS_PER_WEEK)

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;      /* borrowed */
	LfEstate   *estate;      /* borrowed */
	LfBank     *bank;        /* borrowed */
	GPtrArray  *events;      /* "point:event" strings */
} Es;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

/* the length of a (transfer full) array, which it frees */
static guint
len_of(GPtrArray *array)
{
	guint n;

	n = array->len;
	g_ptr_array_unref(array);
	return n;
}

static gboolean
on_event(
	LfHookEvent *event,
	gpointer     user_data
){
	Es *t;

	t = (Es *)user_data;
	g_ptr_array_add(t->events, g_strdup_printf("%s:%s",
	                lf_enum_to_nick(LF_TYPE_HOOK_POINT, lf_hook_event_get_point(event)),
	                lf_hook_event_get_string(event, "event")));
	return FALSE;
}

static guint
count_events(
	Es          *t,
	const gchar *what
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < t->events->len; i++)
		if (strcmp((const gchar *)g_ptr_array_index(t->events, i), what) == 0)
			n++;
	return n;
}

static void
go_to_town(Es *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_economy_player_region(t->session), ==, 0);
}

static void
es_setup(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	g_object_set(t->world.config, "estate-enabled", TRUE, "business-enabled", TRUE, "invest-enabled", TRUE,
	             "debug-seed", 4242, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Landlord", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	t->estate = lf_estate_get_for_session(t->session);
	g_assert_nonnull(t->estate);
	t->bank = lf_economy_get_bank(lf_session_get_economy(t->session));
	t->events = g_ptr_array_new_with_free_func(g_free);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ESTATE_EVENT, on_event, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_BUSINESS_EVENT, on_event, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_INVESTMENT_EVENT, on_event, t, NULL, 0);
	/* the clock starts: later advances run the weeks */
	lf_estate_advance_to(t->estate, lf_estate_now(t->estate));
}

static void
es_teardown(
	Es            *t,
	gconstpointer  data
){
	(void)data;
	g_ptr_array_unref(t->events);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* the account of region 0 */
static gint
balance(Es *t)
{
	return lf_bank_get_balance(t->bank, 0);
}

static void
fund(
	Es  *t,
	gint purse,
	gint account
){
	lf_entity_set_gold(LF_ENTITY(t->player), purse);
	g_assert_true(lf_bank_add_balance(t->bank, 0, account - lf_bank_get_balance(t->bank, 0)));
}

/* a house for sale in the town, its key */
static gint
house_for_sale(Es *t)
{
	return lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE_FOR_SALE, 7, 7, 0, 12, 0, "Hilltop Cottage");
}

/* advances the estate @weeks week boundaries from its last day */
static void
run_weeks(
	Es  *t,
	guint weeks
){
	guint day;

	day = lf_estate_get_week(t->estate) * LF_ESTATE_DAYS_PER_WEEK;
	/* the next boundary after the last day run, then @weeks - 1 more */
	lf_estate_advance_to(t->estate, (guint32)(day + LF_ESTATE_DAYS_PER_WEEK * weeks) * DAY + 60);
}

/* ------------------------------------------------------------------ */
/* the market model                                                    */
/* ------------------------------------------------------------------ */

static void
test_market_model(void)
{
	gint war;
	gint prosper;
	gint noise;
	guint m;
	gint lo;
	gint hi;

	/* the dice are a function of the keys */
	g_assert_cmpuint(lf_estate_market_hash(1, 2, 3, 4), ==, lf_estate_market_hash(1, 2, 3, 4));
	g_assert_cmpuint(lf_estate_market_hash(1, 2, 3, 4), !=, lf_estate_market_hash(2, 2, 3, 4));
	for (m = 0; m < 200; m++) {
		gint r = lf_estate_market_roll(9, m, 1, 2, -5, 5);

		g_assert_cmpint(r, >=, -5);
		g_assert_cmpint(r, <=, 5);
	}
	g_assert_cmpint(lf_estate_market_roll(9, 1, 1, 1, 7, 3), ==, 7);

	/* conditions roll at their chances; prosperity has no plague or famine */
	war = 0;
	prosper = 0;
	for (m = 0; m < 2000; m++) {
		LfRegionCondition c;

		c = lf_estate_market_roll_conditions(77, 5, m);
		g_assert_cmpuint(c & ~(guint)LF_REGION_CONDITION_ALL, ==, 0);
		g_assert_cmpuint(c, ==, lf_estate_market_roll_conditions(77, 5, m));
		if (c & LF_REGION_CONDITION_WAR)
			war++;
		if (c & LF_REGION_CONDITION_PROSPERITY) {
			prosper++;
			g_assert_false(c & (LF_REGION_CONDITION_PLAGUE | LF_REGION_CONDITION_FAMINE));
		}
	}
	g_assert_cmpint(war, >, 2000 * 3 / 100);
	g_assert_cmpint(war, <, 2000 * 10 / 100);
	g_assert_cmpint(prosper, >, 2000 * 6 / 100);
	g_assert_cmpint(prosper, <, 2000 * 15 / 100);

	/* the drift is slow: one draw in, one out each month */
	noise = lf_estate_market_table_int("drift-noise", 0);
	g_assert_cmpint(noise, ==, 120);
	for (m = 0; m < 120; m++) {
		gint d0 = lf_estate_market_get_drift(42, 3, m);
		gint d1 = lf_estate_market_get_drift(42, 3, m + 1);

		g_assert_cmpint(ABS(d0), <=, noise);
		g_assert_cmpint(ABS(d1 - d0), <=, 2 * noise / 6 + 1);
		g_assert_cmpint(d0, ==, lf_estate_market_get_drift(42, 3, m));
	}
	/* seeded per region: two regions do not move together */
	lo = 0;
	for (m = 0; m < 24; m++)
		if (lf_estate_market_get_drift(42, 3, m) != lf_estate_market_get_drift(42, 4, m))
			lo++;
	g_assert_cmpint(lo, >, 12);

	/* conditions move the index; it stays in its range */
	g_assert_cmpint(lf_estate_market_get_condition_effect(LF_REGION_CONDITION_NONE), ==, 0);
	g_assert_cmpint(lf_estate_market_get_condition_effect(LF_REGION_CONDITION_WAR | LF_REGION_CONDITION_PLAGUE), ==,
	                -360);
	g_assert_cmpint(lf_estate_market_get_condition_effect(LF_REGION_CONDITION_PROSPERITY), ==, 140);
	g_assert_cmpint(lf_estate_market_get_index(42, 3, 10, LF_REGION_CONDITION_PROSPERITY) -
	                lf_estate_market_get_index(42, 3, 10, LF_REGION_CONDITION_NONE), ==, 140);
	g_assert_cmpint(lf_estate_market_get_index(42, 3, 10, LF_REGION_CONDITION_ALL), >=, 500);
	lf_estate_market_table_range("index-range", &lo, &hi, 0, 0);
	g_assert_cmpint(lo, ==, 500);
	g_assert_cmpint(hi, ==, 1700);

	/* values by type, quality and town */
	g_assert_cmpint(lf_estate_market_get_base_value(LF_BUILDING_TYPE_TEMPLE, 10, LF_LOCATION_TYPE_TOWN_CITY), ==, 0);
	g_assert_cmpint(lf_estate_market_get_base_value(LF_BUILDING_TYPE_PALACE, 10, LF_LOCATION_TYPE_TOWN_CITY), ==, 0);
	g_assert_cmpint(lf_estate_market_get_base_value(LF_BUILDING_TYPE_HOUSE4, 10, LF_LOCATION_TYPE_TOWN_HAMLET), ==,
	                6000);
	g_assert_cmpint(lf_estate_market_get_base_value(LF_BUILDING_TYPE_HOUSE4, 10, LF_LOCATION_TYPE_TOWN_CITY), ==, 9000);
	g_assert_cmpint(lf_estate_market_get_base_value(LF_BUILDING_TYPE_HOUSE4, 15, LF_LOCATION_TYPE_TOWN_HAMLET), ==,
	                7200);
	g_assert_cmpint(lf_estate_market_get_base_value((LfBuildingType)200, 10, LF_LOCATION_TYPE_TOWN_HAMLET), ==, 0);
	g_assert_cmpint(lf_estate_market_get_town_factor(LF_LOCATION_TYPE_DUNGEON_RUIN), ==, 600);
	g_assert_true(lf_estate_market_is_residence(LF_BUILDING_TYPE_HOUSE_FOR_SALE));
	g_assert_false(lf_estate_market_is_residence(LF_BUILDING_TYPE_TAVERN));
	g_assert_cmpint(lf_estate_market_get_renown_effect(500), ==, 50);
	g_assert_cmpint(lf_estate_market_get_renown_effect(-30), ==, -15);
}

/* a detached estate: overrides, values, the clock */
static gboolean
on_price(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_set_int(event, "value", lf_hook_event_get_int(event, "value", 0) * 2);
	return FALSE;
}

static void
test_detached(void)
{
	g_autoptr(LfEstate) estate = NULL;
	g_autoptr(LfEstate) again = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gint base;
	gint value;

	estate = lf_estate_new(1234);
	g_assert_true(lf_estate_is_enabled(estate));
	g_assert_null(lf_estate_get_session(estate));
	g_assert_cmpuint(lf_estate_get_seed(estate), ==, 1234);

	/* an override wins for its month only */
	lf_estate_set_conditions(estate, 4, 7, LF_REGION_CONDITION_WAR | LF_REGION_CONDITION_FAMINE);
	g_assert_cmpuint(lf_estate_get_conditions(estate, 4, 7), ==, LF_REGION_CONDITION_WAR | LF_REGION_CONDITION_FAMINE);
	g_assert_cmpuint(lf_estate_get_conditions(estate, 4, 8), ==, lf_estate_market_roll_conditions(1234, 4, 8));
	lf_estate_set_conditions(estate, 4, 7, LF_REGION_CONDITION_PROSPERITY);
	g_assert_cmpuint(lf_estate_get_conditions(estate, 4, 7), ==, LF_REGION_CONDITION_PROSPERITY);
	g_assert_cmpint(lf_estate_get_index(estate, 4, 7), ==,
	                lf_estate_market_get_index(1234, 4, 7, LF_REGION_CONDITION_PROSPERITY));

	/* the value is the base times the index */
	base = lf_estate_market_get_base_value(LF_BUILDING_TYPE_HOUSE2, 10, LF_LOCATION_TYPE_TOWN_HAMLET);
	value = lf_estate_get_value(estate, LF_BUILDING_TYPE_HOUSE2, 10, LF_LOCATION_TYPE_TOWN_HAMLET, 4, 7);
	g_assert_cmpint(value, ==, (gint)((gint64)base * lf_estate_get_index(estate, 4, 7) / 1000));
	g_assert_cmpint(lf_estate_get_value(estate, LF_BUILDING_TYPE_TEMPLE, 10, LF_LOCATION_TYPE_TOWN_HAMLET, 4, 7), ==, 0);
	g_assert_cmpint(lf_estate_get_weekly_rent(estate, 10000), ==, 60);
	/* no session: no reputation, the value is asked */
	g_assert_cmpint(lf_estate_get_asking_price(estate, 10000, 4), ==, 10000);

	/* the clock: the first advance only remembers */
	lf_estate_advance_to(estate, 10 * DAY);
	g_assert_cmpuint(lf_estate_now(estate), ==, 10 * DAY);
	lf_estate_advance_to(estate, 30 * DAY);
	g_assert_cmpuint(lf_estate_get_week(estate), ==, 30 / 7);

	/* no bank: buying, paying refuse */
	g_assert_cmpuint(lf_estate_buy(estate, 5, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_estate_pay(estate, 0, 10, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_estate_pay(estate, 0, 0, TRUE, NULL));
	g_assert_false(lf_estate_deposit(estate, 0, 10));

	/* the state round trip and its failures */
	state = lf_estate_save_state(estate);
	again = lf_estate_new(1234);
	g_assert_true(lf_estate_restore_state(again, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_conditions(again, 4, 7), ==, LF_REGION_CONDITION_PROSPERITY);
	g_assert_cmpuint(lf_estate_get_week(again), ==, 30 / 7);
	{
		g_autoptr(GVariant) not_a_state = g_variant_ref_sink(g_variant_new_int32(3));

		g_assert_false(lf_estate_restore_state(again, not_a_state, &error));
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		GVariantDict dict;
		g_autoptr(GVariant) newer = NULL;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "version", "u", 99u);
		newer = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_estate_restore_state(again, newer, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	/* unchanged by the failures */
	g_assert_cmpuint(lf_estate_get_conditions(again, 4, 7), ==, LF_REGION_CONDITION_PROSPERITY);

	/* a hook changes the value (the session's estates have the bus) */
	(void)on_price;
}

/* ------------------------------------------------------------------ */
/* the ledger                                                          */
/* ------------------------------------------------------------------ */

static void
on_recorded(
	LfLedger      *ledger,
	LfLedgerEntry *entry,
	gpointer       user_data
){
	(void)ledger;
	*(guint *)user_data = entry->id;
}

static void
test_ledger(void)
{
	g_autoptr(LfLedger) ledger = NULL;
	g_autoptr(LfLedger) copy = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GPtrArray) some = NULL;
	g_autoptr(GError) error = NULL;
	guint last;
	guint i;

	ledger = lf_ledger_new();
	last = 0;
	g_signal_connect(ledger, "recorded", G_CALLBACK(on_recorded), &last);
	g_assert_cmpuint(lf_ledger_record(ledger, 100, LF_LEDGER_ACCOUNT_ESTATE, 1, "Bought", -500), ==, 1);
	g_assert_cmpuint(last, ==, 1);
	lf_ledger_record(ledger, 200, LF_LEDGER_ACCOUNT_ESTATE, 1, "Rent", 40);
	lf_ledger_record(ledger, 300, LF_LEDGER_ACCOUNT_BUSINESS, 2, "Takings", 90);
	lf_ledger_record(ledger, 400, LF_LEDGER_ACCOUNT_ESTATE, 3, "Rent", 25);
	g_assert_cmpint(lf_ledger_sum(ledger, LF_LEDGER_ACCOUNT_ESTATE, 0, 0), ==, -435);
	g_assert_cmpint(lf_ledger_sum(ledger, LF_LEDGER_ACCOUNT_ESTATE, 1, 0), ==, -460);
	g_assert_cmpint(lf_ledger_sum(ledger, LF_LEDGER_ACCOUNT_ESTATE, 0, 200), ==, 65);
	g_assert_cmpint(lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_BUSINESS), ==, 90);
	some = lf_ledger_get_entries_for(ledger, LF_LEDGER_ACCOUNT_ESTATE, 0);
	g_assert_cmpuint(some->len, ==, 3);
	g_assert_cmpuint(((LfLedgerEntry *)g_ptr_array_index(some, 0))->id, ==, 4);

	/* the oldest go past ledger-max; the totals keep them */
	for (i = 0; i < 2100; i++)
		lf_ledger_record(ledger, 500 + i, LF_LEDGER_ACCOUNT_INVEST, 9, "Coupon", 1);
	g_assert_cmpuint(lf_ledger_get_entries(ledger)->len, ==, 2000);
	g_assert_cmpint(lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_INVEST), ==, 2100);
	g_assert_cmpint(lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_ESTATE), ==, -435);

	/* round trip, and refusals that change nothing */
	state = lf_ledger_save_state(ledger);
	copy = lf_ledger_new();
	g_assert_true(lf_ledger_restore_state(copy, state, &error));
	g_assert_cmpuint(lf_ledger_get_entries(copy)->len, ==, 2000);
	g_assert_cmpint(lf_ledger_get_total(copy, LF_LEDGER_ACCOUNT_INVEST), ==, 2100);
	g_assert_cmpuint(lf_ledger_record(copy, 9999, LF_LEDGER_ACCOUNT_ESTATE, 0, "x", 1), ==, 2104 + 1);
	{
		g_autoptr(GVariant) not_a_ledger = g_variant_ref_sink(g_variant_new_string("no"));

		g_assert_false(lf_ledger_restore_state(copy, not_a_ledger, &error));
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_ledger_get_entries(copy)->len, ==, 2000);
	lf_ledger_clear(copy);
	g_assert_cmpuint(lf_ledger_get_entries(copy)->len, ==, 0);
	g_assert_cmpint(lf_ledger_get_total(copy, LF_LEDGER_ACCOUNT_INVEST), ==, 0);
}

/* ------------------------------------------------------------------ */
/* buying, selling, renting                                            */
/* ------------------------------------------------------------------ */

/* the listing of @key, or NULL */
static LfPropertyListing *
listing_of(
	Es  *t,
	gint key
){
	g_autoptr(GPtrArray) listings = NULL;
	guint i;

	listings = lf_estate_get_listings(t->estate);
	for (i = 0; i < listings->len; i++) {
		LfPropertyListing *l;

		l = (LfPropertyListing *)g_ptr_array_index(listings, i);
		if (l->building_key == key)
			return lf_property_listing_ref(l);
	}
	return NULL;
}

static void
test_buy_sell(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	g_autoptr(LfPropertyListing) gone = NULL;
	LfLedgerEntry *entry;
	LfProperty *p;
	gint key;
	gint sale;
	guint id;

	(void)data;
	/* outside a town nothing is listed */
	g_assert_cmpuint(len_of(lf_estate_get_listings(t->estate)), ==, 0);
	go_to_town(t);
	key = house_for_sale(t);
	listing = listing_of(t, key);
	g_assert_nonnull(listing);
	g_assert_false(listing->for_rent);
	g_assert_cmpstr(listing->name, ==, "Hilltop Cottage");
	g_assert_cmpint(listing->value, ==,
	                lf_estate_get_value(t->estate, LF_BUILDING_TYPE_HOUSE_FOR_SALE, 12, LF_LOCATION_TYPE_TOWN_CITY, 0,
	                                    lf_estate_now(t->estate) / DAY / 30) +
	                0 * listing->value);

	/* gold short */
	g_assert_cmpuint(lf_estate_buy(t->estate, key, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* not for rent */
	g_assert_cmpuint(lf_estate_rent(t->estate, key, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the purse, then the account pays */
	fund(t, 100, listing->price);
	id = lf_estate_buy(t->estate, key, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_cmpint(balance(t), ==, 100);
	p = lf_estate_get_property(t->estate, id);
	g_assert_nonnull(p);
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_VACANT);
	g_assert_cmpint(p->paid, ==, listing->price);
	g_assert_cmpstr(p->owner, ==, LF_ESTATE_PLAYER);
	g_assert_cmpstr(p->town, ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_estate_find_here(t->estate, key) == p);
	g_assert_true(lf_estate_player_may_use(t->estate, key));
	entry = (LfLedgerEntry *)g_ptr_array_index(lf_ledger_get_entries(lf_estate_get_ledger(t->estate)), 0);
	g_assert_cmpint(entry->amount, ==, -listing->price);
	g_assert_cmpint(entry->account, ==, LF_LEDGER_ACCOUNT_ESTATE);
	g_assert_cmpuint(count_events(t, "estate-event:bought"), ==, 1);
	/* off the market now */
	gone = listing_of(t, key);
	g_assert_null(gone);

	/* the sale price: the value less the fee */
	sale = lf_estate_get_sale_price(t->estate, p);
	g_assert_cmpint(sale, ==, lf_estate_get_property_value(t->estate, p) * 950 / 1000);
	g_assert_cmpint(sale, <, listing->value);
	/* a worse condition, a lower value */
	p->condition = 0;
	g_assert_cmpint(lf_estate_get_property_value(t->estate, p), ==, listing->value / 2);
	p->condition = 100;
	/* a better reputation, a better price */
	lf_faction_table_change_legal_reputation(lf_session_get_factions(t->session), 0, 60, "test");
	g_assert_cmpint(lf_estate_get_sale_price(t->estate, p), >, sale);
	g_assert_cmpint(lf_estate_get_asking_price(t->estate, 10000, 0), ==, 10000 * 970 / 1000);
	sale = lf_estate_get_sale_price(t->estate, p);

	/* rentals are not sold; selling pays into the bank */
	g_assert_false(lf_estate_end_rent(t->estate, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_estate_sell(t->estate, id, &error));
	g_assert_no_error(error);
	g_assert_cmpint(balance(t), ==, 100 + sale);
	g_assert_null(lf_estate_get_property(t->estate, id));
	g_assert_false(lf_estate_sell(t->estate, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(count_events(t, "estate-event:sold"), ==, 1);
	g_assert_cmpint(lf_ledger_get_total(lf_estate_get_ledger(t->estate), LF_LEDGER_ACCOUNT_ESTATE), ==,
	                sale - listing->price);

	/* estate.enabled off: the market closes */
	g_object_set(lf_session_get_config(t->session), "estate-enabled", FALSE, NULL);
	g_assert_cmpuint(len_of(lf_estate_get_listings(t->estate)), ==, 0);
	fund(t, 1000000, 0);
	g_assert_cmpuint(lf_estate_buy(t->estate, key, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* the estate's price hook doubles every value */
static void
test_price_hook(
	Es            *t,
	gconstpointer  data
){
	gint before;

	(void)data;
	before = lf_estate_get_value(t->estate, LF_BUILDING_TYPE_HOUSE3, 10, LF_LOCATION_TYPE_TOWN_HAMLET, 0, 3);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ESTATE_PRICE, on_price, NULL, NULL, 0);
	g_assert_cmpint(lf_estate_get_value(t->estate, LF_BUILDING_TYPE_HOUSE3, 10, LF_LOCATION_TYPE_TOWN_HAMLET, 0, 3), ==,
	                before * 2);
}

/* @count residences; the first one listed for rent (or sale) */
static gint
listed_residence(
	Es       *t,
	gboolean  for_rent
){
	g_autoptr(GPtrArray) listings = NULL;
	guint i;

	for (i = 1; i <= 40; i++)
		lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE2, 7, 7, i, 8, 0, NULL);
	listings = lf_estate_get_listings(t->estate);
	for (i = 0; i < listings->len; i++) {
		LfPropertyListing *l;

		l = (LfPropertyListing *)g_ptr_array_index(listings, i);
		if (l->for_rent == for_rent && l->building_type == LF_BUILDING_TYPE_HOUSE2) {
			g_assert_true(g_str_has_prefix(l->name, "The "));
			return l->building_key;
		}
	}
	g_assert_not_reached();
	return 0;
}

static void
test_rent_upkeep(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	LfProperty *p;
	gint key;
	gint rent;
	guint id;
	guint owned;

	(void)data;
	go_to_town(t);
	key = listed_residence(t, TRUE);
	listing = listing_of(t, key);
	rent = listing->price;
	g_assert_cmpint(rent, ==, lf_estate_get_weekly_rent(t->estate, listing->value));
	g_assert_cmpuint(len_of(lf_estate_get_listings(t->estate)), <=, 12);

	/* the first week now, then from the account */
	fund(t, rent, 3 * rent);
	id = lf_estate_rent(t->estate, key, &error);
	g_assert_no_error(error);
	p = lf_estate_get_property(t->estate, id);
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_RENTED);
	g_assert_cmpint(p->rent, ==, rent);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_true(lf_estate_player_may_use(t->estate, key));
	g_assert_cmpint(lf_estate_get_sale_price(t->estate, p), ==, 0);
	g_assert_false(lf_estate_sell(t->estate, id, &error));
	g_clear_error(&error);
	g_assert_false(lf_estate_repair(t->estate, id, &error));
	g_clear_error(&error);
	run_weeks(t, 3);
	g_assert_cmpint(balance(t), ==, 0);
	g_assert_cmpint(p->owed, ==, 0);
	/* the account is empty: rent is owed, then the rental ends */
	run_weeks(t, 1);
	g_assert_cmpint(p->owed, ==, rent);
	g_assert_cmpuint(count_events(t, "estate-event:upkeep-owed"), ==, 1);
	run_weeks(t, 3);
	g_assert_null(lf_estate_get_property(t->estate, id));
	g_assert_cmpuint(count_events(t, "estate-event:repossessed"), ==, 1);

	/* an owned property's upkeep comes from the account */
	key = house_for_sale(t);
	listing = (lf_property_listing_unref(listing), listing_of(t, key));
	fund(t, listing->price, 0);
	id = lf_estate_buy(t->estate, key, &error);
	g_assert_no_error(error);
	p = lf_estate_get_property(t->estate, id);
	g_assert_cmpint(lf_estate_get_upkeep(t->estate, p), >=, 4);
	fund(t, 0, 2 * lf_estate_get_upkeep(t->estate, p));
	owned = id;
	run_weeks(t, 2);
	g_assert_cmpint(p->owed, ==, 0);
	g_assert_cmpint(balance(t), <, lf_estate_get_upkeep(t->estate, p));
	run_weeks(t, 1);
	g_assert_cmpint(p->owed, >, 0);
	/* paying what is owed */
	g_assert_false(lf_estate_pay_owed(t->estate, owned, &error));
	g_clear_error(&error);
	fund(t, 1000, 0);
	g_assert_true(lf_estate_pay_owed(t->estate, owned, &error));
	g_assert_cmpint(p->owed, ==, 0);
	g_assert_false(lf_estate_pay_owed(t->estate, owned, &error));
	g_clear_error(&error);
	/* home */
	g_assert_true(lf_estate_set_home(t->estate, owned, &error));
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_HOME);
	g_assert_false(lf_estate_set_home(t->estate, owned, &error));
	g_clear_error(&error);
}

/* a let property's weeks: rent, lateness, damage */
static gchar *
tenant_run(guint weeks)
{
	Es t;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	GString *trace;
	LfProperty *p;
	gint key;
	guint id;
	guint i;

	es_setup(&t, NULL);
	go_to_town(&t);
	key = house_for_sale(&t);
	listing = listing_of(&t, key);
	fund(&t, listing->price, 1000000);
	id = lf_estate_buy(t.estate, key, &error);
	g_assert_no_error(error);
	g_assert_true(lf_estate_let(t.estate, id, &error));
	g_assert_no_error(error);
	p = lf_estate_get_property(t.estate, id);
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_LET);
	g_assert_nonnull(p->tenant);
	g_assert_cmpint(p->reliability, >=, 45);
	g_assert_cmpint(p->reliability, <=, 95);
	g_assert_cmpint(p->rent, >, 0);
	g_assert_false(lf_estate_player_may_use(t.estate, key));
	g_assert_false(lf_estate_let(t.estate, id, &error));
	g_clear_error(&error);
	trace = g_string_new(NULL);
	for (i = 0; i < weeks && lf_estate_get_property(t.estate, id) != NULL &&
	     lf_estate_get_property(t.estate, id)->state == LF_PROPERTY_STATE_LET; i++)
		run_weeks(&t, 1);
	for (i = 0; i < t.events->len; i++)
		g_string_append_printf(trace, "%s;", (const gchar *)g_ptr_array_index(t.events, i));
	g_string_append_printf(trace, "rent=%" G_GINT64_FORMAT,
	                       lf_ledger_sum(lf_estate_get_ledger(t.estate), LF_LEDGER_ACCOUNT_ESTATE, id, 0));
	es_teardown(&t, NULL);
	return g_string_free(trace, FALSE);
}

static void
test_tenants(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	LfProperty *p;
	gint key;
	gint before;
	guint32 since;
	guint id;
	guint week;

	(void)data;
	/* the same game, the same tenants */
	first = tenant_run(30);
	second = tenant_run(30);
	g_assert_cmpstr(first, ==, second);
	g_assert_nonnull(strstr(first, "tenant-paid"));

	/* events over many weeks: late rent, damage, the agent's eviction */
	go_to_town(t);
	key = house_for_sale(t);
	listing = listing_of(t, key);
	fund(t, listing->price, 10000000);
	id = lf_estate_buy(t->estate, key, &error);
	before = balance(t);
	since = lf_estate_now(t->estate) + 1;
	for (week = 0; week < 150; week++) {
		p = lf_estate_get_property(t->estate, id);
		if (p->state != LF_PROPERTY_STATE_LET) {
			g_assert_true(lf_estate_let(t->estate, id, &error));
			g_assert_no_error(error);
		}
		run_weeks(t, 1);
	}
	g_assert_cmpuint(count_events(t, "estate-event:tenant-paid"), >, 50);
	g_assert_cmpuint(count_events(t, "estate-event:tenant-late"), >, 0);
	g_assert_cmpuint(count_events(t, "estate-event:tenant-damage"), >, 0);
	g_assert_cmpint(lf_ledger_sum(lf_estate_get_ledger(t->estate), LF_LEDGER_ACCOUNT_ESTATE, id, since), >, 0);
	g_assert_cmpint(balance(t), >, before);
	p = lf_estate_get_property(t->estate, id);
	g_assert_cmpint(p->condition, <, 100);

	/* repairs restore the condition */
	g_assert_cmpint(lf_estate_get_repair_cost(t->estate, p), >, 0);
	fund(t, 100000, balance(t));
	g_assert_true(lf_estate_repair(t->estate, id, &error));
	g_assert_cmpint(p->condition, ==, 100);
	g_assert_false(lf_estate_repair(t->estate, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* eviction */
	if (p->state != LF_PROPERTY_STATE_LET)
		g_assert_true(lf_estate_let(t->estate, id, NULL));
	g_assert_true(lf_estate_evict(t->estate, id, &error));
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_VACANT);
	g_assert_null(p->tenant);
	g_assert_false(lf_estate_evict(t->estate, id, &error));
	g_clear_error(&error);
}

/* ------------------------------------------------------------------ */
/* furniture                                                           */
/* ------------------------------------------------------------------ */

static void
test_furniture(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	g_autoptr(GPtrArray) pieces = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfItem) item = NULL;
	g_auto(GStrv) kinds = NULL;
	static const gdouble spot[3] = { 1.0, 0.0, -2.0 };
	LfFurniture *chest;
	LfProperty *p;
	gint key;
	gint gold;
	guint id;
	guint bed;
	guint box;

	(void)data;
	kinds = lf_estate_get_furniture_kinds();
	g_assert_true(g_strv_contains((const gchar * const *)kinds, "bed"));
	g_assert_true(g_strv_contains((const gchar * const *)kinds, "chest"));
	g_assert_cmpint(lf_estate_get_furniture_price("bed"), ==, 120);
	g_assert_cmpint(lf_estate_get_furniture_price("throne"), ==, 0);

	go_to_town(t);
	key = house_for_sale(t);
	listing = listing_of(t, key);
	fund(t, listing->price + 1000, 0);
	id = lf_estate_buy(t->estate, key, &error);
	g_assert_no_error(error);
	p = lf_estate_get_property(t->estate, id);

	/* an unknown kind, an unknown property */
	g_assert_cmpuint(lf_estate_place_furniture(t->estate, id, "throne", spot, 0.0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_estate_place_furniture(t->estate, 999, "bed", spot, 0.0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* outside the property the placement mode refuses */
	g_assert_cmpuint(lf_estate_place_furniture_here(t->estate, "bed", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	bed = lf_estate_place_furniture(t->estate, id, "bed", spot, 90.0, &error);
	g_assert_no_error(error);
	box = lf_estate_place_furniture(t->estate, id, "chest", spot, 0.0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 1000 - 120 - 60);
	g_assert_null(lf_estate_get_furniture_piece(t->estate, bed)->storage);
	chest = lf_estate_get_furniture_piece(t->estate, box);
	g_assert_nonnull(chest->storage);
	g_assert_cmpuint(chest->model, ==, 41811);
	pieces = lf_estate_get_furniture(t->estate, id);
	g_assert_cmpuint(pieces->len, ==, 2);
	g_assert_true(lf_estate_move_furniture(t->estate, bed, spot, 180.0));
	g_assert_cmpfloat(lf_estate_get_furniture_piece(t->estate, bed)->yaw, ==, 180.0);
	g_assert_false(lf_estate_move_furniture(t->estate, 999, spot, 0.0));

	/* a chest holds the player's things: no sale, no removal, no tenant */
	item = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_GEMS, 0, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_container_get_items(chest->storage), item);
	g_assert_false(lf_estate_remove_furniture(t->estate, box, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_estate_sell(t->estate, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_estate_let(t->estate, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* saved with its items */
	state = lf_estate_save_state(t->estate);
	lf_estate_reset(t->estate);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 0);
	g_assert_true(lf_estate_restore_state(t->estate, state, &error));
	g_assert_no_error(error);
	p = lf_estate_get_property(t->estate, id);
	g_assert_nonnull(p);
	chest = lf_estate_get_furniture_piece(t->estate, box);
	g_assert_nonnull(chest);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(chest->storage)), ==, 1);
	g_assert_cmpfloat(chest->position[2], ==, -2.0);

	/* emptied: the piece goes for half its price */
	lf_item_collection_clear(lf_container_get_items(chest->storage));
	gold = balance(t);
	g_assert_true(lf_estate_remove_furniture(t->estate, box, &error));
	g_assert_no_error(error);
	g_assert_cmpint(balance(t), ==, gold + 30);
	g_assert_null(lf_estate_get_furniture_piece(t->estate, box));
	g_assert_false(lf_estate_remove_furniture(t->estate, box, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_estate_open_storage(t->estate, bed, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* a let property takes no furniture */
	g_assert_true(lf_estate_let(t->estate, id, &error));
	g_assert_cmpuint(lf_estate_place_furniture(t->estate, id, "bed", spot, 0.0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* selling takes the furniture with it */
	g_assert_true(lf_estate_evict(t->estate, id, NULL));
	g_assert_true(lf_estate_sell(t->estate, id, &error));
	g_assert_null(lf_estate_get_furniture_piece(t->estate, bed));
}

/* ------------------------------------------------------------------ */
/* furniture is solid, moves and opens (M13 gaps)                      */
/* ------------------------------------------------------------------ */

/* whether a capsule walking from 1.5 m east of the piece's far corner toward its wall (yaw 0: the wall
 * lies along X at the piece's Z) is stopped by it */
static gboolean
wall_blocks(
	Es            *t,
	const gdouble *at
){
	LfCollisionMove move;
	gfloat feet[3];
	gfloat motion[3];

	feet[0] = (gfloat)at[0] + 0.75f;
	feet[1] = (gfloat)at[1];
	feet[2] = (gfloat)at[2] + 1.5f;
	motion[0] = 0.0f;
	motion[1] = 0.0f;
	motion[2] = -1.5f;
	g_assert_true(lf_collision_world_move_capsule(lf_world_get_collision(lf_session_get_world(t->session)), feet,
	                                              0.4f, 1.7f, motion, 0.2f, 50.0f, &move));
	/* open floor takes it the whole way; the wall stops it a capsule's radius short */
	return move.hit_wall && move.position[2] > (gfloat)at[2] + 0.2f;
}

static void
test_furniture_solid(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	LfCollisionWorld *collision;
	LfFurniture *chest;
	LfWorld *world;
	gdouble spot[3];
	gdouble far[3];
	gfloat feet[3];
	gint key;
	guint objects;
	guint id;
	guint box;
	guint r;
	guint l;

	(void)data;
	go_to_town(t);
	world = lf_session_get_world(t->session);
	/* a residence of the town's real blocks that is on the market in one of the coming months
	 * (the market draws per building and month), bought or rented */
	{
		guint month;

		key = -1;
		id = 0;
		for (month = 0; month < 240 && id == 0; month++) {
			g_autoptr(GPtrArray) listings = NULL;
			guint i;

			listings = lf_estate_get_listings(t->estate);
			for (i = 0; i < listings->len && id == 0; i++) {
				LfPropertyListing *listing;

				listing = (LfPropertyListing *)g_ptr_array_index(listings, i);
				/* only the blocks' record 1 (the tavern) has interior models in the fixture */
				if (lf_building_directory_lookup(lf_session_get_buildings(t->session), listing->building_key) == NULL ||
				    (listing->building_key & 0xff) != 1)
					continue;
				fund(t, listing->price + 1000, 0);
				key = listing->building_key;
				id = listing->for_rent ? lf_estate_rent(t->estate, key, &error) : lf_estate_buy(t->estate, key, &error);
				g_assert_no_error(error);
			}
			if (id == 0) {
				/* a month on; the estate's weeks run before anything is bought */
				lf_world_time_raise_time(lf_session_get_world_time(t->session), 30.0 * 86400.0);
				lf_estate_advance_to(t->estate, lf_estate_now(t->estate));
			}
		}
		g_assert_cmpint(key, >=, 0);
		g_assert_cmpuint(id, !=, 0);
	}
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	{
		guint bx;
		guint by;
		guint record;

		lf_building_directory_split_key(key, &bx, &by, &record);
		if (!lf_world_enter_building(world, town, bx, by, record, -1, &error))
			g_error("entering building %d (%u,%u,%u): %s", key, bx, by, record, error != NULL ? error->message : "?");
	}
	g_assert_no_error(error);
	g_assert_cmpint(lf_economy_current_building_key(t->session), ==, key);
	collision = lf_world_get_collision(world);
	objects = lf_collision_world_get_object_count(collision);

	/* --- a chest placed before the player is drawn and solid --- */
	box = lf_estate_place_furniture_here(t->estate, "chest", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_drawn_count(t->estate), ==, 1);
	g_assert_cmpuint(lf_collision_world_get_object_count(collision), ==, objects + 1);
	chest = lf_estate_get_furniture_piece(t->estate, box);
	g_assert_nonnull(chest);

	/* --- moved (a script's call): the body goes with it, nothing is drawn twice --- */
	lf_session_get_player_position(t->session, feet);
	spot[0] = (gdouble)feet[0] + 4.0;
	spot[1] = (gdouble)feet[1];
	spot[2] = (gdouble)feet[2];
	far[0] = spot[0] + 10.0;
	far[1] = spot[1];
	far[2] = spot[2];
	g_assert_true(lf_estate_move_furniture(t->estate, box, spot, 0.0));
	g_assert_cmpuint(lf_estate_get_drawn_count(t->estate), ==, 1);
	g_assert_cmpuint(lf_collision_world_get_object_count(collision), ==, objects + 1);
	g_assert_true(wall_blocks(t, spot));
	g_assert_true(lf_estate_move_furniture(t->estate, box, far, 0.0));
	g_assert_false(wall_blocks(t, spot));
	g_assert_true(wall_blocks(t, far));
	g_assert_cmpfloat(lf_estate_get_furniture_piece(t->estate, box)->position[0], ==, far[0]);

	/* --- gaps: a move that ends on the player's space is pushed out of it --- */
	{
		gdouble on_player[3];
		gdouble dx;
		gdouble dz;

		on_player[0] = (gdouble)feet[0];
		on_player[1] = (gdouble)feet[1];
		on_player[2] = (gdouble)feet[2];
		g_assert_true(lf_estate_move_furniture(t->estate, box, on_player, 0.0));
		dx = lf_estate_get_furniture_piece(t->estate, box)->position[0] - (gdouble)feet[0];
		dz = lf_estate_get_furniture_piece(t->estate, box)->position[2] - (gdouble)feet[2];
		g_assert_cmpfloat(sqrt(dx * dx + dz * dz), >=, 0.45);
		g_assert_true(lf_estate_move_furniture(t->estate, box, far, 0.0));
	}

	/* --- the move mode: aim, pick up, carry, set down --- */
	g_assert_cmpuint(lf_estate_get_held_furniture(t->estate), ==, 0);
	g_assert_true(lf_estate_move_furniture(t->estate, box, far, 0.0));
	{
		gdouble ahead[3];
		gfloat eye[3];
		gfloat dir[3];

		/* the piece 2 m along the view ray, on the floor */
		g_assert_true(lf_session_get_player_ray(t->session, eye, dir));
		lf_session_get_player_position(t->session, feet);
		ahead[0] = (gdouble)feet[0] + 2.0 * dir[0];
		ahead[1] = (gdouble)feet[1];
		ahead[2] = (gdouble)feet[2] + 2.0 * dir[2];
		g_assert_true(lf_estate_move_furniture(t->estate, box, ahead, 0.0));
	}
	g_assert_true(lf_estate_carry_furniture(t->estate, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_held_furniture(t->estate), ==, box);
	/* carried: not solid, and the same single body when set down */
	g_assert_cmpuint(lf_collision_world_get_object_count(collision), ==, objects);
	/* the player walks on: the piece follows, still one model */
	{
		g_autoptr(LfHookEvent) tick = NULL;
		gdouble before;

		/* one tick settles it ahead of the player, a metre's walk moves it a metre */
		tick = lf_hook_event_new(LF_HOOK_POST_UPDATE);
		lf_hook_bus_emit(t->world.hooks, tick);
		before = lf_estate_get_furniture_piece(t->estate, box)->position[0];
		feet[0] += 1.0f;
		lf_session_teleport_player(t->session, feet);
		lf_hook_bus_emit(t->world.hooks, tick);
		g_assert_cmpfloat(fabs(lf_estate_get_furniture_piece(t->estate, box)->position[0] - before - 1.0), <, 0.01);
	}
	g_assert_cmpuint(lf_estate_get_drawn_count(t->estate), ==, 1);
	g_assert_true(lf_estate_carry_furniture(t->estate, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_held_furniture(t->estate), ==, 0);
	g_assert_cmpuint(lf_collision_world_get_object_count(collision), ==, objects + 1);
	/* nothing aimed at: refused */
	g_assert_true(lf_estate_move_furniture(t->estate, box, far, 0.0));
	g_assert_false(lf_estate_carry_furniture(t->estate, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- removed: the body goes --- */
	g_assert_cmpuint(lf_estate_get_furniture_piece(t->estate, box)->id, ==, box);
	g_assert_true(lf_estate_remove_furniture(t->estate, box, &error));
	g_assert_cmpuint(lf_collision_world_get_object_count(collision), ==, objects);
	g_assert_cmpuint(lf_estate_get_drawn_count(t->estate), ==, 0);
	(void)id;
	/* outside a property the move mode refuses */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_false(lf_estate_carry_furniture(t->estate, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

/*
 * The gaps unit (G2): a business's hires stand in its building.  A real
 * building of the fixture's town (record 1, the one with interior
 * models) bought, a shop opened there with two hires; entering the
 * building puts both in the space as people with their names, on the
 * floor round the shopkeeper or the door, apart; entering again keeps
 * two, not four.
 */
static void
test_business_staff(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	g_autoptr(GPtrArray) candidates = NULL;
	LfBusinesses *businesses;
	LfNpcManager *npcs;
	LfBusiness *shop;
	LfWorld *world;
	gfloat where[2][3];
	guint found;
	gint key;
	guint id;
	guint property;
	guint r;
	guint l;
	guint i;

	(void)data;
	go_to_town(t);
	world = lf_session_get_world(t->session);
	businesses = lf_estate_get_businesses(t->estate);
	key = -1;
	property = 0;
	{
		guint month;

		for (month = 0; month < 240 && property == 0; month++) {
			g_autoptr(GPtrArray) listings = NULL;

			listings = lf_estate_get_listings(t->estate);
			for (i = 0; i < listings->len && property == 0; i++) {
				LfPropertyListing *listing;

				listing = (LfPropertyListing *)g_ptr_array_index(listings, i);
				if (listing->for_rent ||
				    lf_building_directory_lookup(lf_session_get_buildings(t->session), listing->building_key) == NULL ||
				    (listing->building_key & 0xff) != 1)
					continue;
				fund(t, listing->price + 1000, 0);
				key = listing->building_key;
				property = lf_estate_buy(t->estate, key, &error);
				g_assert_no_error(error);
			}
			if (property == 0) {
				lf_world_time_raise_time(lf_session_get_world_time(t->session), 30.0 * 86400.0);
				lf_estate_advance_to(t->estate, lf_estate_now(t->estate));
			}
		}
	}
	g_assert_cmpuint(property, !=, 0);
	fund(t, lf_businesses_get_setup_cost(LF_BUSINESS_KIND_SHOP), 50000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_SHOP, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, !=, 0);
	shop = lf_businesses_get(businesses, id);
	candidates = lf_businesses_get_candidates(businesses, id);
	g_assert_cmpuint(lf_businesses_hire(businesses, id, 0, &error), !=, 0);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_businesses_hire(businesses, id, 0, &error), !=, 0);
	g_assert_no_error(error);
	g_assert_cmpuint(shop->staff->len, ==, 2);

	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	npcs = lf_session_get_npcs(t->session);
	for (l = 0; l < 2; l++) {
		guint bx;
		guint by;
		guint record;

		lf_building_directory_split_key(key, &bx, &by, &record);
		g_assert_true(lf_world_enter_building(world, town, bx, by, record, -1, &error));
		g_assert_no_error(error);
		found = 0;
		for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
			LfNpc *npc;
			guint k;

			npc = lf_npc_manager_get_npc(npcs, i);
			if ((lf_npc_get_load_id(npc) & G_GUINT64_CONSTANT(0xffffff0000000000)) != LF_STAFF_NPC_LOAD_ID_FLAG)
				continue;
			g_assert_cmpuint(found, <, 2);
			for (k = 0; k < shop->staff->len; k++)
				if (g_strcmp0(lf_npc_get_name(npc),
				              ((LfStaffMember *)g_ptr_array_index(shop->staff, k))->name) == 0)
					break;
			g_assert_cmpuint(k, <, shop->staff->len);
			g_assert_true(lf_npc_get_flat(npc, NULL, NULL));
			g_assert_cmpint(lf_npc_get_building_key(npc), ==, key);
			lf_npc_get_position(npc, where[found]);
			found++;
		}
		g_assert_cmpuint(found, ==, 2);
		/* apart, on one floor */
		g_assert_cmpfloat(hypotf(where[0][0] - where[1][0], where[0][2] - where[1][2]), >, 0.5f);
		g_assert_cmpfloat(fabsf(where[0][1] - where[1][1]), <, 1.0f);
		g_assert_true(lf_world_exit_interior(world, &error));
		g_assert_no_error(error);
	}
}

/* ------------------------------------------------------------------ */
/* businesses                                                          */
/* ------------------------------------------------------------------ */

/* an owned property of quality @quality */
static guint
owned_property(
	Es  *t,
	gint record,
	gint quality
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPropertyListing) listing = NULL;
	gint key;
	guint id;

	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE_FOR_SALE, 7, 7, (guint)record, quality, 0, NULL);
	listing = listing_of(t, key);
	g_assert_nonnull(listing);
	fund(t, listing->price, balance(t));
	id = lf_estate_buy(t->estate, key, &error);
	g_assert_no_error(error);
	return id;
}

static gboolean
on_demand_zero(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_cmpstr(lf_hook_event_get_string(event, "kind"), ==, "smithy");
	lf_hook_event_set_int(event, "value", 0);
	return FALSE;
}

static void
test_business(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) candidates = NULL;
	LfBusinesses *businesses;
	LfBusinessWeek a;
	LfBusinessWeek b;
	LfBusiness *shop;
	LfProperty *p;
	guint property;
	guint id;
	guint hire;
	guint week;
	gint stock;
	gint before;
	gint64 takings;

	(void)data;
	businesses = lf_estate_get_businesses(t->estate);
	go_to_town(t);
	property = owned_property(t, 0, 10);

	/* a bank branch needs a fine building; gold is short */
	g_assert_cmpuint(lf_businesses_open(businesses, property, LF_BUSINESS_KIND_BANK_BRANCH, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	fund(t, 0, 0);
	g_assert_cmpuint(lf_businesses_open(businesses, property, LF_BUSINESS_KIND_SHOP, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_businesses_open(businesses, 999, LF_BUSINESS_KIND_SHOP, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	fund(t, lf_businesses_get_setup_cost(LF_BUSINESS_KIND_SHOP), 50000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_SHOP, NULL, &error);
	g_assert_no_error(error);
	shop = lf_businesses_get(businesses, id);
	g_assert_cmpstr(shop->name, ==, "Landlord's Trading Post");
	p = lf_estate_get_property(t->estate, property);
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_BUSINESS);
	g_assert_cmpuint(p->business, ==, id);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 0);
	g_assert_false(lf_estate_sell(t->estate, property, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_businesses_open(businesses, property, LF_BUSINESS_KIND_TAVERN, NULL, &error), ==, 0);
	g_clear_error(&error);

	/* the simulation is a function of the business and the week */
	week = lf_estate_get_week(t->estate) + 1;
	lf_business_simulate_week(businesses, shop, week, &a);
	lf_business_simulate_week(businesses, shop, week, &b);
	g_assert_cmpmem(&a, sizeof(a), &b, sizeof(b));
	/* no stock: no sales */
	g_assert_cmpint(a.sales, ==, 0);
	g_assert_cmpint(a.customers, >, 0);

	/* wholesale stock: paid from the account */
	before = balance(t);
	g_assert_cmpint(lf_businesses_restock(businesses, id, NULL, 100, &error), ==, 100);
	g_assert_no_error(error);
	g_assert_cmpint(shop->stock, ==, 100);
	g_assert_cmpint(shop->stock_quality, ==, 50);
	g_assert_cmpint(balance(t), <, before);
	g_assert_cmpint(lf_businesses_restock(businesses, id, "nowhere", 10, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_businesses_restock(businesses, id, NULL, 0, &error), ==, 0);
	g_clear_error(&error);

	/* prices: cheaper draws more customers */
	lf_businesses_set_price_level(businesses, id, 50);
	lf_business_simulate_week(businesses, shop, week, &a);
	lf_businesses_set_price_level(businesses, id, 200);
	lf_business_simulate_week(businesses, shop, week, &b);
	g_assert_cmpint(a.customers, >, b.customers);
	g_assert_cmpint(shop->price_level, ==, 200);
	lf_businesses_set_price_level(businesses, id, 1000);
	g_assert_cmpint(shop->price_level, ==, 200);
	lf_businesses_set_price_level(businesses, id, 100);

	/* staff: candidates of the week, hired with their wage */
	candidates = lf_businesses_get_candidates(businesses, id);
	g_assert_cmpuint(candidates->len, ==, 3);
	hire = lf_businesses_hire(businesses, id, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(shop->staff->len, ==, 1);
	g_assert_cmpstr(((LfStaffMember *)g_ptr_array_index(shop->staff, 0))->name, ==,
	                ((LfStaffMember *)g_ptr_array_index(candidates, 0))->name);
	g_assert_cmpuint(len_of(lf_businesses_get_candidates(businesses, id)), ==, 2);
	g_assert_cmpuint(lf_businesses_hire(businesses, id, 7, &error), ==, 0);
	g_clear_error(&error);
	lf_business_simulate_week(businesses, shop, week, &a);
	g_assert_cmpint(a.wages, ==, ((LfStaffMember *)g_ptr_array_index(candidates, 0))->wage);
	g_assert_true(lf_businesses_fire(businesses, id, hire, &error));
	g_assert_false(lf_businesses_fire(businesses, id, hire, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* a clerk serves more than the owner alone */
	{
		g_autoptr(GPtrArray) people = lf_businesses_get_candidates(businesses, id);
		LfBusinessWeek alone;
		guint i;

		lf_businesses_set_price_level(businesses, id, 50);
		lf_business_simulate_week(businesses, shop, week, &alone);
		for (i = 0; i < people->len; i++)
			if (((LfStaffMember *)g_ptr_array_index(people, i))->role == LF_STAFF_ROLE_CLERK)
				break;
		if (i < people->len) {
			lf_businesses_hire(businesses, id, i, &error);
			g_assert_no_error(error);
			lf_business_simulate_week(businesses, shop, week, &a);
			g_assert_cmpint(a.sales, >=, alone.sales);
			g_assert_cmpint(alone.sales, <=, 15);
		}
		lf_businesses_set_price_level(businesses, id, 100);
	}

	/* weeks run: stock sold, the till, the accounts */
	stock = shop->stock;
	run_weeks(t, 4);
	shop = lf_businesses_get(businesses, id);
	g_assert_nonnull(shop);
	g_assert_cmpuint(shop->weeks, ==, 4);
	g_assert_cmpint(shop->stock, <, stock);
	takings = 0;
	{
		g_autoptr(GPtrArray) lines = lf_ledger_get_entries_for(lf_estate_get_ledger(t->estate),
		                                                       LF_LEDGER_ACCOUNT_BUSINESS, id);
		guint i;

		for (i = 0; i < lines->len; i++)
			if (strcmp(((LfLedgerEntry *)g_ptr_array_index(lines, i))->what, "Takings") == 0)
				takings += ((LfLedgerEntry *)g_ptr_array_index(lines, i))->amount;
	}
	g_assert_cmpint(takings, >, 0);
	g_assert_cmpuint(count_events(t, "business-event:week"), ==, 4);
	before = balance(t);
	{
		gint till = shop->till;

		g_assert_cmpint(lf_businesses_collect(businesses, id), ==, till);
		g_assert_cmpint(shop->till, ==, 0);
		g_assert_cmpint(balance(t), ==, before + till);
	}

	/* the weekly restock tops the stock up */
	lf_businesses_set_restock_target(businesses, id, 80);
	run_weeks(t, 1);
	g_assert_cmpint(shop->stock, ==, 80);

	/* closing: the property is vacant again */
	g_assert_true(lf_businesses_close(businesses, id, &error));
	g_assert_null(lf_businesses_get(businesses, id));
	g_assert_cmpint(p->state, ==, LF_PROPERTY_STATE_VACANT);
	g_assert_false(lf_businesses_close(businesses, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
}

static void
test_business_demand(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBusinesses *businesses;
	LfBusinessWeek peace;
	LfBusinessWeek war;
	LfBusiness *smithy;
	guint property;
	guint id;
	guint week;
	guint month;

	(void)data;
	businesses = lf_estate_get_businesses(t->estate);
	go_to_town(t);
	property = owned_property(t, 0, 10);
	fund(t, 100000, 100000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_SMITHY, "Anvil and Ash", &error);
	g_assert_no_error(error);
	smithy = lf_businesses_get(businesses, id);
	g_assert_cmpstr(smithy->name, ==, "Anvil and Ash");

	/* war brings a smithy work */
	week = lf_estate_get_week(t->estate) + 1;
	month = week * 7 / 30;
	lf_estate_set_conditions(t->estate, 0, month, LF_REGION_CONDITION_NONE);
	lf_business_simulate_week(businesses, smithy, week, &peace);
	lf_estate_set_conditions(t->estate, 0, month, LF_REGION_CONDITION_WAR);
	lf_business_simulate_week(businesses, smithy, week, &war);
	g_assert_cmpint(war.customers, >, peace.customers);

	/* a mod's demand */
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_BUSINESS_DEMAND, on_demand_zero, NULL, NULL, 0);
	lf_business_simulate_week(businesses, smithy, week, &war);
	g_assert_cmpint(war.customers, ==, 0);
}

static void
test_business_events(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;
	guint property;
	guint id;
	guint w;
	guint thefts;
	guint inspections;
	guint rivals;

	(void)data;
	businesses = lf_estate_get_businesses(t->estate);
	go_to_town(t);
	property = owned_property(t, 0, 10);
	fund(t, 100000, 1000000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_TAVERN, NULL, &error);
	g_assert_no_error(error);
	b = lf_businesses_get(businesses, id);

	/* events over a long run, seen in the simulation */
	thefts = 0;
	inspections = 0;
	rivals = 0;
	for (w = 1; w < 400; w++) {
		LfBusinessWeek week;

		lf_business_simulate_week(businesses, b, w, &week);
		if (strstr(week.events, "theft") != NULL)
			thefts++;
		if (strstr(week.events, "fine") != NULL || strstr(week.events, "inspection") != NULL)
			inspections++;
		if (strstr(week.events, "rival") != NULL)
			rivals++;
	}
	g_assert_cmpuint(thefts, >, 5);
	g_assert_cmpuint(inspections, >, 5);
	g_assert_cmpuint(rivals, >, 5);

	/* bankruptcy: wages nobody pays */
	{
		guint i;

		for (i = 0; i < 6; i++) {
			g_autoptr(GPtrArray) people = lf_businesses_get_candidates(businesses, id);

			if (people->len == 0)
				break;
			lf_businesses_hire(businesses, id, 0, NULL);
		}
	}
	g_assert_cmpuint(b->staff->len, >, 0);
	fund(t, 0, 0);
	run_weeks(t, 3);
	g_assert_null(lf_businesses_get(businesses, id));
	g_assert_cmpuint(count_events(t, "business-event:bankrupt"), ==, 1);
	g_assert_cmpint(lf_estate_get_property(t->estate, property)->state, ==, LF_PROPERTY_STATE_VACANT);
}

/* --- a crafted stock source (as professions would add) --- */

#define TEST_TYPE_CRAFTED (test_crafted_get_type())
G_DECLARE_FINAL_TYPE(TestCrafted, test_crafted, TEST, CRAFTED, GObject)

struct _TestCrafted {
	GObject parent_instance;
	gint    left;
};

static void test_crafted_iface_init(LfStockSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestCrafted, test_crafted, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_STOCK_SOURCE, test_crafted_iface_init))

static const gchar *
crafted_name(LfStockSource *self)
{
	(void)self;
	return "crafted";
}

static gint
crafted_available(
	LfStockSource  *self,
	LfBusinessKind  kind
){
	return kind == LF_BUSINESS_KIND_SMITHY ? TEST_CRAFTED(self)->left : 0;
}

static gint
crafted_take(
	LfStockSource  *self,
	LfBusinessKind  kind,
	gint            units,
	gint           *unit_cost,
	gint           *quality
){
	(void)kind;
	TEST_CRAFTED(self)->left -= units;
	*unit_cost = 0;
	*quality = 90;
	return units;
}

static void
test_crafted_iface_init(LfStockSourceInterface *iface)
{
	iface->get_name = crafted_name;
	iface->get_available = crafted_available;
	iface->take = crafted_take;
}

static void
test_crafted_class_init(TestCraftedClass *klass)
{
	(void)klass;
}

static void
test_crafted_init(TestCrafted *self)
{
	self->left = 30;
}

static void
test_stock_sources(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(TestCrafted) crafted = NULL;
	g_auto(GStrv) names = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;
	guint property;
	guint id;
	gint before;

	(void)data;
	businesses = lf_estate_get_businesses(t->estate);

	/* the M13 integration's seam: the session registers the professions'
	 * bag as the "crafted" source; a smithy takes its metal, a tavern
	 * its meals, a bank branch nothing; the goods are free, their
	 * quality by tier */
	{
		LfProfessions *professions;
		LfMaterialsBag *bag;
		gint quality;
		gint cost;
		gint taken;

		professions = lf_professions_get_for_session(t->session);
		g_assert_nonnull(professions);
		g_assert_nonnull(lf_businesses_get_stock_source(businesses, "crafted"));
		bag = lf_professions_get_bag(professions);
		lf_materials_bag_add(bag, "iron-ingot", LF_ITEM_TIER_RARE, 2);
		lf_materials_bag_add(bag, "steel-ingot", LF_ITEM_TIER_COMMON, 1);
		lf_materials_bag_add(bag, "grilled-fish", LF_ITEM_TIER_COMMON, 4);
		g_assert_cmpint(lf_stock_source_get_available(lf_businesses_get_stock_source(businesses, "crafted"),
		                                              LF_BUSINESS_KIND_SMITHY), ==, 3);
		g_assert_cmpint(lf_stock_source_get_available(lf_businesses_get_stock_source(businesses, "crafted"),
		                                              LF_BUSINESS_KIND_TAVERN), ==, 4);
		g_assert_cmpint(lf_stock_source_get_available(lf_businesses_get_stock_source(businesses, "crafted"),
		                                              LF_BUSINESS_KIND_BANK_BRANCH), ==, 0);
		cost = -1;
		quality = 0;
		/* (outside the assertion: g_assert_cmpint() may evaluate twice) */
		taken = lf_stock_source_take(lf_businesses_get_stock_source(businesses, "crafted"),
		                             LF_BUSINESS_KIND_SMITHY, 2, &cost, &quality);
		g_assert_cmpint(taken, ==, 2);
		g_assert_cmpint(cost, ==, 0);
		/* iron first (sorted ids), its rare units: 45 + 10 * rare */
		g_assert_cmpint(quality, ==, 45 + 10 * (gint)LF_ITEM_TIER_RARE);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "iron-ingot"), ==, 0);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "steel-ingot"), ==, 1);
		g_assert_cmpint(lf_materials_bag_get_total(bag, "grilled-fish"), ==, 4);
		/* the test's own source takes the name below */
		g_assert_true(lf_businesses_remove_stock_source(businesses, "crafted"));
	}

	crafted = (TestCrafted *)g_object_new(TEST_TYPE_CRAFTED, NULL);
	g_assert_true(lf_businesses_add_stock_source(businesses, LF_STOCK_SOURCE(crafted)));
	g_assert_false(lf_businesses_add_stock_source(businesses, LF_STOCK_SOURCE(crafted)));
	names = lf_businesses_get_stock_source_names(businesses);
	g_assert_cmpstr(names[0], ==, "wholesale");
	g_assert_cmpstr(names[1], ==, "crafted");
	g_assert_null(names[2]);

	go_to_town(t);
	property = owned_property(t, 0, 10);
	fund(t, 100000, 100000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_SMITHY, NULL, &error);
	b = lf_businesses_get(businesses, id);
	g_assert_cmpint(lf_businesses_restock(businesses, id, NULL, 30, &error), ==, 30);
	/* crafted goods: free, finer, limited */
	before = balance(t) + lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_cmpint(lf_businesses_restock(businesses, id, "crafted", 50, &error), ==, 30);
	g_assert_no_error(error);
	g_assert_cmpint(balance(t) + lf_entity_get_gold(LF_ENTITY(t->player)), ==, before);
	g_assert_cmpint(b->stock, ==, 60);
	g_assert_cmpint(b->stock_quality, ==, 70);
	g_assert_cmpint(lf_businesses_restock(businesses, id, "crafted", 5, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* a bank branch takes no goods */
	g_assert_false(lf_businesses_remove_stock_source(businesses, "wholesale"));
	g_assert_true(lf_businesses_remove_stock_source(businesses, "crafted"));
	g_assert_null(lf_businesses_get_stock_source(businesses, "crafted"));
}

/* ------------------------------------------------------------------ */
/* investments                                                         */
/* ------------------------------------------------------------------ */

/* the offer of @kind (the first, or the one with key @key when > 0) */
static LfInvestmentOffer *
offer_of(
	Es               *t,
	LfInvestmentKind  kind,
	gint              key
){
	g_autoptr(GPtrArray) offers = NULL;
	guint i;

	offers = lf_investments_get_offers_here(lf_estate_get_investments(t->estate));
	for (i = 0; i < offers->len; i++) {
		LfInvestmentOffer *o;

		o = (LfInvestmentOffer *)g_ptr_array_index(offers, i);
		if (o->kind == kind && (key <= 0 || o->key == key))
			return lf_investment_offer_ref(o);
	}
	return NULL;
}

static void
test_investments(
	Es            *t,
	gconstpointer  data
){
	gint64 value;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfInvestmentOffer) deposit = NULL;
	g_autoptr(LfInvestmentOffer) venture = NULL;
	g_autoptr(LfInvestmentOffer) company = NULL;
	g_autoptr(LfInvestmentOffer) bond = NULL;
	LfInvestments *investments;
	LfInvestment *inv;
	guint dep;
	guint early;
	guint ven;
	guint shares;
	guint bon;
	gint before;
	gint price0;
	gint price1;
	guint w;

	(void)data;
	investments = lf_estate_get_investments(t->estate);
	g_assert_cmpuint(len_of(lf_investments_get_offers_here(investments)), ==, 0);
	go_to_town(t);
	deposit = offer_of(t, LF_INVESTMENT_KIND_DEPOSIT, 3);
	venture = offer_of(t, LF_INVESTMENT_KIND_VENTURE, 0);
	company = offer_of(t, LF_INVESTMENT_KIND_COMPANY, 0);
	bond = offer_of(t, LF_INVESTMENT_KIND_BOND, 0);
	g_assert_nonnull(deposit);
	g_assert_nonnull(venture);
	g_assert_nonnull(company);
	g_assert_nonnull(bond);
	g_assert_cmpint(deposit->rate, ==, 5);
	g_assert_cmpint(venture->risk, >=, 10);
	g_assert_cmpint(venture->months, >=, 1);
	g_assert_cmpint(company->unit_price, >, 0);

	/* below the minimum, gold short */
	fund(t, 0, 0);
	g_assert_cmpuint(lf_investments_invest(investments, deposit, 10, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_investments_invest(investments, deposit, 1000, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	fund(t, 0, 20000);
	dep = lf_investments_invest(investments, deposit, 1000, &error);
	g_assert_no_error(error);
	early = lf_investments_invest(investments, deposit, 1000, &error);
	ven = lf_investments_invest(investments, venture, 1000, &error);
	shares = lf_investments_invest(investments, company, company->unit_price * 10 + 1, &error);
	bon = lf_investments_invest(investments, bond, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpint(balance(t), ==, 20000 - 4000 - company->unit_price * 10);
	inv = lf_investments_get(investments, shares);
	g_assert_cmpint(inv->units, ==, 10);
	g_assert_cmpint(inv->principal, ==, company->unit_price * 10);
	g_assert_cmpuint(count_events(t, "investment-event:opened"), ==, 5);

	/* early withdrawal: the deposit's principal; a venture on the road stays */
	before = balance(t);
	g_assert_cmpint(lf_investments_withdraw(investments, early, &error), ==, 1000);
	g_assert_cmpint(balance(t), ==, before + 1000);
	g_assert_cmpint(lf_investments_withdraw(investments, ven, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_investments_withdraw(investments, 999, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* shares follow the walk of the price */
	price0 = lf_investments_get_share_price(investments, 0, 10);
	g_assert_cmpint(price0, ==, lf_investments_get_share_price(investments, 0, 10));
	price1 = price0;
	for (w = 11; w < 40 && price1 == price0; w++)
		price1 = lf_investments_get_share_price(investments, 0, w);
	g_assert_cmpint(price1, !=, price0);

	/* four months: the deposit pays out with interest, the venture comes
	 * home or is lost, coupons come in */
	before = balance(t);
	for (w = 0; w < 18; w++)
		run_weeks(t, 1);
	g_assert_null(lf_investments_get(investments, dep));
	g_assert_null(lf_investments_get(investments, ven));
	g_assert_cmpuint(count_events(t, "investment-event:matured"), >=, 1);
	g_assert_cmpuint(count_events(t, "investment-event:returned") + count_events(t, "investment-event:lost"), ==, 1);
	g_assert_cmpuint(count_events(t, "investment-event:interest"), >=, 3);
	g_assert_cmpint(balance(t), >=, before + 1000 * 1015 / 1000);
	inv = lf_investments_get(investments, bon);
	if (inv != NULL)
		g_assert_cmpint(inv->earned, >, 0);
	inv = lf_investments_get(investments, shares);
	g_assert_nonnull(inv);
	g_assert_cmpint(inv->value, ==, 10 * lf_investments_get_share_price(investments, 0, lf_estate_get_week(t->estate)));
	before = balance(t);
	/* the withdrawal frees the record: its value is read first */
	value = inv->value;
	g_assert_cmpint(lf_investments_withdraw(investments, shares, &error), ==, value);

	/* off: no offers, no investing */
	g_object_set(lf_session_get_config(t->session), "invest-enabled", FALSE, NULL);
	g_assert_cmpuint(len_of(lf_investments_get_offers_here(investments)), ==, 0);
	g_assert_cmpuint(lf_investments_invest(investments, deposit, 1000, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_bonds_and_stakes(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfInvestmentOffer) bond = NULL;
	g_autoptr(GPtrArray) offers = NULL;
	LfInvestments *investments;
	LfInvestmentOffer stake;
	guint month;
	guint i;
	guint id;

	(void)data;
	investments = lf_estate_get_investments(t->estate);
	go_to_town(t);
	/* a treasury at war pays more and may default */
	month = lf_estate_now(t->estate) / DAY / 30;
	for (i = 0; i < 24; i++)
		lf_estate_set_conditions(t->estate, 0, month + i,
		                         LF_REGION_CONDITION_WAR | LF_REGION_CONDITION_PLAGUE | LF_REGION_CONDITION_FAMINE);
	bond = offer_of(t, LF_INVESTMENT_KIND_BOND, 0);
	g_assert_cmpint(bond->rate, ==, 14);
	g_assert_cmpint(bond->risk, ==, 9);
	fund(t, 0, 100000);
	for (i = 0; i < 20; i++)
		g_assert_cmpuint(lf_investments_invest(investments, bond, 1000, &error), >, 0);
	g_assert_no_error(error);

	/* a stake in a shop of the town (no names: the shop's key) */
	{
		gint keys[1] = { 1234 };

		offers = lf_investments_get_offers(investments, 0, keys, 1);
	}
	memset(&stake, 0, sizeof(stake));
	for (i = 0; i < offers->len; i++)
		if (((LfInvestmentOffer *)g_ptr_array_index(offers, i))->kind == LF_INVESTMENT_KIND_STAKE)
			stake = *(LfInvestmentOffer *)g_ptr_array_index(offers, i);
	g_assert_cmpint(stake.kind, ==, LF_INVESTMENT_KIND_STAKE);
	g_assert_cmpint(stake.key, ==, 1234);
	id = lf_investments_invest(investments, &stake, 5000, &error);
	g_assert_no_error(error);
	for (i = 0; i < 14; i++)
		run_weeks(t, 4);
	g_assert_cmpuint(count_events(t, "investment-event:defaulted"), >, 0);
	g_assert_cmpuint(count_events(t, "investment-event:coupon"), >, 0);
	g_assert_cmpuint(count_events(t, "investment-event:dividend"), >, 0);
	g_assert_nonnull(lf_investments_get(investments, id));
	g_assert_cmpint(lf_investments_get(investments, id)->earned, >, 0);
	g_assert_cmpint(lf_ledger_get_total(lf_estate_get_ledger(t->estate), LF_LEDGER_ACCOUNT_INVEST), !=, 0);
}

/* ------------------------------------------------------------------ */
/* the save sections                                                   */
/* ------------------------------------------------------------------ */

static void
test_save_sections(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) estate_state = NULL;
	g_autoptr(GVariant) business_state = NULL;
	g_autoptr(GVariant) invest_state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(LfInvestmentOffer) deposit = NULL;
	LfBusinesses *businesses;
	LfInvestments *investments;
	LfSaveGame *save;
	guint property;
	guint id;

	(void)data;
	businesses = lf_estate_get_businesses(t->estate);
	investments = lf_estate_get_investments(t->estate);
	save = lf_session_get_save_game(t->session);
	g_assert_cmpint(LF_SAVE_VERSION_ESTATE, ==, 1);
	g_assert_cmpint(LF_SAVE_VERSION_BUSINESSES, ==, 1);
	g_assert_cmpint(LF_SAVE_VERSION_INVESTMENTS, ==, 1);
	(void)save;

	go_to_town(t);
	property = owned_property(t, 0, 10);
	g_assert_true(lf_estate_let(t->estate, property, &error));
	property = owned_property(t, 1, 14);
	fund(t, 100000, 100000);
	id = lf_businesses_open(businesses, property, LF_BUSINESS_KIND_ALCHEMIST, NULL, &error);
	g_assert_no_error(error);
	lf_businesses_hire(businesses, id, 1, &error);
	g_assert_no_error(error);
	lf_businesses_restock(businesses, id, NULL, 20, &error);
	deposit = offer_of(t, LF_INVESTMENT_KIND_DEPOSIT, 6);
	lf_investments_invest(investments, deposit, 2000, &error);
	g_assert_no_error(error);
	run_weeks(t, 2);

	estate_state = lf_estate_save_state(t->estate);
	business_state = lf_businesses_save_state(businesses);
	invest_state = lf_investments_save_state(investments);

	/* a new game empties everything; the states bring it all back */
	lf_hook_bus_emit_simple(lf_session_get_hooks(t->session), LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 0);
	g_assert_cmpuint(lf_businesses_get_all(businesses)->len, ==, 0);
	g_assert_cmpuint(lf_investments_get_all(investments)->len, ==, 0);
	/* businesses need their properties: refused first */
	g_assert_false(lf_businesses_restore_state(businesses, business_state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_estate_restore_state(t->estate, estate_state, &error));
	g_assert_true(lf_businesses_restore_state(businesses, business_state, &error));
	g_assert_true(lf_investments_restore_state(investments, invest_state, &error));
	g_assert_no_error(error);
	again = lf_estate_save_state(t->estate);
	g_assert_true(g_variant_equal(again, estate_state));
	g_clear_pointer(&again, g_variant_unref);
	again = lf_businesses_save_state(businesses);
	g_assert_true(g_variant_equal(again, business_state));
	g_clear_pointer(&again, g_variant_unref);
	again = lf_investments_save_state(investments);
	g_assert_true(g_variant_equal(again, invest_state));
	g_assert_cmpuint(lf_businesses_get(businesses, id)->staff->len, ==, 1);
	g_assert_cmpint(lf_businesses_get(businesses, id)->stock, <=, 20);

	/* broken states refuse and change nothing */
	{
		g_autoptr(GVariant) not_investments = g_variant_ref_sink(g_variant_new_boolean(TRUE));

		g_assert_false(lf_investments_restore_state(investments, not_investments, &error));
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		g_autoptr(GVariant) not_businesses = g_variant_ref_sink(g_variant_new_boolean(TRUE));

		g_assert_false(lf_businesses_restore_state(businesses, not_businesses, &error));
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_investments_get_all(investments)->len, ==, 1);
	g_assert_cmpuint(lf_businesses_get_all(businesses)->len, ==, 1);
}

/* a whole save game: the sections are written and read back */
static void
test_save_game(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSaveGame *save;
	guint property;

	(void)data;
	go_to_town(t);
	property = owned_property(t, 0, 10);
	g_assert_true(lf_estate_set_home(t->estate, property, &error));
	{
		g_autoptr(LfInvestmentOffer) deposit = NULL;
		guint shop;

		shop = owned_property(t, 1, 10);
		fund(t, 100000, 100000);
		g_assert_cmpuint(lf_businesses_open(lf_estate_get_businesses(t->estate), shop, LF_BUSINESS_KIND_SHOP,
		                                    "Saved Shop", &error), >, 0);
		deposit = offer_of(t, LF_INVESTMENT_KIND_DEPOSIT, 12);
		g_assert_cmpuint(lf_investments_invest(lf_estate_get_investments(t->estate), deposit, 500, &error), >, 0);
	}
	save = lf_session_get_save_game(t->session);
	g_assert_true(lf_save_game_save(save, "estate", LF_SAVE_KIND_MANUAL, "estate", &error));
	g_assert_no_error(error);
	lf_estate_reset(t->estate);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 0);
	g_assert_true(lf_save_game_load(save, "estate", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 2);
	g_assert_cmpint(lf_estate_get_property(t->estate, property)->state, ==, LF_PROPERTY_STATE_HOME);
	g_assert_cmpuint(lf_businesses_get_all(lf_estate_get_businesses(t->estate))->len, ==, 1);
	g_assert_cmpstr(((LfBusiness *)g_ptr_array_index(lf_businesses_get_all(lf_estate_get_businesses(t->estate)), 0))->name,
	                ==, "Saved Shop");
	g_assert_cmpuint(lf_investments_get_all(lf_estate_get_investments(t->estate))->len, ==, 1);

	/* a save from before M13 has no estate sections: no holdings after it */
	lf_save_game_unregister_section(save, LF_ESTATE_SAVE_SECTION);
	lf_save_game_unregister_section(save, LF_BUSINESSES_SAVE_SECTION);
	lf_save_game_unregister_section(save, LF_INVESTMENTS_SAVE_SECTION);
	g_assert_true(lf_save_game_save(save, "old", LF_SAVE_KIND_MANUAL, "old", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 2);
	g_assert_true(lf_save_game_load(save, "old", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_estate_get_properties(t->estate)->len, ==, 0);
	g_assert_cmpuint(lf_businesses_get_all(lf_estate_get_businesses(t->estate))->len, ==, 0);
	g_assert_cmpuint(lf_investments_get_all(lf_estate_get_investments(t->estate))->len, ==, 0);
}

/* ------------------------------------------------------------------ */
/* the windows                                                         */
/* ------------------------------------------------------------------ */

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	g_assert_true(lf_ui_frame_is_visible(frame));
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
}

static void
test_windows(
	Es            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autofree gchar *row = NULL;
	LfBusinesses *businesses;
	gint key;

	(void)data;
	go_to_town(t);
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	businesses = lf_estate_get_businesses(t->estate);
	key = house_for_sale(t);

	/* the market: the house, bought with a click */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET));
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET, 0);
	g_assert_nonnull(row);
	g_assert_nonnull(strstr(row, "Hilltop Cottage"));
	click(ui, "PropertyMarketWindowRow0A");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET), !=, "Bought: see your properties.");
	g_assert_null(lf_estate_find_here(t->estate, key));
	fund(t, 1000000, 1000000);
	click(ui, "PropertyMarketWindowRow0A");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET), ==, "Bought: see your properties.");
	g_assert_nonnull(lf_estate_find_here(t->estate, key));

	/* to the properties: select, let, evict */
	click(ui, "PropertyMarketWindowProperties");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PROPERTY_MARKET));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PROPERTIES));
	g_clear_pointer(&row, g_free);
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_PROPERTIES, 0);
	g_assert_nonnull(strstr(row, "vacant"));
	click(ui, "PropertiesWindowTool1");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_PROPERTIES), ==, "Select a property first.");
	click(ui, "PropertiesWindowRow0A");
	click(ui, "PropertiesWindowTool1");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_PROPERTIES), ==, "A tenant moved in.");
	g_clear_pointer(&row, g_free);
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_PROPERTIES, 0);
	g_assert_nonnull(strstr(row, ": let, "));
	click(ui, "PropertiesWindowTool1");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_PROPERTIES), ==, "The tenant left.");

	/* the business window: open a tavern, hire, stock, accounts */
	click(ui, "PropertiesWindowBusiness");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_BUSINESS));
	click(ui, "BusinessWindowTool5");
	click(ui, "BusinessWindowRow0B");
	click(ui, "BusinessWindowRow0A");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_BUSINESS), ==, "Opened.");
	g_assert_cmpuint(lf_businesses_get_all(businesses)->len, ==, 1);
	g_assert_cmpint(((LfBusiness *)g_ptr_array_index(lf_businesses_get_all(businesses), 0))->kind, ==,
	                LF_BUSINESS_KIND_TAVERN);
	click(ui, "BusinessWindowTool2");
	click(ui, "BusinessWindowRow0A");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_BUSINESS), ==, "Hired.");
	click(ui, "BusinessWindowTool3");
	click(ui, "BusinessWindowRow2B");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_BUSINESS), ==, "Stocked.");
	click(ui, "BusinessWindowRow0B");
	g_assert_cmpint(((LfBusiness *)g_ptr_array_index(lf_businesses_get_all(businesses), 0))->price_level, ==, 110);
	click(ui, "BusinessWindowTool4");
	g_clear_pointer(&row, g_free);
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_BUSINESS, 0);
	g_assert_true(g_str_has_prefix(row, "Last week"));

	/* the ledger window: an offer taken, the entries listed */
	click(ui, "BusinessWindowLedger");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LEDGER));
	click(ui, "LedgerWindowTool1");
	click(ui, "LedgerWindowRow0A");
	g_assert_cmpstr(lf_ui_estate_get_status(ui, LF_UI_WINDOW_KIND_LEDGER), ==, "Invested.");
	click(ui, "LedgerWindowTool0");
	g_clear_pointer(&row, g_free);
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_LEDGER, 0);
	g_assert_nonnull(strstr(row, "Term deposit"));
	click(ui, "LedgerWindowTool2");
	g_clear_pointer(&row, g_free);
	row = lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_LEDGER, 0);
	g_assert_nonnull(strstr(row, "invest"));
	click(ui, "LedgerWindowClose");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LEDGER));

	/* the estate action opens and closes the properties */
	g_assert_true(lf_ui_windows_handle_action(ui, "estate"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PROPERTIES));
	g_assert_true(lf_ui_windows_handle_action(ui, "estate"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PROPERTIES));
	g_assert_null(lf_ui_estate_get_row(ui, LF_UI_WINDOW_KIND_PROPERTIES, 0));
}

/* ------------------------------------------------------------------ */
/* the script modules, headless                                        */
/* ------------------------------------------------------------------ */

static const gchar estate_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('estate: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.estate.properties() == '', 'no properties')\n"
	"  check(lf.estate.index(0) >= 500, 'index')\n"
	"  check(lf.estate.set_conditions(0, 'war,plague'), 'set conditions')\n"
	"  check(lf.estate.conditions(0) == 'war,plague', 'conditions ' .. lf.estate.conditions(0))\n"
	"  check(not pcall(lf.estate.set_conditions, 0, 'dragons'), 'bad condition')\n"
	"  check(not pcall(lf.estate.buy, 4242), 'nothing to buy')\n"
	"  check(lf.business.list() == '', 'no businesses')\n"
	"  check(string.find(lf.business.sources(), 'wholesale') == 1, 'sources')\n"
	"  check(not pcall(lf.business.open, 1, 'brothel'), 'bad kind')\n"
	"  check(lf.invest.holdings() == '', 'no investments')\n"
	"  check(lf.invest.total('estate') == 0, 'total')\n"
	"  check(not pcall(lf.invest.total, 'lottery'), 'bad account')\n"
	"  check(lf.estate.week() >= 0, 'week')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "30",
	                        "-s", "estate.enabled=true", "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "estate.lua", NULL);
	g_assert_true(g_file_set_contents(script, estate_script, -1, NULL));
	args[8] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/estate/market-model", test_market_model);
	g_test_add_func("/estate/detached", test_detached);
	g_test_add_func("/estate/ledger", test_ledger);
	g_test_add("/estate/buy-sell", Es, NULL, es_setup, test_buy_sell, es_teardown);
	g_test_add("/estate/price-hook", Es, NULL, es_setup, test_price_hook, es_teardown);
	g_test_add("/estate/rent-upkeep", Es, NULL, es_setup, test_rent_upkeep, es_teardown);
	g_test_add("/estate/tenants", Es, NULL, es_setup, test_tenants, es_teardown);
	g_test_add("/estate/furniture", Es, NULL, es_setup, test_furniture, es_teardown);
	g_test_add("/estate/furniture-solid", Es, NULL, es_setup, test_furniture_solid, es_teardown);
	g_test_add("/estate/business", Es, NULL, es_setup, test_business, es_teardown);
	g_test_add("/estate/business-staff", Es, NULL, es_setup, test_business_staff, es_teardown);
	g_test_add("/estate/business-demand", Es, NULL, es_setup, test_business_demand, es_teardown);
	g_test_add("/estate/business-events", Es, NULL, es_setup, test_business_events, es_teardown);
	g_test_add("/estate/stock-sources", Es, NULL, es_setup, test_stock_sources, es_teardown);
	g_test_add("/estate/investments", Es, NULL, es_setup, test_investments, es_teardown);
	g_test_add("/estate/bonds-stakes", Es, NULL, es_setup, test_bonds_and_stakes, es_teardown);
	g_test_add("/estate/save-sections", Es, NULL, es_setup, test_save_sections, es_teardown);
	g_test_add("/estate/save-game", Es, NULL, es_setup, test_save_game, es_teardown);
	g_test_add("/estate/windows", Es, NULL, es_setup, test_windows, es_teardown);
	g_test_add_func("/estate/script", test_script);
	return g_test_run();
}
