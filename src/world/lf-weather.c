/*
 * lf-weather.c - regional weather (climate and season), its effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * Weather/Weather.cs (WeatherType, WeatherClimateSeason.GetWeather,
 * WeatherTable.GetWeather), WeatherManager.cs (SetWeather, the fog
 * settings, SetSunlightScale, SetAmbientEffects, SetClimateWeathers,
 * SetWeatherFromWeatherClimateArray, IsSnowFreeClimate), PlayerEntity's
 * daily climate weather roll, DaggerfallSky's sky index and clear
 * colour and SongManager's music weather.  The chances live in
 * data/tables/weather.yaml.  See docs/world/weather.org and
 * docs/licenses.org.
 */

#include "librefall.h"
#include "world/lf-weather.h"

#include <math.h>
#include <string.h>

/* applied_slot after a restore: adopt the next pixel's slot silently */
#define RESTORED_SLOT (-2)

/* classic minutes per day */
#define MINUTES_PER_DAY (1440)

/* WeatherManager's sunlight factors */
#define SUNLIGHT_DEFAULT  (1.0f)
#define SUNLIGHT_WINTER   (0.65f)
#define SUNLIGHT_OVERCAST (0.65f)
#define SUNLIGHT_RAIN     (0.45f)
#define SUNLIGHT_STORM    (0.25f)
#define SUNLIGHT_SNOW     (0.45f)

/* WeatherManager's fog settings (Unity units are metres, as ours) */
#define FOG_LINEAR_END     (2400.0f)
#define FOG_RAIN_DENSITY   (0.003f)
#define FOG_SNOW_DENSITY   (0.005f)
#define FOG_HEAVY_DENSITY  (0.05f)
#define FOG_INTERIOR       (0.001f)
#define FOG_DUNGEON        (0.005f)

G_DEFINE_ENUM_TYPE(LfWeatherType, lf_weather_type,
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_SUNNY, "sunny"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_CLOUDY, "cloudy"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_OVERCAST, "overcast"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_FOG, "fog"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_RAIN, "rain"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_THUNDER, "thunder"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_TYPE_SNOW, "snow"))

G_DEFINE_ENUM_TYPE(LfWeatherClimate, lf_weather_climate,
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_DESERT, "desert"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_MOUNTAINS, "mountains"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_JUNGLE, "jungle"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_SWAMP, "swamp"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_SUBTROPICAL, "subtropical"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_CLIMATE_WOODLANDS, "woodlands"))

G_DEFINE_ENUM_TYPE(LfWeatherSkyStyle, lf_weather_sky_style,
	G_DEFINE_ENUM_VALUE(LF_WEATHER_SKY_STYLE_NORMAL, "normal"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_SKY_STYLE_RAIN1, "rain1"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_SKY_STYLE_RAIN2, "rain2"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_SKY_STYLE_SNOW1, "snow1"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_SKY_STYLE_SNOW2, "snow2"))

G_DEFINE_ENUM_TYPE(LfWeatherFogMode, lf_weather_fog_mode,
	G_DEFINE_ENUM_VALUE(LF_WEATHER_FOG_MODE_LINEAR, "linear"),
	G_DEFINE_ENUM_VALUE(LF_WEATHER_FOG_MODE_EXPONENTIAL, "exponential"))

/* the season keys of the table, by LfWorldSeason */
static const gchar *const season_keys[4] = { "fall", "spring", "summer", "winter" };

/*
 * the order WeatherClimateSeason.CompileOdds walks the chances in (snow
 * before thunder, unlike the enum)
 */
static const LfWeatherType roll_order[LF_WEATHER_TYPE_COUNT] = {
	LF_WEATHER_TYPE_SUNNY,
	LF_WEATHER_TYPE_CLOUDY,
	LF_WEATHER_TYPE_OVERCAST,
	LF_WEATHER_TYPE_FOG,
	LF_WEATHER_TYPE_RAIN,
	LF_WEATHER_TYPE_SNOW,
	LF_WEATHER_TYPE_THUNDER
};

