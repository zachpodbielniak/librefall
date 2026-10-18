/*
 * lf-script-api-weather.c - lf.weather.*: the regional weather
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 lane travel), bound as the
 * nested table lf.weather and the flat names lf_weather_* (registered by
 * the M6 contract in LF_SCRIPT_API_MODULES).  The session's #LfWeather:
 *
 *   current()                 the active weather (LfWeatherType nick:
 *                             "sunny", "cloudy", "overcast", "fog",
 *                             "rain", "thunder", "snow")
 *   set(nick)                 forces a weather now (quests, tests); the
 *                             next climate change or day replaces it
 *   slot(climate)             today's weather of a climate slot
 *                             (LfWeatherClimate nick: "desert",
 *                             "mountains", "jungle", "swamp",
 *                             "subtropical", "woodlands")
 *   set_slot(climate, nick)   overrides a slot; applied outside
 *   climate()                 the slot of the player's pixel
 *   raining(), storming(), snowing(), overcast()
 *   sky_index()               the SKY set the sky shows
 *   fog_density()             the active space's exponential density
 *                             (0 for linear fog)
 *   sunlight()                the sunlight factor
 *
 * M14 U14.2 (the weather fronts, lying snow, the enhanced sky):
 *   fronts_at(x, y)           the fronts' weather at map pixel (x, y)
 *   set_front(x, y, m, s)     forces the field cell over map pixel
 *                             (x, y) to moisture m and storminess s
 *   wind()                    today's wind speed, metres per second
 *   snow_level(), set_snow_level(level)   the lying snow, 0 .. 1
 *   tracks()                  footprints in the snow
 *   sky_sightings()           distant showers and storms in view
 *                             (windowed: the game's sky view)
 *   sky_strike()              a strike in the nearest distant storm
 *   sky_stars()               stars above the horizon now
 *   sky_moon(masser)          Masser's (true) or Secunda's phase
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "world/lf-weather.h"
#include "game/lf-game-private.h"

/* the session's weather (after an arity check), or an error */
static LfWeather *
require_weather(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	if (out_session != NULL)
		*out_session = session;
	return lf_weather_get_for_session(session);
}

/* reads an enum nick argument */
static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	const gchar *nick;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown value \"%s\"", name,
		            nick);
		return FALSE;
	}
	return TRUE;
}

/* the CLIMATE.PAK value of the player's pixel (woodlands without one) */
static gint
player_climate(LfSession *session)
{
	LfWorld *world;
	LfMapsFile *maps;
	gint x;
	gint y;
	gint climate;

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return LF_CLIMATE_DEFAULT;
	maps = lf_world_get_maps(world);
	climate = maps != NULL ? lf_maps_file_get_climate_index(maps, x, y) : -1;
	return climate >= 0 ? climate : LF_CLIMATE_DEFAULT;
}

static gboolean
host_weather_current(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeather *weather;

	(void)scripting;
	(void)args;
	weather = require_weather(user_data, "lf.weather.current", n_args, 0, 0, NULL, error);
	if (weather == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WEATHER_TYPE,
	                        (gint)lf_weather_get_weather(weather)));
	return TRUE;
}

static gboolean
host_weather_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeather *weather;
	LfSession *session;
	gint type;

	(void)scripting;
	(void)return_value;
	weather = require_weather(user_data, "lf.weather.set", n_args, 1, 1, &session, error);
	if (weather == NULL ||
	    !require_nick("lf.weather.set", LF_TYPE_WEATHER_TYPE, args, 0, &type, error))
		return FALSE;
	lf_weather_set_weather(weather, (LfWeatherType)type, lf_session_get_random(session));
	return TRUE;
}

static gboolean
host_weather_slot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeather *weather;
	gint climate;

	(void)scripting;
	weather = require_weather(user_data, "lf.weather.slot", n_args, 1, 1, NULL, error);
	if (weather == NULL ||
	    !require_nick("lf.weather.slot", LF_TYPE_WEATHER_CLIMATE, args, 0, &climate, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WEATHER_TYPE,
	                        (gint)lf_weather_get_climate_weather(weather, (LfWeatherClimate)climate)));
	return TRUE;
}

static gboolean
host_weather_set_slot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeather *weather;
	gint climate;
	gint type;

	(void)scripting;
	(void)return_value;
	weather = require_weather(user_data, "lf.weather.set_slot", n_args, 2, 2, NULL, error);
	if (weather == NULL ||
	    !require_nick("lf.weather.set_slot", LF_TYPE_WEATHER_CLIMATE, args, 0, &climate, error) ||
	    !require_nick("lf.weather.set_slot", LF_TYPE_WEATHER_TYPE, args, 1, &type, error))
		return FALSE;
	lf_weather_set_climate_weather(weather, (LfWeatherClimate)climate, (LfWeatherType)type);
	return TRUE;
}

static gboolean
host_weather_climate(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (require_weather(user_data, "lf.weather.climate", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WEATHER_CLIMATE,
	                        (gint)lf_weather_climate_slot(player_climate(session))));
	return TRUE;
}

/* the four flags share one shape */
typedef gboolean (*WeatherFlag)(LfWeather *weather);

