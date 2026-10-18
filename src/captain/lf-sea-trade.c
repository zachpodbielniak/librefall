/*
 * lf-sea-trade.c - trade goods and the harbours' markets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Trade goods").  Our own
 * numbers: no table of Daggerfall's is involved (Daggerfall has no trade
 * goods).  See lf-sea-trade.h for the model.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the pressure's price factor per unit, and its bounds */
#define PRESSURE_STEP   (0.03)
#define PRESSURE_LOW    (0.6)
#define PRESSURE_HIGH   (1.6)
/* the share of the pressure kept from one day to the next */
#define PRESSURE_KEEP   (0.8)
/* the drift's amplitude and its shortest period (days) */
#define DRIFT_AMPLITUDE (0.18)
#define DRIFT_PERIOD    (23.0)
/* buying costs, selling earns, a tenth off the market price */
#define SPREAD          (0.1)

G_DEFINE_ENUM_TYPE(LfSeaGood, lf_sea_good,
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_FISH, "fish"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_GRAIN, "grain"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_WINE, "wine"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_TIMBER, "timber"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_CLOTH, "cloth"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_SPICES, "spices"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_IRON, "iron"),
	G_DEFINE_ENUM_VALUE(LF_SEA_GOOD_SALT, "salt"))

G_DEFINE_ENUM_TYPE(LfSeaStance, lf_sea_stance,
	G_DEFINE_ENUM_VALUE(LF_SEA_STANCE_PRODUCES, "produces"),
	G_DEFINE_ENUM_VALUE(LF_SEA_STANCE_NEUTRAL, "neutral"),
	G_DEFINE_ENUM_VALUE(LF_SEA_STANCE_DEMANDS, "demands"))

/* name, kilograms a unit, base gold a unit */
static const struct {
	const gchar *name;
	gdouble      mass;
	gint         price;
} goods[LF_SEA_GOOD_COUNT] = {
	{ "salted fish", 50.0, 12 },
	{ "grain", 60.0, 9 },
	{ "wine", 60.0, 30 },
	{ "timber", 90.0, 14 },
	{ "cloth", 30.0, 38 },
	{ "spices", 10.0, 70 },
	{ "iron", 100.0, 24 },
	{ "salt", 50.0, 16 }
};

const gchar *
lf_sea_good_get_name(LfSeaGood good)
{
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, NULL);
	return goods[good].name;
}

gdouble
lf_sea_good_get_mass(LfSeaGood good)
{
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0.0);
	return goods[good].mass;
}

gint
lf_sea_good_get_base_price(LfSeaGood good)
{
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0);
	return goods[good].price;
}

/* ------------------------------------------------------------------ */
/* The market                                                          */
/* ------------------------------------------------------------------ */

typedef struct {
	gdouble pressure;
	guint64 day;        /* the day the pressure was last decayed to */
} Pressure;

struct _LfSeaMarket {
	GObject     parent_instance;

	guint32     seed;
	GHashTable *pressure;   /* "harbour\x1fgood" -> Pressure * */
};

G_DEFINE_FINAL_TYPE(LfSeaMarket, lf_sea_market, G_TYPE_OBJECT)

static void
lf_sea_market_finalize(GObject *object)
{
	LfSeaMarket *self;

	self = LF_SEA_MARKET(object);
	g_clear_pointer(&self->pressure, g_hash_table_unref);
	G_OBJECT_CLASS(lf_sea_market_parent_class)->finalize(object);
}

static void
lf_sea_market_class_init(LfSeaMarketClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_sea_market_finalize;
}

static void
lf_sea_market_init(LfSeaMarket *self)
{
	self->pressure = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfSeaMarket *
lf_sea_market_new(guint32 seed)
{
	LfSeaMarket *self;

	self = (LfSeaMarket *)g_object_new(LF_TYPE_SEA_MARKET, NULL);
	self->seed = seed;
	return self;
}

guint32
lf_sea_market_get_seed(LfSeaMarket *self)
{
	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0u);
	return self->seed;
}

void
lf_sea_market_set_seed(
	LfSeaMarket *self,
	guint32      seed
){
	g_return_if_fail(LF_IS_SEA_MARKET(self));
	self->seed = seed;
}

