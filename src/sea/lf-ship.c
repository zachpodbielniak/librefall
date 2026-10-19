/*
 * lf-ship.c - ship types, owned ships, the wind and the sailing laws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/ships.org).  Re-derived from the described
 * behaviour of Come Sail Away (RedRoryOTheGlen's Daggerfall Unity mod;
 * its licence is a permission, so nothing of its code or numbers is
 * used): rowing, sails filled by a wind and trimmed, a cargo that weighs
 * the boat down, stopping on a beach.  The numbers are our own
 * (data/tables/ships.yaml); the buoyancy is Archimedes', the points of
 * sail the textbook polar shapes.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* ================================================================== */
/* Enums                                                              */
/* ================================================================== */

G_DEFINE_ENUM_TYPE(LfShipClass, lf_ship_class,
	G_DEFINE_ENUM_VALUE(LF_SHIP_CLASS_ROWBOAT, "rowboat"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_CLASS_SLOOP, "sloop"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_CLASS_COG, "cog"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_CLASS_CARAVEL, "caravel"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_CLASS_CARRACK, "carrack"))

G_DEFINE_ENUM_TYPE(LfShipRig, lf_ship_rig,
	G_DEFINE_ENUM_VALUE(LF_SHIP_RIG_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_RIG_FORE_AFT, "fore-aft"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_RIG_SQUARE, "square"))

G_DEFINE_ENUM_TYPE(LfShipState, lf_ship_state,
	G_DEFINE_ENUM_VALUE(LF_SHIP_STATE_BERTHED, "berthed"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STATE_SAILING, "sailing"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STATE_ANCHORED, "anchored"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STATE_WRECKED, "wrecked"))

G_DEFINE_ENUM_TYPE(LfShipUpgrade, lf_ship_upgrade,
	G_DEFINE_ENUM_VALUE(LF_SHIP_UPGRADE_HULL, "hull"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_UPGRADE_SAILS, "sails"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_UPGRADE_HOLD, "hold"))

G_DEFINE_FLAGS_TYPE(LfShipStepFlags, lf_ship_step_flags,
	G_DEFINE_ENUM_VALUE(LF_SHIP_STEP_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STEP_MOVED, "moved"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STEP_AGROUND, "aground"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STEP_DAMAGED, "damaged"),
	G_DEFINE_ENUM_VALUE(LF_SHIP_STEP_WRECKED, "wrecked"))

/* the sail and rudder ease, per second */
#define RUDDER_RATE      (2.5)
/* below this way the rudder bites only partly (metres a second) */
#define STEERAGE_WAY     (1.5)
/* the least share of the turn rate at rest (a sailing ship drifts round) */
#define TURN_AT_REST     (0.15)
/* a rowed boat pivots on her oars */
#define TURN_ROWED       (0.7)
/* drag: a furled, unrowed ship loses this share of her way per second */
#define COAST_DRAG       (0.12)
/* the anchor's drag */
#define ANCHOR_DRAG      (1.6)
/* a grounding faster than this hurts (m/s); hull points per m/s */
#define GROUND_HURT      (0.5)
#define GROUND_DAMAGE    (4.0)
/* backing under oars is half as quick */
#define ASTERN_FACTOR    (0.5)

/* ================================================================== */
/* Ship types and the table                                           */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfShipType, lf_ship_type, lf_ship_type_ref, lf_ship_type_unref)

LfShipType *
lf_ship_type_ref(LfShipType *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_ship_type_unref(LfShipType *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self);
	}
}

typedef struct {
	guint   levels;
	gdouble bonus;
	gdouble cost;
} UpgradeRow;

struct _LfShipTable {
	GObject     parent_instance;
	LfShipType *types[LF_SHIP_CLASS_COUNT];
	gdouble     ideal_wind;
	gdouble     wind_max_factor;
	UpgradeRow  upgrades[LF_SHIP_UPGRADE_COUNT];
	gint        crew_fee;
	gdouble     resale;
	gdouble     berth_depth;
	gdouble     quay_reach;
	guint       berths_city;
	guint       berths_hamlet;
	guint       berths_village;
	guint       berths_other;
};

G_DEFINE_FINAL_TYPE(LfShipTable, lf_ship_table, G_TYPE_OBJECT)

static void
lf_ship_table_finalize(GObject *object)
{
	LfShipTable *self;
	guint i;

	self = LF_SHIP_TABLE(object);
	for (i = 0; i < LF_SHIP_CLASS_COUNT; i++)
		g_clear_pointer(&self->types[i], lf_ship_type_unref);
	G_OBJECT_CLASS(lf_ship_table_parent_class)->finalize(object);
}

static void
lf_ship_table_class_init(LfShipTableClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_ship_table_finalize;
}

static void
lf_ship_table_init(LfShipTable *self)
{
	(void)self;
}

/* a number (integer or float) at @key of a vardict */
static gboolean
read_number(
	GVariant     *dict,
	const gchar  *what,
	const gchar  *key,
	gdouble       min_value,
	gdouble      *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	gdouble number;

	value = g_variant_lookup_value(dict, key, NULL);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s has no \"%s\"", what, key);
		return FALSE;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		number = (gdouble)g_variant_get_int64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		number = g_variant_get_double(value);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "ships table: %s's \"%s\" is not a number", what, key);
		return FALSE;
	}
	if (!isfinite(number) || number < min_value) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "ships table: %s's \"%s\" is %g, under %g", what, key, number, min_value);
		return FALSE;
	}
	*out = number;
	return TRUE;
}

