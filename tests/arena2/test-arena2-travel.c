/*
 * test-arena2-travel.c - travel, the travel map and weather on real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (M8 lane travel; built by the tests/arena2 pattern rule, run
 * by `make test-arena2` once its recipe runs every tests/arena2 binary,
 * see docs/design/lane-requests/travel.org): uses $LIBREFALL_ARENA2 or
 * the autodetected install and skips every case without one.  Checks
 * that the travel map's art loads (overview, region picker, palette,
 * every placed region image, the popup and button art), that the
 * picker and the dots make sense, that the sky files give colours, and
 * that a headless session travels from Daggerfall to Wayrest in a
 * plausible time and arrives beside Wayrest.  Nothing is written.
 */

#include "librefall.h"

#define LIBREFALL_INSIDE
#include "travel/lf-travel-time.h"
#include "travel/lf-travel.h"
#include "travel/lf-travel-map.h"
#include "world/lf-weather.h"
#undef LIBREFALL_INSIDE

#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* MAPS.BSA with CLIMATE.PAK and POLITIC.PAK, as the session opens it */
static LfMapsFile *
open_maps(LfVfs *vfs)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) climate_bytes = NULL;
	g_autoptr(GBytes) politic_bytes = NULL;
	g_autoptr(LfPakFile) climate = NULL;
	g_autoptr(LfPakFile) politic = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	bytes = lf_vfs_map_arena2(vfs, "MAPS.BSA", &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	climate_bytes = lf_vfs_map_arena2(vfs, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	climate = lf_pak_file_new_from_bytes(climate_bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	politic_bytes = lf_vfs_map_arena2(vfs, "POLITIC.PAK", &error);
	g_assert_no_error(error);
	politic = lf_pak_file_new_from_bytes(politic_bytes, "POLITIC.PAK", &error);
	g_assert_no_error(error);
	lf_maps_file_set_climate_pak(maps, climate);
	lf_maps_file_set_politic_pak(maps, politic);
	return maps;
}

/* an IMG of ARENA2 decodes */
static void
assert_img(
	LfVfs       *vfs,
	const gchar *name
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;

	bytes = lf_vfs_map_arena2(vfs, name, &error);
	if (bytes == NULL)
		g_error("%s: %s", name, error->message);
	img = lf_img_file_new_from_bytes(bytes, name, &error);
	if (img == NULL)
		g_error("%s: %s", name, error->message);
	image = lf_img_file_get_image(img);
	g_assert_nonnull(image);
	g_assert_cmpuint(lf_indexed_image_get_width(image), >, 0);
	g_assert_cmpuint(lf_indexed_image_get_height(image), >, 0);
}

/* the art of the travel map and the popup, and every placed region image */
static void
test_travel_map_art(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTravelMap) map = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) regions = NULL;
	static const gchar *const art[] = {
		"TRAV0I00.IMG", "TRAV0I01.IMG", "TRAV0I03.IMG", "TRAV0I04.IMG", "TRAV01I0.IMG",
		"TRAV01I1.IMG", "TRAVAI05.IMG", "TRAVBI05.IMG", "TRAVCI05.IMG", "TRAVDI05.IMG",
		"MBRD00I0.IMG"
	};
	guint images;
	guint region;
	guint i;
	gint x;
	gint y;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	for (i = 0; i < G_N_ELEMENTS(art); i++)
		assert_img(vfs, art[i]);

	maps = open_maps(vfs);
	map = lf_travel_map_new(maps, NULL);
	g_assert_true(lf_travel_map_load_art(map, vfs, &error));
	g_assert_no_error(error);

	/* every image the table places exists and decodes */
	images = 0;
	for (region = 0; region < lf_maps_file_get_region_count(maps); region++) {
		g_auto(GStrv) names = NULL;
		guint count;

		count = lf_travel_map_get_map_count(map, region);
		if (count == 0)
			continue;
		names = lf_travel_map_get_region_map_names(region);
		for (i = 0; i < count; i++) {
			assert_img(vfs, names[i]);
			images++;
		}
	}
	g_assert_cmpuint(images, >=, 50);

	/* the picker names many regions; the land has a region */
	regions = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (y = 0; y < 200; y += 2)
		for (x = 0; x < 320; x += 2) {
			gint r;

			r = lf_travel_map_region_at(map, x, y);
			if (r >= 0)
				g_hash_table_add(regions, GINT_TO_POINTER(r + 1));
		}
	g_assert_cmpuint(g_hash_table_size(regions), >=, 40);

	/* the city-state of Daggerfall shows its towns, coloured from FMAP_PAL.COL */
	{
		g_autoptr(GArray) dots = NULL;
		gint daggerfall;
		guint8 rgb[3];

		daggerfall = lf_maps_file_get_region_index("Daggerfall");
		g_assert_cmpint(daggerfall, >=, 0);
		g_assert_cmpuint(lf_travel_map_get_map_count(map, (guint)daggerfall), >, 0);
		dots = lf_travel_map_list_dots(map, NULL, (guint)daggerfall, 0, LF_TRAVEL_MAP_FILTER_NONE);
		g_test_message("Daggerfall: %u dots", dots->len);
		g_assert_cmpuint(dots->len, >, 50);
		lf_travel_map_get_dot_color(map, 11, rgb);
		g_assert_cmpuint((guint)rgb[0] + rgb[1] + rgb[2], >, 0);
	}
}

