/*
 * lf-weather.h - regional weather (climate and season), its effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.4).  Daggerfall Unity's WeatherManager,
 * PlayerWeather and Weather/WeatherTable (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/world/weather.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WEATHER_H
#define LF_WEATHER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "rules/lf-random.h"
#include "rules/lf-tables.h"
#include "vfs/lf-vfs.h"
#include "world/lf-world-time.h"

G_BEGIN_DECLS

/**
 * LfWeatherType:
 * @LF_WEATHER_TYPE_SUNNY: clear sky
 * @LF_WEATHER_TYPE_CLOUDY: clouds, no overcast
 * @LF_WEATHER_TYPE_OVERCAST: overcast sky
 * @LF_WEATHER_TYPE_FOG: heavy fog under a rain sky
 * @LF_WEATHER_TYPE_RAIN: rain
 * @LF_WEATHER_TYPE_THUNDER: thunderstorm (rain with lightning)
 * @LF_WEATHER_TYPE_SNOW: snow
 *
 * Daggerfall Unity's WeatherType, ordered by descending pleasantness;
 * the values are stored in saves.  The nicks ("sunny", "thunder") are
 * the names scripts, hooks and data/tables/weather.yaml use.
 */
typedef enum {
	LF_WEATHER_TYPE_SUNNY,
	LF_WEATHER_TYPE_CLOUDY,
	LF_WEATHER_TYPE_OVERCAST,
	LF_WEATHER_TYPE_FOG,
	LF_WEATHER_TYPE_RAIN,
	LF_WEATHER_TYPE_THUNDER,
	LF_WEATHER_TYPE_SNOW
} LfWeatherType;

GType
lf_weather_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEATHER_TYPE (lf_weather_type_get_type())

/**
 * LF_WEATHER_TYPE_COUNT:
 *
 * Number of #LfWeatherType values.
 */
#define LF_WEATHER_TYPE_COUNT (7)

/**
 * LfWeatherClimate:
 * @LF_WEATHER_CLIMATE_DESERT: desert (CLIMATE.PAK 224, 225)
 * @LF_WEATHER_CLIMATE_MOUNTAINS: mountains (226, 230)
 * @LF_WEATHER_CLIMATE_JUNGLE: rainforest (227)
 * @LF_WEATHER_CLIMATE_SWAMP: swamp and the ocean (228, 223)
 * @LF_WEATHER_CLIMATE_SUBTROPICAL: subtropical (229)
 * @LF_WEATHER_CLIMATE_WOODLANDS: woodlands (231, 232)
 *
 * The climates of the weather table (WeatherTable's members).  The
 * values are also the six slots of the daily climate weathers
 * (PlayerWeather.ClimateWeathers), although a pixel's slot is chosen by
 * lf_weather_climate_slot(), which puts mountain woods with the
 * woodlands and the ocean with the desert, as classic does.
 */
typedef enum {
	LF_WEATHER_CLIMATE_DESERT,
	LF_WEATHER_CLIMATE_MOUNTAINS,
	LF_WEATHER_CLIMATE_JUNGLE,
	LF_WEATHER_CLIMATE_SWAMP,
	LF_WEATHER_CLIMATE_SUBTROPICAL,
	LF_WEATHER_CLIMATE_WOODLANDS
} LfWeatherClimate;

GType
lf_weather_climate_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEATHER_CLIMATE (lf_weather_climate_get_type())

/**
 * LF_WEATHER_CLIMATE_COUNT:
 *
 * Number of #LfWeatherClimate values (and climate weather slots).
 */
#define LF_WEATHER_CLIMATE_COUNT (6)

/**
 * LfWeatherSkyStyle:
 * @LF_WEATHER_SKY_STYLE_NORMAL: the season's sky
 * @LF_WEATHER_SKY_STYLE_RAIN1: the first rain sky
 * @LF_WEATHER_SKY_STYLE_RAIN2: the second rain sky
 * @LF_WEATHER_SKY_STYLE_SNOW1: the first snow sky
 * @LF_WEATHER_SKY_STYLE_SNOW2: the second snow sky
 *
 * Daggerfall Unity's WeatherStyle: the values are SKY set offsets from
 * the climate's sky base (#LfClimateSettings.sky_base).
 */