static GVariant *
read_dict(
	GVariant     *dict,
	const gchar  *what,
	const gchar  *key,
	GError      **error
){
	GVariant *value;

	value = g_variant_lookup_value(dict, key, G_VARIANT_TYPE_VARDICT);
	if (value == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "ships table: %s has no mapping \"%s\"", what, key);
	return value;
}

static gboolean
parse_type(
	LfShipTable  *self,
	LfShipClass   klass,
	GVariant     *row,
	GError      **error
){
	g_autoptr(LfShipType) type = NULL;
	g_autoptr(GVariant) crew = NULL;
	const gchar *nick;
	const gchar *text;
	gdouble number;
	gint rig;

	nick = lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)klass);
	type = g_new0(LfShipType, 1);
	type->ref_count = 1;
	type->klass = klass;

	if (!g_variant_lookup(row, "name", "&s", &text) || text[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s has no name", nick);
		return FALSE;
	}
	type->name = g_strdup(text);
	if (!g_variant_lookup(row, "rig", "&s", &text) || !lf_enum_from_nick(LF_TYPE_SHIP_RIG, text, &rig)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s has no known rig", nick);
		return FALSE;
	}
	type->rig = (LfShipRig)rig;

	/* --- the numbers --- */
	if (!read_number(row, nick, "price", 1.0, &number, error))
		return FALSE;
	type->price = (gint)number;
	if (!read_number(row, nick, "hull", 1.0, &number, error))
		return FALSE;
	type->hull = (gint)number;
	if (!read_number(row, nick, "cargo", 0.0, &type->cargo, error) ||
	    !read_number(row, nick, "oars", 0.0, &type->oars, error) ||
	    !read_number(row, nick, "sail", 0.0, &type->sail, error) ||
	    !read_number(row, nick, "turn", 0.1, &type->turn, error) ||
	    !read_number(row, nick, "accel", 0.01, &type->accel, error) ||
	    !read_number(row, nick, "mass", 1.0, &type->mass, error) ||
	    !read_number(row, nick, "length", 0.5, &type->length, error) ||
	    !read_number(row, nick, "beam", 0.3, &type->beam, error) ||
	    !read_number(row, nick, "depth", 0.1, &type->depth, error) ||
	    !read_number(row, nick, "block", 0.1, &type->block, error) ||
	    !read_number(row, nick, "masts", 0.0, &number, error))
		return FALSE;
	type->masts = (guint)MIN(number, 3.0);
	if (type->block > 1.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s's block is over 1", nick);
		return FALSE;
	}
	if (type->oars <= 0.0 && (type->sail <= 0.0 || type->rig == LF_SHIP_RIG_NONE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s has neither oars nor sails", nick);
		return FALSE;
	}

	/* --- the crew: [min, max] --- */
	crew = g_variant_lookup_value(row, "crew", G_VARIANT_TYPE("av"));
	if (crew == NULL || g_variant_n_children(crew) != 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: %s's crew is not [min, max]", nick);
		return FALSE;
	}
	{
		g_autoptr(GVariant) low_box = NULL;
		g_autoptr(GVariant) high_box = NULL;
		g_autoptr(GVariant) low = NULL;
		g_autoptr(GVariant) high = NULL;

		low_box = g_variant_get_child_value(crew, 0);
		high_box = g_variant_get_child_value(crew, 1);
		low = g_variant_get_variant(low_box);
		high = g_variant_get_variant(high_box);
		if (!g_variant_is_of_type(low, G_VARIANT_TYPE_INT64) || !g_variant_is_of_type(high, G_VARIANT_TYPE_INT64) ||
		    g_variant_get_int64(low) < 0 || g_variant_get_int64(high) < g_variant_get_int64(low) ||
		    g_variant_get_int64(high) > 500) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "ships table: %s's crew is not 0 <= min <= max <= 500", nick);
			return FALSE;
		}
		type->crew_min = (guint)g_variant_get_int64(low);
		type->crew_max = (guint)g_variant_get_int64(high);
	}
	self->types[klass] = g_steal_pointer(&type);
	return TRUE;
}