/* TravelTimeCalculator.climateIndices: CLIMATE.PAK - 223 to the slot */
static const LfWeatherClimate climate_slots[10] = {
	LF_WEATHER_CLIMATE_DESERT,       /* ocean */
	LF_WEATHER_CLIMATE_DESERT,       /* desert */
	LF_WEATHER_CLIMATE_DESERT,       /* desert 2 */
	LF_WEATHER_CLIMATE_MOUNTAINS,    /* mountain */
	LF_WEATHER_CLIMATE_JUNGLE,       /* rainforest */
	LF_WEATHER_CLIMATE_SWAMP,        /* swamp */
	LF_WEATHER_CLIMATE_SUBTROPICAL,  /* subtropical */
	LF_WEATHER_CLIMATE_WOODLANDS,    /* mountain woods */
	LF_WEATHER_CLIMATE_WOODLANDS,    /* woodlands */
	LF_WEATHER_CLIMATE_WOODLANDS     /* haunted woodlands */
};

struct _LfWeather {
	GObject            parent_instance;

	LfHookBus         *hooks;      /* owned, nullable */
	/* percent chances [climate][season][type], normalized to 100 */
	gdouble            chances[LF_WEATHER_CLIMATE_COUNT][4][LF_WEATHER_TYPE_COUNT];

	LfWeatherType      weather;
	LfWeatherSkyStyle  sky_style;
	LfWeatherType      slots[LF_WEATHER_CLIMATE_COUNT];
	gboolean           initialized;      /* climate weathers rolled once */
	gboolean           pending;          /* apply the slots at the next update outside */
	gint64             last_day;         /* classic day of the last roll */
	gint               applied_slot;     /* -1 before the first application,
	                                        RESTORED_SLOT after a restore */
	gint               map_x;            /* the player's pixel, for the hook */
	gint               map_y;

	LfRandom          *random;           /* owned, nullable: the session's */

	gboolean           held;             /* M21: photo mode keeps the weather as set */

	/* M14 U14.2: where the slots come from instead of the daily roll */
	LfWeatherSlotFunc  slot_func;
	gpointer           slot_data;
	GDestroyNotify     slot_destroy;
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfWeather, lf_weather, G_TYPE_OBJECT)

static void
lf_weather_dispose(GObject *object)
{
	LfWeather *self;

	self = LF_WEATHER(object);
	g_clear_object(&self->hooks);
	g_clear_object(&self->random);
	lf_weather_set_slot_func(self, NULL, NULL, NULL);
	G_OBJECT_CLASS(lf_weather_parent_class)->dispose(object);
}

static void
lf_weather_class_init(LfWeatherClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_weather_dispose;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
	                                       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                       G_TYPE_NONE, 2, LF_TYPE_WEATHER_TYPE,
	                                       LF_TYPE_WEATHER_TYPE);
}

static void
lf_weather_init(LfWeather *self)
{
	guint c;
	guint s;

	/* without a table every climate is always sunny */
	for (c = 0; c < LF_WEATHER_CLIMATE_COUNT; c++) {
		for (s = 0; s < 4; s++)
			self->chances[c][s][LF_WEATHER_TYPE_SUNNY] = 100.0;
		self->slots[c] = LF_WEATHER_TYPE_SUNNY;
	}
	self->weather = LF_WEATHER_TYPE_SUNNY;
	self->sky_style = LF_WEATHER_SKY_STYLE_NORMAL;
	self->applied_slot = -1;
	self->last_day = -1;
}

/*
 * load_table:
 * Reads every climate/season from the "weather" table.  A season whose
 * chances do not add up to 100 is scaled (WeatherClimateSeason.Validate);
 * an empty or missing season stays always sunny.
 */
static void
load_table(
	LfWeather *self,
	LfTables  *tables
){
	guint c;
	guint s;
	guint t;

	if (tables == NULL || !lf_tables_has_table(tables, "weather")) {
		g_warning("weather: no \"weather\" table; it is always sunny");
		return;
	}

	for (c = 0; c < LF_WEATHER_CLIMATE_COUNT; c++) {
		const gchar *climate;

		climate = lf_enum_to_nick(LF_TYPE_WEATHER_CLIMATE, (gint)c);
		for (s = 0; s < 4; s++) {
			gdouble values[LF_WEATHER_TYPE_COUNT];
			gdouble total;

			total = 0.0;
			for (t = 0; t < LF_WEATHER_TYPE_COUNT; t++) {
				g_autofree gchar *path = NULL;
				gdouble value;

				path = g_strdup_printf("climates/%s/%s/%s", climate, season_keys[s],
				                       lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)t));
				value = 0.0;
				if (!lf_tables_lookup_double(tables, "weather", path, &value) || value < 0.0)
					value = 0.0;
				values[t] = value;
				total += value;
			}
			if (total <= 0.0)
				continue;
			if (fabs(total - 100.0) >= 0.1)
				g_warning("weather: %s %s adds up to %g, normalizing", climate,
				          season_keys[s], total);
			for (t = 0; t < LF_WEATHER_TYPE_COUNT; t++)
				self->chances[c][s][t] = values[t] * 100.0 / total;
		}
	}
}