typedef enum {
	LF_WEATHER_SKY_STYLE_NORMAL = 0,
	LF_WEATHER_SKY_STYLE_RAIN1 = 4,
	LF_WEATHER_SKY_STYLE_RAIN2 = 5,
	LF_WEATHER_SKY_STYLE_SNOW1 = 6,
	LF_WEATHER_SKY_STYLE_SNOW2 = 7
} LfWeatherSkyStyle;

GType
lf_weather_sky_style_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEATHER_SKY_STYLE (lf_weather_sky_style_get_type())

/**
 * LfWeatherFogMode:
 * @LF_WEATHER_FOG_MODE_LINEAR: linear between start and end
 * @LF_WEATHER_FOG_MODE_EXPONENTIAL: exp(-density x distance)
 *
 * Unity's FogMode as WeatherManager uses it.
 */
typedef enum {
	LF_WEATHER_FOG_MODE_LINEAR,
	LF_WEATHER_FOG_MODE_EXPONENTIAL
} LfWeatherFogMode;

GType
lf_weather_fog_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WEATHER_FOG_MODE (lf_weather_fog_mode_get_type())

/**
 * LfWeatherFog:
 * @mode: linear or exponential
 * @density: exponential density per engine unit (metre)
 * @start: linear start distance (engine units)
 * @end: linear end distance
 * @exclude_sky: the sky dome is drawn without fog
 *
 * WeatherManager.FogSettings.  Plain value type.
 */
typedef struct {
	LfWeatherFogMode mode;
	gfloat           density;
	gfloat           start;
	gfloat           end;
	gboolean         exclude_sky;
} LfWeatherFog;

#define LF_TYPE_WEATHER (lf_weather_get_type())

G_DECLARE_FINAL_TYPE(LfWeather, lf_weather, LF, WEATHER, GObject)

/**
 * LfWeather:
 *
 * The weather of the world (Daggerfall Unity's WeatherManager without
 * its rendering).  Every game day rolls one weather per weather
 * climate from the table (WeatherManager.SetClimateWeathers, the
 * classic "climate weathers"); outside, the player's pixel takes the
 * weather of its climate's slot (SetWeatherFromWeatherClimateArray), so
 * walking or travelling into another climate changes the weather and a
 * new day may too.  Inside nothing changes until the player is out
 * again (WeatherManager.Update returns early inside).  A changed
 * weather emits #LfWeather::changed and %LF_HOOK_WEATHER_CHANGED
 * (fields "weather", "previous" (nicks), "climate" (#LfWeatherClimate
 * nick), "map-x", "map-y").
 *
 * The derived state is what the rest of the game reads: rain, storm,
 * snow and overcast flags, the sky style (SKY set offset), the fog
 * settings for the active space, the sunlight scale, the music weather
 * and the ambient preset.  Random decisions draw from the session's
 * #LfRandom (deterministic headless).  GPU-free;
 * #LfWeatherView draws the precipitation.
 */

/**
 * LfWeather::changed:
 * @weather: the #LfWeather
 * @current: the new #LfWeatherType
 * @previous: the #LfWeatherType before
 *
 * The active weather changed (also when forced with
 * lf_weather_set_weather()).
 */

/**
 * lf_weather_new:
 * @tables: (nullable): the tables holding "weather", %NULL for the
 *   built-in ones
 * @hooks: (nullable): the bus %LF_HOOK_WEATHER_CHANGED goes to
 *
 * Reads and validates the "weather" table (a season that does not add
 * up to 100 is normalized, as WeatherClimateSeason.Validate does).  A
 * missing table leaves every climate always sunny.
 *
 * Returns: (transfer full): the weather, sunny
 */
LfWeather *
lf_weather_new(
	LfTables  *tables,
	LfHookBus *hooks
);

/**
 * lf_weather_get_for_session:
 * @session: an #LfSession
 *
 * The session's weather: the same as lf_session_get_weather() (kept for
 * the travel lane's callers).  The session creates it with its tables
 * and hooks and updates it every tick (unless `world.weather` is off).
 *
 * Returns: (transfer none) (nullable): the weather
 */
LfWeather *
lf_weather_get_for_session(LfSession *session);

/**
 * lf_weather_set_random:
 * @self: an #LfWeather
 * @random: (nullable): the stream lf_weather_update() rolls from, %NULL
 *   for the session's
 *
 * The session gives the weather a stream of its own (seeded from the
 * session seed), as Daggerfall Unity rolls weather apart from its game
 * random, so the weather's rolls never shift combat, loot or AI rolls.
 */