static gboolean
return_flag(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	GValue        *return_value,
	WeatherFlag    flag,
	GError       **error
){
	LfWeather *weather;

	weather = require_weather(user_data, name, n_args, 0, 0, NULL, error);
	if (weather == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, flag(weather));
	return TRUE;
}

static gboolean
host_weather_raining(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_flag(user_data, "lf.weather.raining", n_args, return_value,
	                   lf_weather_is_raining, error);
}

static gboolean
host_weather_storming(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_flag(user_data, "lf.weather.storming", n_args, return_value,
	                   lf_weather_is_storming, error);
}

static gboolean
host_weather_snowing(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_flag(user_data, "lf.weather.snowing", n_args, return_value,
	                   lf_weather_is_snowing, error);
}

static gboolean
host_weather_overcast(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return return_flag(user_data, "lf.weather.overcast", n_args, return_value,
	                   lf_weather_is_overcast, error);
}

static gboolean
host_weather_sky_index(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfClimateSettings settings;
	LfWeather *weather;
	LfSession *session;
	LfWorldTime *clock;

	(void)scripting;
	(void)args;
	weather = require_weather(user_data, "lf.weather.sky_index", n_args, 0, 0, &session, error);
	if (weather == NULL)
		return FALSE;
	lf_maps_file_get_world_climate_settings(player_climate(session), &settings);
	clock = lf_session_get_world_time(session);
	lf_script_return_int(return_value,
	                     lf_weather_get_sky_index(weather, settings.sky_base,
	                                              clock != NULL ? lf_world_time_get_season(clock)
	                                                            : LF_WORLD_SEASON_SUMMER));
	return TRUE;
}