LfWeather *
lf_weather_new(
	LfTables  *tables,
	LfHookBus *hooks
){
	LfWeather *self;

	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfWeather *)g_object_new(LF_TYPE_WEATHER, NULL);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	load_table(self, tables != NULL ? tables : lf_tables_get_default());
	return self;
}

/* the session owns its weather (lf_session_get_weather()) */
LfWeather *
lf_weather_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return lf_session_get_weather(session);
}

void
lf_weather_set_random(
	LfWeather *self,
	LfRandom  *random
){
	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail(random == NULL || LF_IS_RANDOM(random));

	g_set_object(&self->random, random);
}

/* --- climates --- */

LfWeatherClimate
lf_weather_climate_from_world(gint world_climate)
{
	switch (world_climate) {
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
		return LF_WEATHER_CLIMATE_DESERT;
	case LF_CLIMATE_MOUNTAIN:
	case LF_CLIMATE_MOUNTAIN_WOODS:
		return LF_WEATHER_CLIMATE_MOUNTAINS;
	case LF_CLIMATE_RAINFOREST:
		return LF_WEATHER_CLIMATE_JUNGLE;
	case LF_CLIMATE_OCEAN:
	case LF_CLIMATE_SWAMP:
		return LF_WEATHER_CLIMATE_SWAMP;
	case LF_CLIMATE_SUBTROPICAL:
		return LF_WEATHER_CLIMATE_SUBTROPICAL;
	case LF_CLIMATE_WOODLANDS:
	case LF_CLIMATE_HAUNTED_WOODLANDS:
	default:
		return LF_WEATHER_CLIMATE_WOODLANDS;
	}
}

LfWeatherClimate
lf_weather_climate_slot(gint world_climate)
{
	if (world_climate < LF_CLIMATE_OCEAN || world_climate > LF_CLIMATE_HAUNTED_WOODLANDS)
		return LF_WEATHER_CLIMATE_WOODLANDS;
	return climate_slots[world_climate - LF_CLIMATE_OCEAN];
}

gboolean
lf_weather_is_snow_free_climate(gint world_climate)
{
	switch (world_climate) {
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
	case LF_CLIMATE_RAINFOREST:
	case LF_CLIMATE_SUBTROPICAL:
		return TRUE;
	default:
		return FALSE;
	}
}

/* clamps the enum arguments the table is indexed with */
static gboolean
valid_cell(
	LfWeatherClimate climate,
	LfWorldSeason    season
){
	return (guint)climate < LF_WEATHER_CLIMATE_COUNT && (guint)season < 4;
}

gdouble
lf_weather_get_chance(
	LfWeather        *self,
	LfWeatherClimate  climate,
	LfWorldSeason     season,
	LfWeatherType     type
){
	g_return_val_if_fail(LF_IS_WEATHER(self), 0.0);

	if (!valid_cell(climate, season) || (guint)type >= LF_WEATHER_TYPE_COUNT)
		return 0.0;
	return self->chances[climate][season][type];
}

/*
 * lf_weather_roll:
 * WeatherClimateSeason.GetWeather with Random.Range(0f, 100f).
 */
LfWeatherType
lf_weather_roll(
	LfWeather        *self,
	LfWeatherClimate  climate,
	LfWorldSeason     season,
	LfRandom         *random
){
	gdouble rand;
	guint i;

	g_return_val_if_fail(LF_IS_WEATHER(self), LF_WEATHER_TYPE_SUNNY);
	g_return_val_if_fail(LF_IS_RANDOM(random), LF_WEATHER_TYPE_SUNNY);

	if (!valid_cell(climate, season))
		return LF_WEATHER_TYPE_SUNNY;

	rand = (gdouble)lf_random_float_range(random, 0.0f, 100.0f);
	for (i = 0; i < LF_WEATHER_TYPE_COUNT; i++) {
		rand -= self->chances[climate][season][roll_order[i]];
		if (rand <= 0.0)
			return roll_order[i];
	}
	/* rounding left a sliver: DFU logs and returns sunny */
	return LF_WEATHER_TYPE_SUNNY;
}

