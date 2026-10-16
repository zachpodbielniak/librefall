/*
 * test-weather.c - regional weather (M8 lane travel, U8.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  The table (data/tables/weather.yaml), the climate mapping,
 * the derived state of every weather (WeatherManager's numbers), the
 * daily climate weathers and their application outside on the
 * synthetic world of lf-test-session, the sky colour from a synthetic
 * SKY file and the save state.
 */

#include <librefall.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define LIBREFALL_INSIDE
#include "world/lf-weather.h"
#include "world/lf-weather-view.h"
#undef LIBREFALL_INSIDE

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* the table                                                           */
/* ------------------------------------------------------------------ */

static void
test_table(void)
{
	g_autoptr(LfWeather) weather = NULL;
	guint c;
	guint s;

	weather = lf_weather_new(NULL, NULL);

	/* a few cells of the Chronicles' table */
	g_assert_cmpfloat_with_epsilon(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_WOODLANDS,
	                               LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SUNNY), 60.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_MOUNTAINS,
	                               LF_WORLD_SEASON_WINTER, LF_WEATHER_TYPE_SNOW), 35.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_JUNGLE,
	                               LF_WORLD_SEASON_SPRING, LF_WEATHER_TYPE_RAIN), 37.0, 1e-9);
	g_assert_cmpfloat(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_DESERT,
	                  LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SNOW), ==, 0.0);
	g_assert_cmpfloat(lf_weather_get_chance(weather, (LfWeatherClimate)9,
	                  LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SUNNY), ==, 0.0);

	/* every season adds up to 100 */
	for (c = 0; c < LF_WEATHER_CLIMATE_COUNT; c++) {
		for (s = 0; s < 4; s++) {
			gdouble total;
			guint t;

			total = 0.0;
			for (t = 0; t < LF_WEATHER_TYPE_COUNT; t++)
				total += lf_weather_get_chance(weather, (LfWeatherClimate)c, (LfWorldSeason)s,
				                               (LfWeatherType)t);
			g_assert_cmpfloat_with_epsilon(total, 100.0, 1e-6);
		}
	}
}

/* a season that does not add up is normalized; a missing table is sunny */
static void
test_table_custom(void)
{
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfTables) empty = NULL;
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(LfWeather) sunny = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	tables = lf_tables_new();
	g_assert_true(lf_tables_load_data(tables, "weather",
		"provenance:\n  source: test\n  license: test\n"
		"data:\n  climates:\n    desert:\n      summer: {sunny: 10, rain: 40}\n", &error));
	g_assert_no_error(error);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*normalizing*");
	weather = lf_weather_new(tables, NULL);
	g_test_assert_expected_messages();
	g_assert_cmpfloat_with_epsilon(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_DESERT,
	                               LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_RAIN), 80.0, 1e-9);
	/* cells the table leaves out stay always sunny */
	g_assert_cmpfloat(lf_weather_get_chance(weather, LF_WEATHER_CLIMATE_SWAMP,
	                  LF_WORLD_SEASON_FALL, LF_WEATHER_TYPE_SUNNY), ==, 100.0);

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*always sunny*");
	empty = lf_tables_new();
	sunny = lf_weather_new(empty, NULL);
	g_test_assert_expected_messages();
	random = lf_random_new(5);
	for (i = 0; i < 50; i++)
		g_assert_cmpint(lf_weather_roll(sunny, LF_WEATHER_CLIMATE_SWAMP, LF_WORLD_SEASON_SPRING,
		                                random), ==, LF_WEATHER_TYPE_SUNNY);
}