void
lf_weather_set_random(
	LfWeather *self,
	LfRandom  *random
);

/**
 * lf_weather_climate_from_world:
 * @world_climate: a CLIMATE.PAK value (223-232)
 *
 * WeatherTable.GetWeather's climate mapping.
 *
 * Returns: the weather table climate; unknown values give the woodlands
 */
LfWeatherClimate
lf_weather_climate_from_world(gint world_climate);

/**
 * lf_weather_climate_slot:
 * @world_climate: a CLIMATE.PAK value (223-232)
 *
 * The climate weather slot of a pixel's climate:
 * TravelTimeCalculator.climateIndices as
 * SetWeatherFromWeatherClimateArray uses it (ocean and deserts 0,
 * mountain 1, rainforest 2, swamp 3, subtropical 4, the woods 5).
 *
 * Returns: the slot; unknown values give the woodlands slot
 */
LfWeatherClimate
lf_weather_climate_slot(gint world_climate);

/**
 * lf_weather_is_snow_free_climate:
 * @world_climate: a CLIMATE.PAK value
 *
 * WeatherManager.IsSnowFreeClimate: deserts, rainforest, subtropical.
 *
 * Returns: %TRUE when it never snows there (snowy footsteps, ground)
 */
gboolean
lf_weather_is_snow_free_climate(gint world_climate);

/**
 * lf_weather_get_chance:
 * @self: an #LfWeather
 * @climate: a weather climate
 * @season: a season
 * @type: a weather
 *
 * Returns: the percent chance of @type (normalized table)
 */
gdouble
lf_weather_get_chance(
	LfWeather        *self,
	LfWeatherClimate  climate,
	LfWorldSeason     season,
	LfWeatherType     type
);

/**
 * lf_weather_roll:
 * @self: an #LfWeather
 * @climate: a weather climate
 * @season: a season
 * @random: the random source
 *
 * WeatherClimateSeason.GetWeather: a uniform 0-100 draw walks the
 * cumulative chances in the order sunny, cloudy, overcast, fog, rain,
 * snow, thunder.
 *
 * Returns: the weather
 */
LfWeatherType
lf_weather_roll(
	LfWeather        *self,
	LfWeatherClimate  climate,
	LfWorldSeason     season,
	LfRandom         *random
);

/**
 * lf_weather_roll_climate_weathers:
 * @self: an #LfWeather
 * @season: the season
 * @random: the random source
 *
 * WeatherManager.SetClimateWeathers: a new weather for each of the six
 * slots.  The active weather does not change until the next
 * lf_weather_update() outside (or lf_weather_apply_climate()).
 */
void
lf_weather_roll_climate_weathers(
	LfWeather     *self,
	LfWorldSeason  season,
	LfRandom      *random
);

/**
 * LfWeatherSlotFunc:
 * @weather: the #LfWeather
 * @slot: the climate weather slot to fill
 * @season: the season
 * @user_data: (closure): the data given to lf_weather_set_slot_func()
 *
 * Where a slot's weather comes from instead of the daily roll (M14: the
 * weather fronts of #LfAtmosphere).
 *
 * Returns: an #LfWeatherType, or -1 to roll the slot from the table
 */
typedef gint (*LfWeatherSlotFunc)(LfWeather     *weather,
                                  LfWeatherClimate slot,
                                  LfWorldSeason  season,
                                  gpointer       user_data);

/**
 * lf_weather_set_slot_func:
 * @self: an #LfWeather
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the
 *   slot source, %NULL for the table's daily roll
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced or disposed
 *
 * With a slot function every roll (lf_weather_roll_climate_weathers())
 * asks it first; slots it answers -1 for are rolled as before.
 */
void
lf_weather_set_slot_func(
	LfWeather         *self,
	LfWeatherSlotFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
);

/**
 * lf_weather_refresh_slots:
 * @self: an #LfWeather
 * @season: the season
 *
 * Asks the slot function again (the fronts moved); changed slots are
 * applied at the next lf_weather_update() outside, as a roll is.
 * Nothing happens without a slot function or before the first roll.
 *
 * Returns: %TRUE when a slot changed
 */
gboolean
lf_weather_refresh_slots(
	LfWeather     *self,
	LfWorldSeason  season
);

/**
 * lf_weather_get_climate_weather:
 * @self: an #LfWeather
 * @slot: a slot
 *
 * Returns: the weather rolled for @slot today
 */
