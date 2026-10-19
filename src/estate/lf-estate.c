/*
 * lf-estate.c - real estate: the property market, owned and rented
 *   properties, tenants, upkeep, furniture and storage
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  The estate is the hub of the player's holdings: the
 * market of the current town (drawn from the building directory), the
 * properties with their tenants and upkeep, the furniture placed in
 * them, the week and month clock that also runs the businesses and the
 * investments, the ledger, and the save section "estate".  Money moves
 * through the purse and the region's bank account (LfBank).  See
 * docs/economy/estate.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"
#include "economy/lf-economy-private.h"
#include "save/lf-save-migrations-private.h"
#include "world/lf-scene-geometry-private.h"

#include <math.h>
#include <string.h>

#define ESTATE_DATA_KEY   "lf-estate"
#define ESTATE_STATE_VERSION (1u)

/* the properties' save layout: id, owner, region, map x, map y, town,
 * town type, key, building type, quality, name, state, paid, acquired,
 * condition, rent, tenant, reliability, arrears, late weeks, owed, owed
 * weeks, business */
#define PROPERTY_TYPE "(usiiisiiiisiiuiisiiuiuu)"
#define FURNITURE_TYPE "(uusudddd" "bv)"
#define OVERRIDE_TYPE "(iuu)"

/* what lf_estate_market_hash() rolls (its third key) */
#define ROLL_LIST_SALE   (0x1000u)
#define ROLL_LIST_RENT   (0x1001u)
#define ROLL_LIST_SHOP   (0x1002u)
#define ROLL_TENANT      (0x2000u)
#define ROLL_TENANT_LATE (0x2100u)
#define ROLL_TENANT_HURT (0x2200u)
#define ROLL_TENANT_GONE (0x2300u)

/* the most days one advance runs (a year) */
#define MAX_CATCH_UP_DAYS (360u)

/* the estate's own random stream xored into the session seed */
#define ESTATE_RANDOM_STREAM (G_GUINT64_CONSTANT(0x457374617465212e))

G_DEFINE_ENUM_TYPE(LfPropertyState, lf_property_state,
	G_DEFINE_ENUM_VALUE(LF_PROPERTY_STATE_VACANT, "vacant"),
	G_DEFINE_ENUM_VALUE(LF_PROPERTY_STATE_HOME, "home"),
	G_DEFINE_ENUM_VALUE(LF_PROPERTY_STATE_LET, "let"),
	G_DEFINE_ENUM_VALUE(LF_PROPERTY_STATE_BUSINESS, "business"),
	G_DEFINE_ENUM_VALUE(LF_PROPERTY_STATE_RENTED, "rented"))

G_DEFINE_BOXED_TYPE(LfPropertyListing, lf_property_listing, lf_property_listing_ref, lf_property_listing_unref)
G_DEFINE_BOXED_TYPE(LfProperty, lf_property, lf_property_ref, lf_property_unref)
G_DEFINE_BOXED_TYPE(LfFurniture, lf_furniture, lf_furniture_ref, lf_furniture_unref)

/* a region's conditions set for a month */
typedef struct {
	gint   region;
	guint  month;
	guint  conditions;
} Override;

/* a piece drawn in the current scene: its model and, unless it is being
 * carried, the scene object whose collision stops the player */
typedef struct {
	guint           furniture;
	gint            model;
	LfSceneObject  *object;
} Drawn;

static void
drawn_clear(gpointer data)
{
	Drawn *d;

	d = (Drawn *)data;
	g_clear_object(&d->object);
}

struct _LfEstate {
	GObject         parent_instance;

	guint64         seed;
	LfSession      *session;        /* weak */
	LfHookBus      *hooks;          /* owned, nullable */
	gchar          *owner;          /* this instance's hook owner */
	guint           hook_ids[6];
	gboolean        section_seen;   /* the "estate" section came with this load */

	LfLedger       *ledger;         /* owned */
	LfBusinesses   *businesses;     /* owned */
	LfInvestments  *investments;    /* owned */

	GPtrArray      *properties;     /* LfProperty *, owned */
	guint           next_property;
	GPtrArray      *furniture;      /* LfFurniture *, owned */
	guint           next_furniture;
	GArray         *overrides;      /* Override */

	gboolean        started;        /* the clock was seen once */
	guint           last_day;       /* the last classic day run */
	guint32         clock;          /* a detached estate's clock */
	guint32         step_minute;    /* the boundary being run, 0 none */

	GArray         *drawn;          /* Drawn: pieces in the current scene */
	gpointer        drawn_scene;    /* the scene they were added to (compared only) */
	guint           held;           /* the piece being carried (move mode), 0 none */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfEstate, lf_estate, G_TYPE_OBJECT)

/* =========================================================================
 * Boxed records
 * ========================================================================= */

static LfPropertyListing *
listing_new(void)
{
	LfPropertyListing *self;

	self = g_new0(LfPropertyListing, 1);
	self->ref_count = 1;
	return self;
}

LfPropertyListing *
lf_property_listing_ref(LfPropertyListing *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_property_listing_unref(LfPropertyListing *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self);
	}
}

static LfProperty *
property_new(void)
{
	LfProperty *self;

	self = g_new0(LfProperty, 1);
	self->ref_count = 1;
	self->condition = 100;
	return self;
}

LfProperty *
lf_property_ref(LfProperty *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_property_unref(LfProperty *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->owner);
		g_free(self->town);
		g_free(self->name);
		g_free(self->tenant);
		g_free(self);
	}
}

static LfFurniture *
furniture_new(void)
{
	LfFurniture *self;

	self = g_new0(LfFurniture, 1);
	self->ref_count = 1;
	return self;
}

LfFurniture *
lf_furniture_ref(LfFurniture *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_furniture_unref(LfFurniture *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->kind);
		g_clear_object(&self->storage);
		g_free(self);
	}
}

/* =========================================================================
 * The object
 * ========================================================================= */

static void
disconnect_hooks(LfEstate *self)
{
	guint i;

	if (self->hooks == NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS(self->hook_ids); i++)
		if (self->hook_ids[i] != 0)
			lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
}

static void
lf_estate_dispose(GObject *object)
{
	LfEstate *self;

	self = LF_ESTATE(object);
	disconnect_hooks(self);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->businesses);
	g_clear_object(&self->investments);
	G_OBJECT_CLASS(lf_estate_parent_class)->dispose(object);
}

static void
lf_estate_finalize(GObject *object)
{
	LfEstate *self;

	self = LF_ESTATE(object);
	g_clear_object(&self->ledger);
	g_ptr_array_unref(self->properties);
	g_ptr_array_unref(self->furniture);
	g_array_unref(self->overrides);
	g_array_unref(self->drawn);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_estate_parent_class)->finalize(object);
}

static void
lf_estate_class_init(LfEstateClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_estate_dispose;
	object_class->finalize = lf_estate_finalize;

	/* LfEstate::changed (documented in the header) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_estate_init(LfEstate *self)
{
	self->ledger = lf_ledger_new();
	self->properties = g_ptr_array_new_with_free_func((GDestroyNotify)lf_property_unref);
	self->furniture = g_ptr_array_new_with_free_func((GDestroyNotify)lf_furniture_unref);
	self->overrides = g_array_new(FALSE, FALSE, sizeof(Override));
	self->drawn = g_array_new(FALSE, FALSE, sizeof(Drawn));
	g_array_set_clear_func(self->drawn, drawn_clear);
	self->next_property = 1;
	self->next_furniture = 1;
}

LfEstate *
lf_estate_new(guint64 seed)
{
	LfEstate *self;

	self = (LfEstate *)g_object_new(LF_TYPE_ESTATE, NULL);
	self->seed = seed;
	self->businesses = lf_businesses_new(self);
	self->investments = lf_investments_new(self);
	return self;
}

void
lf_estate_changed(LfEstate *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

LfSession *
lf_estate_get_session(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);
	return self->session;
}

guint64
lf_estate_get_seed(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	return self->seed;
}

LfLedger *
lf_estate_get_ledger(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);
	return self->ledger;
}

LfBusinesses *
lf_estate_get_businesses(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);
	return self->businesses;
}

LfInvestments *
lf_estate_get_investments(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);
	return self->investments;
}

gboolean
lf_estate_option(
	LfEstate    *self,
	const gchar *name,
	gboolean     fallback
){
	LfConfig *config;
	gboolean value;

	if (self->session == NULL)
		return fallback;
	config = lf_session_get_config(self->session);
	if (config == NULL || g_object_class_find_property(G_OBJECT_GET_CLASS(config), name) == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

gboolean
lf_estate_is_enabled(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);
	return lf_estate_option(self, "estate-enabled", TRUE);
}

guint32
lf_estate_now(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	if (self->step_minute != 0)
		return self->step_minute;
	if (self->session != NULL && lf_session_get_world_time(self->session) != NULL)
		return lf_economy_now(self->session);
	return self->clock;
}

/* the month and week of the estate's clock */
static guint
month_now(LfEstate *self)
{
	return lf_estate_now(self) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_MONTH;
}

guint
lf_estate_get_week(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	return self->last_day / LF_ESTATE_DAYS_PER_WEEK;
}

/* =========================================================================
 * Shared helpers
 * ========================================================================= */

/* our own names: no game text */
static const gchar * const first_names[] = {
	"Ilsa", "Corvin", "Maren", "Tobin", "Edda", "Halvard", "Sorrel", "Brannoc", "Wynne", "Aldric",
	"Petra", "Osric", "Lisbet", "Garran", "Nessa", "Rurik", "Thea", "Dorran", "Mirel", "Cade",
	"Yvaine", "Bram", "Selka", "Odo"
};

static const gchar * const surnames[] = {
	"Corwen", "Ashdown", "Fenwick", "Marrow", "Thistle", "Blackwell", "Harrow", "Vane", "Oakes",
	"Pellam", "Rook", "Stonebridge", "Wren", "Holloway", "Tarn", "Greaves", "Linden", "Quarry"
};

gchar *
lf_estate_make_name(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c
){
	guint64 roll;

	roll = lf_estate_market_hash(seed, a, b, c);
	return g_strdup_printf("%s %s", first_names[roll % G_N_ELEMENTS(first_names)],
	                       surnames[(roll >> 20) % G_N_ELEMENTS(surnames)]);
}

gint
lf_estate_player_region(LfEstate *self)
{
	return self->session != NULL ? lf_economy_player_region(self->session) : -1;
}

static LfBank *
bank_of(LfEstate *self)
{
	LfEconomy *economy;

	economy = self->session != NULL ? lf_session_get_economy(self->session) : NULL;
	return economy != NULL ? lf_economy_get_bank(economy) : NULL;
}

gint64
lf_estate_funds(
	LfEstate *self,
	gint      region
){
	LfBank *bank;
	gint64 funds;

	bank = bank_of(self);
	if (bank == NULL)
		return 0;
	funds = lf_economy_gold_amount(self->session);
	if (region >= 0 && region < LF_REGION_COUNT)
		funds += lf_bank_get_balance(bank, region);
	return funds;
}

gint64
lf_estate_account_balance(
	LfEstate *self,
	gint      region
){
	LfBank *bank;

	bank = bank_of(self);
	if (bank == NULL || region < 0 || region >= LF_REGION_COUNT)
		return 0;
	return lf_bank_get_balance(bank, region);
}

gboolean
lf_estate_pay(
	LfEstate  *self,
	gint       region,
	gint       amount,
	gboolean   use_purse,
	GError   **error
){
	LfBank *bank;
	gint purse;
	gint balance;
	gint from_purse;
	gint rest;

	if (amount <= 0)
		return TRUE;
	bank = bank_of(self);
	if (bank == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no bank to pay through.");
		return FALSE;
	}
	purse = use_purse ? lf_economy_gold_amount(self->session) : 0;
	balance = region >= 0 && region < LF_REGION_COUNT ? lf_bank_get_balance(bank, region) : 0;
	if ((gint64)purse + balance < amount) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold (%d needed).", amount);
		return FALSE;
	}
	/* the purse first, then the account (as the bank's purchases) */
	from_purse = MIN(purse, amount);
	rest = amount - from_purse;
	if (from_purse > 0) {
		gint unpaid;

		unpaid = lf_economy_deduct_gold(self->session, from_purse);
		rest += unpaid;
		lf_economy_inventory_changed(self->session, "estate", NULL);
	}
	if (rest > 0 && !lf_bank_add_balance(bank, region, -rest)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your account cannot cover %d gold.", rest);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_estate_deposit(
	LfEstate *self,
	gint      region,
	gint      amount
){
	LfBank *bank;

	bank = bank_of(self);
	if (bank == NULL || amount < 0)
		return FALSE;
	return lf_bank_add_balance(bank, region, amount);
}

void
lf_estate_book(
	LfEstate         *self,
	LfLedgerAccount   account,
	guint             source,
	const gchar      *what,
	gint              amount
){
	lf_ledger_record(self->ledger, lf_estate_now(self), account, source, what, amount);
}

void
lf_estate_emit(
	LfEstate     *self,
	LfHookPoint   point,
	const gchar  *event,
	guint         id,
	gint          amount,
	gint          region,
	const gchar  *text
){
	g_autoptr(LfHookEvent) hook = NULL;

	if (self->hooks == NULL || lf_hook_bus_get_handler_count(self->hooks, point) == 0)
		return;
	hook = lf_hook_event_new(point);
	lf_hook_event_set_string(hook, "event", event);
	lf_hook_event_set_int(hook, "id", (gint64)id);
	lf_hook_event_set_int(hook, "amount", amount);
	lf_hook_event_set_int(hook, "region", region);
	lf_hook_event_set_string(hook, "text", text != NULL ? text : "");
	lf_hook_bus_emit(self->hooks, hook);
}

gint
lf_estate_transform(
	LfEstate     *self,
	LfHookPoint   point,
	LfHookEvent  *event,
	gint          value
){
	gdouble result;

	if (self->hooks == NULL || event == NULL || lf_hook_bus_get_handler_count(self->hooks, point) == 0)
		return value;
	lf_hook_event_set_int(event, "value", value);
	lf_hook_bus_emit(self->hooks, event);
	/* an integer or a floating value, whichever the last handler stored */
	result = lf_hook_event_get_double(event, "value", (gdouble)value);
	if (!isfinite(result))
		return value;
	result = floor(result + 0.5);
	return (gint)CLAMP(result, (gdouble)G_MININT, (gdouble)G_MAXINT);
}

void
lf_estate_message(
	LfEstate    *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

/* refuses with LF_ERROR_NOT_ALLOWED */
static gboolean
refuse(
	GError      **error,
	const gchar  *text
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, text);
	return FALSE;
}

/* =========================================================================
 * The market
 * ========================================================================= */

LfRegionCondition
lf_estate_get_conditions(
	LfEstate *self,
	gint      region,
	guint     month
){
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), LF_REGION_CONDITION_NONE);

	for (i = 0; i < self->overrides->len; i++) {
		Override *o;

		o = &g_array_index(self->overrides, Override, i);
		if (o->region == region && o->month == month)
			return (LfRegionCondition)o->conditions;
	}
	return lf_estate_market_roll_conditions(self->seed, region, month);
}

