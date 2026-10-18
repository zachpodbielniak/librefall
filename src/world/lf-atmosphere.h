/*
 * lf-atmosphere.h - weather fronts, the daily wind and lying snow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 U14.2.  The simulation half of the enhanced sky and weather
 * (docs/world/sky.org): a weather field over the Iliac Bay whose fronts
 * drift on each day's wind (libregnum's LrgWeatherField), the weather
 * every climate gets from it, the storms and showers near the player,
 * and the snow lying around the player (LrgSnowCover).  GPU-free;
 * #LfSkyView draws it.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ATMOSPHERE_H
#define LF_ATMOSPHERE_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-maps-file.h"
#include "world/lf-weather.h"
#include "world/lf-world-time.h"

G_BEGIN_DECLS

/**
 * LF_ATMOSPHERE_SAVE_SECTION:
 *
 * The save section of the atmosphere (version 1): the weather field and
 * the snow level.
 */
#define LF_ATMOSPHERE_SAVE_SECTION "atmosphere"

/**
 * LF_ATMOSPHERE_CELL_PIXELS:
 *
 * Map pixels along one side of a weather field cell.
 */
#define LF_ATMOSPHERE_CELL_PIXELS (8)

/**
 * LF_ATMOSPHERE_FIELD_WIDTH:
 *
 * Field cells west to east (the 1000 map pixels).
 */
#define LF_ATMOSPHERE_FIELD_WIDTH (125)

/**
 * LF_ATMOSPHERE_FIELD_HEIGHT:
 *
 * Field cells north to south (the 500 map pixels).
 */
#define LF_ATMOSPHERE_FIELD_HEIGHT (63)

/**
 * LF_ATMOSPHERE_PIXEL_METRES:
 *
 * Metres across one map pixel (a terrain tile's 819.2).
 */
#define LF_ATMOSPHERE_PIXEL_METRES (819.2)

/**
 * LF_ATMOSPHERE_MAX_SIGHTINGS:
 *
 * Most distant showers and storms lf_atmosphere_find_near() reports.
 */
#define LF_ATMOSPHERE_MAX_SIGHTINGS (8)

/**
 * LfAtmosphereSighting:
 * @bearing: radians from the player in world space: 0 east (+X), pi/2
 *   south (+Z)
 * @distance: metres to the cell's centre
 * @strength: how heavy the weather there is, 0 .. 1
 * @weather: what it is there (rain, thunder or snow)
 *
 * A shower or storm the player could see on the horizon.  Plain value
 * type.
 */
typedef struct {
	gfloat        bearing;
	gfloat        distance;
	gfloat        strength;
	LfWeatherType weather;
} LfAtmosphereSighting;

#define LF_TYPE_ATMOSPHERE (lf_atmosphere_get_type())

G_DECLARE_FINAL_TYPE(LfAtmosphere, lf_atmosphere, LF, ATMOSPHERE, GObject)

/**
 * LfAtmosphere:
 *
 * The weather fronts, the daily wind and the lying snow.  Attached to a
 * session (lf_atmosphere_attach()) it follows the game clock after
 * every tick: the field steps every game hour on the day's wind, and
 * with `weather.fronts` it becomes the source of #LfWeather's climate
 * weathers (lf_weather_set_slot_func()), so the weather moves with the
 * fronts instead of being rolled per climate every morning; with
 * `weather.snow-cover` snow settles while it snows and melts by
 * season, climate and daylight.  Off (the default) it does nothing to
 * the game.  Everything is deterministic from the session seed.
 */

/**
 * lf_atmosphere_new:
 * @seed: the seed of the fronts and the winds
 *
 * Returns: (transfer full): an atmosphere over a uniform climate, not
 *   spun up (lf_atmosphere_spin_up())
 */
LfAtmosphere *
lf_atmosphere_new(guint32 seed);

/**
 * lf_atmosphere_attach:
 * @session: an #LfSession
 *
 * Creates the session's atmosphere (once; later calls return it): the
 * climate of the session's maps, hooks after every tick, new game and
 * load, the save section %LF_ATMOSPHERE_SAVE_SECTION, and the slot
 * function of the session's weather.
 *
 * Returns: (transfer none): the atmosphere
 */
LfAtmosphere *
lf_atmosphere_attach(LfSession *session);