LfShipTable *
lf_ship_table_new_from_data(
	GVariant  *data,
	GError   **error
){
	g_autoptr(LfShipTable) self = NULL;
	g_autoptr(GVariant) types = NULL;
	g_autoptr(GVariant) wind = NULL;
	g_autoptr(GVariant) upgrades = NULL;
	g_autoptr(GVariant) berths = NULL;
	gdouble number;
	guint i;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: data is not a mapping");
		return NULL;
	}
	self = (LfShipTable *)g_object_new(LF_TYPE_SHIP_TABLE, NULL);

	/* --- the five types, each once --- */
	types = read_dict(data, "data", "types", error);
	if (types == NULL)
		return NULL;
	for (i = 0; i < LF_SHIP_CLASS_COUNT; i++) {
		g_autoptr(GVariant) row = NULL;
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)i);
		row = read_dict(types, "types", nick, error);
		if (row == NULL || !parse_type(self, (LfShipClass)i, row, error))
			return NULL;
	}
	if (g_variant_n_children(types) != LF_SHIP_CLASS_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "ships table: types has %" G_GSIZE_FORMAT " rows, not %d",
		            g_variant_n_children(types), LF_SHIP_CLASS_COUNT);
		return NULL;
	}

	/* --- the wind --- */
	wind = read_dict(data, "data", "wind", error);
	if (wind == NULL || !read_number(wind, "wind", "ideal", 0.5, &self->ideal_wind, error) ||
	    !read_number(wind, "wind", "max-factor", 1.0, &self->wind_max_factor, error))
		return NULL;

	/* --- the upgrades --- */
	upgrades = read_dict(data, "data", "upgrades", error);
	if (upgrades == NULL)
		return NULL;
	for (i = 0; i < LF_SHIP_UPGRADE_COUNT; i++) {
		g_autoptr(GVariant) row = NULL;
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_SHIP_UPGRADE, (gint)i);
		row = read_dict(upgrades, "upgrades", nick, error);
		if (row == NULL || !read_number(row, nick, "levels", 0.0, &number, error) ||
		    !read_number(row, nick, "bonus", 0.0, &self->upgrades[i].bonus, error) ||
		    !read_number(row, nick, "cost", 0.0, &self->upgrades[i].cost, error))
			return NULL;
		self->upgrades[i].levels = (guint)MIN(number, 9.0);
	}

	/* --- the harbours --- */
	if (!read_number(data, "data", "crew-fee", 0.0, &number, error))
		return NULL;
	self->crew_fee = (gint)number;
	if (!read_number(data, "data", "resale", 0.0, &self->resale, error) ||
	    !read_number(data, "data", "berth-depth", 0.5, &self->berth_depth, error) ||
	    !read_number(data, "data", "quay-reach", 5.0, &self->quay_reach, error))
		return NULL;
	if (self->resale > 100.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ships table: resale is over 100 per cent");
		return NULL;
	}
	berths = read_dict(data, "data", "berths", error);
	if (berths == NULL)
		return NULL;
	if (!read_number(berths, "berths", "city", 1.0, &number, error))
		return NULL;
	self->berths_city = (guint)MIN(number, 8.0);
	if (!read_number(berths, "berths", "hamlet", 1.0, &number, error))
		return NULL;
	self->berths_hamlet = (guint)MIN(number, 8.0);
	if (!read_number(berths, "berths", "village", 1.0, &number, error))
		return NULL;
	self->berths_village = (guint)MIN(number, 8.0);
	if (!read_number(berths, "berths", "other", 1.0, &number, error))
		return NULL;
	self->berths_other = (guint)MIN(number, 8.0);
	return g_steal_pointer(&self);
}

LfShipTable *
lf_ship_table_get_default(void)
{
	static LfShipTable *table = NULL;
	static gboolean tried = FALSE;

	if (!tried) {
		g_autoptr(GError) error = NULL;
		GVariant *data;

		tried = TRUE;
		/* transfer none: the tables keep it */
		data = lf_tables_get_data(lf_tables_get_default(), "ships");
		if (data == NULL)
			g_warning("sea: the built-in tables have no \"ships\" table");
		else if ((table = lf_ship_table_new_from_data(data, &error)) == NULL)
			g_warning("sea: the built-in ships table: %s", error->message);
	}
	return table;
}

const LfShipType *
lf_ship_table_get_ship_type(
	LfShipTable *self,
	LfShipClass  klass
){
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), NULL);
	g_return_val_if_fail((guint)klass < LF_SHIP_CLASS_COUNT, NULL);
	return self->types[klass];
}

gdouble
lf_ship_table_get_ideal_wind(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 8.0);
	return self->ideal_wind;
}

gdouble
lf_ship_table_get_wind_max_factor(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 1.0);
	return self->wind_max_factor;
}

void
lf_ship_table_get_upgrade(
	LfShipTable   *self,
	LfShipUpgrade  upgrade,
	guint         *levels,
	gdouble       *bonus,
	gdouble       *cost
){
	g_return_if_fail(LF_IS_SHIP_TABLE(self));
	g_return_if_fail((guint)upgrade < LF_SHIP_UPGRADE_COUNT);
	if (levels != NULL)
		*levels = self->upgrades[upgrade].levels;
	if (bonus != NULL)
		*bonus = self->upgrades[upgrade].bonus;
	if (cost != NULL)
		*cost = self->upgrades[upgrade].cost;
}

gint
lf_ship_table_get_crew_fee(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 0);
	return self->crew_fee;
}

gdouble
lf_ship_table_get_resale(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 0.0);
	return self->resale;
}

gdouble
lf_ship_table_get_berth_depth(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 3.0);
	return self->berth_depth;
}

gdouble
lf_ship_table_get_quay_reach(LfShipTable *self)
{
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 100.0);
	return self->quay_reach;
}

guint
lf_ship_table_get_berth_count(
	LfShipTable *self,
	gint         location_type
){
	g_return_val_if_fail(LF_IS_SHIP_TABLE(self), 1);
	switch (location_type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
		return self->berths_city;
	case LF_LOCATION_TYPE_TOWN_HAMLET:
		return self->berths_hamlet;
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
		return self->berths_village;
	default:
		return self->berths_other;
	}
}

/* ================================================================== */
/* The wind                                                           */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfWind, lf_wind, lf_wind_copy, lf_wind_free)

LfWind *
lf_wind_copy(const LfWind *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfWind *)g_memdup2(self, sizeof(LfWind));
}

void
lf_wind_free(LfWind *self)
{
	g_free(self);
}