void
lf_estate_set_conditions(
	LfEstate          *self,
	gint               region,
	guint              month,
	LfRegionCondition  conditions
){
	Override o;
	guint i;

	g_return_if_fail(LF_IS_ESTATE(self));
	g_return_if_fail(region >= 0 && region < LF_REGION_COUNT);

	conditions &= LF_REGION_CONDITION_ALL;
	for (i = 0; i < self->overrides->len; i++) {
		Override *old;

		old = &g_array_index(self->overrides, Override, i);
		if (old->region == region && old->month == month) {
			old->conditions = (guint)conditions;
			lf_estate_changed(self);
			return;
		}
	}
	/* old months' overrides are dropped: only this month and later matter */
	i = 0;
	while (i < self->overrides->len) {
		if (g_array_index(self->overrides, Override, i).month + 1 < month_now(self))
			g_array_remove_index(self->overrides, i);
		else
			i++;
	}
	o.region = region;
	o.month = month;
	o.conditions = (guint)conditions;
	g_array_append_val(self->overrides, o);
	lf_estate_changed(self);
}

gint
lf_estate_get_index(
	LfEstate *self,
	gint      region,
	guint     month
){
	g_return_val_if_fail(LF_IS_ESTATE(self), 1000);
	return lf_estate_market_get_index(self->seed, region, month, lf_estate_get_conditions(self, region, month));
}

gint
lf_estate_index_now(
	LfEstate *self,
	gint      region
){
	return lf_estate_get_index(self, region, month_now(self));
}

gint
lf_estate_get_value(
	LfEstate       *self,
	LfBuildingType  building_type,
	gint            quality,
	LfLocationType  town_type,
	gint            region,
	guint           month
){
	g_autoptr(LfHookEvent) event = NULL;
	gint64 value;
	gint base;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	base = lf_estate_market_get_base_value(building_type, quality, town_type);
	if (base <= 0)
		return 0;
	value = (gint64)base * lf_estate_get_index(self, region, month) / 1000;
	/* a mod's prices */
	event = lf_hook_event_new(LF_HOOK_ESTATE_PRICE);
	lf_hook_event_set_int(event, "building-type", building_type);
	lf_hook_event_set_int(event, "quality", quality);
	lf_hook_event_set_int(event, "region", region);
	lf_hook_event_set_int(event, "month", month);
	return MAX(0, lf_estate_transform(self, LF_HOOK_ESTATE_PRICE, event, (gint)MIN(value, G_MAXINT)));
}

gint
lf_estate_get_reputation(
	LfEstate *self,
	gint      region
){
	LfFactionTable *factions;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	if (factions == NULL || region < 0 || region >= LF_REGION_COUNT)
		return 0;
	return lf_faction_table_get_legal_reputation(factions, region);
}

gint
lf_estate_get_asking_price(
	LfEstate *self,
	gint      value,
	gint      region
){
	g_return_val_if_fail(LF_IS_ESTATE(self), value);
	return (gint)((gint64)value * (1000 - lf_estate_market_get_renown_effect(lf_estate_get_reputation(self, region))) /
	              1000);
}

gint
lf_estate_get_weekly_rent(
	LfEstate *self,
	gint      value
){
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	return MAX(1, (gint)((gint64)value * lf_estate_market_table_int("rent-rate", 6) / 1000));
}

/* --- the current town --- */

typedef struct {
	gint            region;
	gint            map_x;
	gint            map_y;
	const gchar    *name;
	LfLocationType  type;
} Town;

static gboolean
current_town(
	LfEstate *self,
	Town     *out
){
	LfLocation *location;
	LfWorld *world;

	memset(out, 0, sizeof(Town));
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL)
		return FALSE;
	out->region = (gint)lf_location_get_region_index(location);
	out->map_x = -1;
	out->map_y = -1;
	lf_world_get_map_pixel(world, &out->map_x, &out->map_y);
	out->name = lf_location_get_name(location);
	out->type = lf_location_get_summary(location)->location_type;
	return TRUE;
}

/* the buildings of the current town: the directory's, then the economy's */
static GPtrArray *
town_buildings(LfEstate *self)
{
	g_autoptr(GHashTable) seen = NULL;
	LfBuildingDirectory *directory;
	LfEconomy *economy;
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new();
	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	directory = lf_session_get_buildings(self->session);
	if (directory != NULL)
		for (i = 0; i < lf_building_directory_get_count(directory); i++) {
			const LfBuildingInfo *info;

			info = lf_building_directory_get_building(directory, i);
			if (info != NULL && !g_hash_table_contains(seen, GINT_TO_POINTER(info->key))) {
				g_hash_table_add(seen, GINT_TO_POINTER(info->key));
				g_ptr_array_add(out, (gpointer)info);
			}
		}
	economy = lf_session_get_economy(self->session);
	if (economy != NULL) {
		g_autoptr(GPtrArray) added = lf_economy_get_buildings(economy);

		for (i = 0; i < added->len; i++) {
			const LfBuildingInfo *info;

			info = (const LfBuildingInfo *)g_ptr_array_index(added, i);
			if (!g_hash_table_contains(seen, GINT_TO_POINTER(info->key))) {
				g_hash_table_add(seen, GINT_TO_POINTER(info->key));
				g_ptr_array_add(out, (gpointer)info);
			}
		}
	}
	return out;
}

/* a building's name: its own, or a residence's family */
static gchar *
building_name(
	LfEstate             *self,
	const Town           *town,
	const LfBuildingInfo *info
){
	guint64 roll;

	if (info->name != NULL && info->name[0] != '\0')
		return g_strdup(info->name);
	roll = lf_estate_market_hash(self->seed, (guint64)(guint)(town->map_x * 1000 + town->map_y),
	                             (guint64)(guint)info->key, 0x77u);
	return g_strdup_printf("The %s house", surnames[roll % G_N_ELEMENTS(surnames)]);
}

/* whether @info is on the market this month, and how */
static gboolean
listed(
	LfEstate             *self,
	const Town           *town,
	const LfBuildingInfo *info,
	guint                 month,
	gboolean             *for_rent
){
	guint64 place;
	guint64 key;

	place = (guint64)(guint)(town->map_x * 1000 + town->map_y);
	key = ((guint64)(guint)info->key << 16) | month;
	*for_rent = FALSE;
	if (info->building_type == LF_BUILDING_TYPE_HOUSE_FOR_SALE)
		return TRUE;
	if (lf_estate_market_is_residence(info->building_type)) {
		if (lf_estate_market_roll(self->seed, place, key, ROLL_LIST_SALE, 0, 99) <
		    lf_estate_market_table_int("listing-chance-sale", 18))
			return TRUE;
		*for_rent = lf_estate_market_roll(self->seed, place, key, ROLL_LIST_RENT, 0, 99) <
		            lf_estate_market_table_int("listing-chance-rent", 12);
		return *for_rent;
	}
	return lf_estate_market_get_base_value(info->building_type, info->quality, town->type) > 0 &&
	       lf_estate_market_roll(self->seed, place, key, ROLL_LIST_SHOP, 0, 99) <
	       lf_estate_market_table_int("listing-chance-shop", 8);
}

