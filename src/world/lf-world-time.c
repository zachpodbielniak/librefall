/*
 * lf-world-time.c - the Daggerfall calendar and clock
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/
 * DaggerfallDateTime.cs, Internal/WorldTime.cs, the sun angle of
 * Game/SunlightManager.cs and the sky index/frame of
 * Internal/DaggerfallSky.cs; the light and sky curves are the
 * keyframes of Prefabs/World/SunlightRig.prefab (as overridden in
 * Scenes/DaggerfallUnityGame.unity) and Prefabs/World/SkyRig.prefab.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"

#include <math.h>

#define SECONDS_PER_HOUR   (LF_WORLD_TIME_SECONDS_PER_MINUTE * LF_WORLD_TIME_MINUTES_PER_HOUR)
#define DAYS_PER_YEAR      (LF_WORLD_TIME_DAYS_PER_MONTH * LF_WORLD_TIME_MONTHS_PER_YEAR)
#define SECONDS_PER_MONTH  (LF_WORLD_TIME_SECONDS_PER_DAY * LF_WORLD_TIME_DAYS_PER_MONTH)
#define SECONDS_PER_YEAR   ((guint64)SECONDS_PER_MONTH * LF_WORLD_TIME_MONTHS_PER_YEAR)

/* SunlightManager.Angle */
#define SUN_YAW            (-90.0f)

/* sky frames per day (DaggerfallSky multiplies the curve by 64) */
#define SKY_FRAMES         (64)

/* an unweighted Unity AnimationCurve keyframe */
typedef struct {
	gfloat time;
	gfloat value;
	gfloat slope;
} CurveKey;

/* SunlightRig LightCurve with the game scene's overrides */
static const CurveKey light_curve[] = {
	{ 0.0f, 0.0f, 0.0f },
	{ 0.15f, 0.65f, 2.6095238f },
	{ 0.5f, 0.96f, 0.000000029802322f },
	{ 0.85f, 0.65f, -2.609524f },
	{ 1.0f, 0.0f, 0.0f }
};

/* SkyRig SkyCurve: fast dawn and dusk ramps, slow midday */
static const CurveKey sky_curve[] = {
	{ 0.0f, 0.0f, 1.807229f },
	{ 0.083f, 0.15f, 1.9096386f },
	{ 0.166f, 0.317f, 1.2799762f },
	{ 0.5f, 0.5f, 0.0f },
	{ 0.834f, 0.683f, 1.2799761f },
	{ 0.917f, 0.85f, 1.9096383f },
	{ 1.0f, 1.0f, 1.8072286f }
};

enum {
	PROP_0,
	PROP_TIME_SCALE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

struct _LfWorldTime {
	GObject parent_instance;
	gint    year;
	gint    month;
	gint    day;
	gint    hour;
	gint    minute;
	gdouble second;
	gdouble time_scale;