/* the rolls follow the chances */
static void
test_roll(void)
{
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(LfRandom) random = NULL;
	guint counts[LF_WEATHER_TYPE_COUNT];
	guint i;
	const guint n = 20000;

	weather = lf_weather_new(NULL, NULL);
	random = lf_random_new(1234);
	memset(counts, 0, sizeof(counts));
	for (i = 0; i < n; i++)
		counts[lf_weather_roll(weather, LF_WEATHER_CLIMATE_WOODLANDS, LF_WORLD_SEASON_SUMMER,
		                       random)]++;
	/* 60 / 20 / 5 / 0 / 10 / 5 / 0 percent, within 1.5 points */
	g_assert_cmpfloat(fabs(counts[LF_WEATHER_TYPE_SUNNY] * 100.0 / n - 60.0), <, 1.5);
	g_assert_cmpfloat(fabs(counts[LF_WEATHER_TYPE_CLOUDY] * 100.0 / n - 20.0), <, 1.5);
	g_assert_cmpfloat(fabs(counts[LF_WEATHER_TYPE_RAIN] * 100.0 / n - 10.0), <, 1.5);
	g_assert_cmpuint(counts[LF_WEATHER_TYPE_SNOW], ==, 0);
	g_assert_cmpuint(counts[LF_WEATHER_TYPE_FOG], ==, 0);

	/* the same seed, the same weathers */
	{
		g_autoptr(LfRandom) a = lf_random_new(77);
		g_autoptr(LfRandom) b = lf_random_new(77);

		for (i = 0; i < 100; i++)
			g_assert_cmpint(lf_weather_roll(weather, LF_WEATHER_CLIMATE_SWAMP,
			                                LF_WORLD_SEASON_WINTER, a), ==,
			                lf_weather_roll(weather, LF_WEATHER_CLIMATE_SWAMP,
			                                LF_WORLD_SEASON_WINTER, b));
	}
}

static void
test_climates(void)
{
	/* WeatherTable.GetWeather */
	g_assert_cmpint(lf_weather_climate_from_world(LF_CLIMATE_DESERT2), ==, LF_WEATHER_CLIMATE_DESERT);
	g_assert_cmpint(lf_weather_climate_from_world(LF_CLIMATE_MOUNTAIN_WOODS), ==,
	                LF_WEATHER_CLIMATE_MOUNTAINS);
	g_assert_cmpint(lf_weather_climate_from_world(LF_CLIMATE_OCEAN), ==, LF_WEATHER_CLIMATE_SWAMP);
	g_assert_cmpint(lf_weather_climate_from_world(LF_CLIMATE_RAINFOREST), ==,
	                LF_WEATHER_CLIMATE_JUNGLE);
	g_assert_cmpint(lf_weather_climate_from_world(-1), ==, LF_WEATHER_CLIMATE_WOODLANDS);

	/* the climate weather slots (climateIndices) */
	g_assert_cmpint(lf_weather_climate_slot(LF_CLIMATE_OCEAN), ==, LF_WEATHER_CLIMATE_DESERT);
	g_assert_cmpint(lf_weather_climate_slot(LF_CLIMATE_MOUNTAIN), ==, LF_WEATHER_CLIMATE_MOUNTAINS);
	g_assert_cmpint(lf_weather_climate_slot(LF_CLIMATE_MOUNTAIN_WOODS), ==,
	                LF_WEATHER_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_weather_climate_slot(LF_CLIMATE_SWAMP), ==, LF_WEATHER_CLIMATE_SWAMP);
	g_assert_cmpint(lf_weather_climate_slot(LF_CLIMATE_SUBTROPICAL), ==,
	                LF_WEATHER_CLIMATE_SUBTROPICAL);
	g_assert_cmpint(lf_weather_climate_slot(500), ==, LF_WEATHER_CLIMATE_WOODLANDS);

	g_assert_true(lf_weather_is_snow_free_climate(LF_CLIMATE_DESERT));
	g_assert_true(lf_weather_is_snow_free_climate(LF_CLIMATE_SUBTROPICAL));
	g_assert_false(lf_weather_is_snow_free_climate(LF_CLIMATE_WOODLANDS));

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, LF_WEATHER_TYPE_THUNDER), ==, "thunder");
}