/* FNV-1a over the seed, the harbour id and a salt: the market's dice */
static guint32
hash_of(
	guint32      seed,
	const gchar *harbour,
	guint32      salt
){
	guint32 h;
	const guchar *p;
	guint i;

	h = 2166136261u;
	for (i = 0; i < 4; i++) {
		h ^= (seed >> (i * 8)) & 0xffu;
		h *= 16777619u;
	}
	for (p = (const guchar *)(harbour != NULL ? harbour : ""); *p != '\0'; p++) {
		h ^= *p;
		h *= 16777619u;
	}
	for (i = 0; i < 4; i++) {
		h ^= (salt >> (i * 8)) & 0xffu;
		h *= 16777619u;
	}
	/* a final avalanche so near ids part ways */
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

LfSeaStance
lf_sea_market_get_stance(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good
){
	guint32 h;
	guint makes;
	guint wants;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), LF_SEA_STANCE_NEUTRAL);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, LF_SEA_STANCE_NEUTRAL);

	/* every harbour makes one good and wants another for sure ... */
	h = hash_of(self->seed, harbour, 0x5eau);
	makes = h % LF_SEA_GOOD_COUNT;
	wants = (makes + 1u + (h >> 8) % (LF_SEA_GOOD_COUNT - 1u)) % LF_SEA_GOOD_COUNT;
	if ((guint)good == makes)
		return LF_SEA_STANCE_PRODUCES;
	if ((guint)good == wants)
		return LF_SEA_STANCE_DEMANDS;
	/* ... and for the rest one chance in four each way */
	h = hash_of(self->seed, harbour, 0x100u + (guint32)good);
	switch (h % 8u) {
	case 0:
	case 1:
		return LF_SEA_STANCE_PRODUCES;
	case 2:
	case 3:
		return LF_SEA_STANCE_DEMANDS;
	default:
		return LF_SEA_STANCE_NEUTRAL;
	}
}

gdouble
lf_sea_market_get_drift(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
){
	guint32 h;
	gdouble period;
	gdouble phase;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 1.0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 1.0);

	h = hash_of(self->seed, harbour, 0x200u + (guint32)good);
	period = DRIFT_PERIOD + (gdouble)(h % 17u);
	phase = (gdouble)((h >> 8) % 1000u) / 1000.0;
	return 1.0 + DRIFT_AMPLITUDE * sin(2.0 * G_PI * ((gdouble)(day % 100000u) / period + phase));
}

static gchar *
pressure_key(
	const gchar *harbour,
	LfSeaGood    good
){
	return g_strdup_printf("%s\x1f%s", harbour != NULL ? harbour : "", lf_enum_to_nick(LF_TYPE_SEA_GOOD, good));
}

/* the pressure decayed from its day to @day (a later day only) */
static gdouble
decayed(
	const Pressure *p,
	guint64         day
){
	guint64 days;

	if (day <= p->day)
		return p->pressure;
	days = MIN(day - p->day, (guint64)400u);
	return p->pressure * pow(PRESSURE_KEEP, (gdouble)days);
}

gdouble
lf_sea_market_get_pressure(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
){
	g_autofree gchar *key = NULL;
	Pressure *p;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0.0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0.0);

	key = pressure_key(harbour, good);
	p = (Pressure *)g_hash_table_lookup(self->pressure, key);
	return p != NULL ? decayed(p, day) : 0.0;
}

/* the market price under a given pressure */
static gdouble
price_under(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day,
	gdouble      pressure
){
	static const gdouble stance_factor[] = { 0.7, 1.0, 1.35 };
	gdouble price;

	price = (gdouble)goods[good].price * stance_factor[lf_sea_market_get_stance(self, harbour, good)] *
	        lf_sea_market_get_drift(self, harbour, good, day);
	return price * CLAMP(1.0 - PRESSURE_STEP * pressure, PRESSURE_LOW, PRESSURE_HIGH);
}

gdouble
lf_sea_market_get_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
){
	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0.0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0.0);

	return price_under(self, harbour, good, day, lf_sea_market_get_pressure(self, harbour, good, day));
}