/* a stable 32-bit mix (splitmix32-style) of the seed, the day and a lane */
static guint32
wind_hash(
	guint32 seed,
	guint   day,
	guint   lane
){
	guint32 h;

	h = seed ^ (0x9e3779b9u * (day + 1u)) ^ (0x85ebca6bu * (lane + 1u));
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

static gdouble
unit_of(guint32 h)
{
	return (gdouble)h / 4294967296.0;
}

/* the shortest signed turn from @from to @to, degrees in (-180, 180] */
static gdouble
angle_delta(
	gdouble from,
	gdouble to
){
	gdouble d;

	d = fmod(to - from, 360.0);
	if (d <= -180.0)
		d += 360.0;
	else if (d > 180.0)
		d -= 360.0;
	return d;
}

static gdouble
wrap_degrees(gdouble value)
{
	value = fmod(value, 360.0);
	if (value < 0.0)
		value += 360.0;
	return value;
}

static gdouble
weather_factor(LfWeatherType weather)
{
	switch (weather) {
	case LF_WEATHER_TYPE_FOG:
		return 0.5;
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
		return 1.1;
	case LF_WEATHER_TYPE_RAIN:
		return 1.3;
	case LF_WEATHER_TYPE_SNOW:
		return 1.2;
	case LF_WEATHER_TYPE_THUNDER:
		return 1.9;
	case LF_WEATHER_TYPE_SUNNY:
	default:
		return 1.0;
	}
}

void
lf_wind_sample(
	guint32        seed,
	guint          day,
	gdouble        hours,
	LfWeatherType  weather,
	LfWind        *out
){
	gdouble today_dir;
	gdouble next_dir;
	gdouble today_speed;
	gdouble next_speed;
	gdouble blend;
	gdouble veer;
	gdouble gust;
	gdouble minutes;

	g_return_if_fail(out != NULL);

	if (!isfinite(hours))
		hours = 0.0;
	hours = CLAMP(hours, 0.0, 24.0);

	/* --- the prevailing wind of today and of tomorrow --- */
	today_dir = unit_of(wind_hash(seed, day, 0)) * 360.0;
	next_dir = unit_of(wind_hash(seed, day + 1u, 0)) * 360.0;
	today_speed = 2.5 + unit_of(wind_hash(seed, day, 1)) * 8.5;
	next_speed = 2.5 + unit_of(wind_hash(seed, day + 1u, 1)) * 8.5;

	/* --- through the day: towards tomorrow's after noon, veering by
	 * up to 25 degrees on a slow swing --- */
	blend = hours <= 12.0 ? 0.0 : (hours - 12.0) / 24.0;
	blend = blend * blend * (3.0 - 2.0 * blend);
	veer = 25.0 * sin((hours / 24.0) * 2.0 * G_PI * 2.0 + unit_of(wind_hash(seed, day, 2)) * 2.0 * G_PI);
	out->towards = wrap_degrees(today_dir + angle_delta(today_dir, next_dir) * blend + veer);

	/* --- gusts over minutes: two incommensurate swings --- */
	minutes = hours * 60.0;
	(void)minutes;
	gust = lf_wind_get_gust(day, hours, NULL);
	out->speed = (today_speed + (next_speed - today_speed) * blend) * gust * weather_factor(weather);
	out->speed = MAX(out->speed, 0.0);
}

gdouble
lf_ship_type_get_mast_z(
	const LfShipType *type,
	guint             mast
){
	g_return_val_if_fail(type != NULL, 0.0);

	return mast == 0 ? 0.02 * type->length : mast == 1 ? 0.28 * type->length : -0.3 * type->length;
}

gdouble
lf_ship_type_get_mast_height(
	const LfShipType *type,
	guint             mast
){
	g_return_val_if_fail(type != NULL, 0.0);

	return type->length * (mast == 0 ? 0.8 : 0.6) * (type->length > 15.0 ? 0.9 : 1.0);
}

gdouble
lf_wind_get_gust(
	guint    day,
	gdouble  hours,
	gdouble *out_veer
){
	gdouble minutes;

	if (!isfinite(hours))
		hours = 0.0;
	minutes = hours * 60.0;
	/* two incommensurate swings over minutes (U15.1's seeded field) */
	if (out_veer != NULL)
		*out_veer = 6.0 * sin(minutes * 0.33 + (gdouble)(day % 89u) * 0.7) +
		            3.0 * sin(minutes * 0.71 + 0.4);
	return 1.0 + 0.12 * sin(minutes * 0.21 + (gdouble)(day % 97u)) + 0.08 * sin(minutes * 0.47 + 1.7);
}

gdouble
lf_wind_angle_off(
	const LfWind *wind,
	gdouble       heading
){
	gdouble from;

	g_return_val_if_fail(wind != NULL, 0.0);
	from = wind->towards + 180.0;
	return fabs(angle_delta(heading, from));
}

/* ================================================================== */
/* Owned ships                                                        */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfShip, lf_ship, lf_ship_ref, lf_ship_unref)

LfShip *
lf_ship_new(
	LfShipTable *table,
	LfShipClass  klass,
	const gchar *name
){
	const LfShipType *type;
	LfShip *self;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), NULL);
	g_return_val_if_fail((guint)klass < LF_SHIP_CLASS_COUNT, NULL);

	type = lf_ship_table_get_ship_type(table, klass);
	self = g_new0(LfShip, 1);
	self->ref_count = 1;
	self->klass = klass;
	self->name = g_strdup(name != NULL && name[0] != '\0' ? name : type->name);
	self->state = LF_SHIP_STATE_ANCHORED;
	self->hull = (gdouble)type->hull;
	return self;
}