GPtrArray *
lf_estate_get_listings(LfEstate *self)
{
	g_autoptr(GPtrArray) buildings = NULL;
	g_autoptr(GPtrArray) rentals = NULL;
	GPtrArray *out;
	Town town;
	guint month;
	gint max;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_property_listing_unref);
	if (!lf_estate_is_enabled(self) || !current_town(self, &town))
		return out;
	month = month_now(self);
	max = MAX(lf_estate_market_table_int("listings-max", 12), 1);
	rentals = g_ptr_array_new_with_free_func((GDestroyNotify)lf_property_listing_unref);
	buildings = town_buildings(self);
	for (i = 0; i < buildings->len && (gint)(out->len + rentals->len) < max; i++) {
		const LfBuildingInfo *info;
		LfPropertyListing *listing;
		gboolean for_rent;
		gint value;

		info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);
		if (lf_estate_find_here(self, info->key) != NULL || !listed(self, &town, info, month, &for_rent))
			continue;
		value = lf_estate_get_value(self, info->building_type, info->quality, town.type, town.region, month);
		if (value <= 0)
			continue;
		listing = listing_new();
		listing->building_key = info->key;
		listing->building_type = info->building_type;
		listing->quality = info->quality;
		listing->name = building_name(self, &town, info);
		listing->for_rent = for_rent;
		listing->value = value;
		listing->price = for_rent ? lf_estate_get_weekly_rent(self, value)
		                          : lf_estate_get_asking_price(self, value, town.region);
		g_ptr_array_add(for_rent ? rentals : out, listing);
	}
	/* sales first, then rentals */
	for (i = 0; i < rentals->len; i++)
		g_ptr_array_add(out, lf_property_listing_ref((LfPropertyListing *)g_ptr_array_index(rentals, i)));
	return out;
}

/* the listing of @key this month, or NULL */
static LfPropertyListing *
find_listing(
	LfEstate *self,
	gint      key
){
	g_autoptr(GPtrArray) listings = NULL;
	guint i;

	listings = lf_estate_get_listings(self);
	for (i = 0; i < listings->len; i++) {
		LfPropertyListing *listing;

		listing = (LfPropertyListing *)g_ptr_array_index(listings, i);
		if (listing->building_key == key)
			return lf_property_listing_ref(listing);
	}
	return NULL;
}

/* =========================================================================
 * Properties
 * ========================================================================= */

GPtrArray *
lf_estate_get_properties(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);
	return self->properties;
}

LfProperty *
lf_estate_get_property(
	LfEstate *self,
	guint     id
){
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	for (i = 0; i < self->properties->len; i++) {
		LfProperty *p;

		p = (LfProperty *)g_ptr_array_index(self->properties, i);
		if (p->id == id)
			return p;
	}
	return NULL;
}

LfProperty *
lf_estate_find_here(
	LfEstate *self,
	gint      building_key
){
	Town town;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	if (!current_town(self, &town))
		return NULL;
	for (i = 0; i < self->properties->len; i++) {
		LfProperty *p;

		p = (LfProperty *)g_ptr_array_index(self->properties, i);
		if (p->building_key == building_key && p->map_x == town.map_x && p->map_y == town.map_y)
			return p;
	}
	return NULL;
}

gint
lf_estate_get_property_value(
	LfEstate         *self,
	const LfProperty *property
){
	gint value;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	g_return_val_if_fail(property != NULL, 0);

	value = lf_estate_get_value(self, property->building_type, property->quality, property->town_type,
	                            property->region, month_now(self));
	/* half the value at condition 0 */
	return (gint)((gint64)value * (50 + CLAMP(property->condition, 0, 100) / 2) / 100);
}

gint
lf_estate_get_sale_price(
	LfEstate         *self,
	const LfProperty *property
){
	gint64 value;
	gint renown;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	g_return_val_if_fail(property != NULL, 0);

	if (property->state == LF_PROPERTY_STATE_RENTED)
		return 0;
	value = lf_estate_get_property_value(self, property);
	renown = lf_estate_market_get_renown_effect(lf_estate_get_reputation(self, property->region));
	return (gint)(value * (1000 - lf_estate_market_table_int("sale-fee", 50) + renown) / 1000);
}

gint
lf_estate_get_upkeep(
	LfEstate         *self,
	const LfProperty *property
){
	gint64 value;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	g_return_val_if_fail(property != NULL, 0);

	if (property->state == LF_PROPERTY_STATE_RENTED)
		return property->rent;
	value = lf_estate_get_value(self, property->building_type, property->quality, property->town_type,
	                            property->region, month_now(self));
	return MAX(lf_estate_market_table_int("upkeep-min", 4),
	           (gint)(value * lf_estate_market_table_int("upkeep-rate", 1) / 1000));
}

gint
lf_estate_get_repair_cost(
	LfEstate         *self,
	const LfProperty *property
){
	gint64 value;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	g_return_val_if_fail(property != NULL, 0);

	value = lf_estate_get_value(self, property->building_type, property->quality, property->town_type,
	                            property->region, month_now(self));
	return (gint)(value * lf_estate_market_table_int("repair-rate", 1) * (100 - CLAMP(property->condition, 0, 100)) /
	              1000);
}

/* a new property of the current town from a listing */
static LfProperty *
add_property(
	LfEstate                *self,
	const Town              *town,
	const LfPropertyListing *listing,
	LfPropertyState          state
){
	LfProperty *p;

	p = property_new();
	p->id = self->next_property++;
	p->owner = g_strdup(LF_ESTATE_PLAYER);
	p->region = town->region;
	p->map_x = town->map_x;
	p->map_y = town->map_y;
	p->town = g_strdup(town->name);
	p->town_type = town->type;
	p->building_key = listing->building_key;
	p->building_type = listing->building_type;
	p->quality = listing->quality;
	p->name = g_strdup(listing->name);
	p->state = state;
	p->acquired = lf_estate_now(self);
	g_ptr_array_add(self->properties, p);
	if (self->session != NULL && lf_session_get_buildings(self->session) != NULL)
		lf_building_directory_mark_discovered(lf_session_get_buildings(self->session), p->building_key);
	return p;
}

/* the common refusals of buying and renting */
static LfPropertyListing *
take_listing(
	LfEstate  *self,
	gint       key,
	gboolean   for_rent,
	Town      *town,
	GError   **error
){
	LfPropertyListing *listing;

	if (!lf_estate_is_enabled(self)) {
		refuse(error, "Real estate is off (estate.enabled).");
		return NULL;
	}
	if (!current_town(self, town)) {
		refuse(error, "There is no town here.");
		return NULL;
	}
	listing = find_listing(self, key);
	if (listing == NULL || listing->for_rent != for_rent) {
		refuse(error, for_rent ? "That building is not for rent." : "That building is not for sale.");
		g_clear_pointer(&listing, lf_property_listing_unref);
		return NULL;
	}
	return listing;
}

guint
lf_estate_buy(
	LfEstate  *self,
	gint       building_key,
	GError   **error
){
	g_autoptr(LfPropertyListing) listing = NULL;
	g_autofree gchar *what = NULL;
	LfProperty *p;
	Town town;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	listing = take_listing(self, building_key, FALSE, &town, error);
	if (listing == NULL || !lf_estate_pay(self, town.region, listing->price, TRUE, error))
		return 0;
	p = add_property(self, &town, listing, LF_PROPERTY_STATE_VACANT);
	p->paid = listing->price;
	what = g_strdup_printf("Bought %s", p->name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, p->id, what, -listing->price);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "bought", p->id, listing->price, p->region, p->name);
	lf_estate_changed(self);
	return p->id;
}

guint
lf_estate_rent(
	LfEstate  *self,
	gint       building_key,
	GError   **error
){
	g_autoptr(LfPropertyListing) listing = NULL;
	g_autofree gchar *what = NULL;
	LfProperty *p;
	Town town;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	listing = take_listing(self, building_key, TRUE, &town, error);
	if (listing == NULL || !lf_estate_pay(self, town.region, listing->price, TRUE, error))
		return 0;
	p = add_property(self, &town, listing, LF_PROPERTY_STATE_RENTED);
	p->rent = listing->price;
	what = g_strdup_printf("First week's rent of %s", p->name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, p->id, what, -listing->price);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "rented", p->id, listing->price, p->region, p->name);
	lf_estate_changed(self);
	return p->id;
}

/* whether a chest of @property still holds items */
static gboolean
storage_full(
	LfEstate *self,
	guint     property
){
	guint i;

	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->property == property && f->storage != NULL &&
		    lf_item_collection_get_count(lf_container_get_items(f->storage)) > 0)
			return TRUE;
	}
	return FALSE;
}

static void forget_drawn(LfEstate *self, guint furniture);

/* drops a property and its furniture */
static void
remove_property(
	LfEstate *self,
	guint     id
){
	guint i;

	i = 0;
	while (i < self->furniture->len) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->property == id) {
			forget_drawn(self, f->id);
			g_ptr_array_remove_index(self->furniture, i);
		} else {
			i++;
		}
	}
	for (i = 0; i < self->properties->len; i++)
		if (((LfProperty *)g_ptr_array_index(self->properties, i))->id == id) {
			g_ptr_array_remove_index(self->properties, i);
			break;
		}
}

/* the refusals of giving a property up */
static LfProperty *
property_to_leave(
	LfEstate  *self,
	guint      id,
	gboolean   rented,
	GError   **error
){
	LfProperty *p;

	p = lf_estate_get_property(self, id);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no property %u.", id);
		return NULL;
	}
	if (rented != (p->state == LF_PROPERTY_STATE_RENTED)) {
		refuse(error, rented ? "You do not rent that property." : "You only rent that property.");
		return NULL;
	}
	if (p->state == LF_PROPERTY_STATE_BUSINESS) {
		refuse(error, "Close the business there first.");
		return NULL;
	}
	if (storage_full(self, id)) {
		refuse(error, "Empty its chests first.");
		return NULL;
	}
	return p;
}

gboolean
lf_estate_sell(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *what = NULL;
	g_autofree gchar *name = NULL;
	LfProperty *p;
	gint price;
	gint region;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = property_to_leave(self, id, FALSE, error);
	if (p == NULL)
		return FALSE;
	price = lf_estate_get_sale_price(self, p);
	region = p->region;
	/* what is owed is settled from the sale */
	price -= p->owed;
	if (price > 0 && !lf_estate_deposit(self, region, price))
		return refuse(error, "There is no bank to pay you through.");
	name = g_strdup(p->name);
	what = g_strdup_printf("Sold %s", name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, id, what, price);
	remove_property(self, id);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "sold", id, price, region, name);
	lf_estate_changed(self);
	return TRUE;
}