	/* WorldTime's change trackers */
	gint    last_hour;
	gint    last_day;
	gint    last_month;
	gint    last_year;
};

G_DEFINE_ENUM_TYPE(LfWorldSeason, lf_world_season,
	G_DEFINE_ENUM_VALUE(LF_WORLD_SEASON_FALL, "fall"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_SEASON_SPRING, "spring"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_SEASON_SUMMER, "summer"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_SEASON_WINTER, "winter"))

G_DEFINE_ENUM_TYPE(LfWorldWeekday, lf_world_weekday,
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_SUNDAS, "sundas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_MORNDAS, "morndas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_TIRDAS, "tirdas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_MIDDAS, "middas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_TURDAS, "turdas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_FREDAS, "fredas"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_WEEKDAY_LOREDAS, "loredas"))

G_DEFINE_ENUM_TYPE(LfWorldMonth, lf_world_month,
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_MORNING_STAR, "morning-star"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_SUNS_DAWN, "suns-dawn"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_FIRST_SEED, "first-seed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_RAINS_HAND, "rains-hand"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_SECOND_SEED, "second-seed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_MIDYEAR, "midyear"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_SUNS_HEIGHT, "suns-height"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_LAST_SEED, "last-seed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_HEARTHFIRE, "hearthfire"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_FROSTFALL, "frostfall"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_SUNS_DUSK, "suns-dusk"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_MONTH_EVENING_STAR, "evening-star"))

G_DEFINE_ENUM_TYPE(LfLunarPhase, lf_lunar_phase,
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_NEW, "new"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_ONE_WAX, "one-wax"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_HALF_WAX, "half-wax"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_THREE_WAX, "three-wax"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_FULL, "full"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_THREE_WANE, "three-wane"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_HALF_WANE, "half-wane"),
	G_DEFINE_ENUM_VALUE(LF_LUNAR_PHASE_ONE_WANE, "one-wane"))

G_DEFINE_FLAGS_TYPE(LfWorldTimeChange, lf_world_time_change,
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_HOUR, "hour"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_DAY, "day"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_MONTH, "month"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_YEAR, "year"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_DAWN, "dawn"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_DUSK, "dusk"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_MIDDAY, "midday"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_MIDNIGHT, "midnight"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_LIGHTS_ON, "lights-on"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_TIME_CHANGE_LIGHTS_OFF, "lights-off"))

G_DEFINE_FINAL_TYPE(LfWorldTime, lf_world_time, G_TYPE_OBJECT)

/* --- helpers --- */

/*
 * evaluate_curve:
 * AnimationCurve.Evaluate for unweighted keys: cubic Hermite between
 * neighbouring keys with their tangents scaled by the span; clamped to
 * the end values outside (pre/post infinity mode 2, ClampForever).
 */
static gfloat
evaluate_curve(
	const CurveKey *keys,
	guint           n_keys,
	gfloat          t
){
	guint i;

	if (t <= keys[0].time)
		return keys[0].value;
	if (t >= keys[n_keys - 1].time)
		return keys[n_keys - 1].value;

	for (i = 0; i + 1 < n_keys; i++) {
		const CurveKey *a;
		const CurveKey *b;
		gfloat dt;
		gfloat s;
		gfloat s2;
		gfloat s3;

		a = &keys[i];
		b = &keys[i + 1];
		if (t > b->time)
			continue;
		dt = b->time - a->time;
		s = (t - a->time) / dt;
		s2 = s * s;
		s3 = s2 * s;
		return (2.0f * s3 - 3.0f * s2 + 1.0f) * a->value +
		       (s3 - 2.0f * s2 + s) * a->slope * dt +
		       (-2.0f * s3 + 3.0f * s2) * b->value +
		       (s3 - s2) * b->slope * dt;
	}
	return keys[n_keys - 1].value;
}

/* restart change tracking from the current date (WorldTime.Start) */
static void
reset_tracking(LfWorldTime *self)
{
	self->last_hour = self->hour;
	self->last_day = self->day;
	self->last_month = self->month;
	self->last_year = self->year;
}

/*
 * carry:
 * The carry chain of RaiseTime: each unit is pushed up only when it
 * reached its limit, with integer division as C# (int) casts do.
 */
static void
carry(LfWorldTime *self)
{
	if (self->second >= (gdouble)LF_WORLD_TIME_SECONDS_PER_MINUTE) {
		gint minutes;

		minutes = (gint)(self->second / (gdouble)LF_WORLD_TIME_SECONDS_PER_MINUTE);
		self->second -= (gdouble)minutes * LF_WORLD_TIME_SECONDS_PER_MINUTE;
		self->minute += minutes;
	}
	if (self->minute >= LF_WORLD_TIME_MINUTES_PER_HOUR) {
		gint hours;

		hours = self->minute / LF_WORLD_TIME_MINUTES_PER_HOUR;
		self->minute -= hours * LF_WORLD_TIME_MINUTES_PER_HOUR;
		self->hour += hours;
	}
	if (self->hour >= LF_WORLD_TIME_HOURS_PER_DAY) {
		gint days;

		days = self->hour / LF_WORLD_TIME_HOURS_PER_DAY;
		self->hour -= days * LF_WORLD_TIME_HOURS_PER_DAY;
		self->day += days;
	}
	if (self->day >= LF_WORLD_TIME_DAYS_PER_MONTH) {
		gint months;

		months = self->day / LF_WORLD_TIME_DAYS_PER_MONTH;
		self->day -= months * LF_WORLD_TIME_DAYS_PER_MONTH;
		self->month += months;
	}
	if (self->month >= LF_WORLD_TIME_MONTHS_PER_YEAR) {
		gint years;

		years = self->month / LF_WORLD_TIME_MONTHS_PER_YEAR;
		self->month -= years * LF_WORLD_TIME_MONTHS_PER_YEAR;
		self->year += years;
	}
}

/* --- GObject --- */

static void
lf_world_time_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfWorldTime *self;