/* ------------------------------------------------------------------ */
/* the derived state                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
	guint         changes;
	LfWeatherType current;
	LfWeatherType previous;
	guint         hooks;
	gchar        *hook_weather;
	gchar        *hook_previous;
} Seen;

static void
on_changed(
	LfWeather     *weather,
	LfWeatherType  current,
	LfWeatherType  previous,
	gpointer       user_data
){
	Seen *seen;

	(void)weather;
	seen = (Seen *)user_data;
	seen->changes++;
	seen->current = current;
	seen->previous = previous;
}

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Seen *seen;

	seen = (Seen *)user_data;
	seen->hooks++;
	g_free(seen->hook_weather);
	g_free(seen->hook_previous);
	seen->hook_weather = g_strdup(lf_hook_event_get_string(event, "weather"));
	seen->hook_previous = g_strdup(lf_hook_event_get_string(event, "previous"));
	return FALSE;
}

static void
test_effects(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfWeatherFog fog;
	Seen seen;
	guint8 sky[3] = { 10, 20, 30 };
	guint8 rgb[3];
	gboolean rain1;
	gboolean rain2;
	guint i;

	memset(&seen, 0, sizeof(seen));
	hooks = lf_hook_bus_new();
	lf_hook_bus_connect(hooks, LF_HOOK_WEATHER_CHANGED, on_hook, &seen, NULL, 0);
	weather = lf_weather_new(NULL, hooks);
	g_signal_connect(weather, "changed", G_CALLBACK(on_changed), &seen);

	/* --- sunny: the defaults --- */
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SUNNY);
	g_assert_false(lf_weather_is_overcast(weather));
	g_assert_true(lf_weather_shows_night_sky(weather));
	g_assert_cmpint(lf_weather_get_sky_index(weather, 24, LF_WORLD_SEASON_SUMMER), ==, 26);
	lf_weather_get_fog(weather, LF_SPACE_EXTERIOR, &fog);
	g_assert_cmpint(fog.mode, ==, LF_WEATHER_FOG_MODE_LINEAR);
	g_assert_cmpfloat(fog.end, ==, 2400.0f);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_SUMMER), ==, 1.0f);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_WINTER), ==, 0.65f);
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_SUNNY);
	g_assert_cmpint(lf_weather_get_ambient_preset(weather, TRUE), ==, LF_AMBIENT_PRESET_SUNNY_DAY);
	g_assert_cmpint(lf_weather_get_ambient_preset(weather, FALSE), ==,
	                LF_AMBIENT_PRESET_CLEAR_NIGHT);
	lf_weather_get_fog_color(weather, LF_SPACE_EXTERIOR, sky, rgb);
	g_assert_cmpmem(rgb, 3, sky, 3);

	/* --- setting the same weather is silent --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_SUNNY, NULL);
	g_assert_cmpuint(seen.changes, ==, 0);
	g_assert_cmpuint(seen.hooks, ==, 0);

	/* --- rain --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_RAIN, NULL);
	g_assert_cmpuint(seen.changes, ==, 1);
	g_assert_cmpint(seen.current, ==, LF_WEATHER_TYPE_RAIN);
	g_assert_cmpint(seen.previous, ==, LF_WEATHER_TYPE_SUNNY);
	g_assert_cmpuint(seen.hooks, ==, 1);
	g_assert_cmpstr(seen.hook_weather, ==, "rain");
	g_assert_cmpstr(seen.hook_previous, ==, "sunny");
	g_assert_true(lf_weather_is_raining(weather));
	g_assert_false(lf_weather_is_storming(weather));
	g_assert_true(lf_weather_is_overcast(weather));
	g_assert_false(lf_weather_shows_night_sky(weather));
	g_assert_cmpint(lf_weather_get_sky_style(weather), ==, LF_WEATHER_SKY_STYLE_RAIN1);
	g_assert_cmpint(lf_weather_get_sky_index(weather, 24, LF_WORLD_SEASON_SUMMER), ==, 28);
	lf_weather_get_fog(weather, LF_SPACE_EXTERIOR, &fog);
	g_assert_cmpint(fog.mode, ==, LF_WEATHER_FOG_MODE_EXPONENTIAL);
	g_assert_cmpfloat(fog.density, ==, 0.003f);
	g_assert_true(fog.exclude_sky);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_WINTER), ==, 0.45f);
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_RAIN);
	g_assert_cmpint(lf_weather_get_ambient_preset(weather, TRUE), ==, LF_AMBIENT_PRESET_RAIN);
	lf_weather_get_fog_color(weather, LF_SPACE_EXTERIOR, sky, rgb);
	g_assert_cmpmem(rgb, 3, sky, 3);

	/* --- thunder --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_THUNDER, NULL);
	g_assert_true(lf_weather_is_storming(weather));
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_SUMMER), ==, 0.25f);
	g_assert_cmpint(lf_weather_get_ambient_preset(weather, FALSE), ==, LF_AMBIENT_PRESET_STORM);
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_RAIN);

	/* --- fog: heavy and grey, over the sky too --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_FOG, NULL);
	lf_weather_get_fog(weather, LF_SPACE_EXTERIOR, &fog);
	g_assert_cmpfloat(fog.density, ==, 0.05f);
	g_assert_false(fog.exclude_sky);
	lf_weather_get_fog_color(weather, LF_SPACE_EXTERIOR, sky, rgb);
	g_assert_cmpuint(rgb[0], ==, 127);
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_OVERCAST);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_SUMMER), ==, 0.65f);

	/* --- snow --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_SNOW, NULL);
	g_assert_true(lf_weather_is_snowing(weather));
	g_assert_cmpint(lf_weather_get_sky_style(weather), ==, LF_WEATHER_SKY_STYLE_SNOW1);
	g_assert_cmpint(lf_weather_get_sky_index(weather, 0, LF_WORLD_SEASON_WINTER), ==, 6);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_SUMMER), ==, 0.45f);
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_SNOW);
	lf_weather_get_fog(weather, LF_SPACE_EXTERIOR, &fog);
	g_assert_cmpfloat(fog.density, ==, 0.005f);
	/* exponential 0.005 is denser than rain: grey */
	lf_weather_get_fog_color(weather, LF_SPACE_EXTERIOR, sky, rgb);
	g_assert_cmpuint(rgb[1], ==, 127);

	/* --- overcast and cloudy --- */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_OVERCAST, NULL);
	g_assert_true(lf_weather_is_overcast(weather));
	g_assert_cmpint(lf_weather_get_sky_style(weather), ==, LF_WEATHER_SKY_STYLE_NORMAL);
	g_assert_cmpfloat(lf_weather_get_sunlight_scale(weather, LF_WORLD_SEASON_SUMMER), ==, 0.65f);
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_CLOUDY, NULL);
	g_assert_false(lf_weather_is_overcast(weather));
	g_assert_cmpint(lf_weather_get_music_weather(weather), ==, LF_MUSIC_WEATHER_CLOUDY);

	/* --- inside: the space's own fog, black --- */
	lf_weather_get_fog(weather, LF_SPACE_INTERIOR, &fog);
	g_assert_cmpfloat(fog.density, ==, 0.001f);
	lf_weather_get_fog(weather, LF_SPACE_DUNGEON, &fog);
	g_assert_cmpfloat(fog.density, ==, 0.005f);
	lf_weather_get_fog_color(weather, LF_SPACE_DUNGEON, sky, rgb);
	g_assert_cmpuint(rgb[0] + rgb[1] + rgb[2], ==, 0);

	/* --- the rain sky variant is a coin flip --- */
	random = lf_random_new(9);
	rain1 = FALSE;
	rain2 = FALSE;
	for (i = 0; i < 40; i++) {
		lf_weather_set_weather(weather, LF_WEATHER_TYPE_RAIN, random);
		if (lf_weather_get_sky_style(weather) == LF_WEATHER_SKY_STYLE_RAIN1)
			rain1 = TRUE;
		else if (lf_weather_get_sky_style(weather) == LF_WEATHER_SKY_STYLE_RAIN2)
			rain2 = TRUE;
		lf_weather_set_weather(weather, LF_WEATHER_TYPE_SUNNY, random);
	}
	g_assert_true(rain1 && rain2);

	g_free(seen.hook_weather);
	g_free(seen.hook_previous);
}

