/*
 * test-sky-weather.c - M14 U14.2: the enhanced sky and weather
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The weather fronts (the weather map per place and time, determinism,
 * the daily wind, the save state), the weather's slot function, the
 * lying snow by season and climate, the moon phases against the
 * calendar, the sky presets, the seasonal nature flats, the option
 * mapping, and a headless session with the fronts and the sky view.
 */

#include <librefall.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* the weather map                                                    */
/* ------------------------------------------------------------------ */

static void
test_weather_from(void)
{
	/* dry air is clear, then clouds, overcast, rain */
	g_assert_cmpint(lf_atmosphere_weather_from(0.2f, 0.0f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_SUNNY);
	g_assert_cmpint(lf_atmosphere_weather_from(0.45f, 0.0f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_CLOUDY);
	g_assert_cmpint(lf_atmosphere_weather_from(0.55f, 0.0f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_OVERCAST);
	g_assert_cmpint(lf_atmosphere_weather_from(0.75f, 0.0f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_RAIN);
	/* stormy wet air thunders, still damp air fogs */
	g_assert_cmpint(lf_atmosphere_weather_from(0.75f, 0.6f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_THUNDER);
	g_assert_cmpint(lf_atmosphere_weather_from(0.60f, 0.0f, 0.0f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_FOG);
	/* winter snows, except in the snow-free climates */
	g_assert_cmpint(lf_atmosphere_weather_from(0.75f, 0.4f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_WINTER), ==, LF_WEATHER_TYPE_SNOW);
	g_assert_cmpint(lf_atmosphere_weather_from(0.75f, 0.8f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_WINTER), ==, LF_WEATHER_TYPE_THUNDER);
	g_assert_cmpint(lf_atmosphere_weather_from(0.75f, 0.0f, 0.5f, LF_CLIMATE_RAINFOREST,
	                                           LF_WORLD_SEASON_WINTER), ==, LF_WEATHER_TYPE_RAIN);
	/* deserts are drier, summers clearer */
	g_assert_cmpint(lf_atmosphere_weather_from(0.45f, 0.0f, 0.5f, LF_CLIMATE_DESERT,
	                                           LF_WORLD_SEASON_SPRING), ==, LF_WEATHER_TYPE_SUNNY);
	g_assert_cmpint(lf_atmosphere_weather_from(0.42f, 0.0f, 0.5f, LF_CLIMATE_WOODLANDS,
	                                           LF_WORLD_SEASON_SUMMER), ==, LF_WEATHER_TYPE_SUNNY);

	/* climates have their own base moisture */
	g_assert_cmpfloat(lf_atmosphere_get_climate_moisture(LF_CLIMATE_DESERT), <,
	                  lf_atmosphere_get_climate_moisture(LF_CLIMATE_WOODLANDS));
	g_assert_cmpfloat(lf_atmosphere_get_climate_moisture(LF_CLIMATE_SWAMP), >,
	                  lf_atmosphere_get_climate_moisture(LF_CLIMATE_WOODLANDS));
	g_assert_cmpfloat(lf_atmosphere_cover_for_weather(LF_WEATHER_TYPE_SUNNY), <,
	                  lf_atmosphere_cover_for_weather(LF_WEATHER_TYPE_OVERCAST));
}

static void
test_wind(void)
{
	g_autoptr(LfAtmosphere) a = lf_atmosphere_new(7);
	g_autoptr(LfAtmosphere) b = lf_atmosphere_new(7);
	gint64 day;
	guint eastward = 0;
	gboolean varies = FALSE;
	gfloat first = -1.0f;

	for (day = 1000; day < 1100; day++) {
		gfloat x;
		gfloat z;
		gfloat s;
		gfloat x2;
		gfloat z2;
		gfloat s2;
		gfloat speed;

		speed = lf_atmosphere_get_wind(a, day, &x, &z, &s);
		g_assert_cmpfloat(speed, ==, lf_atmosphere_get_wind(b, day, &x2, &z2, &s2));
		g_assert_cmpfloat(x, ==, x2);
		g_assert_cmpfloat(z, ==, z2);
		g_assert_cmpfloat(speed, >=, 1.0f);
		g_assert_cmpfloat(speed, <=, 12.0f);
		g_assert_cmpfloat_with_epsilon(x * x + z * z, 1.0f, 1e-5f);
		g_assert_cmpfloat(s, >=, 0.0f);
		g_assert_cmpfloat(s, <=, 1.0f);
		if (x > 0.0f)
			eastward++;
		if (first < 0.0f)
			first = s;
		else if (s != first)
			varies = TRUE;
	}
	/* mostly from the west, and each day its own */
	g_assert_cmpuint(eastward, >, 60);
	g_assert_true(varies);
}

/* the fronts move: some place changes its weather within a few days,
 * and two atmospheres of one seed agree on every place and hour */
static void
test_fronts_per_region_and_time(void)
{
	g_autoptr(LfAtmosphere) a = lf_atmosphere_new(1234);
	g_autoptr(LfAtmosphere) b = lf_atmosphere_new(1234);
	LfWeatherType before[50];
	guint changed;
	guint wet;
	guint i;
	guint hour;

	lf_atmosphere_spin_up(a, 4000);
	lf_atmosphere_spin_up(b, 4000);
	for (i = 0; i < 50; i++)
		before[i] = lf_atmosphere_weather_at(a, 20.0 * i + 10.0, 250.0, LF_CLIMATE_WOODLANDS,
		                                     LF_WORLD_SEASON_SPRING, 4000);

	/* two days, in hourly calls for b and one call for a */
	g_assert_cmpuint(lf_atmosphere_advance(a, 2.0 * 86400.0, 4000), ==, 48);
	for (hour = 0; hour < 48; hour++)
		lf_atmosphere_advance(b, 3600.0, 4000 + hour / 24);

	changed = 0;
	wet = 0;
	for (i = 0; i < 50; i++) {
		LfWeatherType now;

		now = lf_atmosphere_weather_at(a, 20.0 * i + 10.0, 250.0, LF_CLIMATE_WOODLANDS,
		                               LF_WORLD_SEASON_SPRING, 4002);
		g_assert_cmpint(now, ==, lf_atmosphere_weather_at(b, 20.0 * i + 10.0, 250.0,
		                                                  LF_CLIMATE_WOODLANDS,
		                                                  LF_WORLD_SEASON_SPRING, 4002));
		if (now != before[i])
			changed++;
		if (now == LF_WEATHER_TYPE_RAIN || now == LF_WEATHER_TYPE_THUNDER)
			wet++;
	}
	g_assert_cmpuint(changed, >, 0);
	(void)wet;

	/* one place, over time, sees more than one weather */
	{
		gboolean seen[LF_WEATHER_TYPE_COUNT];
		guint kinds = 0;
		guint t;

		memset(seen, 0, sizeof(seen));
		for (t = 0; t < 20 * 24; t++) {
			LfWeatherType w;

			lf_atmosphere_advance(a, 3600.0, 4002 + t / 24);
			w = lf_atmosphere_weather_at(a, 500.5, 250.5, LF_CLIMATE_WOODLANDS,
			                             LF_WORLD_SEASON_SPRING, 4002 + t / 24);
			if (!seen[w])
				kinds++;
			seen[w] = TRUE;
		}
		g_assert_cmpuint(kinds, >=, 2);
	}

	/* invalid time does nothing; long jumps are capped at ten days */
	g_assert_cmpuint(lf_atmosphere_advance(a, -1.0, 0), ==, 0);
	g_assert_cmpuint(lf_atmosphere_advance(a, 100.0 * 86400.0, 5000), ==, 240);
}

static void
test_sightings_and_map(void)
{
	g_autoptr(LfAtmosphere) a = lf_atmosphere_new(9);
	g_autoptr(GBytes) image = NULL;
	LfAtmosphereSighting found[LF_ATMOSPHERE_MAX_SIGHTINGS];
	LrgWeatherField *field;
	const guint8 *px;
	gsize n;
	guint count;
	guint i;

	/* a storm two cells east of the player, a shower two cells north */
	field = lf_atmosphere_get_field(a);
	lrg_weather_field_set_cell(field, 64, 31, 0.9f, 0.8f);
	lrg_weather_field_set_cell(field, 62, 29, 0.8f, 0.0f);
	count = lf_atmosphere_find_near(a, 62.5 * 8.0, 31.5 * 8.0, LF_WORLD_SEASON_SPRING, 10, found);
	g_assert_cmpuint(count, >=, 2);
	/* storms first, then the shower; bearing east is 0, north -pi/2 */
	g_assert_cmpint(found[0].weather, ==, LF_WEATHER_TYPE_THUNDER);
	g_assert_cmpfloat(fabsf(found[0].bearing), <, 0.3f);
	g_assert_cmpfloat_with_epsilon(found[0].distance, 2.0f * 8.0f * 819.2f, 1.0f);
	for (i = 0; i < count; i++) {
		g_assert_cmpfloat(found[i].distance, >, 8.0f * 819.2f);
		g_assert_cmpfloat(found[i].strength, >, 0.0f);
	}
	{
		gboolean north = FALSE;

		for (i = 0; i < count; i++)
			if (found[i].weather == LF_WEATHER_TYPE_RAIN &&
			    fabsf(found[i].bearing + (gfloat)G_PI / 2.0f) < 0.3f)
				north = TRUE;
		g_assert_true(north);
	}
	/* overhead weather is not a sighting */
	lrg_weather_field_set_cell(field, 62, 31, 0.95f, 0.9f);
	count = lf_atmosphere_find_near(a, 62.5 * 8.0, 31.5 * 8.0, LF_WORLD_SEASON_SPRING, 10, found);
	for (i = 0; i < count; i++)
		g_assert_cmpfloat(found[i].distance, >, 8.0f * 819.2f);

	/* the weather map: the storm violet, clear sky transparent */
	lrg_weather_field_set_cell(field, 5, 5, 0.1f, 0.0f);
	image = lf_atmosphere_paint_weather(a, LF_WORLD_SEASON_SPRING, 10, 125, 63);
	g_assert_nonnull(image);
	px = g_bytes_get_data(image, &n);
	g_assert_cmpuint(n, ==, 125 * 63 * 4);
	g_assert_cmpuint(px[(31 * 125 + 64) * 4 + 0], ==, 110);
	g_assert_cmpuint(px[(31 * 125 + 64) * 4 + 3], >, 150);
	g_assert_cmpuint(px[(5 * 125 + 5) * 4 + 3], ==, 0);
	g_assert_null(lf_atmosphere_paint_weather(a, LF_WORLD_SEASON_SPRING, 10, 0, 63));
	g_assert_null(lf_atmosphere_paint_weather(a, LF_WORLD_SEASON_SPRING, 10, 5000, 63));
}

static void
test_snow(void)
{
	g_autoptr(LfAtmosphere) a = lf_atmosphere_new(3);
	LrgSnowCover *snow;

	snow = lf_atmosphere_get_snow(a);
	/* winter: builds while it snows and never melts */
	lf_atmosphere_update_snow(a, 3.0 * 3600.0, TRUE, LF_WORLD_SEASON_WINTER, LF_CLIMATE_WOODLANDS, TRUE);
	g_assert_cmpfloat_with_epsilon(lrg_snow_cover_get_level(snow), 0.5, 1e-9);
	lf_atmosphere_update_snow(a, 24.0 * 3600.0, FALSE, LF_WORLD_SEASON_WINTER, LF_CLIMATE_WOODLANDS,
	                          TRUE);
	g_assert_cmpfloat_with_epsilon(lrg_snow_cover_get_level(snow), 0.5, 1e-9);
	/* a spring day melts some, the night less */
	lf_atmosphere_update_snow(a, 2.0 * 3600.0, FALSE, LF_WORLD_SEASON_SPRING, LF_CLIMATE_WOODLANDS,
	                          FALSE);
	g_assert_cmpfloat(lrg_snow_cover_get_level(snow), <, 0.5);
	g_assert_cmpfloat(lrg_snow_cover_get_level(snow), >, 0.45);
	/* summer sun clears it */
	lf_atmosphere_update_snow(a, 12.0 * 3600.0, FALSE, LF_WORLD_SEASON_SUMMER, LF_CLIMATE_WOODLANDS,
	                          TRUE);
	g_assert_cmpfloat(lrg_snow_cover_get_level(snow), ==, 0.0);
	/* a snow-free climate keeps none, even snowing */
	lrg_snow_cover_set_level(snow, 0.8);
	lf_atmosphere_update_snow(a, 3600.0, TRUE, LF_WORLD_SEASON_WINTER, LF_CLIMATE_DESERT, TRUE);
	g_assert_cmpfloat(lrg_snow_cover_get_level(snow), ==, 0.0);
	/* ... but only while the player is there: leaving it brings the
	 * world's snow back, and a save taken there keeps it */
	{
		g_autoptr(GVariant) state = lf_atmosphere_save_state(a);
		gdouble saved = 0.0;

		g_assert_true(g_variant_lookup(state, "snow", "d", &saved));
		g_assert_cmpfloat_with_epsilon(saved, 0.8, 1e-9);
	}
	lf_atmosphere_update_snow(a, 60.0, FALSE, LF_WORLD_SEASON_WINTER, LF_CLIMATE_WOODLANDS, TRUE);
	g_assert_cmpfloat_with_epsilon(lrg_snow_cover_get_level(snow), 0.8, 1e-9);
	lrg_snow_cover_set_level(snow, 0.0);
}

static void
test_state(void)
{
	g_autoptr(LfAtmosphere) a = lf_atmosphere_new(77);
	g_autoptr(LfAtmosphere) b = lf_atmosphere_new(77);
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	guint x;

	lf_atmosphere_spin_up(a, 100);
	lf_atmosphere_advance(a, 30000.0, 100);
	lrg_snow_cover_set_level(lf_atmosphere_get_snow(a), 0.4);
	state = lf_atmosphere_save_state(a);
	g_assert_true(lf_atmosphere_restore_state(b, state, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lrg_snow_cover_get_level(lf_atmosphere_get_snow(b)), ==, 0.4);
	for (x = 0; x < 1000; x += 37)
		g_assert_cmpfloat(lf_atmosphere_get_moisture_at(a, x + 0.5, 240.5), ==,
		                  lf_atmosphere_get_moisture_at(b, x + 0.5, 240.5));

	/* a bad snow level or field changes nothing */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "snow", "d", 3.0);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_atmosphere_restore_state(b, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpfloat(lrg_snow_cover_get_level(lf_atmosphere_get_snow(b)), ==, 0.4);
	g_clear_pointer(&bad, g_variant_unref);

	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, "field", g_variant_new_parsed("@a{sv} {'width': <uint32 3>}"));
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_atmosphere_restore_state(b, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	/* not a dictionary (sunk: restore_state takes no ownership) */
	bad = g_variant_ref_sink(g_variant_new_boolean(TRUE));
	g_assert_false(lf_atmosphere_restore_state(b, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* the weather's slot function                                        */
/* ------------------------------------------------------------------ */

static gint
slot_rain(
	LfWeather        *weather,
	LfWeatherClimate  slot,
	LfWorldSeason     season,
	gpointer          user_data
){
	gint *mode;

	(void)weather;
	(void)season;
	mode = (gint *)user_data;
	if (*mode < 0)
		return -1;
	return slot == LF_WEATHER_CLIMATE_DESERT ? -1 : *mode;
}

static void
test_slot_func(void)
{
	g_autoptr(LfWeather) weather = lf_weather_new(NULL, NULL);
	g_autoptr(LfRandom) random = lf_random_new(5);
	gint mode = LF_WEATHER_TYPE_RAIN;

	/* without a function nothing refreshes */
	g_assert_false(lf_weather_refresh_slots(weather, LF_WORLD_SEASON_SPRING));
	lf_weather_set_slot_func(weather, slot_rain, &mode, NULL);
	lf_weather_roll_climate_weathers(weather, LF_WORLD_SEASON_SPRING, random);
	g_assert_cmpint(lf_weather_get_climate_weather(weather, LF_WEATHER_CLIMATE_WOODLANDS), ==,
	                LF_WEATHER_TYPE_RAIN);
	/* -1 rolls from the (built-in) table: a desert weather, never forced */
	g_assert_cmpint(lf_weather_get_climate_weather(weather, LF_WEATHER_CLIMATE_DESERT), <,
	                LF_WEATHER_TYPE_COUNT);
	/* the fronts moved: a refresh changes the slots */
	mode = LF_WEATHER_TYPE_THUNDER;
	g_assert_true(lf_weather_refresh_slots(weather, LF_WORLD_SEASON_SPRING));
	g_assert_cmpint(lf_weather_get_climate_weather(weather, LF_WEATHER_CLIMATE_SWAMP), ==,
	                LF_WEATHER_TYPE_THUNDER);
	g_assert_false(lf_weather_refresh_slots(weather, LF_WORLD_SEASON_SPRING));
	lf_weather_set_slot_func(weather, NULL, NULL, NULL);
	g_assert_false(lf_weather_refresh_slots(weather, LF_WORLD_SEASON_SPRING));
}

/* ------------------------------------------------------------------ */
/* the sky                                                            */
/* ------------------------------------------------------------------ */

/* the continuous phase agrees with the calendar's discrete phases */
static void
test_moon_phases(void)
{
	g_autoptr(LfWorldTime) clock = lf_world_time_new();
	guint day;

	for (day = 0; day < 64; day++) {
		gboolean masser;

		lf_world_time_set(clock, 405, 0, 0, 12, 0, 0);
		lf_world_time_raise_time(clock, day * 86400.0);
		for (masser = FALSE; masser <= TRUE; masser++) {
			LfLunarPhase discrete;
			gdouble phase;
			gdouble lit;

			discrete = lf_world_time_get_lunar_phase(clock, masser);
			phase = lf_sky_view_moon_phase(clock, masser);
			lit = lrg_celestial_moon_illumination(phase);
			g_assert_cmpfloat(phase, >=, 0.0);
			g_assert_cmpfloat(phase, <, 1.0);
			switch (discrete) {
			case LF_LUNAR_PHASE_FULL:
				g_assert_cmpfloat(lit, >, 0.9);
				break;
			case LF_LUNAR_PHASE_NEW:
				g_assert_cmpfloat(lit, <, 0.1);
				break;
			case LF_LUNAR_PHASE_ONE_WAX:
			case LF_LUNAR_PHASE_HALF_WAX:
			case LF_LUNAR_PHASE_THREE_WAX:
				g_assert_true(lrg_celestial_moon_is_waxing(phase));
				break;
			case LF_LUNAR_PHASE_ONE_WANE:
			case LF_LUNAR_PHASE_HALF_WANE:
			case LF_LUNAR_PHASE_THREE_WANE:
				g_assert_false(lrg_celestial_moon_is_waxing(phase) && lit < 0.9);
				break;
			default:
				g_assert_not_reached();
			}
		}
	}
	/* the sun rises at 6, is up at noon, sets at 18 */
	g_assert_cmpfloat_with_epsilon(lf_sky_view_sun_angle(6.0), 0.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(lf_sky_view_sun_angle(12.0), G_PI / 2.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(lf_sky_view_sun_angle(18.0), G_PI, 1e-12);
}

static void
test_presets(void)
{
	LfSkyPreset sunny;
	LfSkyPreset overcast;
	LfSkyPreset storm;
	LfSkyPreset night;
	LfSkyPreset dusk;

	lf_sky_view_get_preset(LF_WEATHER_TYPE_SUNNY, 0.9f, &sunny);
	lf_sky_view_get_preset(LF_WEATHER_TYPE_OVERCAST, 0.9f, &overcast);
	lf_sky_view_get_preset(LF_WEATHER_TYPE_THUNDER, 0.9f, &storm);
	lf_sky_view_get_preset(LF_WEATHER_TYPE_SUNNY, -0.6f, &night);
	lf_sky_view_get_preset(LF_WEATHER_TYPE_SUNNY, 0.0f, &dusk);

	/* a sunny noon is blue, an overcast one grey, a storm dark */
	g_assert_cmpuint(sunny.zenith[2], >, sunny.zenith[0] + 100);
	g_assert_cmpuint(abs((gint)overcast.zenith[2] - (gint)overcast.zenith[0]), <, 30);
	g_assert_cmpuint(storm.zenith[0] + storm.zenith[1] + storm.zenith[2], <,
	                 overcast.zenith[0] + overcast.zenith[1] + overcast.zenith[2]);
	/* the night is dark; dusk glows orange at the horizon */
	g_assert_cmpuint(night.zenith[0] + night.zenith[1] + night.zenith[2], <, 60);
	g_assert_cmpuint(dusk.horizon[0], >, dusk.horizon[2] + 60);
	/* clear weather shows the sun and the stars, storms hide them */
	g_assert_cmpuint(sunny.sun[3], ==, 255);
	g_assert_cmpuint(storm.sun[3], ==, 0);
	g_assert_cmpfloat(sunny.stars, ==, 1.0f);
	g_assert_cmpfloat(storm.stars, ==, 0.0f);
	g_assert_cmpuint(storm.cloud_lit[0], <, sunny.cloud_lit[0]);
}

static void
test_seasonal_flats(void)
{
	guint8 tree[4];
	guint8 bush[4];
	guint8 spring[4];

	/* summer and winter (the snowy archive) keep the art */
	g_assert_false(lf_sky_view_seasonal_tint(LF_WORLD_SEASON_SUMMER, 3, tree));
	g_assert_cmpuint(tree[0] & tree[1] & tree[2] & tree[3], ==, 255);
	g_assert_false(lf_sky_view_seasonal_tint(LF_WORLD_SEASON_WINTER, 3, tree));
	/* autumn turns the trees more than the bushes and rocks */
	g_assert_true(lf_sky_view_seasonal_tint(LF_WORLD_SEASON_FALL, 3, tree));
	g_assert_true(lf_sky_view_seasonal_tint(LF_WORLD_SEASON_FALL, 28, bush));
	g_assert_cmpuint(tree[2], <, bush[2]);
	g_assert_cmpuint(tree[0], ==, 255);
	/* spring is green */
	g_assert_true(lf_sky_view_seasonal_tint(LF_WORLD_SEASON_SPRING, 3, spring));
	g_assert_cmpuint(spring[1], >, spring[0]);
	g_assert_cmpuint(spring[1], >, spring[2]);
}

/* the defaults (sky on, the rest off) and the YAML mapping */
static void
test_options(void)
{
	static const gchar *const keys[] = {
		"video-sky-bodies", "video-sky-procedural", "video-sky-clouds", "video-sky-cloud-shadows",
		"video-sky-time-lapse", "weather-fronts", "weather-distant-storms", "weather-thunder-delay",
		"weather-rain-curtains", "weather-wind", "weather-snow-cover", "weather-seasonal-flats",
		NULL
	};
	static const gchar yaml[] =
		"video:\n"
		"  sky-bodies: true\n"
		"  sky-procedural: true\n"
		"  sky-clouds: true\n"
		"  sky-cloud-shadows: true\n"
		"  sky-time-lapse: true\n"
		"weather:\n"
		"  fronts: true\n"
		"  distant-storms: true\n"
		"  thunder-delay: true\n"
		"  rain-curtains: true\n"
		"  wind: true\n"
		"  snow-cover: true\n"
		"  seasonal-flats: true\n";
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	guint i;

	/* the first three (bodies, procedural sky, clouds) are on since
	 * v0.16.5; the rest stay off */
	for (i = 0; keys[i] != NULL; i++) {
		gboolean value = i < 3 ? FALSE : TRUE;

		g_object_get(config, keys[i], &value, NULL);
		g_assert_cmpint(value, ==, i < 3);
	}
	g_assert_true(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_no_error(error);
	for (i = 0; keys[i] != NULL; i++) {
		gboolean value = FALSE;

		g_object_get(config, keys[i], &value, NULL);
		g_assert_true(value);
	}
	/* a wrong type is refused and changes nothing */
	g_assert_false(lf_config_load_yaml_data(config, "weather:\n  fronts: [1]\n", -1, &error));
	g_assert_nonnull(error);
}

/* ------------------------------------------------------------------ */
/* a session with the fronts and the sky view                         */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} Game;

static void
game_open(
	Game     *t,
	gboolean  fronts
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	/* the wilderness: no town, no foes (the rest needs a quiet place) */
	g_object_set(t->world.config, "start-in-dungeon", FALSE, "start-tutorial", FALSE,
	             "start-cell-x", LF_TS_EMPTY_X, "start-cell-y", LF_TS_EMPTY_Y,
	             "weather-fronts", fronts, "weather-snow-cover", fronts, "weather-wind", fronts,
	             "video-sky-bodies", fronts, "video-sky-time-lapse", fronts, NULL);
	/* a fixed seed (the tests ran on a clock seed): 117 starts the clock
	 * where the two days raised in /sky-weather/session/fronts end on a
	 * whole day, the case where the fronts' wind once lagged a day */
	g_object_set(t->world.config, "debug-seed", 117, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
}

static void
game_close(Game *t)
{
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static void
test_session_fronts(void)
{
	Game t;
	LfAtmosphere *atmosphere;
	LfWeather *weather;
	LfWorldTime *clock;
	guint64 steps;
	gint map_x;
	gint map_y;
	gint climate;
	gint64 day;
	guint i;

	memset(&t, 0, sizeof(t));
	game_open(&t, TRUE);
	atmosphere = lf_atmosphere_get_for_session(t.session);
	g_assert_nonnull(atmosphere);
	g_assert_true(lf_atmosphere_attach(t.session) == atmosphere);
	weather = lf_session_get_weather(t.session);
	clock = lf_session_get_world_time(t.session);
	lf_session_step(t.session, 1.0 / 60.0);
	lf_session_step(t.session, 1.0 / 60.0);

	/* the weather is the fronts' at the player's pixel */
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(t.session), &map_x, &map_y));
	climate = lf_maps_file_get_climate_index(lf_world_get_maps(lf_session_get_world(t.session)),
	                                         map_x, map_y);
	day = (gint64)(lf_world_time_to_classic(clock) / 1440u);
	g_assert_cmpint(lf_weather_get_weather(weather), ==,
	                lf_atmosphere_weather_at(atmosphere, map_x + 0.5, map_y + 0.5,
	                                         climate < 0 ? LF_CLIMATE_DEFAULT : climate,
	                                         lf_world_time_get_season(clock), day));

	/* two days later the field has stepped 48 hours and the weather
	 * still follows it */
	steps = lrg_weather_field_get_step_count(lf_atmosphere_get_field(atmosphere));
	lf_world_time_raise_time(clock, 2.0 * 86400.0);
	lf_session_step(t.session, 1.0 / 60.0);
	lf_session_step(t.session, 1.0 / 60.0);
	g_assert_cmpuint(lrg_weather_field_get_step_count(lf_atmosphere_get_field(atmosphere)), >=,
	                 steps + 47);
	day = (gint64)(lf_world_time_to_classic(clock) / 1440u);
	g_assert_cmpint(lf_weather_get_weather(weather), ==,
	                lf_atmosphere_weather_at(atmosphere, map_x + 0.5, map_y + 0.5,
	                                         climate < 0 ? LF_CLIMATE_DEFAULT : climate,
	                                         lf_world_time_get_season(clock), day));

	/* the new game starts in Morning Star (winter): snow on the ground */
	g_assert_cmpfloat(lrg_snow_cover_get_level(lf_atmosphere_get_snow(atmosphere)), >, 0.0);

	/* the sky view, headless: bodies, presets, the time-lapse */
	{
		g_autoptr(LfSkyView) view = lf_sky_view_new();
		LfSkyPreset preset;
		LfSkyPreset expected;
		gdouble phase;
		gdouble hours;
		gfloat wind[5];
		gdouble wind_time;
		g_autoptr(GError) error = NULL;

		lf_sky_view_sync(view, t.session, NULL, 0.1);
		g_assert_true(lrg_sky_bodies_get_moon(lf_sky_view_get_bodies(view), 0, &phase, NULL));
		g_assert_cmpfloat_with_epsilon(phase, lf_sky_view_moon_phase(clock, TRUE), 1e-9);
		g_assert_true(lrg_sky_bodies_get_moon(lf_sky_view_get_bodies(view), 1, &phase, NULL));
		g_assert_cmpfloat_with_epsilon(phase, lf_sky_view_moon_phase(clock, FALSE), 1e-9);
		lf_sky_view_get_preset_now(view, &preset);
		{
			gfloat dir[3];

			lrg_celestial_orbit_direction(lf_sky_view_sun_angle(lf_sky_view_get_display_hours(view)),
			                              0.0, dir);
			lf_sky_view_get_preset(lf_weather_get_weather(weather), dir[1], &expected);
		}
		g_assert_cmpmem(preset.zenith, 3, expected.zenith, 3);
		g_assert_true(lf_sky_view_get_wind(view, &wind[0], &wind[1], &wind[2], &wind[3], &wind[4],
		                                   &wind_time));
		g_assert_cmpfloat(wind[2], >, 0.0f);
		g_assert_true(lf_sky_view_is_procedural(view)); /* video.sky-procedural is on by default */

		/* resting with the time-lapse: the sky runs ahead of the clock
		 * within the hour */
		hours = lf_sky_view_get_display_hours(view);
		/* no foes near (the wilderness may spawn some) */
		lf_entity_manager_clear(lf_session_get_entities(t.session));
		if (!lf_rest_start(lf_session_get_rest(t.session), t.session, LF_REST_MODE_LOITER, 3,
		                   &error))
			g_error("rest refused: %s", error->message);
		lf_session_step(t.session, LF_REST_HOUR_SECONDS * 0.5);
		lf_sky_view_sync(view, t.session, NULL, LF_REST_HOUR_SECONDS * 0.5);
		{
			LfRest *rest = lf_session_get_rest(t.session);
			gdouble clock_hours;

			clock_hours = lf_world_time_get_hour(clock) + lf_world_time_get_minute(clock) / 60.0 +
			              lf_world_time_get_second(clock) / 3600.0;
			if (lf_rest_is_resting(rest)) {
				g_assert_cmpfloat(lf_rest_get_hour_progress(rest), >, 0.0);
				g_assert_cmpfloat_with_epsilon(lf_sky_view_get_display_hours(view),
				                               fmod(clock_hours + lf_rest_get_hour_progress(rest), 24.0),
				                               1e-6);
			}
		}
		(void)hours;
	}

	/* the save state round-trips through the session's atmosphere */
	{
		g_autoptr(GVariant) state = lf_atmosphere_save_state(atmosphere);
		g_autoptr(LfAtmosphere) other = lf_atmosphere_new(1);
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_atmosphere_restore_state(other, state, &error));
		g_assert_no_error(error);
		for (i = 0; i < 1000; i += 53)
			g_assert_cmpfloat(lf_atmosphere_get_moisture_at(other, i + 0.5, 100.5), ==,
			                  lf_atmosphere_get_moisture_at(atmosphere, i + 0.5, 100.5));
	}
	game_close(&t);
}

/* with the options off nothing changes: the classic weather rolls */
static void
test_session_classic(void)
{
	Game t;
	LfAtmosphere *atmosphere;
	guint64 steps;

	memset(&t, 0, sizeof(t));
	game_open(&t, FALSE);
	atmosphere = lf_atmosphere_get_for_session(t.session);
	g_assert_nonnull(atmosphere);
	lf_session_step(t.session, 1.0 / 60.0);
	steps = lrg_weather_field_get_step_count(lf_atmosphere_get_field(atmosphere));
	lf_world_time_raise_time(lf_session_get_world_time(t.session), 86400.0);
	lf_session_step(t.session, 1.0 / 60.0);
	/* the fronts never move, the slots are the table's */
	g_assert_cmpuint(lrg_weather_field_get_step_count(lf_atmosphere_get_field(atmosphere)), ==, steps);
	g_assert_cmpfloat(lrg_snow_cover_get_level(lf_atmosphere_get_snow(atmosphere)), >=, 0.0);
	{
		g_autoptr(LfSkyView) view = lf_sky_view_new();
		gfloat wind[5];
		gdouble wind_time;

		lf_sky_view_sync(view, t.session, NULL, 0.1);
		g_assert_false(lf_sky_view_get_wind(view, &wind[0], &wind[1], &wind[2], &wind[3], &wind[4],
		                                    &wind_time));
		g_assert_cmpuint(lf_sky_view_get_sighting_count(view), ==, 0);
		g_assert_false(lf_sky_view_strike(view));
	}
	game_close(&t);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/sky-weather/fronts/weather-from", test_weather_from);
	g_test_add_func("/sky-weather/fronts/wind", test_wind);
	g_test_add_func("/sky-weather/fronts/per-region-and-time", test_fronts_per_region_and_time);
	g_test_add_func("/sky-weather/fronts/sightings-and-map", test_sightings_and_map);
	g_test_add_func("/sky-weather/fronts/snow", test_snow);
	g_test_add_func("/sky-weather/fronts/state", test_state);
	g_test_add_func("/sky-weather/weather/slot-func", test_slot_func);
	g_test_add_func("/sky-weather/sky/moon-phases", test_moon_phases);
	g_test_add_func("/sky-weather/sky/presets", test_presets);
	g_test_add_func("/sky-weather/sky/seasonal-flats", test_seasonal_flats);
	g_test_add_func("/sky-weather/options", test_options);
	g_test_add_func("/sky-weather/session/fronts", test_session_fronts);
	g_test_add_func("/sky-weather/session/classic", test_session_classic);
	return g_test_run();
}