gint
lf_sea_market_get_buy_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
){
	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0);
	return MAX(1, (gint)floor(lf_sea_market_get_price(self, harbour, good, day) * (1.0 + SPREAD) + 0.5));
}

gint
lf_sea_market_get_sell_price(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	guint64      day
){
	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0);
	return MAX(1, (gint)floor(lf_sea_market_get_price(self, harbour, good, day) * (1.0 - SPREAD) + 0.5));
}

gint
lf_sea_market_quote(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	gint         units,
	guint64      day
){
	gdouble pressure;
	gint total;
	gint i;
	gint n;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), 0);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0);

	/* unit by unit: each one sold adds a glut, each one bought a want */
	pressure = lf_sea_market_get_pressure(self, harbour, good, day);
	n = ABS(units);
	total = 0;
	for (i = 0; i < n; i++) {
		gdouble price;

		price = price_under(self, harbour, good, day, pressure);
		if (units > 0) {
			total += MAX(1, (gint)floor(price * (1.0 - SPREAD) + 0.5));
			pressure += 1.0;
		} else {
			total += MAX(1, (gint)floor(price * (1.0 + SPREAD) + 0.5));
			pressure -= 1.0;
		}
	}
	return total;
}

void
lf_sea_market_record(
	LfSeaMarket *self,
	const gchar *harbour,
	LfSeaGood    good,
	gint         units,
	guint64      day
){
	g_autofree gchar *key = NULL;
	Pressure *p;

	g_return_if_fail(LF_IS_SEA_MARKET(self));
	g_return_if_fail((guint)good < LF_SEA_GOOD_COUNT);

	if (units == 0)
		return;
	key = pressure_key(harbour, good);
	p = (Pressure *)g_hash_table_lookup(self->pressure, key);
	if (p == NULL) {
		p = g_new0(Pressure, 1);
		p->day = day;
		g_hash_table_insert(self->pressure, g_steal_pointer(&key), p);
	}
	p->pressure = decayed(p, day) + (gdouble)units;
	p->day = MAX(p->day, day);
}

void
lf_sea_market_reset(LfSeaMarket *self)
{
	g_return_if_fail(LF_IS_SEA_MARKET(self));
	g_hash_table_remove_all(self->pressure);
}

GVariant *
lf_sea_market_save_state(LfSeaMarket *self)
{
	g_autoptr(GList) keys = NULL;
	GVariantBuilder builder;
	GList *l;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), NULL);

	/* sorted, so the same trades save the same bytes */
	keys = g_list_sort(g_hash_table_get_keys(self->pressure), (GCompareFunc)strcmp);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssdt)"));
	for (l = keys; l != NULL; l = l->next) {
		g_auto(GStrv) parts = NULL;
		Pressure *p;

		p = (Pressure *)g_hash_table_lookup(self->pressure, l->data);
		parts = g_strsplit((const gchar *)l->data, "\x1f", 2);
		if (g_strv_length(parts) != 2 || fabs(p->pressure) < 0.001)
			continue;
		g_variant_builder_add(&builder, "(ssdt)", parts[0], parts[1], p->pressure, p->day);
	}
	return g_variant_builder_end(&builder);
}

gboolean
lf_sea_market_restore_state(
	LfSeaMarket  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GHashTable) pressure = NULL;
	GVariantIter iter;
	const gchar *harbour;
	const gchar *nick;
	gdouble value;
	guint64 day;

	g_return_val_if_fail(LF_IS_SEA_MARKET(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a(ssdt)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "market: the state is not a(ssdt)");
		return FALSE;
	}
	pressure = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "(&s&sdt)", &harbour, &nick, &value, &day)) {
		Pressure *p;
		gint good;

		if (!lf_enum_from_nick(LF_TYPE_SEA_GOOD, nick, &good) || !isfinite(value) || harbour[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "market: bad entry '%s' / '%s'", harbour, nick);
			return FALSE;
		}
		p = g_new0(Pressure, 1);
		p->pressure = CLAMP(value, -1000.0, 1000.0);
		p->day = day;
		g_hash_table_replace(pressure, pressure_key(harbour, (LfSeaGood)good), p);
	}
	g_hash_table_unref(self->pressure);
	self->pressure = g_steal_pointer(&pressure);
	return TRUE;
}