gboolean
lf_estate_end_rent(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *name = NULL;
	LfProperty *p;
	gint region;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = property_to_leave(self, id, TRUE, error);
	if (p == NULL)
		return FALSE;
	name = g_strdup(p->name);
	region = p->region;
	remove_property(self, id);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "rent-ended", id, 0, region, name);
	lf_estate_changed(self);
	return TRUE;
}

/* an owned property in one of @states, or NULL with an error */
static LfProperty *
owned(
	LfEstate          *self,
	guint              id,
	guint              states,
	const gchar       *refusal,
	GError           **error
){
	LfProperty *p;

	p = lf_estate_get_property(self, id);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no property %u.", id);
		return NULL;
	}
	if ((states & (1u << p->state)) == 0) {
		refuse(error, refusal);
		return NULL;
	}
	return p;
}

gboolean
lf_estate_set_home(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	LfProperty *p;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = owned(self, id, 1u << LF_PROPERTY_STATE_VACANT, "Only a vacant property you own can be your home.", error);
	if (p == NULL)
		return FALSE;
	p->state = LF_PROPERTY_STATE_HOME;
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "home", id, 0, p->region, p->name);
	lf_estate_changed(self);
	return TRUE;
}

gboolean
lf_estate_let(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *text = NULL;
	LfProperty *p;
	gint lo;
	gint hi;
	gint share;
	guint week;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = owned(self, id, (1u << LF_PROPERTY_STATE_VACANT) | (1u << LF_PROPERTY_STATE_HOME),
	          "Only a vacant property you own can be let.", error);
	if (p == NULL)
		return FALSE;
	if (!lf_estate_is_enabled(self))
		return refuse(error, "Real estate is off (estate.enabled).");
	if (storage_full(self, id))
		return refuse(error, "Empty its chests before a tenant moves in.");

	/* a tenant drawn per property per week */
	week = lf_estate_now(self) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_WEEK;
	g_free(p->tenant);
	p->tenant = lf_estate_make_name(self->seed, p->id, week, ROLL_TENANT);
	lf_estate_market_table_range("tenant-reliability", &lo, &hi, 45, 95);
	p->reliability = lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT + 1, lo, hi);
	lf_estate_market_table_range("tenant-rent", &lo, &hi, 800, 1150);
	share = lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT + 2, lo, hi);
	p->rent = MAX(1, (gint)((gint64)lf_estate_get_weekly_rent(self, lf_estate_get_property_value(self, p)) *
	                        share / 1000));
	p->arrears = 0;
	p->late_weeks = 0;
	p->state = LF_PROPERTY_STATE_LET;
	text = g_strdup_printf("%s rents %s for %d gold a week.", p->tenant, p->name, p->rent);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "let", id, p->rent, p->region, text);
	lf_estate_changed(self);
	return TRUE;
}

/* the tenant leaves; @event names why */
static void
tenant_leaves(
	LfEstate    *self,
	LfProperty  *p,
	const gchar *event
){
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("%s left %s.", p->tenant != NULL ? p->tenant : "The tenant", p->name);
	g_clear_pointer(&p->tenant, g_free);
	p->state = LF_PROPERTY_STATE_VACANT;
	p->rent = 0;
	p->arrears = 0;
	p->late_weeks = 0;
	p->reliability = 0;
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, event, p->id, 0, p->region, text);
	lf_estate_message(self, text);
}

gboolean
lf_estate_evict(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	LfProperty *p;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = owned(self, id, 1u << LF_PROPERTY_STATE_LET, "No tenant lives there.", error);
	if (p == NULL)
		return FALSE;
	tenant_leaves(self, p, "evicted");
	lf_estate_changed(self);
	return TRUE;
}

gboolean
lf_estate_repair(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *what = NULL;
	LfProperty *p;
	gint cost;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = owned(self, id, ~(1u << LF_PROPERTY_STATE_RENTED), "The owner repairs a rented property.", error);
	if (p == NULL)
		return FALSE;
	if (p->condition >= 100)
		return refuse(error, "Nothing there needs repair.");
	cost = lf_estate_get_repair_cost(self, p);
	if (!lf_estate_pay(self, p->region, cost, TRUE, error))
		return FALSE;
	p->condition = 100;
	what = g_strdup_printf("Repairs to %s", p->name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, id, what, -cost);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "repaired", id, cost, p->region, p->name);
	lf_estate_changed(self);
	return TRUE;
}

gboolean
lf_estate_pay_owed(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *what = NULL;
	LfProperty *p;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = lf_estate_get_property(self, id);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no property %u.", id);
		return FALSE;
	}
	if (p->owed <= 0)
		return refuse(error, "You owe nothing there.");
	if (!lf_estate_pay(self, p->region, p->owed, TRUE, error))
		return FALSE;
	what = g_strdup_printf("Paid what was owed on %s", p->name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, id, what, -p->owed);
	p->owed = 0;
	p->owed_weeks = 0;
	lf_estate_changed(self);
	return TRUE;
}

gboolean
lf_estate_player_may_use(
	LfEstate *self,
	gint      building_key
){
	LfProperty *p;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	p = lf_estate_find_here(self, building_key);
	return p != NULL && p->state != LF_PROPERTY_STATE_LET;
}

void
lf_estate_set_business(
	LfEstate *self,
	guint     property,
	guint     business
){
	LfProperty *p;

	p = lf_estate_get_property(self, property);
	if (p == NULL)
		return;
	p->business = business;
	p->state = business != 0 ? LF_PROPERTY_STATE_BUSINESS : LF_PROPERTY_STATE_VACANT;
	lf_estate_changed(self);
}

/* =========================================================================
 * Furniture
 * ========================================================================= */

/* the catalog row of @kind: its price, model and storage; FALSE unknown */
static gboolean
catalog(
	const gchar *kind,
	gint        *price,
	guint32     *model,
	gboolean    *storage
){
	guint i;

	if (kind == NULL)
		return FALSE;
	for (i = 0; i < 64; i++) {
		g_autofree gchar *path = g_strdup_printf("furniture/%u/0", i);
		g_autofree gchar *id = lf_tables_lookup_string(lf_tables_get_default(), LF_ESTATE_TABLE, path);
		g_autofree gchar *base = NULL;

		if (id == NULL)
			return FALSE;
		if (strcmp(id, kind) != 0)
			continue;
		base = g_strdup_printf("furniture/%u", i);
		if (price != NULL)
			*price = lf_estate_table_at(base, 1, 0);
		if (model != NULL)
			*model = (guint32)lf_estate_table_at(base, 2, 0);
		if (storage != NULL)
			*storage = lf_estate_table_at(base, 3, 0) > 0;
		return TRUE;
	}
	return FALSE;
}

GStrv
lf_estate_get_furniture_kinds(void)
{
	GPtrArray *kinds;
	guint i;

	kinds = g_ptr_array_new();
	for (i = 0; i < 64; i++) {
		g_autofree gchar *path = g_strdup_printf("furniture/%u/0", i);
		gchar *id;

		id = lf_tables_lookup_string(lf_tables_get_default(), LF_ESTATE_TABLE, path);
		if (id == NULL)
			break;
		g_ptr_array_add(kinds, id);
	}
	g_ptr_array_add(kinds, NULL);
	return (GStrv)g_ptr_array_free(kinds, FALSE);
}

/* gaps (G10): the catalog's model ids against the data.  A kind fails when
 * its model cannot be read or has no width or depth (nothing to stand on). */
GStrv
lf_estate_check_furniture_models(LfAssets *assets)
{
	g_auto(GStrv) kinds = NULL;
	GPtrArray *bad;
	guint i;

	g_return_val_if_fail(assets != NULL, NULL);

	bad = g_ptr_array_new();
	kinds = lf_estate_get_furniture_kinds();
	for (i = 0; kinds[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;
		LfMesh *mesh;
		guint32 model;
		gfloat min[3];
		gfloat max[3];

		model = 0;
		if (!catalog(kinds[i], NULL, &model, NULL)) {
			g_ptr_array_add(bad, g_strdup(kinds[i]));
			continue;
		}
		mesh = lf_assets_get_mesh(assets, model, &error);
		if (mesh == NULL) {
			g_ptr_array_add(bad, g_strdup(kinds[i]));
			continue;
		}
		lf_mesh_get_bounds(lf_mesh_get_original(mesh), min, max);
		if (max[0] - min[0] <= 0.0f || max[2] - min[2] <= 0.0f || max[1] - min[1] <= 0.0f)
			g_ptr_array_add(bad, g_strdup(kinds[i]));
	}
	g_ptr_array_add(bad, NULL);
	return (GStrv)g_ptr_array_free(bad, FALSE);
}

gint
lf_estate_get_furniture_price(const gchar *kind)
{
	gint price;

	if (!catalog(kind, &price, NULL, NULL))
		return 0;
	return price;
}

static void draw_piece(LfEstate *self, LfFurniture *piece);
static void reposition_piece(LfEstate *self, LfFurniture *piece);
static void carry_spot(LfEstate *self, gdouble distance, gdouble *where, gdouble *yaw);
static void detach_collision(LfEstate *self, Drawn *d);
static gboolean piece_engine(LfEstate *self, const LfFurniture *piece, LfMesh **mesh_out, LfTransform *engine,
                             gfloat *extent);

/* a load id no other container uses: the estate's tag, the piece id */
static guint64
storage_load_id(guint id)
{
	return G_GUINT64_CONSTANT(0x4553000000000000) | (guint64)id;
}

guint
lf_estate_place_furniture(
	LfEstate       *self,
	guint           property,
	const gchar    *kind,
	const gdouble  *position,
	gdouble         yaw,
	GError        **error
){
	g_autofree gchar *what = NULL;
	LfFurniture *piece;
	LfProperty *p;
	gboolean storage;
	guint32 model;
	gint price;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	if (!catalog(kind, &price, &model, &storage)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "There is no furniture called \"%s\".",
		            kind != NULL ? kind : "");
		return 0;
	}
	p = owned(self, property, ~(1u << LF_PROPERTY_STATE_LET), "A tenant lives there.", error);
	if (p == NULL)
		return 0;
	count = 0;
	for (i = 0; i < self->furniture->len; i++)
		if (((LfFurniture *)g_ptr_array_index(self->furniture, i))->property == property)
			count++;
	if ((gint)count >= lf_estate_market_table_int("furniture-max", 40)) {
		refuse(error, "There is no room for more furniture there.");
		return 0;
	}
	if (!lf_estate_pay(self, p->region, price, TRUE, error))
		return 0;

	piece = furniture_new();
	piece->id = self->next_furniture++;
	piece->property = property;
	piece->kind = g_strdup(kind);
	piece->model = model;
	memcpy(piece->position, position, sizeof(piece->position));
	piece->yaw = yaw;
	if (storage) {
		gfloat where[3];

		where[0] = (gfloat)position[0];
		where[1] = (gfloat)position[1];
		where[2] = (gfloat)position[2];
		piece->storage = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, storage_load_id(piece->id), where);
		lf_container_set_name(piece->storage, kind);
	}
	g_ptr_array_add(self->furniture, piece);
	what = g_strdup_printf("A %s for %s", kind, p->name);
	lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, property, what, -price);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "furnished", piece->id, price, p->region, kind);
	draw_piece(self, piece);
	lf_estate_changed(self);
	return piece->id;
}