static void
test_climate_weathers(void)
{
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(LfRandom) random = NULL;

	weather = lf_weather_new(NULL, NULL);
	random = lf_random_new(3);
	lf_weather_roll_climate_weathers(weather, LF_WORLD_SEASON_SUMMER, random);
	/* the desert never snows or fogs in summer */
	g_assert_cmpint(lf_weather_get_climate_weather(weather, LF_WEATHER_CLIMATE_DESERT), <=,
	                LF_WEATHER_TYPE_CLOUDY);

	lf_weather_set_climate_weather(weather, LF_WEATHER_CLIMATE_SWAMP, LF_WEATHER_TYPE_FOG);
	lf_weather_set_climate_weather(weather, LF_WEATHER_CLIMATE_DESERT, LF_WEATHER_TYPE_SUNNY);
	g_assert_true(lf_weather_apply_climate(weather, LF_CLIMATE_SWAMP, NULL));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_FOG);
	g_assert_false(lf_weather_apply_climate(weather, LF_CLIMATE_SWAMP, NULL));
	/* the ocean uses the desert's slot */
	g_assert_true(lf_weather_apply_climate(weather, LF_CLIMATE_OCEAN, NULL));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SUNNY);
}

/* ------------------------------------------------------------------ */
/* in a session                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfWeather *weather;   /* borrowed */
	Seen       seen;
} Sky;