LfShip *
lf_ship_copy(const LfShip *self)
{
	LfShip *copy;

	g_return_val_if_fail(self != NULL, NULL);
	copy = (LfShip *)g_memdup2(self, sizeof(LfShip));
	copy->ref_count = 1;
	copy->name = g_strdup(self->name);
	copy->harbour = g_strdup(self->harbour);
	return copy;
}

LfShip *
lf_ship_ref(LfShip *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_ship_unref(LfShip *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self->harbour);
		g_free(self);
	}
}

GVariant *
lf_ship_save_state(const LfShip *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(self != NULL, NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "id", g_variant_new_uint32(self->id));
	g_variant_builder_add(&builder, "{sv}", "type",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)self->klass)));
	g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(self->name != NULL ? self->name : ""));
	g_variant_builder_add(&builder, "{sv}", "state",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_SHIP_STATE, (gint)self->state)));
	g_variant_builder_add(&builder, "{sv}", "hull", g_variant_new_double(self->hull));
	g_variant_builder_add(&builder, "{sv}", "crew", g_variant_new_uint32(self->crew));
	g_variant_builder_add(&builder, "{sv}", "cargo", g_variant_new_double(self->cargo));
	g_variant_builder_add(&builder, "{sv}", "upgrades",
	                      g_variant_new("(uuu)", self->upgrades[0], self->upgrades[1], self->upgrades[2]));
	g_variant_builder_add(&builder, "{sv}", "position", g_variant_new("(dd)", self->world_x, self->world_z));
	g_variant_builder_add(&builder, "{sv}", "heading", g_variant_new_double(self->heading));
	g_variant_builder_add(&builder, "{sv}", "speed", g_variant_new_double(self->speed));
	g_variant_builder_add(&builder, "{sv}", "sail", g_variant_new_double(self->sail));
	g_variant_builder_add(&builder, "{sv}", "rudder", g_variant_new_double(self->rudder));
	if (self->harbour != NULL) {
		g_variant_builder_add(&builder, "{sv}", "harbour", g_variant_new_string(self->harbour));
		g_variant_builder_add(&builder, "{sv}", "berth", g_variant_new_uint32(self->berth));
	}
	return g_variant_builder_end(&builder);
}

static gboolean
finite_in(
	gdouble value,
	gdouble low,
	gdouble high
){
	return isfinite(value) && value >= low && value <= high;
}

LfShip *
lf_ship_new_from_state(
	LfShipTable  *table,
	GVariant     *state,
	GError      **error
){
	g_autoptr(LfShip) self = NULL;
	const gchar *text;
	const gchar *name;
	gint klass;
	gint ship_state;
	guint32 number;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), NULL);
	g_return_val_if_fail(state != NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ship: the state is not a dictionary");
		return NULL;
	}
	if (!g_variant_lookup(state, "type", "&s", &text) || !lf_enum_from_nick(LF_TYPE_SHIP_CLASS, text, &klass)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ship: no known type");
		return NULL;
	}
	if (!g_variant_lookup(state, "name", "&s", &name))
		name = NULL;
	self = lf_ship_new(table, (LfShipClass)klass, name);
	if (!g_variant_lookup(state, "id", "u", &self->id))
		self->id = 0;
	if (!g_variant_lookup(state, "state", "&s", &text) ||
	    !lf_enum_from_nick(LF_TYPE_SHIP_STATE, text, &ship_state)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ship: no known state");
		return NULL;
	}
	self->state = (LfShipState)ship_state;
	(void)g_variant_lookup(state, "hull", "d", &self->hull);
	if (g_variant_lookup(state, "crew", "u", &number))
		self->crew = number;
	(void)g_variant_lookup(state, "cargo", "d", &self->cargo);
	(void)g_variant_lookup(state, "upgrades", "(uuu)", &self->upgrades[0], &self->upgrades[1],
	                       &self->upgrades[2]);
	(void)g_variant_lookup(state, "position", "(dd)", &self->world_x, &self->world_z);
	(void)g_variant_lookup(state, "heading", "d", &self->heading);
	(void)g_variant_lookup(state, "speed", "d", &self->speed);
	(void)g_variant_lookup(state, "sail", "d", &self->sail);
	(void)g_variant_lookup(state, "rudder", "d", &self->rudder);
	if (g_variant_lookup(state, "harbour", "&s", &text) && text[0] != '\0') {
		self->harbour = g_strdup(text);
		if (!g_variant_lookup(state, "berth", "u", &self->berth))
			self->berth = 0;
	}

	/* --- the numbers must make sense --- */
	if (!finite_in(self->hull, 0.0, 1.0e6) || !finite_in(self->cargo, 0.0, 1.0e8) ||
	    !finite_in(self->world_x, -1.0e9, 1.0e9) || !finite_in(self->world_z, -1.0e9, 1.0e9) ||
	    !finite_in(self->heading, -1.0e6, 1.0e6) || !finite_in(self->speed, -100.0, 100.0) ||
	    !finite_in(self->sail, 0.0, 1.0) || !finite_in(self->rudder, -1.0, 1.0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ship %u: a number is out of range", self->id);
		return NULL;
	}
	{
		const LfShipType *type;
		guint i;

		type = lf_ship_table_get_ship_type(table, self->klass);
		self->crew = MIN(self->crew, type->crew_max);
		for (i = 0; i < LF_SHIP_UPGRADE_COUNT; i++) {
			guint levels;

			lf_ship_table_get_upgrade(table, (LfShipUpgrade)i, &levels, NULL, NULL);
			self->upgrades[i] = MIN(self->upgrades[i], levels);
		}
		self->hull = MIN(self->hull, lf_ship_get_max_hull(table, self));
	}
	self->heading = wrap_degrees(self->heading);
	return g_steal_pointer(&self);
}