/* the property the player stands in, or NULL */
static LfProperty *
property_here(LfEstate *self)
{
	if (self->session == NULL)
		return NULL;
	return lf_estate_find_here(self, lf_economy_current_building_key(self->session));
}

guint
lf_estate_place_furniture_here(
	LfEstate     *self,
	const gchar  *kind,
	GError      **error
){
	LfProperty *p;
	LfFurniture probe;
	LfTransform engine;
	gfloat extent;
	guint32 model;
	gboolean storage;
	gint price;
	gdouble where[3];
	gdouble yaw;

	g_return_val_if_fail(LF_IS_ESTATE(self), 0);

	p = property_here(self);
	if (p == NULL) {
		refuse(error, "Furniture is placed inside a property of yours.");
		return 0;
	}
	/* ahead on the floor, turned to face the player, clear of the player's own
	 * space: 0.8 m plus half the piece's width (1.5 m when its model is unknown) */
	extent = 0.7f;
	if (kind != NULL && catalog(kind, &price, &model, &storage)) {
		memset(&probe, 0, sizeof(probe));
		probe.model = model;
		if (piece_engine(self, &probe, NULL, &engine, &extent))
			extent = MIN(extent, 3.0f);
	}
	carry_spot(self, 0.8 + (gdouble)extent, where, &yaw);
	return lf_estate_place_furniture(self, p->id, kind, where, yaw, error);
}

LfFurniture *
lf_estate_get_furniture_piece(
	LfEstate *self,
	guint     id
){
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->id == id)
			return f;
	}
	return NULL;
}

/* gaps (G10): a piece whose move ends on the player's space is pushed out
 * along the line from the player to it (the view direction when it sits on
 * their very feet), to the piece's half width plus the player's radius, so
 * the solid body never appears around the player and traps them.  A piece
 * more than a body's height above or below the feet is left. */
static void
clear_of_player(
	LfEstate    *self,
	LfFurniture *f
){
	LfTransform engine;
	gfloat extent;
	gfloat feet[3];
	gdouble dx;
	gdouble dz;
	gdouble length;
	gdouble need;

	if (self->session == NULL || !piece_engine(self, f, NULL, &engine, &extent))
		return;
	lf_session_get_player_position(self->session, feet);
	if (fabs(f->position[1] - (gdouble)feet[1]) > 1.8)
		return;
	need = (gdouble)extent + 0.45;
	dx = f->position[0] - (gdouble)feet[0];
	dz = f->position[2] - (gdouble)feet[2];
	length = sqrt(dx * dx + dz * dz);
	if (length >= need)
		return;
	if (length < 1e-3) {
		gfloat eye[3];
		gfloat dir[3];

		if (!lf_session_get_player_ray(self->session, eye, dir))
			return;
		dx = (gdouble)dir[0];
		dz = (gdouble)dir[2];
		length = sqrt(dx * dx + dz * dz);
		if (length < 1e-4) {
			dx = 0.0;
			dz = -1.0;
			length = 1.0;
		}
	}
	f->position[0] = (gdouble)feet[0] + dx / length * (need + 0.05);
	f->position[2] = (gdouble)feet[2] + dz / length * (need + 0.05);
	if (f->storage != NULL) {
		gfloat where[3];

		where[0] = (gfloat)f->position[0];
		where[1] = (gfloat)f->position[1];
		where[2] = (gfloat)f->position[2];
		lf_container_set_position(f->storage, where);
	}
}

gboolean
lf_estate_move_furniture(
	LfEstate      *self,
	guint          id,
	const gdouble *position,
	gdouble        yaw
){
	LfFurniture *f;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	f = lf_estate_get_furniture_piece(self, id);
	if (f == NULL)
		return FALSE;
	memcpy(f->position, position, sizeof(f->position));
	f->yaw = yaw;
	if (self->held != id)
		clear_of_player(self, f);
	/* a chest's items stay with it: its container moves too */
	if (f->storage != NULL) {
		gfloat where[3];

		where[0] = (gfloat)position[0];
		where[1] = (gfloat)position[1];
		where[2] = (gfloat)position[2];
		lf_container_set_position(f->storage, where);
	}
	/* the drawn model and its solid body move in place */
	reposition_piece(self, f);
	lf_estate_changed(self);
	return TRUE;
}

/* the carry spot: @distance metres ahead of the player on the floor, @yaw turned to face the player */
static void
carry_spot(
	LfEstate *self,
	gdouble   distance,
	gdouble  *where,
	gdouble  *yaw
){
	gfloat feet[3];
	gfloat eye[3];
	gfloat dir[3];
	gdouble length;

	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_ray(self->session, eye, dir);
	length = sqrt((gdouble)dir[0] * dir[0] + (gdouble)dir[2] * dir[2]);
	if (length < 1e-4) {
		dir[0] = 0.0f;
		dir[2] = -1.0f;
		length = 1.0;
	}
	where[0] = feet[0] + distance * dir[0] / length;
	where[1] = feet[1];
	where[2] = feet[2] + distance * dir[2] / length;
	*yaw = fmod(atan2(-(gdouble)dir[0], -(gdouble)dir[2]) * 180.0 / G_PI + 180.0, 360.0);
}

guint
lf_estate_get_held_furniture(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	return self->held;
}

/* the piece of the property here the player aims at: nearest to the view ray within reach; NULL for none */
static LfFurniture *
aimed_piece(
	LfEstate   *self,
	LfProperty *here
){
	LfFurniture *best;
	gdouble best_distance;
	gfloat eye[3];
	gfloat dir[3];
	guint i;

	best = NULL;
	best_distance = 1e9;
	if (!lf_session_get_player_ray(self->session, eye, dir))
		return NULL;
	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;
		LfTransform engine;
		gfloat extent;
		gdouble v[3];
		gdouble along;
		gdouble miss;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->property != here->id || !piece_engine(self, f, NULL, &engine, &extent))
			continue;
		/* the vector from the eye to the piece's middle (half a metre up) */
		v[0] = f->position[0] - (gdouble)eye[0];
		v[1] = f->position[1] + 0.5 - (gdouble)eye[1];
		v[2] = f->position[2] - (gdouble)eye[2];
		along = v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2];
		if (along < 0.0 || along > LF_ESTATE_CARRY_REACH)
			continue;
		miss = sqrt(MAX(0.0, v[0] * v[0] + v[1] * v[1] + v[2] * v[2] - along * along));
		/* the ray may pass a little over a low piece: the reach is its half width and a generous margin */
		if (miss <= MAX(1.2, (gdouble)extent + 0.8) && miss < best_distance) {
			best = f;
			best_distance = miss;
		}
	}
	return best;
}

gboolean
lf_estate_carry_furniture(
	LfEstate  *self,
	GError   **error
){
	LfFurniture *piece;
	LfProperty *here;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	/* --- set down what is carried: solid again where it stands --- */
	if (self->held != 0) {
		guint held;

		held = self->held;
		self->held = 0;
		piece = lf_estate_get_furniture_piece(self, held);
		if (piece != NULL) {
			clear_of_player(self, piece);
			reposition_piece(self, piece);
		}
		lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "furniture-set-down", held, 0, 0, piece != NULL ? piece->kind : "");
		lf_estate_changed(self);
		return TRUE;
	}

	/* --- pick up what the player aims at, inside a property of theirs --- */
	here = property_here(self);
	if (here == NULL || here->state == LF_PROPERTY_STATE_LET) {
		refuse(error, "Furniture is moved inside a property of yours.");
		return FALSE;
	}
	piece = aimed_piece(self, here);
	if (piece == NULL) {
		refuse(error, "There is nothing to pick up there.");
		return FALSE;
	}
	self->held = piece->id;
	/* a carried piece is not solid: the player walks with it */
	for (i = 0; i < self->drawn->len; i++) {
		Drawn *d;

		d = &g_array_index(self->drawn, Drawn, i);
		if (d->furniture == piece->id)
			detach_collision(self, d);
	}
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "furniture-picked-up", piece->id, 0, here->region, piece->kind);
	return TRUE;
}

/* a carried piece follows the player: ahead of them, facing them; set down where it hangs when they leave */
static void
carry_update(LfEstate *self)
{
	LfFurniture *piece;
	LfProperty *here;
	LfTransform engine;
	gfloat extent;
	gdouble where[3];
	gdouble yaw;

	if (self->held == 0 || self->session == NULL)
		return;
	piece = lf_estate_get_furniture_piece(self, self->held);
	here = property_here(self);
	if (piece == NULL || here == NULL || here->id != piece->property) {
		/* the player left the property, or the piece is gone: it stays where it was last put */
		self->held = 0;
		if (piece != NULL)
			lf_estate_changed(self);
		return;
	}
	if (!piece_engine(self, piece, NULL, &engine, &extent))
		extent = 0.5f;
	carry_spot(self, 0.8 + (gdouble)extent, where, &yaw);
	memcpy(piece->position, where, sizeof(piece->position));
	piece->yaw = yaw;
	reposition_piece(self, piece);
}

gboolean
lf_estate_remove_furniture(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	g_autofree gchar *what = NULL;
	LfFurniture *f;
	LfProperty *p;
	gint refund;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	f = lf_estate_get_furniture_piece(self, id);
	if (f == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no piece %u.", id);
		return FALSE;
	}
	if (f->storage != NULL && lf_item_collection_get_count(lf_container_get_items(f->storage)) > 0)
		return refuse(error, "Empty it first.");
	p = lf_estate_get_property(self, f->property);
	refund = (gint)((gint64)lf_estate_get_furniture_price(f->kind) *
	                lf_estate_market_table_int("furniture-refund", 500) / 1000);
	if (p != NULL && refund > 0 && lf_estate_deposit(self, p->region, refund)) {
		what = g_strdup_printf("The %s taken away", f->kind);
		lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, f->property, what, refund);
	}
	forget_drawn(self, id);
	for (i = 0; i < self->furniture->len; i++)
		if (g_ptr_array_index(self->furniture, i) == (gpointer)f) {
			g_ptr_array_remove_index(self->furniture, i);
			break;
		}
	lf_estate_changed(self);
	return TRUE;
}

GPtrArray *
lf_estate_get_furniture(
	LfEstate *self,
	guint     property
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	out = g_ptr_array_new();
	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (property == 0 || f->property == property)
			g_ptr_array_add(out, f);
	}
	return out;
}