static void
sky_open(
	Sky      *t,
	gboolean  in_dungeon
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	g_object_set(t->world.config, "start-in-dungeon", in_dungeon, "start-tutorial", FALSE,
	             NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	t->weather = lf_weather_get_for_session(t->session);
	g_assert_true(lf_weather_get_for_session(t->session) == t->weather);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_WEATHER_CHANGED, on_hook, &t->seen, NULL, 0);
}

static void
sky_teardown(Sky *t)
{
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	g_free(t->seen.hook_weather);
	g_free(t->seen.hook_previous);
}

static void
step(Sky *t)
{
	lf_session_step(t->session, 1.0 / 60.0);
}

/* the ticks roll the day's weathers and apply the pixel's slot */
static void
test_session_outside(void)
{
	Sky t;
	LfWorldTime *clock;
	LfWeatherType slot;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) day_before = NULL;
	g_autoptr(GError) error = NULL;

	memset(&t, 0, sizeof(t));
	sky_open(&t, FALSE);
	clock = lf_session_get_world_time(t.session);

	/* the first tick rolls (the woods of Castle Test use slot 5) */
	step(&t);
	slot = lf_weather_get_climate_weather(t.weather, LF_WEATHER_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_weather_get_weather(t.weather), ==, slot);

	/* a forced slot applies at the next tick, with the hook */
	lf_weather_set_climate_weather(t.weather, LF_WEATHER_CLIMATE_WOODLANDS,
	                               slot == LF_WEATHER_TYPE_SNOW ? LF_WEATHER_TYPE_RAIN
	                                                            : LF_WEATHER_TYPE_SNOW);
	t.seen.hooks = 0;
	step(&t);
	g_assert_cmpint(lf_weather_get_weather(t.weather), !=, slot);
	g_assert_cmpuint(t.seen.hooks, ==, 1);

	/* the next day rolls again (several days pass in any case) */
	day_before = lf_weather_save_state(t.weather);
	lf_world_time_raise_time(clock, 3.0 * 86400.0);
	step(&t);
	state = lf_weather_save_state(t.weather);
	{
		gint64 before;
		gint64 after;

		g_assert_true(g_variant_lookup(day_before, "day", "x", &before));
		g_assert_true(g_variant_lookup(state, "day", "x", &after));
		g_assert_cmpint(after, ==, before + 3);
	}
	g_assert_cmpint(lf_weather_get_weather(t.weather), ==,
	                lf_weather_get_climate_weather(t.weather, LF_WEATHER_CLIMATE_WOODLANDS));

	/* the state comes back; a restored weather stands until a change */
	{
		g_autoptr(LfWeather) other = NULL;

		other = lf_weather_new(NULL, NULL);
		g_assert_true(lf_weather_restore_state(other, state, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_weather_get_weather(other), ==, lf_weather_get_weather(t.weather));
		g_assert_cmpint(lf_weather_get_climate_weather(other, LF_WEATHER_CLIMATE_DESERT), ==,
		                lf_weather_get_climate_weather(t.weather, LF_WEATHER_CLIMATE_DESERT));
	}
	sky_teardown(&t);
}