static gboolean
host_weather_fog_density(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeatherFog fog;
	LfWeather *weather;
	LfSession *session;
	LfWorld *world;

	(void)scripting;
	(void)args;
	weather = require_weather(user_data, "lf.weather.fog_density", n_args, 0, 0, &session,
	                          error);
	if (weather == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	lf_weather_get_fog(weather, world != NULL ? lf_world_get_space(world) : LF_SPACE_EXTERIOR,
	                   &fog);
	lf_script_return_double(return_value,
	                        fog.mode == LF_WEATHER_FOG_MODE_EXPONENTIAL ? (gdouble)fog.density
	                                                                    : 0.0);
	return TRUE;
}

static gboolean
host_weather_sunlight(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWeather *weather;
	LfSession *session;
	LfWorldTime *clock;

	(void)scripting;
	(void)args;
	weather = require_weather(user_data, "lf.weather.sunlight", n_args, 0, 0, &session, error);
	if (weather == NULL)
		return FALSE;
	clock = lf_session_get_world_time(session);
	lf_script_return_double(return_value, (gdouble)lf_weather_get_sunlight_scale(weather,
	                        clock != NULL ? lf_world_time_get_season(clock) : LF_WORLD_SEASON_SUMMER));
	return TRUE;
}

/* --- M14 U14.2: the fronts, the snow, the sky --- */

/* the session's atmosphere (after an arity check), or an error */
static LfAtmosphere *
require_atmosphere(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         n_wanted,
	GError      **error
){
	LfSession *session;
	LfAtmosphere *atmosphere;

	if (!lf_script_check_arity(name, n_args, n_wanted, n_wanted, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	atmosphere = lf_atmosphere_get_for_session(session);
	if (atmosphere == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: no atmosphere", name);
	return atmosphere;
}

/* the game's sky view (windowed), or an error */
static LfSkyView *
require_sky(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         n_wanted,
	GError      **error
){
	LfGame *game;

	if (!lf_script_check_arity(name, n_args, n_wanted, n_wanted, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	return game != NULL ? lf_game_get_sky_view(game) : NULL;
}

static gboolean
host_weather_fronts_at(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;
	LfSession *session;
	LfWorldTime *clock;
	gdouble x;
	gdouble y;

	(void)scripting;
	atmosphere = require_atmosphere(user_data, "lf.weather.fronts_at", n_args, 2, error);
	if (atmosphere == NULL || !lf_script_require_number("lf.weather.fronts_at", args, 0, &x, error) ||
	    !lf_script_require_number("lf.weather.fronts_at", args, 1, &y, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.weather.fronts_at", error);
	clock = lf_session_get_world_time(session);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WEATHER_TYPE,
	                        (gint)lf_atmosphere_weather_at(atmosphere, x + 0.5, y + 0.5,
	                                                       LF_CLIMATE_WOODLANDS,
	                                                       lf_world_time_get_season(clock),
	                                                       (gint64)(lf_world_time_to_classic(clock) / 1440u))));
	return TRUE;
}

static gboolean
host_weather_set_front(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;
	gdouble v[4];
	guint i;

	(void)scripting;
	(void)return_value;
	atmosphere = require_atmosphere(user_data, "lf.weather.set_front", n_args, 4, error);
	if (atmosphere == NULL)
		return FALSE;
	for (i = 0; i < 4; i++)
		if (!lf_script_require_number("lf.weather.set_front", args, i, &v[i], error))
			return FALSE;
	if (v[0] < 0.0 || v[1] < 0.0 || v[0] >= 1000.0 || v[1] >= 500.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.weather.set_front: map pixel (%g, %g) outside the map", v[0], v[1]);
		return FALSE;
	}
	lrg_weather_field_set_cell(lf_atmosphere_get_field(atmosphere),
	                           (guint)(v[0] / LF_ATMOSPHERE_CELL_PIXELS),
	                           (guint)(v[1] / LF_ATMOSPHERE_CELL_PIXELS), (gfloat)v[2], (gfloat)v[3]);
	return TRUE;
}

static gboolean
host_weather_wind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;
	LfSession *session;
	LfWorldTime *clock;

	(void)scripting;
	(void)args;
	atmosphere = require_atmosphere(user_data, "lf.weather.wind", n_args, 0, error);
	if (atmosphere == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.weather.wind", error);
	clock = lf_session_get_world_time(session);
	lf_script_return_double(return_value, (gdouble)lf_atmosphere_get_wind(atmosphere,
	                        (gint64)(lf_world_time_to_classic(clock) / 1440u), NULL, NULL, NULL));
	return TRUE;
}

static gboolean
host_weather_snow_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;

	(void)scripting;
	(void)args;
	atmosphere = require_atmosphere(user_data, "lf.weather.snow_level", n_args, 0, error);
	if (atmosphere == NULL)
		return FALSE;
	lf_script_return_double(return_value, lrg_snow_cover_get_level(lf_atmosphere_get_snow(atmosphere)));
	return TRUE;
}

static gboolean
host_weather_set_snow_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;
	gdouble level;

	(void)scripting;
	(void)return_value;
	atmosphere = require_atmosphere(user_data, "lf.weather.set_snow_level", n_args, 1, error);
	if (atmosphere == NULL ||
	    !lf_script_require_number("lf.weather.set_snow_level", args, 0, &level, error))
		return FALSE;
	lrg_snow_cover_set_level(lf_atmosphere_get_snow(atmosphere), level);
	return TRUE;
}

static gboolean
host_weather_tracks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAtmosphere *atmosphere;

	(void)scripting;
	(void)args;
	atmosphere = require_atmosphere(user_data, "lf.weather.tracks", n_args, 0, error);
	if (atmosphere == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lrg_snow_cover_get_track_count(lf_atmosphere_get_snow(atmosphere)));
	return TRUE;
}

static gboolean
host_weather_sky_sightings(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSkyView *sky;

	(void)scripting;
	(void)args;
	sky = require_sky(user_data, "lf.weather.sky_sightings", n_args, 0, error);
	if (sky == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_sky_view_get_sighting_count(sky));
	return TRUE;
}

static gboolean
host_weather_sky_strike(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSkyView *sky;

	(void)scripting;
	(void)args;
	sky = require_sky(user_data, "lf.weather.sky_strike", n_args, 0, error);
	if (sky == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_sky_view_strike(sky));
	return TRUE;
}

static gboolean
host_weather_sky_stars(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSkyView *sky;

	(void)scripting;
	(void)args;
	sky = require_sky(user_data, "lf.weather.sky_stars", n_args, 0, error);
	if (sky == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lrg_sky_bodies_count_visible_stars(lf_sky_view_get_bodies(sky)));
	return TRUE;
}

static gboolean
host_weather_sky_moon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfWorldTime *clock;

	(void)scripting;
	if (!lf_script_check_arity("lf.weather.sky_moon", n_args, 1, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.weather.sky_moon", error);
	if (session == NULL || (clock = lf_session_get_world_time(session)) == NULL)
		return FALSE;
	lf_script_return_double(return_value,
	                        lf_sky_view_moon_phase(clock, lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

const LfHostFunction lf_script_api_weather_functions[] = {
	{ "lf_weather_current", host_weather_current },
	{ "lf_weather_set", host_weather_set },
	{ "lf_weather_slot", host_weather_slot },
	{ "lf_weather_set_slot", host_weather_set_slot },
	{ "lf_weather_climate", host_weather_climate },
	{ "lf_weather_raining", host_weather_raining },
	{ "lf_weather_storming", host_weather_storming },
	{ "lf_weather_snowing", host_weather_snowing },
	{ "lf_weather_overcast", host_weather_overcast },
	{ "lf_weather_sky_index", host_weather_sky_index },
	{ "lf_weather_fog_density", host_weather_fog_density },
	{ "lf_weather_sunlight", host_weather_sunlight },
	{ "lf_weather_fronts_at", host_weather_fronts_at },
	{ "lf_weather_set_front", host_weather_set_front },
	{ "lf_weather_wind", host_weather_wind },
	{ "lf_weather_snow_level", host_weather_snow_level },
	{ "lf_weather_set_snow_level", host_weather_set_snow_level },
	{ "lf_weather_tracks", host_weather_tracks },
	{ "lf_weather_sky_sightings", host_weather_sky_sightings },
	{ "lf_weather_sky_strike", host_weather_sky_strike },
	{ "lf_weather_sky_stars", host_weather_sky_stars },
	{ "lf_weather_sky_moon", host_weather_sky_moon },
	{ NULL, NULL }
};