/* the sky sets give a colour by day and the night skies exist */
static void
test_sky_colors(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWeather) weather = NULL;
	guint8 rgb[3];
	gint base;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	clock = lf_world_time_new();
	weather = lf_weather_new(NULL, NULL);
	for (base = 0; base < 32; base += 8) {
		g_autoptr(GError) error = NULL;
		gint index;

		lf_world_time_set(clock, 405, 6, 1, 10, 0, 0.0);
		index = lf_weather_get_sky_index(weather, base, lf_world_time_get_season(clock));
		g_assert_true(lf_weather_read_sky_color(vfs, index, clock, rgb, &error));
		g_assert_no_error(error);
		lf_world_time_set(clock, 405, 6, 1, 23, 0, 0.0);
		g_assert_true(lf_weather_read_sky_color(vfs, index, clock, rgb, &error));
		g_assert_no_error(error);

		/* the rain skies of the set */
		lf_weather_set_weather(weather, LF_WEATHER_TYPE_RAIN, NULL);
		lf_world_time_set(clock, 405, 6, 1, 14, 0, 0.0);
		index = lf_weather_get_sky_index(weather, base, lf_world_time_get_season(clock));
		g_assert_cmpint(index, ==, base + 4);
		g_assert_true(lf_weather_read_sky_color(vfs, index, clock, rgb, &error));
		g_assert_no_error(error);
		lf_weather_set_weather(weather, LF_WEATHER_TYPE_SUNNY, NULL);
	}
}

/* Daggerfall to Wayrest: a plausible trip, headless, arriving beside Wayrest */
static void
test_daggerfall_to_wayrest(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRegion) region = NULL;
	LfTravel *travel;
	LfWeather *weather;
	LfTravelPlan plan;
	LfTravelResult result;
	LfMapsFile *maps;
	LfWorldTime *clock;
	guint region_index;
	guint location_index;
	const LfLocationSummary *wayrest;
	guint64 before;
	gint x;
	gint y;

	if (require_arena2() == NULL)
		return;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 8, "start-in-dungeon", FALSE, "start-tutorial", FALSE,
	             "world-view-distance", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);

	options = lf_new_game_options_new_from_config(config);
	g_free(options->location);
	options->location = g_strdup("Daggerfall");
	g_free(options->region);
	options->region = g_strdup("Daggerfall");
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_EXTERIOR);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), 1000);
	weather = lf_weather_get_for_session(session);
	g_assert_true(lf_session_run_headless(session, 2, &error));

	/* Wayrest's pixel */
	maps = lf_world_get_maps(lf_session_get_world(session));
	g_assert_true(lf_maps_file_find_location(maps, "Wayrest", "Wayrest", &region_index,
	                                         &location_index, &error));
	region = lf_maps_file_get_region(maps, region_index, &error);
	g_assert_no_error(error);
	wayrest = lf_region_get_location(region, location_index);
	g_assert_nonnull(wayrest);

	/* cautious, inns, by ship: days of travel across the Bay's coast */
	travel = lf_travel_get_for_session(session);
	g_assert_true(lf_travel_plan(travel, session, wayrest->map_pixel_x, wayrest->map_pixel_y,
	                             NULL, &plan, &error));
	g_assert_no_error(error);
	g_test_message("Daggerfall (%d, %d) -> Wayrest (%d, %d): %d minutes, %d days, %d gold, "
	               "%d ocean pixels", plan.from_x, plan.from_y, plan.to_x, plan.to_y,
	               plan.minutes, plan.days, plan.total_cost, plan.ocean_pixels);
	g_assert_cmpint(plan.days, >=, 3);
	g_assert_cmpint(plan.days, <=, 40);
	g_assert_cmpint(plan.total_cost, >=, 5);
	/* the plan agrees with the calculator */
	g_assert_cmpint(plan.minutes, ==,
	                lf_travel_time_calculate(maps, plan.from_x, plan.from_y, plan.to_x,
	                                         plan.to_y, &plan.options, NULL));

	clock = lf_session_get_world_time(session);
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_travel_execute(travel, session, &plan, &result, &error));
	g_assert_no_error(error);
	g_assert_false(result.interrupted);
	g_assert_true(result.at_location);
	g_assert_true(lf_travel_get_player_pixel(session, &x, &y));
	g_assert_cmpint(x, ==, wayrest->map_pixel_x);
	g_assert_cmpint(y, ==, wayrest->map_pixel_y);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(lf_session_get_world(session))),
	                ==, "Wayrest");
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, >=, (guint64)plan.minutes * 60);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, <=,
	                 (guint64)plan.minutes * 60 + 24 * 3600);

	/* the session runs on in Wayrest, the weather follows the new climate */
	g_assert_true(lf_session_run_headless(session, 30, &error));
	g_assert_no_error(error);
	g_test_message("weather at Wayrest: %s",
	               lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)lf_weather_get_weather(weather)));
	g_assert_cmpint(lf_weather_get_weather(weather), ==,
	                lf_weather_get_climate_weather(weather,
	                        lf_weather_climate_slot(lf_maps_file_get_climate_index(maps, x, y))));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	g_test_init(&argc, &argv, NULL);

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_add_func("/arena2/travel/map-art", test_travel_map_art);
	g_test_add_func("/arena2/travel/sky-colors", test_sky_colors);
	g_test_add_func("/arena2/travel/daggerfall-to-wayrest", test_daggerfall_to_wayrest);
	return g_test_run();
}