/* inside nothing changes until the player is out */
static void
test_session_inside(void)
{
	Sky t;
	LfWeatherType before;
	g_autoptr(GError) error = NULL;

	memset(&t, 0, sizeof(t));
	sky_open(&t, TRUE);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(t.session)), ==, LF_SPACE_DUNGEON);
	step(&t);
	before = lf_weather_get_weather(t.weather);
	lf_weather_set_climate_weather(t.weather, LF_WEATHER_CLIMATE_WOODLANDS,
	                               before == LF_WEATHER_TYPE_FOG ? LF_WEATHER_TYPE_CLOUDY
	                                                             : LF_WEATHER_TYPE_FOG);
	step(&t);
	g_assert_cmpint(lf_weather_get_weather(t.weather), ==, before);

	g_assert_true(lf_world_exit_interior(lf_session_get_world(t.session), &error));
	g_assert_no_error(error);
	step(&t);
	g_assert_cmpint(lf_weather_get_weather(t.weather), ==,
	                lf_weather_get_climate_weather(t.weather, LF_WEATHER_CLIMATE_WOODLANDS));
	sky_teardown(&t);
}

static void
test_state_invalid(void)
{
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) bad_slot = NULL;
	g_autoptr(GError) error = NULL;

	weather = lf_weather_new(NULL, NULL);
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"{'weather': <int32 42>, 'sky-style': <int32 0>, 'slots': <[0, 0, 0, 0, 0, 0]>, "
		"'day': <int64 0>, 'initialized': <true>}"));
	g_assert_false(lf_weather_restore_state(weather, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bad_slot = g_variant_ref_sink(g_variant_new_parsed(
		"{'weather': <int32 1>, 'sky-style': <int32 0>, 'slots': <[0, 0, 9, 0, 0, 0]>, "
		"'day': <int64 0>, 'initialized': <true>}"));
	g_assert_false(lf_weather_restore_state(weather, bad_slot, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SUNNY);
}

/* ------------------------------------------------------------------ */
/* the sky colour                                                      */
/* ------------------------------------------------------------------ */

/*
 * a SKY file whose frame n has palette colour 9 = (n, 2n, 200) and
 * colour 9 at the bottom-left pixel of both records
 */
static GBytes *
build_sky(void)
{
	guint8 *data;
	guint frame;
	guint record;

	data = (guint8 *)g_malloc0(LF_SKY_FILE_SIZE);
	for (frame = 0; frame < LF_SKY_FRAME_COUNT; frame++) {
		data[frame * 776 + 8 + 9 * 3 + 0] = (guint8)frame;
		data[frame * 776 + 8 + 9 * 3 + 1] = (guint8)(2 * frame);
		data[frame * 776 + 8 + 9 * 3 + 2] = (guint8)200;
	}
	for (record = 0; record < 2; record++)
		for (frame = 0; frame < LF_SKY_FRAME_COUNT; frame++)
			data[549120 + (gsize)(record * 32 + frame) * 512 * 220 + 219 * 512] =
				(guint8)(record == 1 ? 9 : 0);
	return g_bytes_new_take(data, LF_SKY_FILE_SIZE);
}

static void
test_sky_color(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(GError) error = NULL;
	guint8 rgb[3];
	gint frame;

	root = g_dir_make_tmp("lf-weather-XXXXXX", NULL);
	bytes = build_sky();
	path = g_build_filename(root, "SKY26.DAT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
	vfs = lf_vfs_new(root);
	clock = lf_world_time_new();

	/* a morning frame: the west record's frame n */
	lf_world_time_set(clock, 405, 6, 1, 9, 0, 0.0);
	frame = lf_world_time_get_sky_frame(clock);
	g_assert_cmpint(frame, <, LF_SKY_FRAME_COUNT);
	g_assert_true(lf_weather_read_sky_color(vfs, 26, clock, rgb, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(rgb[0], ==, (guint)frame);
	g_assert_cmpuint(rgb[1], ==, (guint)(2 * frame));

	/* the afternoon replays 63 - n from the east record (index 0 there) */
	lf_world_time_set(clock, 405, 6, 1, 16, 0, 0.0);
	frame = lf_world_time_get_sky_frame(clock);
	g_assert_cmpint(frame, >=, LF_SKY_FRAME_COUNT);
	g_assert_true(lf_weather_read_sky_color(vfs, 26, clock, rgb, &error));
	g_assert_cmpuint(rgb[0], ==, 0);

	/* missing files and the night without NITE art */
	g_assert_false(lf_weather_read_sky_color(vfs, 3, clock, rgb, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	lf_world_time_set(clock, 405, 6, 1, 23, 0, 0.0);
	g_assert_false(lf_weather_read_sky_color(vfs, 26, clock, rgb, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_weather_read_sky_color(vfs, 120, clock, rgb, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	g_unlink(path);
	g_rmdir(root);
}

/* ------------------------------------------------------------------ */
/* the presentation (no GPU: lf_weather_view_draw() is not called)     */
/* ------------------------------------------------------------------ */

static void
test_view(void)
{
	g_autoptr(LfWeather) weather = NULL;
	g_autoptr(LfWeatherView) view = NULL;
	guint i;

	weather = lf_weather_new(NULL, NULL);
	view = lf_weather_view_new();
	g_assert_nonnull(lf_weather_view_get_manager(view));

	/* clear skies show nothing */
	lf_weather_view_sync(view, weather, LF_SPACE_EXTERIOR);
	lf_weather_view_update(view, 0.5f);
	g_assert_null(lf_weather_view_get_active(view));
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), ==, 0);

	/* rain fades in outside */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_RAIN, NULL);
	lf_weather_view_sync(view, weather, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(lf_weather_view_get_active(view), ==, "rain");
	for (i = 0; i < 20; i++)
		lf_weather_view_update(view, 0.5f);
	g_assert_cmpfloat(lf_weather_view_get_intensity(view), >, 0.0f);
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), >, 0);
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), <=, LF_WEATHER_VIEW_MAX_PARTICLES);

	/* inside: off at once */
	lf_weather_view_sync(view, weather, LF_SPACE_INTERIOR);
	lf_weather_view_update(view, 0.1f);
	g_assert_null(lf_weather_view_get_active(view));
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), ==, 0);

	/* snow, storm and fog outside */
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_SNOW, NULL);
	lf_weather_view_sync(view, weather, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(lf_weather_view_get_active(view), ==, "snow");
	for (i = 0; i < 20; i++)
		lf_weather_view_update(view, 0.5f);
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), >, 0);
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_THUNDER, NULL);
	lf_weather_view_sync(view, weather, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(lf_weather_view_get_active(view), ==, "storm");
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_FOG, NULL);
	lf_weather_view_sync(view, weather, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(lf_weather_view_get_active(view), ==, "fog");
	g_assert_false(lf_weather_view_is_flashing(view));
	for (i = 0; i < 20; i++)
		lf_weather_view_update(view, 0.5f);
	g_assert_cmpfloat(lf_weather_view_get_intensity(view), >, 0.0f);
	g_assert_cmpuint(lf_weather_view_get_particle_count(view), ==, 0);

	/* no weather object: clear */
	lf_weather_view_sync(view, NULL, LF_SPACE_EXTERIOR);
	g_assert_null(lf_weather_view_get_active(view));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/weather/table", test_table);
	g_test_add_func("/weather/table/custom", test_table_custom);
	g_test_add_func("/weather/roll", test_roll);
	g_test_add_func("/weather/climates", test_climates);
	g_test_add_func("/weather/effects", test_effects);
	g_test_add_func("/weather/climate-weathers", test_climate_weathers);
	g_test_add_func("/weather/session/outside", test_session_outside);
	g_test_add_func("/weather/session/inside", test_session_inside);
	g_test_add_func("/weather/state/invalid", test_state_invalid);
	g_test_add_func("/weather/sky-color", test_sky_color);
	g_test_add_func("/weather/view", test_view);
	return g_test_run();
}