	self = LF_WORLD_TIME(object);
	switch (prop_id) {
	case PROP_TIME_SCALE:
		g_value_set_double(value, self->time_scale);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_world_time_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfWorldTime *self;

	self = LF_WORLD_TIME(object);
	switch (prop_id) {
	case PROP_TIME_SCALE:
		lf_world_time_set_time_scale(self, g_value_get_double(value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_world_time_class_init(LfWorldTimeClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->get_property = lf_world_time_get_property;
	object_class->set_property = lf_world_time_set_property;

	/**
	 * LfWorldTime:time-scale:
	 *
	 * Game seconds per real second (0-1000).
	 */
	properties[PROP_TIME_SCALE] = g_param_spec_double("time-scale", NULL,
		"Game seconds per real second", 0.0, 1000.0, LF_WORLD_TIME_DEFAULT_SCALE,
		G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);
}

/* DaggerfallDateTime's field defaults */
static void
lf_world_time_init(LfWorldTime *self)
{
	self->year = 405;
	self->month = 5;
	self->day = 0;
	self->hour = 12;
	self->minute = 0;
	self->second = 0.0;
	self->time_scale = LF_WORLD_TIME_DEFAULT_SCALE;
	reset_tracking(self);
}

LfWorldTime *
lf_world_time_new(void)
{
	return (LfWorldTime *)g_object_new(LF_TYPE_WORLD_TIME, NULL);
}

LfWorldTime *
lf_world_time_new_from_config(LfConfig *config)
{
	LfWorldTime *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = lf_world_time_new();
	g_object_bind_property(config, "world-time-scale", self, "time-scale", G_BINDING_SYNC_CREATE);
	return self;
}

gdouble
lf_world_time_get_time_scale(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_WORLD_TIME_DEFAULT_SCALE);
	return self->time_scale;
}

void
lf_world_time_set_time_scale(
	LfWorldTime *self,
	gdouble      scale
){
	g_return_if_fail(LF_IS_WORLD_TIME(self));

	scale = CLAMP(scale, 0.0, 1000.0);
	if (scale == self->time_scale)
		return;
	self->time_scale = scale;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_TIME_SCALE]);
}

void
lf_world_time_set(
	LfWorldTime *self,
	gint         year,
	gint         month,
	gint         day,
	gint         hour,
	gint         minute,
	gdouble      second
){
	g_return_if_fail(LF_IS_WORLD_TIME(self));

	self->year = year;
	self->month = month;
	self->day = day;
	self->hour = hour;
	self->minute = minute;
	self->second = second;
	carry(self);
	reset_tracking(self);
}

gint
lf_world_time_get_year(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->year;
}

gint
lf_world_time_get_month(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->month;
}

gint
lf_world_time_get_day(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->day;
}

gint
lf_world_time_get_hour(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->hour;
}

gint
lf_world_time_get_minute(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->minute;
}

gdouble
lf_world_time_get_second(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0.0);
	return self->second;
}

/* RaiseTime: DFU throws on negative input; that is a caller bug here */
void
lf_world_time_raise_time(
	LfWorldTime *self,
	gdouble      seconds
){
	g_return_if_fail(LF_IS_WORLD_TIME(self));
	g_return_if_fail(seconds >= 0.0);

	self->second += seconds;
	carry(self);
}

void
lf_world_time_update(
	LfWorldTime *self,
	gdouble      real_seconds
){
	g_return_if_fail(LF_IS_WORLD_TIME(self));
	g_return_if_fail(real_seconds >= 0.0);

	lf_world_time_raise_time(self, real_seconds * self->time_scale);
}

/*
 * lf_world_time_poll_changes:
 * The milestone checks compare against the previous hour before it is
 * updated, as RaiseEvents orders them.
 */
LfWorldTimeChange
lf_world_time_poll_changes(LfWorldTime *self)
{
	guint changes;

	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_WORLD_TIME_CHANGE_NONE);