/**
 * lf_atmosphere_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the attached atmosphere
 */
LfAtmosphere *
lf_atmosphere_get_for_session(LfSession *session);

/**
 * lf_atmosphere_get_field: (skip)
 * @self: an #LfAtmosphere
 *
 * Returns: (transfer none): the weather field (cells of
 *   %LF_ATMOSPHERE_CELL_PIXELS map pixels)
 */
LrgWeatherField *
lf_atmosphere_get_field(LfAtmosphere *self);

/**
 * lf_atmosphere_get_snow: (skip)
 * @self: an #LfAtmosphere
 *
 * Returns: (transfer none): the lying snow around the player
 */
LrgSnowCover *
lf_atmosphere_get_snow(LfAtmosphere *self);

/**
 * lf_atmosphere_set_climates:
 * @self: an #LfAtmosphere
 * @maps: the world's maps (CLIMATE.PAK)
 *
 * Each cell's base moisture from the climates of its pixels: deserts
 * dry, swamps and rainforest wet, the sea in between.
 */
void
lf_atmosphere_set_climates(
	LfAtmosphere *self,
	LfMapsFile   *maps
);

/**
 * lf_atmosphere_get_climate_moisture:
 * @world_climate: a CLIMATE.PAK value (223-232)
 *
 * Returns: the base moisture of that climate, 0 .. 1
 */
gfloat
lf_atmosphere_get_climate_moisture(gint world_climate);

/**
 * lf_atmosphere_get_wind:
 * @self: an #LfAtmosphere
 * @day: a game day (classic minutes / 1440)
 * @out_x: (out) (optional): downwind direction, world +X (east)
 * @out_z: (out) (optional): downwind direction, world +Z (south)
 * @out_strength: (out) (optional): 0 (calm) .. 1 (gale)
 *
 * The day's wind, a pure function of the seed and the day: mostly
 * light and mostly from the west (the sea), now and then strong or
 * from elsewhere.
 *
 * Returns: the wind speed, metres per second (1 .. 12)
 */
gfloat
lf_atmosphere_get_wind(
	LfAtmosphere *self,
	gint64        day,
	gfloat       *out_x,
	gfloat       *out_z,
	gfloat       *out_strength
);

/**
 * lf_atmosphere_spin_up:
 * @self: an #LfAtmosphere
 * @day: the game day it is
 *
 * Resets the field and runs it over the three days before @day, so a
 * new game starts with fronts already on the map.
 */
void
lf_atmosphere_spin_up(
	LfAtmosphere *self,
	gint64        day
);

/**
 * lf_atmosphere_advance:
 * @self: an #LfAtmosphere
 * @seconds: game seconds that passed (capped at ten days: the field
 *   forgets older weather anyway)
 * @day: the game day at the start of the time
 *
 * Steps the field day by day on each day's wind.
 *
 * Returns: the field steps run (0: the weather did not move)
 */
guint
lf_atmosphere_advance(
	LfAtmosphere *self,
	gdouble       seconds,
	gint64        day
);

/**
 * lf_atmosphere_weather_from:
 * @moisture: the field's moisture, 0 .. 1
 * @storm: the field's storminess, 0 .. 1
 * @wind: the day's wind strength, 0 .. 1
 * @world_climate: a CLIMATE.PAK value
 * @season: the season
 *
 * The weather of a place: dry air is sunny, then cloudy, overcast (fog
 * in still air), and wet air rains (thunder where it is stormy, snow in
 * winter outside the snow-free climates, where only the strongest storms
 * thunder); winter is a little greyer,
 * summer a little clearer, deserts much drier.
 *
 * Returns: the weather
 */
LfWeatherType
lf_atmosphere_weather_from(
	gfloat         moisture,
	gfloat         storm,
	gfloat         wind,
	gint           world_climate,
	LfWorldSeason  season
);

/**
 * lf_atmosphere_weather_at:
 * @self: an #LfAtmosphere
 * @map_x: map pixel x (fractional: 0.5 is the pixel's centre)
 * @map_y: map pixel y
 * @world_climate: the CLIMATE.PAK value there
 * @season: the season
 * @day: the game day (its wind)
 *
 * Returns: the weather the fronts give that place
 */