void
lf_weather_roll_climate_weathers(
	LfWeather     *self,
	LfWorldSeason  season,
	LfRandom      *random
){
	guint slot;

	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail(LF_IS_RANDOM(random));

	for (slot = 0; slot < LF_WEATHER_CLIMATE_COUNT; slot++) {
		gint given;

		/* a slot function (the weather fronts) wins over the table */
		given = self->slot_func != NULL ?
		        self->slot_func(self, (LfWeatherClimate)slot, season, self->slot_data) : -1;
		if (given >= 0 && given < LF_WEATHER_TYPE_COUNT)
			self->slots[slot] = (LfWeatherType)given;
		else
			self->slots[slot] = lf_weather_roll(self, (LfWeatherClimate)slot, season, random);
	}
	self->initialized = TRUE;
	self->pending = TRUE;
}

/* documented in lf-weather.h */
void
lf_weather_set_slot_func(
	LfWeather         *self,
	LfWeatherSlotFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	GDestroyNotify old_destroy;
	gpointer old_data;

	g_return_if_fail(LF_IS_WEATHER(self));

	old_destroy = self->slot_destroy;
	old_data = self->slot_data;
	self->slot_func = func;
	self->slot_data = user_data;
	self->slot_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy(old_data);
}

/* documented in lf-weather.h */
gboolean
lf_weather_refresh_slots(
	LfWeather     *self,
	LfWorldSeason  season
){
	gboolean changed;
	guint slot;

	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	if (self->slot_func == NULL || !self->initialized)
		return FALSE;
	changed = FALSE;
	for (slot = 0; slot < LF_WEATHER_CLIMATE_COUNT; slot++) {
		gint given;

		given = self->slot_func(self, (LfWeatherClimate)slot, season, self->slot_data);
		if (given < 0 || given >= LF_WEATHER_TYPE_COUNT || self->slots[slot] == (LfWeatherType)given)
			continue;
		self->slots[slot] = (LfWeatherType)given;
		changed = TRUE;
	}
	if (changed)
		self->pending = TRUE;
	return changed;
}

LfWeatherType
lf_weather_get_climate_weather(
	LfWeather        *self,
	LfWeatherClimate  slot
){
	g_return_val_if_fail(LF_IS_WEATHER(self), LF_WEATHER_TYPE_SUNNY);

	if ((guint)slot >= LF_WEATHER_CLIMATE_COUNT)
		return LF_WEATHER_TYPE_SUNNY;
	return self->slots[slot];
}

void
lf_weather_set_climate_weather(
	LfWeather        *self,
	LfWeatherClimate  slot,
	LfWeatherType     type
){
	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail((guint)slot < LF_WEATHER_CLIMATE_COUNT);
	g_return_if_fail((guint)type < LF_WEATHER_TYPE_COUNT);

	self->slots[slot] = type;
	self->pending = TRUE;
}

/* --- the active weather --- */

static void
emit_changed(
	LfWeather     *self,
	LfWeatherType  previous
){
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, self->weather, previous);

	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_WEATHER_CHANGED) > 0) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_WEATHER_CHANGED);
		lf_hook_event_set_string(event, "weather",
		                         lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)self->weather));
		lf_hook_event_set_string(event, "previous",
		                         lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)previous));
		if (self->applied_slot >= 0)
			lf_hook_event_set_string(event, "climate",
			                         lf_enum_to_nick(LF_TYPE_WEATHER_CLIMATE,
			                                         self->applied_slot));
		lf_hook_event_set_int(event, "map-x", self->map_x);
		lf_hook_event_set_int(event, "map-y", self->map_y);
		lf_hook_bus_emit(self->hooks, event);
	}
}

/*
 * lf_weather_set_weather:
 * WeatherManager.SetWeather: ClearAllWeather, then the type's state.
 * The flags and the fog are derived from the type on demand, so only
 * the sky style is stored.
 */