gboolean
lf_estate_open_storage(
	LfEstate  *self,
	guint      id,
	GError   **error
){
	LfFurniture *f;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);

	f = NULL;
	if (id != 0) {
		f = lf_estate_get_furniture_piece(self, id);
	} else {
		LfProperty *p;

		p = property_here(self);
		for (i = 0; p != NULL && i < self->furniture->len && f == NULL; i++) {
			LfFurniture *piece;

			piece = (LfFurniture *)g_ptr_array_index(self->furniture, i);
			if (piece->property == p->id && piece->storage != NULL)
				f = piece;
		}
	}
	if (f == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no chest of yours here.");
		return FALSE;
	}
	if (f->storage == NULL)
		return refuse(error, "That piece holds nothing.");
	if (self->session == NULL)
		return refuse(error, "There is no one to open it.");
	lf_session_open_container(self->session, f->storage);
	return TRUE;
}

/* --- drawing placed pieces --- */

static LfScene *
current_scene(LfEstate *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	return world != NULL ? lf_world_get_scene(world) : NULL;
}

/* the load id of a piece's collision object (the estate's tag, the piece id) */
static guint64
collision_load_id(guint id)
{
	return G_GUINT64_CONSTANT(0x4543000000000000) | (guint64)id;
}

/* takes a drawn piece's collision out of the active space's collision world */
static void
detach_collision(
	LfEstate *self,
	Drawn    *d
){
	LfWorld *world;

	if (d->object == NULL)
		return;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL && lf_world_get_collision(world) != NULL)
		(void)lf_collision_world_remove_object(lf_world_get_collision(world), d->object);
	g_clear_object(&d->object);
}

/*
 * attach_collision:
 * Gives a drawn piece its solid body: a scene object with the model's own
 * collision triangles at the piece's placement, added to the collision
 * world of the space the player is in, so the player and the foes cannot
 * walk through it.  Not added to the scene: activation finds a piece by
 * its position (on_activate), movement by the collision world.
 */
static void
attach_collision(
	LfEstate          *self,
	LfScene           *scene,
	Drawn             *d,
	const LfFurniture *piece,
	const LfTransform *engine
){
	g_autoptr(GError) error = NULL;
	LfSceneObject *object;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || lf_world_get_collision(world) == NULL || d->object != NULL)
		return;
	object = lf_scene_geometry_new_model_object(scene, LF_SCENE_OBJECT_KIND_CONTAINER, piece->model,
	                                            collision_load_id(piece->id), engine, &error);
	if (object == NULL) {
		g_debug("estate: furniture %u has no collision: %s", piece->id, error != NULL ? error->message : "?");
		return;
	}
	if (!lf_collision_world_add_object(lf_world_get_collision(world), object, &error)) {
		g_debug("estate: furniture %u not solid: %s", piece->id, error != NULL ? error->message : "?");
		g_object_unref(object);
		return;
	}
	d->object = object;
}

static void
forget_drawn(
	LfEstate *self,
	guint     furniture
){
	LfScene *scene;
	guint i;

	scene = current_scene(self);
	for (i = 0; i < self->drawn->len; i++) {
		Drawn *d;

		d = &g_array_index(self->drawn, Drawn, i);
		if (d->furniture != furniture)
			continue;
		if (scene != NULL && (gpointer)scene == self->drawn_scene) {
			detach_collision(self, d);
			if (d->model >= 0 && (guint)d->model < lf_scene_get_model_count(scene))
				lf_scene_set_model_visible(scene, (guint)d->model, FALSE);
		}
		g_array_remove_index(self->drawn, i);
		return;
	}
}

/*
 * piece_engine:
 * The engine placement of a piece, as the interior builder places props:
 * on its lowest point, in Unity space (Z mirrored), turned about Y.  Also
 * the piece's mesh and half its horizontal extent in metres.  FALSE when
 * the model does not load.
 */
static gboolean
piece_engine(
	LfEstate          *self,
	const LfFurniture *piece,
	LfMesh           **mesh_out,
	LfTransform       *engine,
	gfloat            *extent
){
	g_autoptr(GError) error = NULL;
	LfTransform unity;
	LfMesh *mesh;
	gfloat pos[3];
	gfloat rot[3];
	gfloat min[3];
	gfloat max[3];

	if (self->session == NULL || lf_session_get_assets(self->session) == NULL)
		return FALSE;
	mesh = lf_assets_get_mesh(lf_session_get_assets(self->session), piece->model, &error);
	if (mesh == NULL) {
		g_debug("estate: furniture model %u: %s", piece->model, error != NULL ? error->message : "missing");
		return FALSE;
	}
	lf_mesh_get_bounds(lf_mesh_get_original(mesh), min, max);
	pos[0] = (gfloat)piece->position[0];
	pos[1] = (gfloat)piece->position[1] + max[1] * LF_WORLD_SCALE;
	pos[2] = -(gfloat)piece->position[2];
	rot[0] = 0.0f;
	rot[1] = (gfloat)piece->yaw;
	rot[2] = 0.0f;
	lf_transform_unity_trs(pos, rot, NULL, &unity);
	lf_transform_from_unity(&unity, engine);
	if (mesh_out != NULL)
		*mesh_out = mesh;
	if (extent != NULL)
		*extent = 0.5f * MAX(max[0] - min[0], max[2] - min[2]) * LF_WORLD_SCALE;
	return TRUE;
}

/* draws @piece when the player stands in its property */
static void
draw_piece(
	LfEstate    *self,
	LfFurniture *piece
){
	g_autoptr(GError) error = NULL;
	LfTransform engine;
	LfProperty *here;
	LfScene *scene;
	LfMesh *mesh;
	Drawn d;

	here = property_here(self);
	scene = current_scene(self);
	if (here == NULL || here->id != piece->property || scene == NULL)
		return;
	if ((gpointer)scene != self->drawn_scene) {
		g_array_set_size(self->drawn, 0);
		self->drawn_scene = scene;
	}
	if (!piece_engine(self, piece, &mesh, &engine, NULL))
		return;
	d.furniture = piece->id;
	d.object = NULL;
	d.model = lf_scene_add_model_mesh(scene, mesh, &engine, FALSE, &error);
	if (d.model < 0) {
		g_debug("estate: furniture %u not drawn: %s", piece->id, error != NULL ? error->message : "?");
		return;
	}
	/* a carried piece is not solid until it is set down */
	if (piece->id != self->held)
		attach_collision(self, scene, &d, piece, &engine);
	g_array_append_val(self->drawn, d);
}

/*
 * reposition_piece:
 * A piece that is already drawn moves where its record says: the model's
 * transform changes in place (nothing is added to the scene) and its
 * solid body follows; a piece not drawn yet is drawn.
 */
static void
reposition_piece(
	LfEstate    *self,
	LfFurniture *piece
){
	LfTransform engine;
	LfScene *scene;
	LfMesh *mesh;
	guint i;

	scene = current_scene(self);
	if (scene == NULL || (gpointer)scene != self->drawn_scene) {
		draw_piece(self, piece);
		return;
	}
	for (i = 0; i < self->drawn->len; i++) {
		Drawn *d;
		LfWorld *world;

		d = &g_array_index(self->drawn, Drawn, i);
		if (d->furniture != piece->id)
			continue;
		if (!piece_engine(self, piece, &mesh, &engine, NULL))
			return;
		lf_scene_set_model_transform(scene, (guint)d->model, &engine);
		world = lf_session_get_world(self->session);
		if (d->object != NULL && piece->id != self->held) {
			lf_scene_object_set_transform(d->object, &engine);
			if (world != NULL && lf_world_get_collision(world) != NULL)
				lf_collision_world_update_object(lf_world_get_collision(world), d->object);
		} else if (d->object == NULL && piece->id != self->held) {
			attach_collision(self, scene, d, piece, &engine);
		}
		return;
	}
	draw_piece(self, piece);
}

guint
lf_estate_get_drawn_count(LfEstate *self)
{
	g_return_val_if_fail(LF_IS_ESTATE(self), 0);
	return (gpointer)current_scene(self) == self->drawn_scene ? self->drawn->len : 0;
}

/*
 * place_staff:
 * The gaps unit (G2): the hires of the business running in @here stand
 * in its building (U13.5 left them numbers only): one static person per
 * hire round the shopkeeper, or where the player came in, on the floor
 * (lf_staff_npc_spot()).  Placed anew at every entering (the people of a
 * space go with it); a person already there is kept.
 */
static void
place_staff(
	LfEstate   *self,
	LfProperty *here
){
	LfNpcManager *npcs;
	LfCollisionWorld *collision;
	LfBusiness *business;
	LfNpc *keeper;
	LfWorld *world;
	gboolean redguard;
	gfloat anchor[3];
	guint i;

	if (self->session == NULL || here->business == 0)
		return;
	business = lf_businesses_get(self->businesses, here->business);
	npcs = lf_session_get_npcs(self->session);
	world = lf_session_get_world(self->session);
	if (business == NULL || npcs == NULL || world == NULL || business->staff->len == 0)
		return;
	collision = lf_world_get_collision(world);
	keeper = lf_npc_manager_find_in_building(npcs, here->building_key, 0);
	if (keeper != NULL)
		lf_npc_get_position(keeper, anchor);
	else
		lf_session_get_player_position(self->session, anchor);
	redguard = here->region >= 0 && lf_maps_file_get_region_race((guint)here->region) == 1;
	for (i = 0; i < business->staff->len; i++) {
		g_autoptr(LfNpc) npc = NULL;
		const LfStaffMember *m;
		guint64 load_id;
		gfloat spot[3];

		m = (const LfStaffMember *)g_ptr_array_index(business->staff, i);
		load_id = LF_STAFF_NPC_LOAD_ID_FLAG | ((guint64)(here->id & 0xffffffu) << 8) | (guint64)(m->id & 0xffu);
		if (lf_npc_manager_find(npcs, load_id) != NULL)
			continue;
		/* a floor round the anchor; without one found, the plain ring */
		if (!lf_staff_npc_spot(collision, anchor, i, spot) && !lf_staff_npc_spot(NULL, anchor, i, spot))
			memcpy(spot, anchor, sizeof(spot));
		npc = lf_staff_npc_new(load_id, m->name, lf_staff_npc_pack_look(m->role, m->name, redguard), spot);
		lf_npc_set_building_key(npc, here->building_key);
		lf_npc_manager_add(npcs, npc);
	}
}

/* every piece of the property entered */
static void
draw_here(LfEstate *self)
{
	LfProperty *here;
	guint i;

	g_array_set_size(self->drawn, 0);
	self->drawn_scene = current_scene(self);
	here = property_here(self);
	if (here == NULL)
		return;
	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->property == here->id)
			draw_piece(self, f);
	}
}

/* =========================================================================
 * Weeks
 * ========================================================================= */