LfWeatherType
lf_atmosphere_weather_at(
	LfAtmosphere  *self,
	gdouble        map_x,
	gdouble        map_y,
	gint           world_climate,
	LfWorldSeason  season,
	gint64         day
);

/**
 * lf_atmosphere_get_moisture_at:
 * @self: an #LfAtmosphere
 * @map_x: map pixel x
 * @map_y: map pixel y
 *
 * Returns: the field's moisture there
 */
gfloat
lf_atmosphere_get_moisture_at(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
);

/**
 * lf_atmosphere_get_storm_at:
 * @self: an #LfAtmosphere
 * @map_x: map pixel x
 * @map_y: map pixel y
 *
 * Returns: the field's storminess there
 */
gfloat
lf_atmosphere_get_storm_at(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
);

/**
 * lf_atmosphere_get_cloud_cover:
 * @self: an #LfAtmosphere
 * @map_x: map pixel x
 * @map_y: map pixel y
 *
 * Returns: the sky's cloud cover there, 0 .. 1, from the moisture
 */
gfloat
lf_atmosphere_get_cloud_cover(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
);

/**
 * lf_atmosphere_cover_for_weather:
 * @weather: a weather
 *
 * Returns: the cloud cover a weather shows without fronts
 */
gfloat
lf_atmosphere_cover_for_weather(LfWeatherType weather);

/**
 * lf_atmosphere_find_near:
 * @self: an #LfAtmosphere
 * @map_x: the player's map pixel x (fractional)
 * @map_y: the player's map pixel y
 * @season: the season
 * @day: the game day
 * @out: (out caller-allocates) (array fixed-size=8): the sightings
 *
 * The showers and storms within three cells (about 20 km) but not
 * overhead, the strongest first (storms before showers), at most
 * %LF_ATMOSPHERE_MAX_SIGHTINGS.  The climate is taken as woodlands.
 *
 * Returns: how many were found
 */
guint
lf_atmosphere_find_near(
	LfAtmosphere         *self,
	gdouble               map_x,
	gdouble               map_y,
	LfWorldSeason         season,
	gint64                day,
	LfAtmosphereSighting *out
);

/**
 * lf_atmosphere_update_snow:
 * @self: an #LfAtmosphere
 * @seconds: game seconds that passed
 * @snowing: it snows where the player is
 * @season: the season
 * @world_climate: the player's climate (snow-free climates keep none)
 * @is_day: the sun is up (it melts faster)
 *
 * Steps the lying snow: it builds while it snows and melts by season
 * (not at all in winter), faster by day and slower in the mountains.
 */
void
lf_atmosphere_update_snow(
	LfAtmosphere  *self,
	gdouble        seconds,
	gboolean       snowing,
	LfWorldSeason  season,
	gint           world_climate,
	gboolean       is_day
);

/**
 * lf_atmosphere_paint_weather:
 * @self: an #LfAtmosphere
 * @season: the season
 * @day: the game day
 * @width: image width (1 .. 4096)
 * @height: image height (1 .. 4096)
 *
 * The weather map of the whole Iliac Bay as RGBA: clear sky
 * transparent, clouds a white haze, rain blue, storms violet, snow pale
 * cyan, alpha by the weather's weight.  Row 0 is the north edge.
 *
 * Returns: (transfer full) (nullable): width x height x 4 bytes, %NULL
 *   for a bad size
 */
GBytes *
lf_atmosphere_paint_weather(
	LfAtmosphere  *self,
	LfWorldSeason  season,
	gint64         day,
	guint          width,
	guint          height
);

/**
 * lf_atmosphere_save_state:
 * @self: an #LfAtmosphere
 *
 * Returns: (transfer full): `a{sv}`: "field" (the field's state),
 *   "snow" (`d`), "spun-up" (`b`)
 */
GVariant *
lf_atmosphere_save_state(LfAtmosphere *self);

/**
 * lf_atmosphere_restore_state:
 * @self: an #LfAtmosphere
 * @state: a state from lf_atmosphere_save_state()
 * @error: return location for a #GError
 *
 * Validates everything before applying; nothing changes on failure.
 *
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_atmosphere_restore_state(
	LfAtmosphere  *self,
	GVariant      *state,
	GError       **error
);

G_END_DECLS

#endif /* LF_ATMOSPHERE_H */