/* ================================================================== */
/* The laws                                                           */
/* ================================================================== */

/* a smooth 0 -> 1 between @a and @b */
static gdouble
smooth(
	gdouble a,
	gdouble b,
	gdouble x
){
	gdouble t;

	t = CLAMP((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

gdouble
lf_ship_sail_efficiency(
	LfShipRig rig,
	gdouble   angle_off
){
	if (!isfinite(angle_off))
		return 0.0;
	angle_off = CLAMP(fabs(angle_off), 0.0, 180.0);
	switch (rig) {
	case LF_SHIP_RIG_FORE_AFT:
		/* close-hauled from 35, full on the beam, 0.7 dead downwind */
		if (angle_off <= 90.0)
			return 0.15 * smooth(35.0, 45.0, angle_off) + 0.85 * smooth(35.0, 90.0, angle_off);
		return 1.0 - 0.3 * smooth(90.0, 180.0, angle_off);
	case LF_SHIP_RIG_SQUARE:
		/* nothing inside 60, full from the beam to the broad reach, 0.92 running */
		if (angle_off <= 90.0)
			return smooth(60.0, 95.0, angle_off) * 0.9 + 0.1 * smooth(60.0, 70.0, angle_off);
		if (angle_off <= 150.0)
			return 1.0;
		return 1.0 - 0.08 * smooth(150.0, 180.0, angle_off);
	case LF_SHIP_RIG_NONE:
	default:
		return 0.0;
	}
}

static gdouble
upgrade_bonus(
	LfShipTable   *table,
	const LfShip  *self,
	LfShipUpgrade  upgrade
){
	gdouble bonus;

	lf_ship_table_get_upgrade(table, upgrade, NULL, &bonus, NULL);
	return 1.0 + (gdouble)self->upgrades[upgrade] * bonus / 100.0;
}

gdouble
lf_ship_get_max_hull(
	LfShipTable  *table,
	const LfShip *self
){
	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL, 0.0);
	return floor((gdouble)lf_ship_table_get_ship_type(table, self->klass)->hull *
	             upgrade_bonus(table, self, LF_SHIP_UPGRADE_HULL) + 0.5);
}

gdouble
lf_ship_get_capacity(
	LfShipTable  *table,
	const LfShip *self
){
	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL, 0.0);
	return lf_ship_table_get_ship_type(table, self->klass)->cargo * upgrade_bonus(table, self, LF_SHIP_UPGRADE_HOLD);
}

gdouble
lf_ship_get_draft(
	LfShipTable  *table,
	const LfShip *self
){
	const LfShipType *type;
	gdouble mass;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL, 0.0);

	/* Archimedes: the water displaced weighs what she does (the
	 * player counts as one more hand) */
	type = lf_ship_table_get_ship_type(table, self->klass);
	mass = type->mass + MAX(self->cargo, 0.0) + ((gdouble)self->crew + 1.0) * LF_SHIP_HAND_MASS;
	return mass / (LF_SHIP_WATER_DENSITY * type->length * type->beam * type->block);
}

gdouble
lf_ship_get_freeboard(
	LfShipTable  *table,
	const LfShip *self
){
	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL, 0.0);
	return lf_ship_table_get_ship_type(table, self->klass)->depth - lf_ship_get_draft(table, self);
}

gdouble
lf_ship_get_crew_speed_factor(
	LfShipTable  *table,
	const LfShip *self
){
	const LfShipType *type;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 1.0);
	g_return_val_if_fail(self != NULL, 1.0);
	type = lf_ship_table_get_ship_type(table, self->klass);
	if (self->crew < type->crew_min)
		return 0.4 + 0.6 * (gdouble)self->crew / (gdouble)type->crew_min;
	if (type->crew_max <= type->crew_min)
		return 1.0;
	return 1.0 + 0.15 * (gdouble)(MIN(self->crew, type->crew_max) - type->crew_min) /
	             (gdouble)(type->crew_max - type->crew_min);
}

gdouble
lf_ship_get_crew_handling_factor(
	LfShipTable  *table,
	const LfShip *self
){
	const LfShipType *type;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 1.0);
	g_return_val_if_fail(self != NULL, 1.0);
	type = lf_ship_table_get_ship_type(table, self->klass);
	if (self->crew < type->crew_min)
		return 0.35 + 0.65 * (gdouble)self->crew / (gdouble)type->crew_min;
	if (type->crew_max <= type->crew_min)
		return 1.0;
	return 1.0 + 0.3 * (gdouble)(MIN(self->crew, type->crew_max) - type->crew_min) /
	             (gdouble)(type->crew_max - type->crew_min);
}

gdouble
lf_ship_get_cargo_factor(
	LfShipTable  *table,
	const LfShip *self
){
	gdouble capacity;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 1.0);
	g_return_val_if_fail(self != NULL, 1.0);
	capacity = lf_ship_get_capacity(table, self);
	if (capacity <= 0.0)
		return 1.0;
	return 1.0 - 0.2 * CLAMP(self->cargo / capacity, 0.0, 1.0);
}

static gdouble
wind_strength(
	LfShipTable  *table,
	const LfWind *wind
){
	return CLAMP(wind->speed / lf_ship_table_get_ideal_wind(table), 0.0, lf_ship_table_get_wind_max_factor(table));
}