/* a tenant's week: rent, lateness, damage, leaving */
static void
tenant_week(
	LfEstate   *self,
	LfProperty *p,
	guint       week
){
	g_autofree gchar *what = NULL;
	LfRegionCondition conditions;
	gint chance;
	gint lo;
	gint hi;

	conditions = lf_estate_get_conditions(self, p->region, week * LF_ESTATE_DAYS_PER_WEEK / LF_ESTATE_DAYS_PER_MONTH);
	chance = 100 - p->reliability;
	if (conditions & (LF_REGION_CONDITION_FAMINE | LF_REGION_CONDITION_PLAGUE))
		chance += lf_estate_market_table_int("tenant-hardship", 15);

	/* --- the rent --- */
	if (lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT_LATE, 0, 99) < chance) {
		p->arrears += p->rent;
		p->late_weeks++;
		what = g_strdup_printf("%s is late with the rent of %s.", p->tenant, p->name);
		lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "tenant-late", p->id, p->rent, p->region, what);
		lf_estate_message(self, what);
		if (p->late_weeks > (guint)lf_estate_market_table_int("tenant-late-max", 3)) {
			tenant_leaves(self, p, "evicted");
			return;
		}
	} else {
		gint paid;

		paid = p->rent + p->arrears;
		if (lf_estate_deposit(self, p->region, paid)) {
			what = g_strdup_printf("Rent from %s", p->tenant);
			lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, p->id, what, paid);
			lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "tenant-paid", p->id, paid, p->region, p->tenant);
		}
		p->arrears = 0;
		p->late_weeks = 0;
	}

	/* --- damage --- */
	if (lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT_HURT, 0, 99) <
	    lf_estate_market_table_int("tenant-damage-chance", 6)) {
		g_autofree gchar *text = NULL;
		gint damage;

		lf_estate_market_table_range("tenant-damage", &lo, &hi, 5, 20);
		damage = lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT_HURT + 1, lo, hi);
		p->condition = MAX(0, p->condition - damage);
		text = g_strdup_printf("%s damaged %s.", p->tenant, p->name);
		lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "tenant-damage", p->id, damage, p->region, text);
	}

	/* --- leaving --- */
	if (lf_estate_market_roll(self->seed, p->id, week, ROLL_TENANT_GONE, 0, 99) <
	    lf_estate_market_table_int("tenant-leave-chance", 3))
		tenant_leaves(self, p, "tenant-left");
}

/* the week's upkeep or rent of @p; FALSE when the property was lost */
static gboolean
upkeep_week(
	LfEstate   *self,
	LfProperty *p
){
	g_autofree gchar *what = NULL;
	gint cost;

	/* a business pays its building's upkeep in its own week */
	if (p->state == LF_PROPERTY_STATE_BUSINESS)
		return TRUE;
	cost = lf_estate_get_upkeep(self, p);
	/* the account pays (the player is not at hand), then what was owed */
	if (lf_estate_pay(self, p->region, cost + p->owed, FALSE, NULL)) {
		what = g_strdup_printf(p->state == LF_PROPERTY_STATE_RENTED ? "Rent of %s" : "Upkeep of %s", p->name);
		lf_estate_book(self, LF_LEDGER_ACCOUNT_ESTATE, p->id, what, -(cost + p->owed));
		p->owed = 0;
		p->owed_weeks = 0;
		return TRUE;
	}
	p->owed += cost;
	p->owed_weeks++;
	what = g_strdup_printf("%d gold is owed on %s.", p->owed, p->name);
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "upkeep-owed", p->id, p->owed, p->region, what);
	lf_estate_message(self, what);
	if (p->owed_weeks < (guint)lf_estate_market_table_int("repossess-weeks", 4))
		return TRUE;

	/* the bank takes it (a rental ends) */
	g_free(what);
	what = g_strdup_printf(p->state == LF_PROPERTY_STATE_RENTED ? "The rental of %s ended for want of rent."
	                                                           : "The bank took %s for what was owed.", p->name);
	if (p->business != 0) {
		LfBusiness *b;

		b = lf_businesses_get(self->businesses, p->business);
		if (b != NULL)
			b->till = 0;
		lf_businesses_close(self->businesses, p->business, NULL);
	}
	lf_estate_emit(self, LF_HOOK_ESTATE_EVENT, "repossessed", p->id, p->owed, p->region, what);
	lf_estate_message(self, what);
	/* the chests' items are lost with it */
	remove_property(self, p->id);
	return FALSE;
}

/* one week of every property */
static void
run_week(
	LfEstate *self,
	guint     week
){
	g_autoptr(GPtrArray) ids = NULL;
	guint i;

	/* by id: a property may go while the week runs */
	ids = g_ptr_array_new();
	for (i = 0; i < self->properties->len; i++)
		g_ptr_array_add(ids, GUINT_TO_POINTER(((LfProperty *)g_ptr_array_index(self->properties, i))->id));
	for (i = 0; i < ids->len; i++) {
		LfProperty *p;

		p = lf_estate_get_property(self, GPOINTER_TO_UINT(g_ptr_array_index(ids, i)));
		if (p == NULL || !upkeep_week(self, p))
			continue;
		if (p->state == LF_PROPERTY_STATE_LET)
			tenant_week(self, p, week);
	}
}

void
lf_estate_advance_to(
	LfEstate *self,
	guint32   now
){
	gboolean estate;
	gboolean business;
	gboolean invest;
	guint day;
	guint d;

	g_return_if_fail(LF_IS_ESTATE(self));

	day = now / LF_ESTATE_MINUTES_PER_DAY;
	if (self->session == NULL)
		self->clock = now;
	if (!self->started) {
		self->started = TRUE;
		self->last_day = day;
		return;
	}
	if (day <= self->last_day)
		return;
	estate = lf_estate_is_enabled(self);
	business = lf_businesses_is_enabled(self->businesses);
	invest = lf_investments_is_enabled(self->investments);
	/* at most a year is caught up (a long journey or a rest) */
	if (day - self->last_day > MAX_CATCH_UP_DAYS)
		self->last_day = day - MAX_CATCH_UP_DAYS;
	for (d = self->last_day + 1; d <= day; d++) {
		self->step_minute = d * LF_ESTATE_MINUTES_PER_DAY;
		if (d % LF_ESTATE_DAYS_PER_WEEK == 0) {
			if (estate)
				run_week(self, d / LF_ESTATE_DAYS_PER_WEEK);
			if (business)
				lf_businesses_run_week(self->businesses, d / LF_ESTATE_DAYS_PER_WEEK);
			if (invest)
				lf_investments_run_week(self->investments, d / LF_ESTATE_DAYS_PER_WEEK);
		}
		if (d % LF_ESTATE_DAYS_PER_MONTH == 0 && invest)
			lf_investments_run_month(self->investments, d / LF_ESTATE_DAYS_PER_MONTH);
	}
	self->step_minute = 0;
	self->last_day = day;
	lf_estate_changed(self);
}

void
lf_estate_reset(LfEstate *self)
{
	g_return_if_fail(LF_IS_ESTATE(self));

	g_ptr_array_set_size(self->properties, 0);
	g_ptr_array_set_size(self->furniture, 0);
	g_array_set_size(self->overrides, 0);
	g_array_set_size(self->drawn, 0);
	self->next_property = 1;
	self->next_furniture = 1;
	self->started = FALSE;
	self->last_day = 0;
	self->clock = 0;
	lf_ledger_clear(self->ledger);
	lf_businesses_reset(self->businesses);
	lf_investments_reset(self->investments);
	lf_estate_changed(self);
}

/* =========================================================================
 * State
 * ========================================================================= */

GVariant *
lf_estate_save_state(LfEstate *self)
{
	g_autoptr(GVariant) ledger = NULL;
	GVariantBuilder state;
	GVariantBuilder props;
	GVariantBuilder pieces;
	GVariantBuilder overrides;
	guint i;

	g_return_val_if_fail(LF_IS_ESTATE(self), NULL);

	g_variant_builder_init(&props, G_VARIANT_TYPE("a" PROPERTY_TYPE));
	for (i = 0; i < self->properties->len; i++) {
		LfProperty *p;

		p = (LfProperty *)g_ptr_array_index(self->properties, i);
		g_variant_builder_add(&props, PROPERTY_TYPE, p->id, p->owner, p->region, p->map_x, p->map_y,
		                      p->town != NULL ? p->town : "", (gint32)p->town_type, p->building_key,
		                      (gint32)p->building_type, p->quality, p->name != NULL ? p->name : "",
		                      (gint32)p->state, p->paid, p->acquired, p->condition, p->rent,
		                      p->tenant != NULL ? p->tenant : "", p->reliability, p->arrears, p->late_weeks,
		                      p->owed, p->owed_weeks, p->business);
	}
	g_variant_builder_init(&pieces, G_VARIANT_TYPE("a" FURNITURE_TYPE));
	for (i = 0; i < self->furniture->len; i++) {
		g_autoptr(GVariant) items = NULL;
		LfFurniture *f;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->storage != NULL)
			items = lf_item_collection_save_state(lf_container_get_items(f->storage));
		else
			items = g_variant_ref_sink(g_variant_new_boolean(FALSE));
		g_variant_builder_add(&pieces, FURNITURE_TYPE, f->id, f->property, f->kind, f->model, f->position[0],
		                      f->position[1], f->position[2], f->yaw, f->storage != NULL, items);
	}
	g_variant_builder_init(&overrides, G_VARIANT_TYPE("a" OVERRIDE_TYPE));
	for (i = 0; i < self->overrides->len; i++) {
		Override *o;

		o = &g_array_index(self->overrides, Override, i);
		g_variant_builder_add(&overrides, OVERRIDE_TYPE, o->region, o->month, o->conditions);
	}
	ledger = lf_ledger_save_state(self->ledger);

	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "version", g_variant_new_uint32(ESTATE_STATE_VERSION));
	g_variant_builder_add(&state, "{sv}", "next-property", g_variant_new_uint32(self->next_property));
	g_variant_builder_add(&state, "{sv}", "next-furniture", g_variant_new_uint32(self->next_furniture));
	g_variant_builder_add(&state, "{sv}", "started", g_variant_new_boolean(self->started));
	g_variant_builder_add(&state, "{sv}", "day", g_variant_new_uint32(self->last_day));
	g_variant_builder_add(&state, "{sv}", "properties", g_variant_builder_end(&props));
	g_variant_builder_add(&state, "{sv}", "furniture", g_variant_builder_end(&pieces));
	g_variant_builder_add(&state, "{sv}", "conditions", g_variant_builder_end(&overrides));
	g_variant_builder_add(&state, "{sv}", "ledger", ledger);
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

/* the item templates of the session, or NULL */
static LfItemTemplateTable *
templates_of(LfEstate *self)
{
	return self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
}