void
lf_weather_set_weather(
	LfWeather     *self,
	LfWeatherType  type,
	LfRandom      *random
){
	LfWeatherType previous;
	gboolean second;

	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail((guint)type < LF_WEATHER_TYPE_COUNT);
	g_return_if_fail(random == NULL || LF_IS_RANDOM(random));

	previous = self->weather;

	/* SetRainOvercast / SetSnowOvercast: Random.Range(0f, 1f) > 0.5f */
	second = random != NULL && lf_random_float_range(random, 0.0f, 1.0f) > 0.5f;
	switch (type) {
	case LF_WEATHER_TYPE_FOG:
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		self->sky_style = second ? LF_WEATHER_SKY_STYLE_RAIN2 : LF_WEATHER_SKY_STYLE_RAIN1;
		break;
	case LF_WEATHER_TYPE_SNOW:
		self->sky_style = second ? LF_WEATHER_SKY_STYLE_SNOW2 : LF_WEATHER_SKY_STYLE_SNOW1;
		break;
	case LF_WEATHER_TYPE_SUNNY:
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
	default:
		self->sky_style = LF_WEATHER_SKY_STYLE_NORMAL;
		break;
	}
	self->weather = type;

	g_debug("weather: %s -> %s", lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)previous),
	        lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)type));
	if (previous != type)
		emit_changed(self, previous);
}

LfWeatherType
lf_weather_get_weather(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), LF_WEATHER_TYPE_SUNNY);

	return self->weather;
}

gboolean
lf_weather_apply_climate(
	LfWeather *self,
	gint       world_climate,
	LfRandom  *random
){
	LfWeatherClimate slot;
	LfWeatherType next;

	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	slot = lf_weather_climate_slot(world_climate);
	self->applied_slot = (gint)slot;
	self->pending = FALSE;
	next = self->slots[slot];
	if (next == self->weather)
		return FALSE;
	lf_weather_set_weather(self, next, random);
	return TRUE;
}

/*
 * lf_weather_update:
 * PlayerEntity's daily roll (daysPast > 0) and WeatherManager's
 * UpdateFromClimateArrayCheck, which only runs outside.  A clock set
 * backwards (a loaded save) only rewinds the day counter.
 */
void
lf_weather_update(
	LfWeather *self,
	LfSession *session,
	gdouble    delta
){
	LfWorldTime *clock;
	LfRandom *random;
	LfWorld *world;
	LfMapsFile *maps;
	gint64 day;
	gint map_x;
	gint map_y;
	gint climate;
	LfWeatherClimate slot;

	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail(LF_IS_SESSION(session));
	(void)delta;

	clock = lf_session_get_world_time(session);
	random = self->random != NULL ? self->random : lf_session_get_random(session);
	if (clock == NULL || random == NULL)
		return;

	/* --- 1. the daily climate weathers --- */
	day = (gint64)(lf_world_time_to_classic(clock) / MINUTES_PER_DAY);
	if (!self->initialized || day > self->last_day) {
		lf_weather_roll_climate_weathers(self, lf_world_time_get_season(clock), random);
		self->last_day = day;
	} else if (day < self->last_day) {
		self->last_day = day;
	}

	/* --- 2. outside only: the pixel's climate selects the weather --- */
	if (self->held)
		return;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return;
	if (!lf_world_get_map_pixel(world, &map_x, &map_y))
		return;
	maps = lf_world_get_maps(world);
	climate = maps != NULL ? lf_maps_file_get_climate_index(maps, map_x, map_y) : -1;
	if (climate < 0)
		climate = LF_CLIMATE_DEFAULT;
	slot = lf_weather_climate_slot(climate);

	self->map_x = map_x;
	self->map_y = map_y;
	/* after a restore the saved weather stands until something changes */
	if (self->applied_slot == RESTORED_SLOT) {
		self->applied_slot = (gint)slot;
		if (!self->pending)
			return;
	}
	if (self->pending || (gint)slot != self->applied_slot)
		lf_weather_apply_climate(self, climate, random);
}

/* --- derived state --- */

gboolean
lf_weather_is_raining(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	return self->weather == LF_WEATHER_TYPE_RAIN || self->weather == LF_WEATHER_TYPE_THUNDER;
}

gboolean
lf_weather_is_storming(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	return self->weather == LF_WEATHER_TYPE_THUNDER;
}

gboolean
lf_weather_is_snowing(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	return self->weather == LF_WEATHER_TYPE_SNOW;
}

gboolean
lf_weather_is_overcast(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	return self->weather >= LF_WEATHER_TYPE_OVERCAST;
}

LfWeatherSkyStyle
lf_weather_get_sky_style(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), LF_WEATHER_SKY_STYLE_NORMAL);

	return self->sky_style;
}