gdouble
lf_ship_get_sail_speed(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind
){
	const LfShipType *type;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL, 0.0);
	g_return_val_if_fail(wind != NULL, 0.0);

	type = lf_ship_table_get_ship_type(table, self->klass);
	if (type->rig == LF_SHIP_RIG_NONE || type->sail <= 0.0)
		return 0.0;
	return type->sail * lf_ship_sail_efficiency(type->rig, lf_wind_angle_off(wind, self->heading)) *
	       wind_strength(table, wind) * CLAMP(self->sail, 0.0, 1.0) *
	       upgrade_bonus(table, self, LF_SHIP_UPGRADE_SAILS) * lf_ship_get_crew_speed_factor(table, self) *
	       lf_ship_get_cargo_factor(table, self);
}

void
lf_ship_get_point(
	const LfShip *self,
	gdouble       along,
	gdouble       across,
	gdouble      *world_x,
	gdouble      *world_z
){
	gdouble rad;
	gdouble east;
	gdouble south;

	g_return_if_fail(self != NULL);

	/* engine forward (sin, cos) and right (-cos, sin) of the yaw; the
	 * world's Z runs north, against the engine's */
	rad = self->heading * G_PI / 180.0;
	east = sin(rad) * along - cos(rad) * across;
	south = cos(rad) * along + sin(rad) * across;
	if (world_x != NULL)
		*world_x = self->world_x + east * LF_SHIP_DF_UNITS_PER_METRE;
	if (world_z != NULL)
		*world_z = self->world_z - south * LF_SHIP_DF_UNITS_PER_METRE;
}

/* the water under @along metres ahead of her middle */
static gdouble
depth_at(
	const LfShip    *self,
	gdouble          along,
	LfShipDepthFunc  depth_func,
	gpointer         user_data
){
	gdouble x;
	gdouble z;

	lf_ship_get_point(self, along, 0.0, &x, &z);
	return depth_func(x, z, user_data);
}

LfShipStepFlags
lf_ship_step(
	LfShipTable          *table,
	LfShip               *self,
	const LfWind         *wind,
	const LfShipControls *controls,
	gdouble               delta,
	LfShipDepthFunc       depth_func,
	gpointer              user_data
){
	const LfShipType *type;
	LfShipStepFlags flags;
	gdouble handling;
	gdouble target;
	gdouble row;
	gdouble way;
	gdouble turn;
	gdouble draft;
	gdouble half;
	gdouble step;
	gdouble rad;
	gdouble rudder_goal;
	gboolean rowing;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), LF_SHIP_STEP_NONE);
	g_return_val_if_fail(self != NULL, LF_SHIP_STEP_NONE);
	g_return_val_if_fail(wind != NULL && controls != NULL, LF_SHIP_STEP_NONE);
	g_return_val_if_fail(depth_func != NULL, LF_SHIP_STEP_NONE);

	if (!isfinite(delta) || delta <= 0.0 || self->state == LF_SHIP_STATE_WRECKED ||
	    self->state == LF_SHIP_STATE_BERTHED)
		return LF_SHIP_STEP_NONE;
	delta = MIN(delta, 0.25);
	type = lf_ship_table_get_ship_type(table, self->klass);
	handling = lf_ship_get_crew_handling_factor(table, self);
	flags = LF_SHIP_STEP_NONE;

	/* --- the canvas: set or taken in by the helmsman's ask --- */
	if (type->rig != LF_SHIP_RIG_NONE && isfinite(controls->sail))
		self->sail = CLAMP(self->sail + CLAMP(controls->sail, -1.0, 1.0) * 0.5 * delta, 0.0, 1.0);
	else if (type->rig == LF_SHIP_RIG_NONE)
		self->sail = 0.0;

	/* --- the target speed: the sails and the oars (the hands row, the
	 * player rowing alone in a boat that needs nobody) --- */
	target = lf_ship_get_sail_speed(table, self, wind);
	row = isfinite(controls->oars) ? CLAMP(controls->oars, -1.0, 1.0) : 0.0;
	rowing = type->oars > 0.0 && row != 0.0;
	if (rowing) {
		gdouble oars;

		oars = type->oars * lf_ship_get_crew_speed_factor(table, self) * lf_ship_get_cargo_factor(table, self);
		if (row > 0.0)
			target = MAX(target, target * 0.5 + oars * row);
		else
			target = oars * row * ASTERN_FACTOR;
	}

	/* --- the way: towards the target, braked by the anchor; a ship
	 * neither driven nor rowed drifts to a stop --- */
	if (controls->anchored) {
		self->speed -= self->speed * MIN(ANCHOR_DRAG * delta, 1.0);
		if (fabs(self->speed) < 0.02)
			self->speed = 0.0;
	} else if (target == 0.0 && !rowing) {
		self->speed -= self->speed * MIN(COAST_DRAG * delta, 1.0);
	} else {
		gdouble accel;

		accel = type->accel * handling * delta;
		if (self->speed < target)
			self->speed = MIN(self->speed + accel, target);
		else
			self->speed = MAX(self->speed - accel * 1.5, target);
	}

	/* --- the rudder eases to the helm and turns her by her way --- */
	rudder_goal = isfinite(controls->helm) ? CLAMP(controls->helm, -1.0, 1.0) : 0.0;
	if (self->rudder < rudder_goal)
		self->rudder = MIN(self->rudder + RUDDER_RATE * delta, rudder_goal);
	else
		self->rudder = MAX(self->rudder - RUDDER_RATE * delta, rudder_goal);
	way = CLAMP(fabs(self->speed) / STEERAGE_WAY, 0.0, 1.0);
	way = MAX(way, rowing ? TURN_ROWED : TURN_AT_REST);
	if (controls->anchored)
		way = rowing ? TURN_ROWED * 0.5 : 0.0;
	/* turning to starboard lowers the yaw (the camera convention);
	 * backing swings the bow the other way */
	turn = -self->rudder * type->turn * handling * way * delta * (self->speed < -0.05 ? -1.0 : 1.0);
	if (turn != 0.0) {
		self->heading = wrap_degrees(self->heading + turn);
		flags |= LF_SHIP_STEP_MOVED;
	}

	/* --- the move, unless the water ahead is too shallow --- */
	step = self->speed * delta;
	if (step == 0.0)
		return flags;
	draft = lf_ship_get_draft(table, self);
	half = type->length * 0.5;
	{
		gdouble lead;
		gdouble depth;

		lead = step > 0.0 ? half + step : -half + step;
		depth = depth_at(self, lead, depth_func, user_data);
		if (!isfinite(depth) || depth < draft + LF_SHIP_KEEL_CLEARANCE) {
			gdouble impact;

			impact = fabs(self->speed);
			self->speed = 0.0;
			flags |= LF_SHIP_STEP_AGROUND;
			if (impact > GROUND_HURT) {
				self->hull = MAX(self->hull - impact * GROUND_DAMAGE, 0.0);
				flags |= LF_SHIP_STEP_DAMAGED;
				if (self->hull <= 0.0) {
					self->state = LF_SHIP_STATE_WRECKED;
					self->sail = 0.0;
					flags |= LF_SHIP_STEP_WRECKED;
				}
			}
			return flags;
		}
	}
	rad = self->heading * G_PI / 180.0;
	self->world_x += sin(rad) * step * LF_SHIP_DF_UNITS_PER_METRE;
	self->world_z -= cos(rad) * step * LF_SHIP_DF_UNITS_PER_METRE;
	return flags | LF_SHIP_STEP_MOVED;
}