LfWeatherType
lf_weather_get_climate_weather(
	LfWeather        *self,
	LfWeatherClimate  slot
);

/**
 * lf_weather_set_climate_weather:
 * @self: an #LfWeather
 * @slot: a slot
 * @type: the weather of the slot
 *
 * Overrides one slot (quests, scripts, tests); applied like a roll.
 */
void
lf_weather_set_climate_weather(
	LfWeather        *self,
	LfWeatherClimate  slot,
	LfWeatherType     type
);

/**
 * lf_weather_apply_climate:
 * @self: an #LfWeather
 * @world_climate: the CLIMATE.PAK value of the player's pixel
 * @random: (nullable): picks the rain or snow sky variant
 *
 * WeatherManager.SetWeatherFromWeatherClimateArray: makes the slot's
 * weather the active one (nothing happens when it already is).
 *
 * Returns: %TRUE when the weather changed
 */
gboolean
lf_weather_apply_climate(
	LfWeather *self,
	gint       world_climate,
	LfRandom  *random
);

/**
 * lf_weather_set_weather:
 * @self: an #LfWeather
 * @type: the new weather
 * @random: (nullable): picks the rain or snow sky variant (50/50, as
 *   SetRainOvercast / SetSnowOvercast); %NULL takes the first one
 *
 * WeatherManager.SetWeather: clears the old state, sets the flags, the
 * sky style and the outdoor fog, then emits #LfWeather::changed and
 * the hook when the type changed.
 */
void
lf_weather_set_weather(
	LfWeather     *self,
	LfWeatherType  type,
	LfRandom      *random
);

/**
 * lf_weather_get_weather:
 * @self: an #LfWeather
 *
 * Returns: the active weather
 */
LfWeatherType
lf_weather_get_weather(LfWeather *self);

/**
 * lf_weather_set_held:
 * @self: an #LfWeather
 * @held: whether the weather stays as it is
 *
 * M21 (U21.5): a held weather is not selected from the player's
 * climate by lf_weather_update() (the daily roll still runs, so the
 * slots are current when the hold ends).  Photo mode holds the weather
 * it set while the world runs on (an online session).
 */
void
lf_weather_set_held(
	LfWeather *self,
	gboolean   held
);

/**
 * lf_weather_get_held:
 * @self: an #LfWeather
 *
 * Returns: whether the weather is held
 */
gboolean
lf_weather_get_held(LfWeather *self);

/**
 * lf_weather_update:
 * @self: an #LfWeather
 * @session: the session (clock, world, maps, random)
 * @delta: seconds (unused: the weather follows the clock, not time)
 *
 * One tick: the first call rolls the climate weathers (as a new game
 * does) unless a saved state was restored; a new day (classic minutes /
 * 1440 grew) rolls them again; outside, the player's pixel climate
 * selects the active weather from its slot.  Inside nothing is
 * applied.
 */
void
lf_weather_update(
	LfWeather *self,
	LfSession *session,
	gdouble    delta
);

/**
 * lf_weather_is_raining:
 * @self: an #LfWeather
 *
 * Returns: %TRUE for rain and thunderstorms
 */
gboolean
lf_weather_is_raining(LfWeather *self);

/**
 * lf_weather_is_storming:
 * @self: an #LfWeather
 *
 * Returns: %TRUE for thunderstorms
 */
gboolean
lf_weather_is_storming(LfWeather *self);

/**
 * lf_weather_is_snowing:
 * @self: an #LfWeather
 *
 * Returns: %TRUE for snow
 */
gboolean
lf_weather_is_snowing(LfWeather *self);

/**
 * lf_weather_is_overcast:
 * @self: an #LfWeather
 *
 * Returns: %TRUE for overcast, fog, rain, thunder and snow
 */
gboolean
lf_weather_is_overcast(LfWeather *self);

/**
 * lf_weather_get_sky_style:
 * @self: an #LfWeather
 *
 * Returns: the sky style of the active weather
 */
LfWeatherSkyStyle
lf_weather_get_sky_style(LfWeather *self);

/**
 * lf_weather_get_sky_index:
 * @self: an #LfWeather
 * @sky_base: the climate's sky base (#LfClimateSettings.sky_base)
 * @season: the season
 *
 * DaggerfallSky.ApplyTimeAndSpace: sky base + the weather style, or
 * sky base + season for the normal style.
 *
 * Returns: the SKY set index (SKYnn.DAT)
 */