gint
lf_weather_get_sky_index(
	LfWeather     *self,
	gint           sky_base,
	LfWorldSeason  season
){
	g_return_val_if_fail(LF_IS_WEATHER(self), sky_base);

	if (self->sky_style == LF_WEATHER_SKY_STYLE_NORMAL)
		return sky_base + (gint)season;
	return sky_base + (gint)self->sky_style;
}

gboolean
lf_weather_shows_night_sky(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), TRUE);

	return self->sky_style == LF_WEATHER_SKY_STYLE_NORMAL;
}

static void
set_fog(
	LfWeatherFog     *fog,
	LfWeatherFogMode  mode,
	gfloat            density,
	gfloat            end,
	gboolean          exclude_sky
){
	fog->mode = mode;
	fog->density = density;
	fog->start = 0.0f;
	fog->end = end;
	fog->exclude_sky = exclude_sky;
}

void
lf_weather_get_fog(
	LfWeather    *self,
	LfSpace       space,
	LfWeatherFog *out_fog
){
	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail(out_fog != NULL);

	/* OnTransitionToInterior / OnTransitionToDungeon */
	if (space == LF_SPACE_INTERIOR) {
		set_fog(out_fog, LF_WEATHER_FOG_MODE_EXPONENTIAL, FOG_INTERIOR, 0.0f, FALSE);
		return;
	}
	if (space == LF_SPACE_DUNGEON) {
		set_fog(out_fog, LF_WEATHER_FOG_MODE_EXPONENTIAL, FOG_DUNGEON, 0.0f, FALSE);
		return;
	}

	switch (self->weather) {
	case LF_WEATHER_TYPE_FOG:
		set_fog(out_fog, LF_WEATHER_FOG_MODE_EXPONENTIAL, FOG_HEAVY_DENSITY, 0.0f, FALSE);
		break;
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		set_fog(out_fog, LF_WEATHER_FOG_MODE_EXPONENTIAL, FOG_RAIN_DENSITY, 0.0f, TRUE);
		break;
	case LF_WEATHER_TYPE_SNOW:
		set_fog(out_fog, LF_WEATHER_FOG_MODE_EXPONENTIAL, FOG_SNOW_DENSITY, 0.0f, TRUE);
		break;
	case LF_WEATHER_TYPE_SUNNY:
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
	default:
		set_fog(out_fog, LF_WEATHER_FOG_MODE_LINEAR, 0.0f, FOG_LINEAR_END, TRUE);
		break;
	}
}

void
lf_weather_get_fog_color(
	LfWeather    *self,
	LfSpace       space,
	const guint8 *sky_rgb,
	guint8       *out_rgb
){
	LfWeatherFog fog;

	g_return_if_fail(LF_IS_WEATHER(self));
	g_return_if_fail(sky_rgb != NULL && out_rgb != NULL);

	if (space == LF_SPACE_INTERIOR || space == LF_SPACE_DUNGEON) {
		out_rgb[0] = out_rgb[1] = out_rgb[2] = 0;
		return;
	}
	lf_weather_get_fog(self, space, &fog);
	if (fog.mode == LF_WEATHER_FOG_MODE_EXPONENTIAL && fog.density > FOG_RAIN_DENSITY) {
		/* Unity's Color.gray */
		out_rgb[0] = out_rgb[1] = out_rgb[2] = 127;
		return;
	}
	out_rgb[0] = sky_rgb[0];
	out_rgb[1] = sky_rgb[1];
	out_rgb[2] = sky_rgb[2];
}

gfloat
lf_weather_get_sunlight_scale(
	LfWeather     *self,
	LfWorldSeason  season
){
	gfloat scale;

	g_return_val_if_fail(LF_IS_WEATHER(self), SUNLIGHT_DEFAULT);

	scale = season == LF_WORLD_SEASON_WINTER ? SUNLIGHT_WINTER : SUNLIGHT_DEFAULT;
	if (lf_weather_is_raining(self) && !lf_weather_is_storming(self))
		scale = SUNLIGHT_RAIN;
	else if (lf_weather_is_storming(self))
		scale = SUNLIGHT_STORM;
	else if (lf_weather_is_snowing(self))
		scale = SUNLIGHT_SNOW;
	else if (lf_weather_is_overcast(self))
		scale = SUNLIGHT_OVERCAST;
	return scale;
}