	changes = LF_WORLD_TIME_CHANGE_NONE;
	if (self->last_hour != self->hour) {
		if (self->hour == LF_WORLD_TIME_DAWN_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_DAWN;
		if (self->hour == LF_WORLD_TIME_DUSK_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_DUSK;
		if (self->hour == LF_WORLD_TIME_MIDDAY_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_MIDDAY;
		if (self->hour == LF_WORLD_TIME_MIDNIGHT_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_MIDNIGHT;
		if (self->hour == LF_WORLD_TIME_LIGHTS_ON_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_LIGHTS_ON;
		if (self->hour == LF_WORLD_TIME_LIGHTS_OFF_HOUR)
			changes |= LF_WORLD_TIME_CHANGE_LIGHTS_OFF;
		changes |= LF_WORLD_TIME_CHANGE_HOUR;
	}
	if (self->last_day != self->day)
		changes |= LF_WORLD_TIME_CHANGE_DAY;
	if (self->last_month != self->month)
		changes |= LF_WORLD_TIME_CHANGE_MONTH;
	if (self->last_year != self->year)
		changes |= LF_WORLD_TIME_CHANGE_YEAR;

	reset_tracking(self);
	return (LfWorldTimeChange)changes;
}

guint64
lf_world_time_to_seconds(LfWorldTime *self)
{
	gint64 total;

	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);

	total = (gint64)SECONDS_PER_YEAR * self->year +
	        (gint64)SECONDS_PER_MONTH * self->month +
	        (gint64)LF_WORLD_TIME_SECONDS_PER_DAY * self->day +
	        (gint64)SECONDS_PER_HOUR * self->hour +
	        (gint64)LF_WORLD_TIME_SECONDS_PER_MINUTE * self->minute +
	        (gint64)(gint)self->second;
	return (guint64)total;
}

/* FromSeconds: years and months are counted off whole days */
void
lf_world_time_from_seconds(
	LfWorldTime *self,
	guint64      seconds
){
	guint64 day_clock;
	guint64 day_number;

	g_return_if_fail(LF_IS_WORLD_TIME(self));

	day_clock = seconds % LF_WORLD_TIME_SECONDS_PER_DAY;
	day_number = seconds / LF_WORLD_TIME_SECONDS_PER_DAY;

	self->second = (gdouble)(day_clock % LF_WORLD_TIME_SECONDS_PER_MINUTE);
	self->minute = (gint)((day_clock % SECONDS_PER_HOUR) / LF_WORLD_TIME_SECONDS_PER_MINUTE);
	self->hour = (gint)(day_clock / SECONDS_PER_HOUR);
	self->year = (gint)(day_number / DAYS_PER_YEAR);
	day_number %= DAYS_PER_YEAR;
	self->month = (gint)(day_number / LF_WORLD_TIME_DAYS_PER_MONTH);
	self->day = (gint)(day_number % LF_WORLD_TIME_DAYS_PER_MONTH);
	reset_tracking(self);
}

guint32
lf_world_time_to_classic(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return (guint32)((lf_world_time_to_seconds(self) - LF_WORLD_TIME_CLASSIC_EPOCH) /
	                 LF_WORLD_TIME_SECONDS_PER_MINUTE);
}

void
lf_world_time_from_classic(
	LfWorldTime *self,
	guint32      minutes
){
	g_return_if_fail(LF_IS_WORLD_TIME(self));
	lf_world_time_from_seconds(self, LF_WORLD_TIME_CLASSIC_EPOCH +
	                           (guint64)minutes * LF_WORLD_TIME_SECONDS_PER_MINUTE);
}

void
lf_world_time_set_classic_start(LfWorldTime *self)
{
	lf_world_time_from_classic(self, LF_WORLD_TIME_CLASSIC_START);
}

gint
lf_world_time_get_minute_of_day(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);
	return self->hour * LF_WORLD_TIME_MINUTES_PER_HOUR + self->minute;
}

gint
lf_world_time_get_day_of_month(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 1);
	return self->day + 1;
}

gint
lf_world_time_get_day_of_year(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 1);
	return self->month * LF_WORLD_TIME_DAYS_PER_MONTH + self->day + 1;
}

LfWorldWeekday
lf_world_time_get_weekday(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_WORLD_WEEKDAY_SUNDAS);
	return (LfWorldWeekday)(self->day % LF_WORLD_TIME_DAYS_PER_WEEK);
}

LfWorldMonth
lf_world_time_get_month_value(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_WORLD_MONTH_MORNING_STAR);
	return (LfWorldMonth)self->month;
}

LfWorldSeason
lf_world_time_get_season(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_WORLD_SEASON_SUMMER);

	switch (self->month) {
	case 11:
	case 0:
	case 1:
		return LF_WORLD_SEASON_WINTER;
	case 2:
	case 3:
	case 4:
		return LF_WORLD_SEASON_SPRING;
	case 5:
	case 6:
	case 7:
		return LF_WORLD_SEASON_SUMMER;
	case 8:
	case 9:
	case 10:
		return LF_WORLD_SEASON_FALL;
	default:
		return LF_WORLD_SEASON_SUMMER;
	}
}