gboolean
lf_estate_restore_state(
	LfEstate  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) props = NULL;
	g_autoptr(GVariant) pieces = NULL;
	g_autoptr(GVariant) overrides = NULL;
	g_autoptr(GVariant) ledger_state = NULL;
	g_autoptr(GPtrArray) new_props = NULL;
	g_autoptr(GPtrArray) new_pieces = NULL;
	g_autoptr(GArray) new_overrides = NULL;
	g_autoptr(LfLedger) ledger = NULL;
	GVariantIter iter;
	GVariant *child;
	guint next_property;
	guint next_furniture;
	gboolean started;
	guint day;
	guint version;

	g_return_val_if_fail(LF_IS_ESTATE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "estate: not an a{sv}");
		return FALSE;
	}
	if (g_variant_lookup(state, "version", "u", &version) && version > ESTATE_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "estate: layout %u is newer than %u", version,
		            ESTATE_STATE_VERSION);
		return FALSE;
	}
	props = g_variant_lookup_value(state, "properties", G_VARIANT_TYPE("a" PROPERTY_TYPE));
	pieces = g_variant_lookup_value(state, "furniture", G_VARIANT_TYPE("a" FURNITURE_TYPE));
	overrides = g_variant_lookup_value(state, "conditions", G_VARIANT_TYPE("a" OVERRIDE_TYPE));
	ledger_state = g_variant_lookup_value(state, "ledger", G_VARIANT_TYPE_VARDICT);
	if (props == NULL || pieces == NULL || overrides == NULL || ledger_state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "estate: \"properties\", \"furniture\", \"conditions\" or \"ledger\" is missing");
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-property", "u", &next_property))
		next_property = 1;
	if (!g_variant_lookup(state, "next-furniture", "u", &next_furniture))
		next_furniture = 1;
	if (!g_variant_lookup(state, "started", "b", &started))
		started = FALSE;
	if (!g_variant_lookup(state, "day", "u", &day))
		day = 0;
	ledger = lf_ledger_new();
	if (!lf_ledger_restore_state(ledger, ledger_state, error))
		return FALSE;

	/* --- properties --- */
	new_props = g_ptr_array_new_with_free_func((GDestroyNotify)lf_property_unref);
	g_variant_iter_init(&iter, props);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned_child = child;
		LfProperty *p;
		const gchar *owner;
		const gchar *town;
		const gchar *name;
		const gchar *tenant;
		gint32 town_type;
		gint32 building_type;
		gint32 st;

		p = property_new();
		g_variant_get(owned_child, "(u&siii&siiii&siiuiis" "iiuiuu)", &p->id, &owner, &p->region, &p->map_x,
		              &p->map_y, &town, &town_type, &p->building_key, &building_type, &p->quality, &name, &st,
		              &p->paid, &p->acquired, &p->condition, &p->rent, NULL, &p->reliability, &p->arrears,
		              &p->late_weeks, &p->owed, &p->owed_weeks, &p->business);
		g_variant_get_child(owned_child, 16, "&s", &tenant);
		p->owner = g_strdup(owner);
		p->town = g_strdup(town);
		p->name = g_strdup(name);
		p->tenant = tenant[0] != '\0' ? g_strdup(tenant) : NULL;
		p->town_type = (LfLocationType)town_type;
		p->building_type = (LfBuildingType)building_type;
		p->state = (LfPropertyState)st;
		g_ptr_array_add(new_props, p);
		if (p->id == 0 || st < LF_PROPERTY_STATE_VACANT || st > LF_PROPERTY_STATE_RENTED ||
		    p->region < 0 || p->region >= LF_REGION_COUNT || p->condition < 0 || p->condition > 100) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "estate: property %u is not valid", p->id);
			return FALSE;
		}
		next_property = MAX(next_property, p->id + 1);
	}

	/* --- furniture --- */
	new_pieces = g_ptr_array_new_with_free_func((GDestroyNotify)lf_furniture_unref);
	g_variant_iter_init(&iter, pieces);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned_child = child;
		g_autoptr(GVariant) items = NULL;
		LfFurniture *f;
		const gchar *kind;
		gboolean has_storage;

		f = furniture_new();
		g_variant_get(owned_child, "(uu&sudddd" "bv)", &f->id, &f->property, &kind, &f->model, &f->position[0],
		              &f->position[1], &f->position[2], &f->yaw, &has_storage, &items);
		f->kind = g_strdup(kind);
		g_ptr_array_add(new_pieces, f);
		if (f->id == 0 || f->property == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "estate: furniture %u is not valid", f->id);
			return FALSE;
		}
		if (has_storage) {
			gfloat where[3];

			where[0] = (gfloat)f->position[0];
			where[1] = (gfloat)f->position[1];
			where[2] = (gfloat)f->position[2];
			f->storage = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, storage_load_id(f->id), where);
			lf_container_set_name(f->storage, f->kind);
			/* the items need the templates; without them the chest is empty */
			if (templates_of(self) != NULL &&
			    !lf_item_collection_restore_state(lf_container_get_items(f->storage), templates_of(self), items,
			                                      error))
				return FALSE;
		}
		next_furniture = MAX(next_furniture, f->id + 1);
	}

	/* --- overrides --- */
	new_overrides = g_array_new(FALSE, FALSE, sizeof(Override));
	g_variant_iter_init(&iter, overrides);
	{
		Override o;

		while (g_variant_iter_next(&iter, OVERRIDE_TYPE, &o.region, &o.month, &o.conditions))
			if (o.region >= 0 && o.region < LF_REGION_COUNT)
				g_array_append_val(new_overrides, o);
	}

	g_ptr_array_unref(self->properties);
	self->properties = g_steal_pointer(&new_props);
	g_ptr_array_unref(self->furniture);
	self->furniture = g_steal_pointer(&new_pieces);
	g_array_unref(self->overrides);
	self->overrides = g_steal_pointer(&new_overrides);
	g_object_unref(self->ledger);
	self->ledger = g_steal_pointer(&ledger);
	self->next_property = next_property;
	self->next_furniture = next_furniture;
	self->started = started;
	self->last_day = day;
	g_array_set_size(self->drawn, 0);
	lf_estate_changed(self);
	return TRUE;
}

/* =========================================================================
 * Attached to a session
 * ========================================================================= */

static GVariant *
estate_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_estate_save_state(LF_ESTATE(user_data));
}

static gboolean
estate_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the holdings, never the character */
	if (!lf_estate_restore_state(LF_ESTATE(user_data), state, &local))
		g_message("estate: save section skipped: %s", local->message);
	LF_ESTATE(user_data)->section_seen = TRUE;
	draw_here(LF_ESTATE(user_data));
	return TRUE;
}

static GVariant *
businesses_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_businesses_save_state(LF_ESTATE(user_data)->businesses);
}

static gboolean
businesses_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	if (!lf_businesses_restore_state(LF_ESTATE(user_data)->businesses, state, &local))
		g_message("estate: businesses section skipped: %s", local->message);
	return TRUE;
}

static GVariant *
investments_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_investments_save_state(LF_ESTATE(user_data)->investments);
}

static gboolean
investments_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	if (!lf_investments_restore_state(LF_ESTATE(user_data)->investments, state, &local))
		g_message("estate: investments section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_estate_reset(LF_ESTATE(user_data));
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEstate *self;

	(void)event;
	self = LF_ESTATE(user_data);
	/* loads run inside one call: no update falls between a load's
	 * sections and its hook */
	self->section_seen = FALSE;
	if (self->session != NULL && lf_session_get_world_time(self->session) != NULL)
		lf_estate_advance_to(self, lf_economy_now(self->session));
	carry_update(self);
	return FALSE;
}

/* a save without the section (every save before M13) has no holdings */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEstate *self;

	(void)event;
	self = LF_ESTATE(user_data);
	if (!self->section_seen)
		lf_estate_reset(self);
	self->section_seen = FALSE;
	return FALSE;
}

/*
 * on_activate:
 * Activating a chest, wardrobe or cupboard of the property the player
 * stands in opens its items (the solid body lets the ray hit it): the
 * piece nearest the hit point within its reach.  Other activations, and
 * any while a piece is carried, go on as usual.
 */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEstate *self;
	LfProperty *here;
	LfFurniture *best;
	gdouble best_distance;
	gdouble x;
	gdouble z;
	gdouble y;
	guint i;

	self = LF_ESTATE(user_data);
	if (self->held != 0 || !lf_hook_event_get_boolean(event, "hit", FALSE) ||
	    g_strcmp0(lf_hook_event_get_string(event, "mode"), "grab") != 0)
		return FALSE;
	here = property_here(self);
	if (here == NULL)
		return FALSE;
	x = lf_hook_event_get_double(event, "x", 0.0);
	y = lf_hook_event_get_double(event, "y", 0.0);
	z = lf_hook_event_get_double(event, "z", 0.0);
	best = NULL;
	best_distance = 1e9;
	for (i = 0; i < self->furniture->len; i++) {
		LfFurniture *f;
		LfTransform engine;
		gfloat extent;
		gdouble d;

		f = (LfFurniture *)g_ptr_array_index(self->furniture, i);
		if (f->property != here->id || f->storage == NULL || !piece_engine(self, f, NULL, &engine, &extent))
			continue;
		d = sqrt((x - f->position[0]) * (x - f->position[0]) + (z - f->position[2]) * (z - f->position[2]));
		if (d <= (gdouble)extent + 0.35 && y >= f->position[1] - 0.3 && y <= f->position[1] + 2.5 && d < best_distance) {
			best = f;
			best_distance = d;
		}
	}
	return best != NULL && lf_estate_open_storage(self, best->id, NULL);
}

static gboolean
on_interior_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	draw_here(LF_ESTATE(user_data));
	return FALSE;
}

/* G2: after the space's own people are placed (space-changed comes after
 * the world's space-changed signal the people follow), the hires */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEstate *self;
	LfProperty *here;

	(void)event;
	self = LF_ESTATE(user_data);
	here = property_here(self);
	if (here != NULL)
		place_staff(self, here);
	return FALSE;
}

LfEstate *
lf_estate_attach(LfSession *session)
{
	LfEstate *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_estate_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_estate_new((guint64)lf_session_get_seed(session) ^ ESTATE_RANDOM_STREAM);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ESTATE_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", LF_ESTATE_HOOK_OWNER, (gpointer)self);
		self->hook_ids[0] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game,
		                                             self, NULL, 0);
		self->hook_ids[1] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner,
		                                             on_post_update, self, NULL, 0);
		self->hook_ids[2] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_INTERIOR_ENTER, self->owner,
		                                             on_interior_enter, self, NULL, 0);
		self->hook_ids[3] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner, on_load, self,
		                                             NULL, 0);
		/* before the activation's own handling (the hit may be a wall behind the piece) */
		self->hook_ids[4] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_activate,
		                                             self, NULL, 50);
		self->hook_ids[5] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, self->owner,
		                                             on_space_changed, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL) {
		lf_save_game_register_section(save, LF_ESTATE_SAVE_SECTION, LF_SAVE_VERSION_ESTATE, estate_save,
		                              estate_load, g_object_ref(self), g_object_unref);
		lf_save_game_register_section(save, LF_BUSINESSES_SAVE_SECTION, LF_SAVE_VERSION_BUSINESSES,
		                              businesses_save, businesses_load, g_object_ref(self), g_object_unref);
		lf_save_game_register_section(save, LF_INVESTMENTS_SAVE_SECTION, LF_SAVE_VERSION_INVESTMENTS,
		                              investments_save, investments_load, g_object_ref(self), g_object_unref);
	}
	return self;
}

LfEstate *
lf_estate_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfEstate *)g_object_get_data(G_OBJECT(session), ESTATE_DATA_KEY);
}