LfMusicWeather
lf_weather_get_music_weather(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), LF_MUSIC_WEATHER_SUNNY);

	switch (self->weather) {
	case LF_WEATHER_TYPE_CLOUDY:
		return LF_MUSIC_WEATHER_CLOUDY;
	case LF_WEATHER_TYPE_OVERCAST:
	case LF_WEATHER_TYPE_FOG:
		return LF_MUSIC_WEATHER_OVERCAST;
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		return LF_MUSIC_WEATHER_RAIN;
	case LF_WEATHER_TYPE_SNOW:
		return LF_MUSIC_WEATHER_SNOW;
	case LF_WEATHER_TYPE_SUNNY:
	default:
		return LF_MUSIC_WEATHER_SUNNY;
	}
}

LfAmbientPreset
lf_weather_get_ambient_preset(
	LfWeather *self,
	gboolean   is_day
){
	g_return_val_if_fail(LF_IS_WEATHER(self), LF_AMBIENT_PRESET_NONE);

	if (lf_weather_is_storming(self))
		return LF_AMBIENT_PRESET_STORM;
	if (lf_weather_is_raining(self))
		return LF_AMBIENT_PRESET_RAIN;
	return is_day ? LF_AMBIENT_PRESET_SUNNY_DAY : LF_AMBIENT_PRESET_CLEAR_NIGHT;
}

/* --- sky colour --- */

/* the night sky image of a sky set (DaggerfallSky.LoadVanillaNightSky) */
static gint
night_sky_for(gint sky_index)
{
	if (sky_index >= 0 && sky_index <= 7)
		return 3;
	if (sky_index >= 8 && sky_index <= 15)
		return 1;
	if (sky_index >= 16 && sky_index <= 23)
		return 2;
	return 0;
}

/* the colour of an indexed image's bottom-left pixel */
static void
bottom_left(
	LfIndexedImage *image,
	LfPalette      *palette,
	guint8         *out_rgb
){
	const guint8 *pixels;
	gsize size;
	gsize offset;

	pixels = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), &size);
	offset = (gsize)(lf_indexed_image_get_height(image) - 1) *
	         (gsize)lf_indexed_image_get_width(image);
	if (pixels == NULL || offset >= size) {
		out_rgb[0] = out_rgb[1] = out_rgb[2] = 0;
		return;
	}
	lf_palette_get_color(palette, pixels[offset], &out_rgb[0], &out_rgb[1], &out_rgb[2]);
}

static gboolean
read_night_color(
	LfVfs   *vfs,
	gint     sky_index,
	guint8  *out_rgb,
	GError **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) palette_bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(LfPalette) external = NULL;
	LfPalette *palette;
	const gchar *palette_name;

	name = g_strdup_printf("NITE%02dI0.IMG", night_sky_for(sky_index));
	bytes = lf_vfs_map_arena2(vfs, name, error);
	if (bytes == NULL)
		return FALSE;
	img = lf_img_file_new_from_bytes(bytes, name, error);
	if (img == NULL)
		return FALSE;
	palette = lf_img_file_get_palette(img);
	if (palette == NULL) {
		palette_name = lf_img_file_palette_name_for(name);
		if (palette_name == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no palette", name);
			return FALSE;
		}
		palette_bytes = lf_vfs_map_arena2(vfs, palette_name, error);
		if (palette_bytes == NULL)
			return FALSE;
		external = lf_palette_new_from_bytes(palette_bytes, 1, error);
		if (external == NULL)
			return FALSE;
		palette = external;
	}
	image = lf_img_file_get_image(img);
	if (image == NULL || lf_indexed_image_get_width(image) == 0 ||
	    lf_indexed_image_get_height(image) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is empty", name);
		return FALSE;
	}
	bottom_left(image, palette, out_rgb);
	return TRUE;
}

/*
 * lf_weather_read_sky_color:
 * DaggerfallSky.LoadVanillaDaySky / LoadVanillaNightSky's clearColor.
 * Afternoon frames (32 and up) are drawn as frame 63 - n with east and
 * west swapped, so the west horizon then comes from the east record.
 */