LfClimateSeason
lf_world_time_get_climate_season(LfWorldTime *self)
{
	return lf_world_time_get_season(self) == LF_WORLD_SEASON_WINTER ?
	       LF_CLIMATE_SEASON_WINTER : LF_CLIMATE_SEASON_SUMMER;
}

gboolean
lf_world_time_is_day(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), TRUE);
	return self->hour >= LF_WORLD_TIME_DAWN_HOUR && self->hour < LF_WORLD_TIME_DUSK_HOUR;
}

gboolean
lf_world_time_is_night(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), FALSE);
	return self->hour < LF_WORLD_TIME_DAWN_HOUR || self->hour >= LF_WORLD_TIME_DUSK_HOUR;
}

gboolean
lf_world_time_is_city_lights_on(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), FALSE);
	return self->hour >= LF_WORLD_TIME_LIGHTS_ON_HOUR || self->hour < LF_WORLD_TIME_LIGHTS_OFF_HOUR;
}

LfLunarPhase
lf_world_time_get_lunar_phase(
	LfWorldTime *self,
	gboolean     masser
){
	gint offset;
	gint ratio;

	g_return_val_if_fail(LF_IS_WORLD_TIME(self), LF_LUNAR_PHASE_NONE);

	if (self->year < 0)
		return LF_LUNAR_PHASE_NONE;

	/* 3 aligns Masser's full moon with classic, -1 Secunda's */
	offset = masser ? 3 : -1;
	ratio = (lf_world_time_get_day_of_year(self) + self->year * DAYS_PER_YEAR + offset) % 32;
	if (ratio == 0)
		return LF_LUNAR_PHASE_FULL;
	if (ratio == 16)
		return LF_LUNAR_PHASE_NEW;
	if (ratio <= 5)
		return LF_LUNAR_PHASE_THREE_WANE;
	if (ratio <= 10)
		return LF_LUNAR_PHASE_HALF_WANE;
	if (ratio <= 15)
		return LF_LUNAR_PHASE_ONE_WANE;
	if (ratio <= 22)
		return LF_LUNAR_PHASE_ONE_WAX;
	if (ratio <= 28)
		return LF_LUNAR_PHASE_HALF_WAX;
	return LF_LUNAR_PHASE_THREE_WAX;
}

gfloat
lf_world_time_get_day_fraction(LfWorldTime *self)
{
	gfloat dawn;
	gfloat day_range;

	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0.5f);

	dawn = (gfloat)(LF_WORLD_TIME_DAWN_HOUR * LF_WORLD_TIME_MINUTES_PER_HOUR);
	day_range = (gfloat)(LF_WORLD_TIME_DUSK_HOUR * LF_WORLD_TIME_MINUTES_PER_HOUR) - dawn;
	return ((gfloat)lf_world_time_get_minute_of_day(self) - dawn) / day_range;
}

gfloat
lf_world_time_get_sun_pitch(LfWorldTime *self)
{
	return 180.0f * lf_world_time_get_day_fraction(self);
}

/* the light's forward axis in Unity space, then Z mirrored to engine */
void
lf_world_time_get_sun_direction(
	LfWorldTime *self,
	gfloat      *out_direction
){
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	LfTransform transform;
	gfloat euler[3];
	gfloat unity[3];

	g_return_if_fail(LF_IS_WORLD_TIME(self));
	g_return_if_fail(out_direction != NULL);

	euler[0] = lf_world_time_get_sun_pitch(self);
	euler[1] = SUN_YAW;
	euler[2] = 0.0f;
	lf_transform_unity_trs(zero, euler, NULL, &transform);
	lf_transform_apply(&transform, forward, unity);
	out_direction[0] = unity[0];
	out_direction[1] = unity[1];
	out_direction[2] = -unity[2];
}

gfloat
lf_world_time_get_daylight_scale(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0.0f);

	if (lf_world_time_is_night(self))
		return 0.0f;
	return evaluate_curve(light_curve, G_N_ELEMENTS(light_curve),
	                      lf_world_time_get_day_fraction(self));
}

gint
lf_world_time_get_sky_frame(LfWorldTime *self)
{
	g_return_val_if_fail(LF_IS_WORLD_TIME(self), 0);

	if (lf_world_time_is_night(self))
		return 0;
	return (gint)(evaluate_curve(sky_curve, G_N_ELEMENTS(sky_curve),
	                             lf_world_time_get_day_fraction(self)) * (gfloat)SKY_FRAMES);
}

gint
lf_world_time_get_sky_index(
	LfWorldTime *self,
	gint         sky_base
){
	return sky_base + (gint)lf_world_time_get_season(self);
}