gdouble
lf_ship_get_bob(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind,
	gdouble       time
){
	const LfShipType *type;
	gdouble amplitude;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL && wind != NULL, 0.0);

	type = lf_ship_table_get_ship_type(table, self->klass);
	amplitude = 0.05 + 0.55 * CLAMP(wind->speed / 16.0, 0.0, 1.0);
	/* a long hull rides over the short seas */
	amplitude *= 4.0 / (4.0 + type->length * 0.15);
	return amplitude * sin(time * (1.3 - MIN(type->length, 40.0) * 0.015) + (gdouble)self->id);
}

gdouble
lf_ship_get_heel(
	LfShipTable  *table,
	const LfShip *self,
	const LfWind *wind
){
	const LfShipType *type;
	gdouble side;
	gdouble rad;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0.0);
	g_return_val_if_fail(self != NULL && wind != NULL, 0.0);

	type = lf_ship_table_get_ship_type(table, self->klass);
	if (type->rig == LF_SHIP_RIG_NONE || self->sail <= 0.0)
		return 0.0;
	/* the wind's share across her: away from where it comes from */
	rad = (wind->towards - self->heading) * G_PI / 180.0;
	side = -sin(rad);
	return CLAMP(side * self->sail * wind_strength(table, wind) * 9.0, -18.0, 18.0);
}

gint
lf_ship_get_repair_cost(
	LfShipTable  *table,
	const LfShip *self
){
	const LfShipType *type;
	gdouble missing;
	gdouble cost;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0);
	g_return_val_if_fail(self != NULL, 0);

	type = lf_ship_table_get_ship_type(table, self->klass);
	missing = lf_ship_get_max_hull(table, self) - self->hull;
	if (missing <= 0.0)
		return 0;
	cost = missing * (gdouble)type->price / (gdouble)type->hull / 4.0;
	return MAX((gint)ceil(cost), 1);
}

gint
lf_ship_get_upgrade_cost(
	LfShipTable   *table,
	const LfShip  *self,
	LfShipUpgrade  upgrade
){
	const LfShipType *type;
	guint levels;
	gdouble cost;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), -1);
	g_return_val_if_fail(self != NULL, -1);
	g_return_val_if_fail((guint)upgrade < LF_SHIP_UPGRADE_COUNT, -1);

	lf_ship_table_get_upgrade(table, upgrade, &levels, NULL, &cost);
	if (self->upgrades[upgrade] >= levels)
		return -1;
	type = lf_ship_table_get_ship_type(table, self->klass);
	return (gint)ceil((gdouble)type->price * cost * (gdouble)(self->upgrades[upgrade] + 1u) / 100.0);
}

gint
lf_ship_get_resale_value(
	LfShipTable  *table,
	const LfShip *self
){
	const LfShipType *type;
	gdouble condition;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), 0);
	g_return_val_if_fail(self != NULL, 0);

	type = lf_ship_table_get_ship_type(table, self->klass);
	condition = CLAMP(self->hull / MAX(lf_ship_get_max_hull(table, self), 1.0), 0.0, 1.0);
	if (self->state == LF_SHIP_STATE_WRECKED)
		condition = 0.0;
	return (gint)floor((gdouble)type->price * lf_ship_table_get_resale(table) / 100.0 * condition);
}