gboolean
lf_weather_read_sky_color(
	LfVfs        *vfs,
	gint          sky_index,
	LfWorldTime  *clock,
	guint8       *out_rgb,
	GError      **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSkyFile) sky = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	gint frame;
	guint record;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), FALSE);
	g_return_val_if_fail(out_rgb != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (sky_index < 0 || sky_index > 99) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sky set %d", sky_index);
		return FALSE;
	}
	if (lf_world_time_is_night(clock))
		return read_night_color(vfs, sky_index, out_rgb, error);

	name = lf_sky_file_index_to_filename((guint)sky_index);
	bytes = lf_vfs_map_arena2(vfs, name, error);
	if (bytes == NULL)
		return FALSE;
	sky = lf_sky_file_new_from_bytes(bytes, error);
	if (sky == NULL)
		return FALSE;

	frame = lf_world_time_get_sky_frame(clock);
	record = 1;
	if (frame >= LF_SKY_FRAME_COUNT) {
		frame = 2 * LF_SKY_FRAME_COUNT - 1 - frame;
		record = 0;
	}
	frame = CLAMP(frame, 0, LF_SKY_FRAME_COUNT - 1);

	palette = lf_sky_file_get_palette(sky, (guint)frame, error);
	if (palette == NULL)
		return FALSE;
	image = lf_sky_file_get_frame(sky, record, (guint)frame, error);
	if (image == NULL)
		return FALSE;
	bottom_left(image, palette, out_rgb);
	return TRUE;
}

/* --- saves --- */

GVariant *
lf_weather_save_state(LfWeather *self)
{
	GVariantBuilder builder;
	GVariantBuilder slots;
	guint i;

	g_return_val_if_fail(LF_IS_WEATHER(self), NULL);

	g_variant_builder_init(&slots, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_WEATHER_CLIMATE_COUNT; i++)
		g_variant_builder_add(&slots, "i", (gint32)self->slots[i]);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "weather", g_variant_new_int32((gint32)self->weather));
	g_variant_builder_add(&builder, "{sv}", "sky-style",
	                      g_variant_new_int32((gint32)self->sky_style));
	g_variant_builder_add(&builder, "{sv}", "slots", g_variant_builder_end(&slots));
	g_variant_builder_add(&builder, "{sv}", "day", g_variant_new_int64(self->last_day));
	g_variant_builder_add(&builder, "{sv}", "initialized",
	                      g_variant_new_boolean(self->initialized));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a stored weather type, or -1 */
static gint
checked_type(gint32 value)
{
	return value >= 0 && value < LF_WEATHER_TYPE_COUNT ? (gint)value : -1;
}

gboolean
lf_weather_restore_state(
	LfWeather  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GVariant) slots = NULL;
	LfWeatherType values[LF_WEATHER_CLIMATE_COUNT];
	gint32 weather;
	gint32 style;
	gint64 day;
	gboolean initialized;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- 1. stage and validate --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "weather", "i", &weather) ||
	    !g_variant_lookup(state, "sky-style", "i", &style) ||
	    !g_variant_lookup(state, "day", "x", &day) ||
	    !g_variant_lookup(state, "initialized", "b", &initialized)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "weather state: missing fields");
		return FALSE;
	}
	slots = g_variant_lookup_value(state, "slots", G_VARIANT_TYPE("ai"));
	n = slots != NULL ? g_variant_n_children(slots) : 0;
	if (n != LF_WEATHER_CLIMATE_COUNT || checked_type(weather) < 0 ||
	    (style != LF_WEATHER_SKY_STYLE_NORMAL && (style < LF_WEATHER_SKY_STYLE_RAIN1 ||
	                                              style > LF_WEATHER_SKY_STYLE_SNOW2))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "weather state: bad values");
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		gint32 value;

		g_variant_get_child(slots, i, "i", &value);
		if (checked_type(value) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "weather state: bad slot %" G_GSIZE_FORMAT, i);
			return FALSE;
		}
		values[i] = (LfWeatherType)value;
	}

	/* --- 2. apply (silently, as a load does) --- */
	memcpy(self->slots, values, sizeof(values));
	self->weather = (LfWeatherType)weather;
	self->sky_style = (LfWeatherSkyStyle)style;
	self->last_day = day;
	self->initialized = initialized;
	self->pending = FALSE;
	self->applied_slot = RESTORED_SLOT;
	return TRUE;
}

void
lf_weather_set_held(
	LfWeather *self,
	gboolean   held
){
	g_return_if_fail(LF_IS_WEATHER(self));

	self->held = !!held;
}

gboolean
lf_weather_get_held(LfWeather *self)
{
	g_return_val_if_fail(LF_IS_WEATHER(self), FALSE);

	return self->held;
}