gint
lf_weather_get_sky_index(
	LfWeather     *self,
	gint           sky_base,
	LfWorldSeason  season
);

/**
 * lf_weather_shows_night_sky:
 * @self: an #LfWeather
 *
 * Returns: %FALSE in bad weather (DaggerfallSky hides the clear night
 *   sky for any weather style but normal)
 */
gboolean
lf_weather_shows_night_sky(LfWeather *self);

/**
 * lf_weather_get_fog:
 * @self: an #LfWeather
 * @space: the active space
 * @out_fog: (out caller-allocates): the fog
 *
 * WeatherManager's fog: inside buildings and dungeons their own
 * exponential fog (0.001 and 0.005), outside the active weather's
 * (sunny, cloudy and overcast linear to 2400, rain 0.003, snow 0.005,
 * fog 0.05 over the sky too).
 */
void
lf_weather_get_fog(
	LfWeather    *self,
	LfSpace       space,
	LfWeatherFog *out_fog
);

/**
 * lf_weather_get_fog_color:
 * @self: an #LfWeather
 * @space: the active space
 * @sky_rgb: (array fixed-size=3): the sky's clear colour
 *   (lf_weather_read_sky_color())
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the fog colour
 *
 * DaggerfallSky.SetSkyFogColor: grey for exponential fog denser than
 * rain's, else the sky colour; black inside.
 */
void
lf_weather_get_fog_color(
	LfWeather    *self,
	LfSpace       space,
	const guint8 *sky_rgb,
	guint8       *out_rgb
);

/**
 * lf_weather_get_sunlight_scale:
 * @self: an #LfWeather
 * @season: the season
 *
 * WeatherManager.SetSunlightScale: 1, winter 0.65, overcast 0.65, rain
 * 0.45, storm 0.25, snow 0.45 (the weather wins over winter).
 *
 * Returns: the factor for the sun and the exterior daylight
 */
gfloat
lf_weather_get_sunlight_scale(
	LfWeather     *self,
	LfWorldSeason  season
);

/**
 * lf_weather_get_music_weather:
 * @self: an #LfWeather
 *
 * SongManager.UpdatePlayerMusicWeather.
 *
 * Returns: the music weather (overcast for fog, rain for storms)
 */
LfMusicWeather
lf_weather_get_music_weather(LfWeather *self);

/**
 * lf_weather_get_ambient_preset:
 * @self: an #LfWeather
 * @is_day: daytime
 *
 * WeatherManager.SetAmbientEffects: rain, storm, else sunny day or
 * clear night.
 *
 * Returns: the outdoor ambient preset
 */
LfAmbientPreset
lf_weather_get_ambient_preset(
	LfWeather *self,
	gboolean   is_day
);

/**
 * lf_weather_read_sky_color:
 * @vfs: the VFS with ARENA2
 * @sky_index: a SKY set (lf_weather_get_sky_index())
 * @clock: the clock (day frame, night)
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the colour
 * @error: return location for a #GError
 *
 * DaggerfallSky's clear colour (the bottom-left pixel of the west sky,
 * the horizon): by day SKYnn.DAT's frame for the hour with its frame
 * palette (afternoon frames replay backwards with the halves swapped);
 * at night the NITEnnI0.IMG of the sky set's climate family.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND without the file
 */
gboolean
lf_weather_read_sky_color(
	LfVfs        *vfs,
	gint          sky_index,
	LfWorldTime  *clock,
	guint8       *out_rgb,
	GError      **error
);

/**
 * lf_weather_save_state:
 * @self: an #LfWeather
 *
 * Returns: (transfer full): `a{sv}`: "weather", "sky-style", "slots"
 *   (`ai`), "day" (`x`, the last rolled day), "initialized"
 */
GVariant *
lf_weather_save_state(LfWeather *self);

/**
 * lf_weather_restore_state:
 * @self: an #LfWeather
 * @state: a state from lf_weather_save_state()
 * @error: return location for a #GError
 *
 * Validates everything before applying; nothing changes on failure.
 * The restored weather emits no hook (WeatherManager on load sets it
 * silently for the presentation).
 *
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_weather_restore_state(
	LfWeather  *self,
	GVariant   *state,
	GError    **error
);

G_END_DECLS

#endif /* LF_WEATHER_H */
