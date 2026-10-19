/*
 * test-sea.c - real-time sailing, deep water and the harbours (M15 U15.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws (the ships table and its refusals, the points of sail and the
 * speed under wind angles, buoyancy, the wind field's determinism, the
 * step: rowing, steering, the anchor, running aground, damage and
 * wrecks, crew effects), ship states, the seabed on a synthetic
 * WOODS.WLD (the depth law, sampling determinism, regions, the coast and
 * the shoreline, the sampler's lowered terrain), a harbour laid out at
 * the synthetic port town, and a session on the synthetic world: the
 * shipyard (buy, repair, upgrade, sell), the crew hall, boarding at the
 * quay, sailing under the player's input, docking at a berth, leaving at
 * sea, deep water's surface, the lighthouses, the save section, sailing
 * off, the harbour window and lf.sea from Lua.  No game data.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

#define DT (1.0 / 60.0)
/* the synthetic coast: WOODS rows from this one south are sea floor */
#define SEA_ROW (200)

/* ------------------------------------------------------------------ */
/* Synthetic data                                                      */
/* ------------------------------------------------------------------ */

/*
 * build_woods:
 * A 128 x 256 WOODS.WLD (as lf_tl_build_woods()): rows north of SEA_ROW
 * have small height 10 and relief 10 (land well above the sea), rows
 * from SEA_ROW south 0 and 0 (the sea floor).  Pixel SEA_ROW's south
 * edge is its own (low) value and its north edge its northern
 * neighbour's, so the coast crosses inside it.
 */
static GBytes *
build_woods(void)
{
	GByteArray *b;
	gsize records;
	gsize height_map;
	guint width;
	guint height;
	guint i;

	width = 128;
	height = 256;
	b = g_byte_array_new();
	lf_tw_u32(b, width * height * 4);
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 28 * 4);
	records = 144 + (gsize)width * height * 4;
	for (i = 0; i < width * height; i++)
		lf_tw_u32(b, (guint32)(records + (gsize)i * 47));
	for (i = 0; i < width * height; i++) {
		guint k;

		lf_tw_zeros(b, 22);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, i / width >= SEA_ROW ? 0 : 10);
	}
	height_map = b->len;
	for (i = 0; i < width * height; i++)
		lf_tw_u8(b, i / width >= SEA_ROW ? 0 : 10);
	lf_tw_patch_u32(b, 28, (guint32)height_map);
	return g_byte_array_free_to_bytes(b);
}

/* CLIMATE.PAK: woodlands with the sea south of the port town */
static GBytes *
build_climate(void)
{
	g_autoptr(GArray) points = NULL;
	gint x;
	gint y;

	points = g_array_new(FALSE, FALSE, sizeof(LfTmPakPoint));
	for (y = SEA_ROW + 1; y <= SEA_ROW + 6; y++) {
		for (x = 90; x <= 110; x++) {
			LfTmPakPoint point;

			point.x = x;
			point.y = y;
			point.value = LF_CLIMATE_OCEAN;
			g_array_append_val(points, point);
		}
	}
	return lf_tm_build_pak(LF_CLIMATE_WOODLANDS, (const LfTmPakPoint *)points->data, points->len);
}

static LfWoodsFile *
open_woods(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfWoodsFile *woods;

	bytes = build_woods();
	woods = lf_woods_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return woods;
}

static LfMapsFile *
open_maps(void)
{
	g_autoptr(GBytes) climate_bytes = NULL;
	g_autoptr(LfPakFile) climate = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	maps = lf_tm_open_fixture();
	climate_bytes = build_climate();
	climate = lf_pak_file_new_from_bytes(climate_bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	lf_maps_file_set_climate_pak(maps, climate);
	return maps;
}

static LfShipTable *
table(void)
{
	LfShipTable *t;

	t = lf_ship_table_get_default();
	g_assert_nonnull(t);
	return t;
}

/* the world X, Z of (u, v) in a map pixel */
static void
pixel_point(
	gint     x,
	gint     y,
	gdouble  u,
	gdouble  v,
	gdouble *world_x,
	gdouble *world_z
){
	gint ox;
	gint oz;

	lf_map_coords_map_pixel_to_world_coord(x, y, &ox, &oz);
	*world_x = (gdouble)ox + u * 32768.0;
	*world_z = (gdouble)oz + v * 32768.0;
}

/* ------------------------------------------------------------------ */
/* The ships table                                                     */
/* ------------------------------------------------------------------ */

static void
test_table(void)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	LfShipTable *ships;
	const LfShipType *previous;
	guint levels;
	gdouble bonus;
	gdouble cost;
	guint i;

	ships = table();
	previous = NULL;
	for (i = 0; i < LF_SHIP_CLASS_COUNT; i++) {
		const LfShipType *type;

		type = lf_ship_table_get_ship_type(ships, (LfShipClass)i);
		g_assert_nonnull(type);
		g_assert_cmpint(type->klass, ==, (gint)i);
		g_assert_cmpuint(type->crew_min, <=, type->crew_max);
		g_assert_cmpfloat(type->length, >, type->beam);
		/* dearer and stouter each in turn (the caravel is lighter and
		 * handier than the cog: a racer, not a hold) */
		if (previous != NULL) {
			g_assert_cmpint(type->price, >, previous->price);
			g_assert_cmpint(type->hull, >, previous->hull);
		}
		previous = type;
	}
	/* rowed boats and sailing ships */
	g_assert_cmpint(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_ROWBOAT)->rig, ==, LF_SHIP_RIG_NONE);
	g_assert_cmpfloat(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_ROWBOAT)->oars, >, 0.0);
	g_assert_cmpfloat(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_SLOOP)->oars, >, 0.0);
	g_assert_cmpfloat(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARRACK)->oars, ==, 0.0);
	g_assert_cmpint(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_COG)->rig, ==, LF_SHIP_RIG_SQUARE);
	g_assert_cmpint(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARAVEL)->rig, ==, LF_SHIP_RIG_FORE_AFT);
	g_assert_cmpuint(lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARRACK)->masts, ==, 3);
	/* the harbour numbers: the berths take the deepest keel */
	g_assert_cmpfloat(lf_ship_table_get_berth_depth(ships), >,
	                  lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARRACK)->depth);
	g_assert_cmpuint(lf_ship_table_get_berth_count(ships, LF_LOCATION_TYPE_TOWN_CITY), >,
	                 lf_ship_table_get_berth_count(ships, LF_LOCATION_TYPE_TOWN_VILLAGE));
	lf_ship_table_get_upgrade(ships, LF_SHIP_UPGRADE_SAILS, &levels, &bonus, &cost);
	g_assert_cmpuint(levels, ==, 2);
	g_assert_cmpfloat(bonus, >, 0.0);
	g_assert_cmpint(lf_ship_table_get_crew_fee(ships), >, 0);

	/* --- refusals: the whole table is validated --- */
	data = g_variant_ref_sink(g_variant_new_parsed("{'types': <{'rowboat': <{'name': <'R'>}>}>}"));
	g_assert_null(lf_ship_table_new_from_data(data, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&data, g_variant_unref);
	data = g_variant_ref_sink(g_variant_new_int32(4));
	g_assert_null(lf_ship_table_new_from_data(data, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&data, g_variant_unref);
	{
		GVariant *good;
		g_autofree gchar *text = NULL;
		g_autofree gchar *bad = NULL;
		g_autoptr(GVariant) parsed = NULL;

		/* the built-in table, with the cog's crew turned round */
		good = lf_tables_get_data(lf_tables_get_default(), "ships");
		g_assert_nonnull(good);
		text = g_variant_print(good, TRUE);
		g_assert_nonnull(strstr(text, "[<int64 4>, <int64 12>]"));
		bad = g_strdup(text);
		memcpy(strstr(bad, "[<int64 4>, <int64 12>]"), "[<int64 9>, <int64 02>]", 23);
		parsed = g_variant_parse(NULL, bad, NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_null(lf_ship_table_new_from_data(parsed, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		/* and whole again */
		{
			g_autoptr(LfShipTable) again = NULL;

			again = lf_ship_table_new_from_data(good, &error);
			g_assert_no_error(error);
			g_assert_nonnull(again);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The wind and the points of sail                                     */
/* ------------------------------------------------------------------ */

static void
test_wind(void)
{
	LfWind a;
	LfWind b;
	LfWind c;
	LfWind fog;
	LfWind storm;
	guint day;

	/* the same arguments, the same wind */
	lf_wind_sample(1u, 30u, 9.5, LF_WEATHER_TYPE_SUNNY, &a);
	lf_wind_sample(1u, 30u, 9.5, LF_WEATHER_TYPE_SUNNY, &b);
	g_assert_cmpfloat(a.towards, ==, b.towards);
	g_assert_cmpfloat(a.speed, ==, b.speed);
	g_assert_cmpfloat(a.towards, >=, 0.0);
	g_assert_cmpfloat(a.towards, <, 360.0);
	/* another seed, another day: another wind */
	lf_wind_sample(2u, 30u, 9.5, LF_WEATHER_TYPE_SUNNY, &c);
	g_assert_true(c.towards != a.towards || c.speed != a.speed);
	/* it changes smoothly over a minute, not by much */
	lf_wind_sample(1u, 30u, 9.5 + 1.0 / 60.0, LF_WEATHER_TYPE_SUNNY, &b);
	g_assert_cmpfloat(fabs(b.towards - a.towards), <, 2.0);
	g_assert_cmpfloat(fabs(b.speed - a.speed), <, 1.0);
	/* the weather scales it */
	lf_wind_sample(1u, 30u, 9.5, LF_WEATHER_TYPE_FOG, &fog);
	lf_wind_sample(1u, 30u, 9.5, LF_WEATHER_TYPE_THUNDER, &storm);
	g_assert_cmpfloat_with_epsilon(fog.speed, a.speed * 0.5, 1e-9);
	g_assert_cmpfloat_with_epsilon(storm.speed, a.speed * 1.9, 1e-9);
	g_assert_cmpfloat(fog.towards, ==, a.towards);
	/* a year of days stays in range */
	for (day = 1; day <= 360; day++) {
		lf_wind_sample(7u, day, 13.0, LF_WEATHER_TYPE_RAIN, &c);
		g_assert_cmpfloat(c.speed, >, 0.0);
		g_assert_cmpfloat(c.speed, <, 30.0);
		g_assert_true(isfinite(c.towards));
	}
	/* non-finite hours are noon's start */
	lf_wind_sample(1u, 30u, NAN, LF_WEATHER_TYPE_SUNNY, &c);
	g_assert_true(isfinite(c.speed));

	/* the angle off the wind: blowing south (yaw 0) comes from the north (180) */
	a.towards = 0.0;
	a.speed = 8.0;
	g_assert_cmpfloat_with_epsilon(lf_wind_angle_off(&a, 180.0), 0.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_wind_angle_off(&a, 0.0), 180.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_wind_angle_off(&a, 90.0), 90.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_wind_angle_off(&a, 270.0), 90.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_wind_angle_off(&a, 225.0), 45.0, 1e-9);
}

static void
test_points_of_sail(void)
{
	g_autoptr(LfShip) cog = NULL;
	g_autoptr(LfShip) caravel = NULL;
	LfShipTable *ships;
	LfWind wind;
	gdouble beam;
	gdouble close;
	gdouble run;
	gdouble irons;

	/* in irons nothing; fore-and-aft points higher, square runs better */
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 0.0), ==, 0.0);
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 30.0), ==, 0.0);
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 50.0), >, 0.0);
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_SQUARE, 50.0), ==, 0.0);
	g_assert_cmpfloat_with_epsilon(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 90.0), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_ship_sail_efficiency(LF_SHIP_RIG_SQUARE, 120.0), 1.0, 1e-9);
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 180.0), <,
	                  lf_ship_sail_efficiency(LF_SHIP_RIG_SQUARE, 180.0));
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_NONE, 90.0), ==, 0.0);
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_SQUARE, NAN), ==, 0.0);
	/* rising from close-hauled to the beam */
	g_assert_cmpfloat(lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 60.0), <,
	                  lf_ship_sail_efficiency(LF_SHIP_RIG_FORE_AFT, 75.0));

	/* --- the speed under wind angles --- */
	ships = table();
	caravel = lf_ship_new(ships, LF_SHIP_CLASS_CARAVEL, NULL);
	caravel->crew = lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARAVEL)->crew_min;
	caravel->sail = 1.0;
	wind.towards = 0.0;     /* from the north */
	wind.speed = lf_ship_table_get_ideal_wind(ships);
	caravel->heading = 90.0;
	beam = lf_ship_get_sail_speed(ships, caravel, &wind);
	g_assert_cmpfloat_with_epsilon(beam, lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARAVEL)->sail, 1e-9);
	caravel->heading = 180.0 - 50.0;
	close = lf_ship_get_sail_speed(ships, caravel, &wind);
	caravel->heading = 0.0;
	run = lf_ship_get_sail_speed(ships, caravel, &wind);
	caravel->heading = 180.0;
	irons = lf_ship_get_sail_speed(ships, caravel, &wind);
	g_assert_cmpfloat(irons, ==, 0.0);
	g_assert_cmpfloat(close, >, 0.0);
	g_assert_cmpfloat(close, <, beam);
	g_assert_cmpfloat(run, <, beam);
	/* a stronger wind drives her harder, to the cap; half sail, half speed */
	caravel->heading = 90.0;
	wind.speed = lf_ship_table_get_ideal_wind(ships) * 2.0;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_sail_speed(ships, caravel, &wind),
	                               beam * lf_ship_table_get_wind_max_factor(ships), 1e-9);
	wind.speed = lf_ship_table_get_ideal_wind(ships) * 0.5;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_sail_speed(ships, caravel, &wind), beam * 0.5, 1e-9);
	wind.speed = lf_ship_table_get_ideal_wind(ships);
	caravel->sail = 0.5;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_sail_speed(ships, caravel, &wind), beam * 0.5, 1e-9);
	caravel->sail = 0.0;
	g_assert_cmpfloat(lf_ship_get_sail_speed(ships, caravel, &wind), ==, 0.0);
	/* the sails upgrade adds its bonus */
	caravel->sail = 1.0;
	caravel->upgrades[LF_SHIP_UPGRADE_SAILS] = 2;
	g_assert_cmpfloat(lf_ship_get_sail_speed(ships, caravel, &wind), >, beam * 1.1);

	/* the square-rigged cog cannot point at 50 degrees, runs at 0.92 */
	cog = lf_ship_new(ships, LF_SHIP_CLASS_COG, NULL);
	cog->crew = 4;
	cog->sail = 1.0;
	cog->heading = 130.0;
	g_assert_cmpfloat(lf_ship_get_sail_speed(ships, cog, &wind), ==, 0.0);
	cog->heading = 0.0;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_sail_speed(ships, cog, &wind),
	                               lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_COG)->sail * 0.92, 1e-9);
}

/* ------------------------------------------------------------------ */
/* Buoyancy, crews, cargo                                              */
/* ------------------------------------------------------------------ */

static void
test_buoyancy_and_crew(void)
{
	g_autoptr(LfShip) carrack = NULL;
	g_autoptr(LfShip) cog = NULL;
	const LfShipType *type;
	LfShipTable *ships;
	gdouble empty;
	gdouble laden;

	ships = table();
	carrack = lf_ship_new(ships, LF_SHIP_CLASS_CARRACK, "Gull");
	g_assert_cmpstr(carrack->name, ==, "Gull");
	type = lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_CARRACK);
	/* Archimedes: draft = mass / (density L B block) */
	empty = lf_ship_get_draft(ships, carrack);
	g_assert_cmpfloat_with_epsilon(empty, (type->mass + LF_SHIP_HAND_MASS) /
	                               (LF_SHIP_WATER_DENSITY * type->length * type->beam * type->block), 1e-9);
	g_assert_cmpfloat(lf_ship_get_freeboard(ships, carrack), >, 0.0);
	/* a full hold sits her deeper, still afloat; ten times over swamps her */
	carrack->cargo = lf_ship_get_capacity(ships, carrack);
	laden = lf_ship_get_draft(ships, carrack);
	g_assert_cmpfloat(laden, >, empty);
	g_assert_cmpfloat(laden, <, type->depth);
	g_assert_cmpfloat_with_epsilon(lf_ship_get_cargo_factor(ships, carrack), 0.8, 1e-9);
	carrack->cargo *= 10.0;
	g_assert_cmpfloat(lf_ship_get_freeboard(ships, carrack), <, 0.0);
	carrack->cargo = 0.0;
	g_assert_cmpfloat(lf_ship_get_cargo_factor(ships, carrack), ==, 1.0);
	/* the hold upgrade */
	carrack->upgrades[LF_SHIP_UPGRADE_HOLD] = 1;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_capacity(ships, carrack), type->cargo * 1.25, 1e-6);

	/* --- crews: short-handed slow and clumsy, a full crew a little more --- */
	cog = lf_ship_new(ships, LF_SHIP_CLASS_COG, NULL);
	cog->crew = 0;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_speed_factor(ships, cog), 0.4, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_handling_factor(ships, cog), 0.35, 1e-9);
	cog->crew = 2;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_speed_factor(ships, cog), 0.7, 1e-9);
	cog->crew = 4;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_speed_factor(ships, cog), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_handling_factor(ships, cog), 1.0, 1e-9);
	cog->crew = 12;
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_speed_factor(ships, cog), 1.15, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_ship_get_crew_handling_factor(ships, cog), 1.3, 1e-9);
	/* each hand weighs her down */
	cog->crew = 0;
	empty = lf_ship_get_draft(ships, cog);
	cog->crew = 12;
	g_assert_cmpfloat(lf_ship_get_draft(ships, cog), >, empty);
	/* a rowboat needs nobody */
	{
		g_autoptr(LfShip) boat = NULL;

		boat = lf_ship_new(ships, LF_SHIP_CLASS_ROWBOAT, NULL);
		g_assert_cmpfloat(lf_ship_get_crew_speed_factor(ships, boat), ==, 1.0);
	}

	/* --- the shipyard's prices --- */
	cog->hull = 100.0;
	g_assert_cmpint(lf_ship_get_repair_cost(ships, cog), ==,
	                (gint)ceil(160.0 * (gdouble)lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_COG)->price /
	                           260.0 / 4.0));
	g_assert_cmpint(lf_ship_get_resale_value(ships, cog), <,
	                lf_ship_table_get_ship_type(ships, LF_SHIP_CLASS_COG)->price / 2);
	cog->hull = lf_ship_get_max_hull(ships, cog);
	g_assert_cmpint(lf_ship_get_repair_cost(ships, cog), ==, 0);
	g_assert_cmpint(lf_ship_get_upgrade_cost(ships, cog, LF_SHIP_UPGRADE_HULL), >, 0);
	cog->upgrades[LF_SHIP_UPGRADE_HULL] = 2;
	g_assert_cmpint(lf_ship_get_upgrade_cost(ships, cog, LF_SHIP_UPGRADE_HULL), ==, -1);
	g_assert_cmpfloat(lf_ship_get_max_hull(ships, cog), ==, floor(260.0 * 1.4 + 0.5));
}

/* ------------------------------------------------------------------ */
/* The step                                                            */
/* ------------------------------------------------------------------ */

/* deep water everywhere west of world X 100 000, land from there */
static gdouble
coast_depth(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	(void)world_z;
	(void)user_data;
	return world_x < 100000.0 ? 10.0 : 0.0;
}

static LfShipStepFlags
run_for(
	LfShip               *ship,
	const LfWind         *wind,
	const LfShipControls *controls,
	gdouble               seconds
){
	LfShipStepFlags all;
	gdouble t;

	all = LF_SHIP_STEP_NONE;
	for (t = 0.0; t < seconds; t += DT)
		all |= lf_ship_step(table(), ship, wind, controls, DT, coast_depth, NULL);
	return all;
}

static void
test_step(void)
{
	g_autoptr(LfShip) boat = NULL;
	LfShipControls controls;
	LfWind calm;
	LfShipStepFlags flags;
	gdouble x0;
	gdouble heading;

	calm.towards = 0.0;
	calm.speed = 0.0;
	boat = lf_ship_new(table(), LF_SHIP_CLASS_ROWBOAT, NULL);
	boat->state = LF_SHIP_STATE_SAILING;
	boat->world_x = 0.0;
	boat->heading = 90.0;       /* east */
	memset(&controls, 0, sizeof(controls));

	/* --- rowing: up to the oars' speed, east --- */
	controls.oars = 1.0;
	flags = run_for(boat, &calm, &controls, 20.0);
	g_assert_true((flags & LF_SHIP_STEP_MOVED) != 0);
	g_assert_cmpfloat_with_epsilon(boat->speed, 2.2, 1e-6);
	g_assert_cmpfloat(boat->world_x / LF_SHIP_DF_UNITS_PER_METRE, >, 38.0);
	g_assert_cmpfloat(boat->world_x / LF_SHIP_DF_UNITS_PER_METRE, <, 44.0);
	g_assert_cmpfloat(fabs(boat->world_z), <, 1e-6);
	/* no sails on a rowboat */
	controls.sail = 1.0;
	run_for(boat, &calm, &controls, 1.0);
	g_assert_cmpfloat(boat->sail, ==, 0.0);
	controls.sail = 0.0;

	/* --- steering: the helm to starboard lowers the yaw --- */
	heading = boat->heading;
	controls.helm = 1.0;
	run_for(boat, &calm, &controls, 1.0);
	g_assert_cmpfloat(boat->heading, <, heading);
	g_assert_cmpfloat(boat->heading, >, heading - 60.0);
	controls.helm = -1.0;
	run_for(boat, &calm, &controls, 2.0);
	g_assert_cmpfloat(boat->heading, >, heading);
	controls.helm = 0.0;
	run_for(boat, &calm, &controls, 1.0);
	g_assert_cmpfloat(boat->rudder, ==, 0.0);
	boat->heading = 90.0;

	/* --- the anchor: she stops and stays --- */
	controls.anchored = TRUE;
	run_for(boat, &calm, &controls, 5.0);
	g_assert_cmpfloat(boat->speed, ==, 0.0);
	x0 = boat->world_x;
	run_for(boat, &calm, &controls, 2.0);
	g_assert_cmpfloat(boat->world_x, ==, x0);
	controls.anchored = FALSE;

	/* --- unrowed and furled she drifts to a stop --- */
	controls.oars = 1.0;
	run_for(boat, &calm, &controls, 5.0);
	controls.oars = 0.0;
	run_for(boat, &calm, &controls, 30.0);
	g_assert_cmpfloat(boat->speed, <, 0.1);
	g_assert_cmpfloat(boat->speed, >=, 0.0);

	/* --- backing: astern at half --- */
	x0 = boat->world_x;
	controls.oars = -1.0;
	run_for(boat, &calm, &controls, 10.0);
	g_assert_cmpfloat_with_epsilon(boat->speed, -1.1, 1e-6);
	g_assert_cmpfloat(boat->world_x, <, x0);
	controls.oars = 0.0;
	boat->speed = 0.0;

	/* --- aground: she stops before the land, her bow in the water --- */
	boat->world_x = 90000.0;
	controls.oars = 1.0;
	flags = run_for(boat, &calm, &controls, 120.0);
	g_assert_true((flags & LF_SHIP_STEP_AGROUND) != 0);
	g_assert_cmpfloat(boat->speed, ==, 0.0);
	g_assert_cmpfloat(boat->world_x, <, 100000.0);
	g_assert_cmpfloat(boat->world_x + 2.25 * LF_SHIP_DF_UNITS_PER_METRE, <, 100000.0);
	/* rowed into the bank at full oars: 4 hull points a metre a second */
	g_assert_true((flags & LF_SHIP_STEP_DAMAGED) != 0);
	g_assert_cmpfloat_with_epsilon(boat->hull, 40.0 - 2.2 * 4.0, 1e-6);
	/* creeping onto it hurts nothing; striking it at speed hurts more */
	boat->speed = 0.3;
	flags = lf_ship_step(table(), boat, &calm, &controls, DT, coast_depth, NULL);
	g_assert_true((flags & LF_SHIP_STEP_AGROUND) != 0);
	g_assert_true((flags & LF_SHIP_STEP_DAMAGED) == 0);
	g_assert_cmpfloat_with_epsilon(boat->hull, 31.2, 1e-6);
	boat->speed = 3.0;
	flags = lf_ship_step(table(), boat, &calm, &controls, DT, coast_depth, NULL);
	g_assert_true((flags & LF_SHIP_STEP_DAMAGED) != 0);
	/* (her way eases towards the oars' speed before she strikes) */
	g_assert_cmpfloat(boat->hull, <, 31.2 - 11.5);
	g_assert_cmpfloat(boat->hull, >, 31.2 - 12.0 - 1e-6);
	/* she backs off the bank */
	controls.oars = -1.0;
	flags = run_for(boat, &calm, &controls, 3.0);
	g_assert_true((flags & LF_SHIP_STEP_MOVED) != 0);
	g_assert_cmpfloat(boat->speed, <, 0.0);

	/* --- a wreck: the last of her hull gone --- */
	boat->hull = 1.0;
	boat->world_x = 99950.0;
	boat->heading = 90.0;
	boat->speed = 3.0;
	controls.oars = 1.0;
	flags = lf_ship_step(table(), boat, &calm, &controls, DT, coast_depth, NULL);
	g_assert_true((flags & LF_SHIP_STEP_WRECKED) != 0);
	g_assert_cmpint(boat->state, ==, LF_SHIP_STATE_WRECKED);
	x0 = boat->world_x;
	g_assert_cmpint(run_for(boat, &calm, &controls, 1.0), ==, LF_SHIP_STEP_NONE);
	g_assert_cmpfloat(boat->world_x, ==, x0);

	/* --- nonsense steps change nothing --- */
	boat->state = LF_SHIP_STATE_SAILING;
	g_assert_cmpint(lf_ship_step(table(), boat, &calm, &controls, -1.0, coast_depth, NULL), ==, LF_SHIP_STEP_NONE);
	g_assert_cmpint(lf_ship_step(table(), boat, &calm, &controls, NAN, coast_depth, NULL), ==, LF_SHIP_STEP_NONE);
	boat->state = LF_SHIP_STATE_BERTHED;
	g_assert_cmpint(lf_ship_step(table(), boat, &calm, &controls, DT, coast_depth, NULL), ==, LF_SHIP_STEP_NONE);
}

static void
test_sailing_and_crew(void)
{
	g_autoptr(LfShip) manned = NULL;
	g_autoptr(LfShip) short_handed = NULL;
	LfShipControls controls;
	LfWind wind;
	gdouble manned_turn;
	gdouble short_turn;

	wind.towards = 0.0;
	wind.speed = 8.0;
	memset(&controls, 0, sizeof(controls));
	controls.sail = 1.0;     /* set all the canvas in two seconds */

	manned = lf_ship_new(table(), LF_SHIP_CLASS_COG, NULL);
	manned->state = LF_SHIP_STATE_SAILING;
	manned->heading = 90.0;   /* a beam reach */
	manned->crew = 4;
	short_handed = lf_ship_copy(manned);
	short_handed->crew = 0;
	run_for(manned, &wind, &controls, 60.0);
	run_for(short_handed, &wind, &controls, 60.0);
	g_assert_cmpfloat(manned->sail, ==, 1.0);
	g_assert_cmpfloat_with_epsilon(manned->speed, lf_ship_get_sail_speed(table(), manned, &wind), 1e-6);
	g_assert_cmpfloat(short_handed->speed, <, manned->speed * 0.5);
	g_assert_cmpfloat(manned->world_x, >, short_handed->world_x);
	/* she cannot sail into the wind: turned head to wind she loses way */
	manned->heading = 180.0;
	run_for(manned, &wind, &controls, 60.0);
	g_assert_cmpfloat(manned->speed, <, 0.05);
	/* the short-handed ship turns slower */
	manned->heading = 90.0;
	short_handed->heading = 90.0;
	manned->speed = 3.0;
	short_handed->speed = 3.0;
	controls.helm = 1.0;
	controls.sail = 0.0;
	run_for(manned, &wind, &controls, 2.0);
	run_for(short_handed, &wind, &controls, 2.0);
	manned_turn = 90.0 - manned->heading;
	short_turn = 90.0 - short_handed->heading;
	g_assert_cmpfloat(manned_turn, >, 0.0);
	g_assert_cmpfloat(short_turn, >, 0.0);
	g_assert_cmpfloat(short_turn, <, manned_turn);

	/* the bob and heel are bounded */
	g_assert_cmpfloat(fabs(lf_ship_get_bob(table(), manned, &wind, 12.0)), <=, 0.6);
	manned->sail = 1.0;
	g_assert_cmpfloat(fabs(lf_ship_get_heel(table(), manned, &wind)), >, 0.0);
	g_assert_cmpfloat(fabs(lf_ship_get_heel(table(), manned, &wind)), <=, 18.0);
}

static void
test_ship_state(void)
{
	g_autoptr(LfShip) ship = NULL;
	g_autoptr(LfShip) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;

	ship = lf_ship_new(table(), LF_SHIP_CLASS_SLOOP, "Kittiwake");
	ship->id = 7;
	ship->state = LF_SHIP_STATE_BERTHED;
	ship->hull = 99.5;
	ship->crew = 3;
	ship->cargo = 450.0;
	ship->upgrades[LF_SHIP_UPGRADE_SAILS] = 1;
	ship->world_x = 3277000.5;
	ship->world_z = 9800000.25;
	ship->heading = 271.5;
	ship->speed = 0.0;
	ship->sail = 0.25;
	ship->rudder = -0.5;
	ship->harbour = g_strdup("100,200");
	ship->berth = 2;
	state = g_variant_ref_sink(lf_ship_save_state(ship));
	back = lf_ship_new_from_state(table(), state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(back->id, ==, 7);
	g_assert_cmpint(back->klass, ==, LF_SHIP_CLASS_SLOOP);
	g_assert_cmpstr(back->name, ==, "Kittiwake");
	g_assert_cmpint(back->state, ==, LF_SHIP_STATE_BERTHED);
	g_assert_cmpfloat(back->hull, ==, 99.5);
	g_assert_cmpuint(back->crew, ==, 3);
	g_assert_cmpfloat(back->cargo, ==, 450.0);
	g_assert_cmpuint(back->upgrades[LF_SHIP_UPGRADE_SAILS], ==, 1);
	g_assert_cmpfloat(back->world_x, ==, 3277000.5);
	g_assert_cmpfloat(back->world_z, ==, 9800000.25);
	g_assert_cmpfloat(back->heading, ==, 271.5);
	g_assert_cmpfloat(back->sail, ==, 0.25);
	g_assert_cmpfloat(back->rudder, ==, -0.5);
	g_assert_cmpstr(back->harbour, ==, "100,200");
	g_assert_cmpuint(back->berth, ==, 2);

	/* --- refusals --- */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "type", "s", "galleon");
	broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_null(lf_ship_new_from_state(table(), broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "sail", "d", NAN);
	broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_null(lf_ship_new_from_state(table(), broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "state", "s", "flying");
	broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_null(lf_ship_new_from_state(table(), broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	/* out-of-range crews and upgrades are clamped, not refused */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "crew", "u", 400u);
	g_variant_dict_insert(&dict, "upgrades", "(uuu)", 9u, 9u, 9u);
	broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_clear_pointer(&back, lf_ship_unref);
	back = lf_ship_new_from_state(table(), broken, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(back->crew, ==, 4);
	g_assert_cmpuint(back->upgrades[LF_SHIP_UPGRADE_HULL], ==, 2);
}

/* ------------------------------------------------------------------ */
/* The seabed and the coast                                            */
/* ------------------------------------------------------------------ */

static void
test_seabed(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(LfSeabed) twin = NULL;
	gdouble x;
	gdouble z;
	gdouble deep;
	gdouble d;
	guint i;

	/* the law */
	g_assert_cmpfloat(lf_seabed_depth_from_raw(LF_TERRAIN_OCEAN_ELEVATION, 1.25f), ==, 0.0);
	g_assert_cmpfloat(lf_seabed_depth_from_raw(LF_TERRAIN_OCEAN_ELEVATION + 10.0f, 1.25f), ==, 0.0);
	g_assert_cmpfloat_with_epsilon(lf_seabed_depth_from_raw(LF_TERRAIN_OCEAN_ELEVATION - 4.0f, 1.25f),
	                               4.0 * LF_SEABED_DEPTH_GAIN * 1.25, 1e-5);
	g_assert_cmpfloat_with_epsilon(lf_seabed_depth_from_raw(-1000.0f, 1.25f),
	                               LF_TERRAIN_OCEAN_ELEVATION * 1.25 * 0.95, 1e-4);
	g_assert_cmpfloat(lf_seabed_depth_from_raw(NAN, 1.25f), ==, 0.0);

	woods = open_woods();
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);
	g_assert_cmpfloat_with_epsilon(lf_seabed_get_sea_level(seabed), LF_TERRAIN_OCEAN_ELEVATION * 1.25, 1e-5);

	/* --- land north, deep sea south --- */
	pixel_point(100, SEA_ROW - 3, 0.5, 0.5, &x, &z);
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, x, z), ==, 0.0);
	g_assert_cmpint(lf_seabed_get_region(seabed, x, z), ==, LF_SEA_REGION_LAND);
	g_assert_cmpfloat(lf_seabed_get_ground_height(seabed, x, z), >, lf_seabed_get_sea_level(seabed));
	pixel_point(100, SEA_ROW + 3, 0.5, 0.5, &x, &z);
	deep = lf_seabed_get_depth(seabed, x, z);
	g_assert_cmpfloat(deep, >, LF_SEA_ABYSS_DEPTH);
	g_assert_cmpint(lf_seabed_get_region(seabed, x, z), ==, LF_SEA_REGION_ABYSS);
	g_assert_true(lf_seabed_is_deep_water(seabed, x, z));
	g_assert_cmpfloat_with_epsilon(lf_seabed_get_ground_height(seabed, x, z), lf_seabed_get_sea_level(seabed) - deep,
	                               1e-6);
	/* off the map: no water known */
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, -5.0, -5.0), ==, 0.0);
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, NAN, 0.0), ==, 0.0);

	/* --- the coast pixel: shallow to the north, deeper to the south --- */
	{
		gdouble north;
		gdouble south;

		north = lf_seabed_get_depth_at_pixel(seabed, 100, SEA_ROW, 0.5, 0.9);
		south = lf_seabed_get_depth_at_pixel(seabed, 100, SEA_ROW, 0.5, 0.02);
		g_assert_cmpfloat(north, ==, 0.0);
		g_assert_cmpfloat(south, >, LF_SEA_DEEP_DEPTH);
	}

	/* --- determinism: the same seabed again, sampled in another order --- */
	twin = lf_seabed_new(woods, maps, 1.25f);
	for (i = 0; i < 64; i++) {
		gdouble u;

		u = (gdouble)i / 63.0;
		pixel_point(100, SEA_ROW, u, 1.0 - u, &x, &z);
		d = lf_seabed_get_depth(seabed, x, z);
		g_assert_cmpfloat(lf_seabed_get_depth(twin, x, z), ==, d);
		g_assert_cmpfloat(lf_seabed_get_depth(seabed, x, z), ==, d);
		g_assert_cmpint(lf_seabed_get_region(seabed, x, z), ==, lf_seabed_region_for_depth(d));
	}
	/* the region bands */
	g_assert_cmpint(lf_seabed_region_for_depth(0.0), ==, LF_SEA_REGION_LAND);
	g_assert_cmpint(lf_seabed_region_for_depth(0.5), ==, LF_SEA_REGION_SHORE);
	g_assert_cmpint(lf_seabed_region_for_depth(3.0), ==, LF_SEA_REGION_SHALLOWS);
	g_assert_cmpint(lf_seabed_region_for_depth(10.0), ==, LF_SEA_REGION_DEEP);
	g_assert_cmpint(lf_seabed_region_for_depth(25.0), ==, LF_SEA_REGION_ABYSS);
}

static void
test_coast(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(LfSeabed) blind = NULL;
	g_autoptr(GArray) shore = NULL;
	g_autoptr(GArray) inland = NULL;
	guint beaches;
	guint i;

	woods = open_woods();
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);

	/* --- from MAPS's climate: the pixels by their neighbours --- */
	g_assert_cmpint(lf_seabed_classify_pixel(seabed, 100, SEA_ROW - 5), ==, LF_COAST_INLAND);
	g_assert_cmpint(lf_seabed_classify_pixel(seabed, 100, SEA_ROW), ==, LF_COAST_SHORE);
	g_assert_cmpint(lf_seabed_classify_pixel(seabed, 100, SEA_ROW + 1), ==, LF_COAST_COASTAL_SEA);
	g_assert_cmpint(lf_seabed_classify_pixel(seabed, 100, SEA_ROW + 3), ==, LF_COAST_OPEN_SEA);
	g_assert_true(lf_seabed_is_sea_pixel(seabed, 100, SEA_ROW + 2));
	g_assert_false(lf_seabed_is_sea_pixel(seabed, 100, SEA_ROW));
	/* past the map's edge is the sea */
	g_assert_true(lf_seabed_is_sea_pixel(seabed, -1, 10));

	/* --- without MAPS: by the heights --- */
	blind = lf_seabed_new(woods, NULL, 1.25f);
	g_assert_true(lf_seabed_is_sea_pixel(blind, 100, SEA_ROW + 2));
	g_assert_false(lf_seabed_is_sea_pixel(blind, 100, SEA_ROW - 2));
	g_assert_cmpint(lf_seabed_classify_pixel(blind, 100, SEA_ROW - 5), ==, LF_COAST_INLAND);
	g_assert_cmpint(lf_seabed_classify_pixel(blind, 100, SEA_ROW), ==, LF_COAST_SHORE);

	/* --- the shoreline inside the coast pixel: along it, facing south --- */
	shore = lf_seabed_find_shore(seabed, 100, SEA_ROW, 2);
	g_assert_cmpuint(shore->len, >=, 30);
	beaches = 0;
	for (i = 0; i < shore->len; i++) {
		LfShorePoint *point;
		gdouble seaward;

		point = &g_array_index(shore, LfShorePoint, i);
		/* the point is dry, the water a step towards the sea */
		g_assert_cmpfloat(lf_seabed_get_depth(seabed, point->world_x, point->world_z), ==, 0.0);
		/* towards the sea is south (yaw 0) give or take a corner */
		seaward = point->toward_sea > 180.0 ? point->toward_sea - 360.0 : point->toward_sea;
		g_assert_cmpfloat(fabs(seaward), <=, 45.0);
		g_assert_true(point->slope >= 0.0);
		if (point->beach)
			beaches++;
	}
	g_assert_cmpuint(beaches, >, 0);
	/* an inland pixel has none */
	inland = lf_seabed_find_shore(seabed, 100, SEA_ROW - 5, 4);
	g_assert_cmpuint(inland->len, ==, 0);
}

static void
test_lower_terrain(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autofree gfloat *raw = NULL;
	g_autofree gfloat *heights = NULL;
	g_autofree gfloat *kept = NULL;
	g_autofree guint8 *tiles = NULL;
	gfloat keep[4];
	gfloat ocean;
	guint lowered;
	guint stone;
	gint i;

	woods = open_woods();
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);
	raw = lf_terrain_generate_raw_heights(woods, 100, SEA_ROW + 1, NULL);
	heights = lf_terrain_generate_heights(woods, 100, SEA_ROW + 1, NULL);
	ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	/* Daggerfall's clamp: the raw floor is hidden under a flat sea */
	for (i = 0; i < LF_TERRAIN_HEIGHTMAP_DIM * LF_TERRAIN_HEIGHTMAP_DIM; i++) {
		if (raw[i] < LF_TERRAIN_OCEAN_ELEVATION)
			g_assert_cmpfloat(fabsf(heights[i] - ocean), <, 1e-6f);
	}
	kept = g_memdup2(heights, sizeof(gfloat) * LF_TERRAIN_HEIGHTMAP_DIM * LF_TERRAIN_HEIGHTMAP_DIM);
	tiles = g_new0(guint8, LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	/* keep a block in the middle */
	keep[0] = 60.0f;
	keep[1] = 68.0f;
	keep[2] = 60.0f;
	keep[3] = 68.0f;
	lf_seabed_lower_terrain(seabed, raw, heights, tiles, keep);
	lowered = 0;
	for (i = 0; i < LF_TERRAIN_HEIGHTMAP_DIM * LF_TERRAIN_HEIGHTMAP_DIM; i++) {
		gint cx;
		gint cy;
		gdouble expect;

		cx = i % LF_TERRAIN_HEIGHTMAP_DIM;
		cy = i / LF_TERRAIN_HEIGHTMAP_DIM;
		if (cx >= 60 && cx <= 68 && cy >= 60 && cy <= 68) {
			g_assert_cmpfloat(heights[i], ==, kept[i]);
			continue;
		}
		if (raw[i] >= LF_TERRAIN_OCEAN_ELEVATION) {
			g_assert_cmpfloat(heights[i], ==, kept[i]);
			continue;
		}
		/* down to the floor: the sea level less the depth, in metres */
		expect = (LF_TERRAIN_OCEAN_ELEVATION * 1.25 - lf_seabed_depth_from_raw(raw[i], 1.25f)) / 1.25 /
		         LF_TERRAIN_MAX_HEIGHT;
		g_assert_cmpfloat(fabs((gdouble)heights[i] - expect), <, 1e-6);
		lowered++;
	}
	g_assert_cmpuint(lowered, >, 10000);
	stone = 0;
	for (i = 0; i < LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM; i++) {
		if (lf_terrain_tile_get_record(tiles[i]) == 3u)
			stone++;
	}
	g_assert_cmpuint(stone, >, 10000);
	/* the kept block's tiles stay water */
	g_assert_cmpuint(lf_terrain_tile_get_record(tiles[64 * LF_TERRAIN_TILEMAP_DIM + 64]), ==, 0u);

	/* --- the sampler with the seabed: the sea's ground below the clamp --- */
	{
		g_autoptr(LfTerrainSampler) sampler = NULL;
		g_autoptr(LfTerrainSample) sample = NULL;
		g_autoptr(LfTerrainSample) flat = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(LfSeabed) current = NULL;

		/* no location in these sea pixels: no blocks are read */
		sampler = lf_terrain_sampler_new(woods, maps, NULL);
		flat = lf_terrain_sampler_sample(sampler, 100, SEA_ROW + 2, &error);
		g_assert_no_error(error);
		lf_terrain_sampler_set_seabed(sampler, seabed);
		current = lf_terrain_sampler_get_seabed(sampler);
		g_assert_true(current == seabed);
		sample = lf_terrain_sampler_sample(sampler, 100, SEA_ROW + 2, &error);
		g_assert_no_error(error);
		g_assert_cmpfloat(lf_terrain_sample_sample_height(sample, 0.5f, 0.5f), <,
		                  lf_terrain_sample_sample_height(flat, 0.5f, 0.5f) - 10.0f);
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_sample_height(flat, 0.5f, 0.5f),
		                               LF_TERRAIN_OCEAN_ELEVATION * 1.25f, 1e-3);
		lf_terrain_sampler_set_seabed(sampler, NULL);
		g_clear_object(&current);
		current = lf_terrain_sampler_get_seabed(sampler);
		g_assert_null(current);
	}
}

/* ------------------------------------------------------------------ */
/* The gaps unit (G6): the floor's props, the shelf, the test world's sea */
/* ------------------------------------------------------------------ */

/*
 * The seabed's rocks and kelp are deterministic per tile, lie only where
 * there is water of their depth, stay inside their tile, and both kinds
 * appear across a sea; dry tiles hold nothing.
 */
static void
test_seabed_props(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *path = NULL;
	guint rocks;
	guint kelp;
	gint tx0;
	gint tz0;
	gint x;
	gint z;

	/* the synthetic test world's sea: a floor 13 to 32 m down, so both kinds fit */
	root = g_dir_make_tmp("lf-test-sea-props-XXXXXX", NULL);
	g_assert_nonnull(root);
	arena2 = lf_tl_make_overworld(root);
	lf_tl_add_sea(arena2, SEA_ROW);
	path = g_build_filename(arena2, "WOODS.WLD", NULL);
	woods = lf_woods_file_new_from_file(path, &error);
	g_assert_no_error(error);
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);
	/* the tiles of the sea pixel (100, SEA_ROW + 2): eight a side */
	tx0 = 100 * 8;
	tz0 = (LF_MAP_PIXEL_HEIGHT - 1 - (SEA_ROW + 2)) * 8;
	rocks = 0;
	kelp = 0;
	for (z = tz0; z < tz0 + 8; z++) {
		for (x = tx0; x < tx0 + 8; x++) {
			g_autoptr(GPtrArray) props = NULL;
			g_autoptr(GPtrArray) again = NULL;
			guint i;

			props = lf_seabed_get_props(seabed, x, z);
			again = lf_seabed_get_props(seabed, x, z);
			g_assert_cmpuint(props->len, ==, again->len);
			g_assert_cmpuint(props->len, <=, 5);
			for (i = 0; i < props->len; i++) {
				const LfSeabedProp *a;
				const LfSeabedProp *b;
				gdouble depth;

				a = (const LfSeabedProp *)g_ptr_array_index(props, i);
				b = (const LfSeabedProp *)g_ptr_array_index(again, i);
				g_assert_cmpint(a->kind, ==, b->kind);
				g_assert_cmpfloat(a->world_x, ==, b->world_x);
				g_assert_cmpfloat(a->world_z, ==, b->world_z);
				g_assert_cmpuint(a->variant, ==, b->variant);
				/* inside its tile, a few metres from the edge */
				g_assert_cmpfloat(a->world_x, >, (gdouble)x * LF_SEABED_TILE);
				g_assert_cmpfloat(a->world_x, <, (gdouble)(x + 1) * LF_SEABED_TILE);
				g_assert_cmpfloat(a->world_z, >, (gdouble)z * LF_SEABED_TILE);
				g_assert_cmpfloat(a->world_z, <, (gdouble)(z + 1) * LF_SEABED_TILE);
				depth = lf_seabed_get_depth(seabed, a->world_x, a->world_z);
				g_assert_cmpfloat(a->depth, ==, depth);
				if (a->kind == LF_SEABED_PROP_KELP) {
					kelp++;
					g_assert_cmpfloat(depth, >=, 2.5);
					g_assert_cmpfloat(depth, <=, 24.0);
					/* never to the surface */
					g_assert_cmpfloat(a->size, <=, depth - 0.8 + 1e-9);
				} else {
					rocks++;
					g_assert_cmpfloat(depth, >=, 1.5);
					g_assert_cmpfloat(a->size, >=, 0.6);
					g_assert_cmpfloat(a->size, <=, 3.0);
				}
			}
		}
	}
	g_assert_cmpuint(rocks, >, 0);
	g_assert_cmpuint(kelp, >, 0);

	/* --- dry land holds none; the nicks are stable --- */
	for (z = 0; z < 8; z++) {
		for (x = 0; x < 8; x++) {
			g_autoptr(GPtrArray) props = NULL;

			props = lf_seabed_get_props(seabed, 100 * 8 + x, (LF_MAP_PIXEL_HEIGHT - 1 - 100) * 8 + z);
			g_assert_cmpuint(props->len, ==, 0);
		}
	}
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SEABED_PROP_KIND, LF_SEABED_PROP_ROCK), ==, "rock");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SEABED_PROP_KIND, LF_SEABED_PROP_KELP), ==, "kelp");
	{
		g_autoptr(GPtrArray) props = NULL;
		LfSeabedProp *copy;

		props = lf_seabed_get_props(seabed, tx0, tz0);
		if (props->len > 0) {
			copy = lf_seabed_prop_copy((const LfSeabedProp *)g_ptr_array_index(props, 0));
			g_assert_cmpfloat(copy->world_x, ==, ((const LfSeabedProp *)g_ptr_array_index(props, 0))->world_x);
			lf_seabed_prop_free(copy);
		}
	}
	lf_td_rm_rf(root);
}

/*
 * A town's flattened rectangle that reaches into the sea keeps a shelf
 * at the sea level within a cell of its land, then slopes down to the
 * floor; a rectangle of only sea stays flat.
 */
static void
test_shelf(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autofree gfloat *raw = NULL;
	g_autofree gfloat *heights = NULL;
	gfloat keep[4];
	gfloat ocean;
	gfloat floor_h;
	gfloat last;
	gint n;
	gint i;
	gint j;

	woods = open_woods();
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);
	n = LF_TERRAIN_HEIGHTMAP_DIM;
	raw = g_new(gfloat, n * n);
	heights = g_new(gfloat, n * n);
	ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	for (i = 0; i < n * n; i++) {
		raw[i] = 5.0f;
		heights[i] = ocean;
	}
	/* the town's rectangle: land in its west eight columns, the rest sea */
	keep[0] = 40.0f;
	keep[1] = 60.0f;
	keep[2] = 40.0f;
	keep[3] = 60.0f;
	for (j = 40; j <= 60; j++) {
		for (i = 40; i <= 47; i++) {
			raw[j * n + i] = LF_TERRAIN_OCEAN_ELEVATION + 4.0f;
			heights[j * n + i] = ocean + 0.01f;
		}
	}
	lf_seabed_lower_terrain(seabed, raw, heights, NULL, keep);
	floor_h = (gfloat)((LF_TERRAIN_OCEAN_ELEVATION - lf_seabed_depth_from_raw(5.0f, 1.25f) / 1.25) /
	                   LF_TERRAIN_MAX_HEIGHT);
	/* the land is untouched */
	g_assert_cmpfloat(heights[50 * n + 44], ==, ocean + 0.01f);
	/* the shelf: flat at the sea level beside the land ... */
	g_assert_cmpfloat(fabsf(heights[50 * n + 48] - ocean), <, 1e-5f);
	/* ... then sloping down, never up, to the floor and staying there */
	last = heights[50 * n + 48];
	for (i = 49; i <= 60; i++) {
		g_assert_cmpfloat(heights[50 * n + i], <=, last);
		last = heights[50 * n + i];
	}
	g_assert_cmpfloat(heights[50 * n + 49], <, heights[50 * n + 48]);
	g_assert_cmpfloat(fabsf(heights[50 * n + 60] - floor_h), <, 1e-5f);
	/* the slope reaches the floor six cells past the first shelf cell */
	g_assert_cmpfloat(heights[50 * n + 52], >, floor_h);
	g_assert_cmpfloat(heights[50 * n + 52], <, ocean);
	g_assert_cmpfloat(fabsf(heights[50 * n + 55] - floor_h), <, 1e-5f);
	/* outside the rectangle the sea went to its floor as always */
	g_assert_cmpfloat(fabsf(heights[50 * n + 61] - floor_h), <, 1e-5f);
	g_assert_cmpfloat(fabsf(heights[70 * n + 50] - floor_h), <, 1e-5f);
	/* the rows follow the same shelf (the land's north and south ends) */
	g_assert_cmpfloat(fabsf(heights[40 * n + 48] - ocean), <, 1e-5f);
	g_assert_cmpfloat(heights[40 * n + 50], <, heights[40 * n + 48]);
}

/*
 * The synthetic test world's sea (lf_tl_add_sea()) has a floor with
 * relief: the sampler with the seabed lowers it unevenly pixel to
 * pixel, where it used to be Daggerfall's flat clamped plane.
 */
static void
test_world_sea(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *path = NULL;
	gdouble lo;
	gdouble hi;
	gint x;

	root = g_dir_make_tmp("lf-test-sea-world-XXXXXX", NULL);
	g_assert_nonnull(root);
	arena2 = lf_tl_make_overworld(root);
	lf_tl_add_sea(arena2, SEA_ROW);
	path = g_build_filename(arena2, "WOODS.WLD", NULL);
	woods = lf_woods_file_new_from_file(path, &error);
	g_assert_no_error(error);
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);

	/* the floor varies from pixel to pixel (the ridge and the trench) */
	lo = G_MAXDOUBLE;
	hi = 0.0;
	for (x = 90; x < 100; x++) {
		gdouble d;

		d = lf_seabed_get_depth_at_pixel(seabed, x, SEA_ROW + 3, 0.5, 0.5);
		g_assert_cmpfloat(d, >, 0.0);
		lo = MIN(lo, d);
		hi = MAX(hi, d);
	}
	g_assert_cmpfloat(hi - lo, >, 2.0);
	g_assert_true(lf_seabed_is_sea_pixel(seabed, 100, SEA_ROW + 3));
	g_assert_cmpint(lf_seabed_classify_pixel(seabed, 100, SEA_ROW + 3), ==, LF_COAST_OPEN_SEA);

	/* the sampler: flat without the seabed, relief with it */
	sampler = lf_terrain_sampler_new(woods, maps, NULL);
	{
		g_autoptr(LfTerrainSample) flat = NULL;
		g_autoptr(LfTerrainSample) deep = NULL;
		gfloat a;
		gfloat b;

		flat = lf_terrain_sampler_sample(sampler, 94, SEA_ROW + 3, &error);
		g_assert_no_error(error);
		lf_terrain_sampler_set_seabed(sampler, seabed);
		deep = lf_terrain_sampler_sample(sampler, 94, SEA_ROW + 3, &error);
		g_assert_no_error(error);
		a = lf_terrain_sample_sample_height(deep, 0.2f, 0.3f);
		b = lf_terrain_sample_sample_height(deep, 0.8f, 0.7f);
		g_assert_cmpfloat(lf_terrain_sample_sample_height(flat, 0.2f, 0.3f), ==,
		                  lf_terrain_sample_sample_height(flat, 0.8f, 0.7f));
		g_assert_cmpfloat(a, <, lf_terrain_sample_sample_height(flat, 0.2f, 0.3f) - 3.0f);
		g_assert_cmpfloat(fabsf(a - b), >, 0.05f);
	}
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* Harbours                                                            */
/* ------------------------------------------------------------------ */

static void
test_harbour(void)
{
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(LfHarbour) harbour = NULL;
	g_autoptr(LfHarbour) again = NULL;
	g_autoptr(GError) error = NULL;
	LfHarbourPlace place;
	gdouble quay;
	guint index;
	guint i;

	woods = open_woods();
	maps = open_maps();
	seabed = lf_seabed_new(woods, maps, 1.25f);
	harbour = lf_harbour_lay_out(seabed, table(), maps, NULL, LF_TS_TOWN_X, LF_TS_TOWN_Y, &error);
	g_assert_no_error(error);
	g_assert_nonnull(harbour);
	g_assert_cmpstr(harbour->id, ==, "100,200");
	g_assert_cmpstr(harbour->name, ==, LF_TS_TOWN_NAME);
	g_assert_true(harbour->port_town);
	g_assert_cmpuint(harbour->n_berths, ==, lf_ship_table_get_berth_count(table(), LF_LOCATION_TYPE_TOWN_CITY));
	/* the quay runs out from the shore to the sea, south-ish */
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, harbour->quay[0], harbour->quay[1]), <, 1.0);
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, harbour->quay[2], harbour->quay[3]), >=,
	                  lf_ship_table_get_berth_depth(table()));
	quay = hypot(harbour->quay[2] - harbour->quay[0], harbour->quay[3] - harbour->quay[1]) / 40.0;
	g_assert_cmpfloat(quay, >, 1.0);
	g_assert_cmpfloat(quay, <=, lf_ship_table_get_quay_reach(table()) + 10.0);
	g_assert_cmpfloat(harbour->quay[3], <, harbour->quay[1]);
	/* every berth deep enough for the deepest keel */
	g_assert_cmpfloat(harbour->depth, >=, lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_CARRACK)->depth);
	for (i = 0; i < harbour->n_berths; i++) {
		gdouble x;
		gdouble z;

		g_assert_true(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, i, &x, &z, NULL));
		g_assert_cmpfloat(lf_seabed_get_depth(seabed, x, z), >=, harbour->depth - 1e-9);
	}
	g_assert_false(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, harbour->n_berths, NULL, NULL, NULL));
	/* the shipyard and the crew hall on dry land, the lighthouse on the coast */
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, harbour->shipyard[0], harbour->shipyard[1]), ==, 0.0);
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, harbour->crew_hall[0], harbour->crew_hall[1]), ==, 0.0);
	g_assert_cmpfloat(lf_seabed_get_depth(seabed, harbour->lighthouse[0], harbour->lighthouse[1]), ==, 0.0);
	g_assert_cmpfloat(hypot(harbour->shipyard[0] - harbour->crew_hall[0], harbour->shipyard[1] - harbour->crew_hall[1]),
	                  >, 10.0 * 40.0);
	/* the places are found near them */
	g_assert_true(lf_harbour_find_place(harbour, harbour->shipyard[0] + 40.0, harbour->shipyard[1], 3.0, &place,
	                                    &index));
	g_assert_cmpint(place, ==, LF_HARBOUR_PLACE_SHIPYARD);
	g_assert_true(lf_harbour_find_place(harbour, harbour->berths[3], harbour->berths[4], 3.0, &place, &index));
	g_assert_cmpint(place, ==, LF_HARBOUR_PLACE_BERTH);
	g_assert_cmpuint(index, ==, 1);
	g_assert_false(lf_harbour_find_place(harbour, 0.0, 0.0, 50.0, NULL, NULL));

	/* the same data, the same harbour */
	again = lf_harbour_lay_out(seabed, table(), maps, NULL, LF_TS_TOWN_X, LF_TS_TOWN_Y, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(again->quay, sizeof(again->quay), harbour->quay, sizeof(harbour->quay));
	g_assert_cmpmem(again->berths, sizeof(again->berths), harbour->berths, sizeof(harbour->berths));

	/* --- refusals: no town, an inland or non-town place --- */
	g_assert_null(lf_harbour_lay_out(seabed, table(), maps, NULL, LF_TS_EMPTY_X, LF_TS_EMPTY_Y, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_harbour_lay_out(seabed, table(), maps, NULL, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	{
		g_autoptr(LfSeabed) dry = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfWoodsFile) high = NULL;

		/* the fixture's own (all land) WOODS: no water near the town */
		bytes = lf_tl_build_woods(LF_TL_WOODS_WIDTH, LF_TL_WOODS_HEIGHT, LF_TL_WOODS_BASE, LF_TL_WOODS_LARGE);
		high = lf_woods_file_new_from_bytes(bytes, &error);
		g_assert_no_error(error);
		dry = lf_seabed_new(high, maps, 1.25f);
		g_assert_null(lf_harbour_lay_out(dry, table(), maps, NULL, LF_TS_TOWN_X, LF_TS_TOWN_Y, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}
}

/* ------------------------------------------------------------------ */
/* A session at sea                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPlayer  *player;     /* borrowed */
	LfSea     *sea;        /* borrowed */
	guint      changes;
	guint      services;
	gint       last_service;
} Se;

static void
on_changed(
	LfSea    *sea,
	gpointer  user_data
){
	(void)sea;
	((Se *)user_data)->changes++;
}

static void
on_service(
	LfSea        *sea,
	LfSeaService  service,
	const gchar  *harbour,
	gpointer      user_data
){
	(void)sea;
	g_assert_cmpstr(harbour, ==, "100,200");
	((Se *)user_data)->services++;
	((Se *)user_data)->last_service = (gint)service;
}

static void
write_bytes(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL), (gssize)g_bytes_get_size(bytes), NULL));
}

static void
go_to_town(Se *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

static void
se_setup_with(
	Se       *t,
	gboolean  enabled
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GBytes) woods = NULL;
	g_autoptr(GBytes) climate = NULL;
	GPtrArray *classes;
	LfCareer *career;

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	woods = build_woods();
	climate = build_climate();
	write_bytes(t->world.arena2, "WOODS.WLD", woods);
	write_bytes(t->world.arena2, "CLIMATE.PAK", climate);
	g_object_set(t->world.config, "sea-enabled", enabled, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Mariner", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->sea = lf_sea_get_for_session(t->session);
	g_assert_nonnull(t->sea);
	g_signal_connect(t->sea, "changed", G_CALLBACK(on_changed), t);
	g_signal_connect(t->sea, "service-activated", G_CALLBACK(on_service), t);
	go_to_town(t);
}

static void
se_setup(
	Se            *t,
	gconstpointer  data
){
	(void)data;
	se_setup_with(t, TRUE);
}

static void
se_setup_off(
	Se            *t,
	gconstpointer  data
){
	(void)data;
	se_setup_with(t, FALSE);
}

static void
se_teardown(
	Se            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* the player on foot at a harbour place (a berth: in the water) */
static void
stand_at(
	Se             *t,
	LfHarbourPlace  place,
	guint           index
){
	LfHarbour *harbour;
	gdouble x;
	gdouble z;
	gfloat feet[3];
	gfloat sea_y;
	LfStreamingPlan *plan;

	harbour = lf_sea_find_harbour(t->sea, "100,200");
	g_assert_nonnull(harbour);
	g_assert_true(lf_harbour_get_place(harbour, place, index, &x, &z, NULL));
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	lf_streaming_plan_world_to_engine(plan, x, z, feet);
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	feet[1] = sea_y + 2.0f;
	lf_session_teleport_player(t->session, feet);
}

static LfActivationOutcome
activate(Se *t)
{
	LfActivationResult result;

	memset(&result, 0, sizeof(result));
	g_assert_true(lf_session_activate(t->session, &result, NULL));
	return result.outcome;
}

static void
ticks(
	Se   *t,
	guint n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_session_step(t->session, DT);
}

static void
test_session_shipyard(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GError) error = NULL;
	LfShip *ship;
	LfSeaOffer *offer;
	gint gold;
	guint i;
	guint id;

	(void)data;
	g_assert_true(lf_sea_is_enabled(t->sea));
	g_assert_nonnull(lf_sea_get_seabed(t->sea));
	g_assert_nonnull(lf_sea_get_harbour(t->sea, LF_TS_TOWN_X, LF_TS_TOWN_Y));
	g_assert_null(lf_sea_get_harbour(t->sea, LF_TS_EMPTY_X, LF_TS_EMPTY_Y));

	/* --- away from the harbour: nothing offered --- */
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD);
	stand_at(t, LF_HARBOUR_PLACE_SHIPYARD, 0);
	g_clear_pointer(&offers, g_ptr_array_unref);

	/* --- at the shipyard: the five types, too dear for a poor sailor --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 100);
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD);
	g_assert_cmpuint(offers->len, ==, LF_SHIP_CLASS_COUNT);
	for (i = 0; i < offers->len; i++) {
		offer = (LfSeaOffer *)g_ptr_array_index(offers, i);
		g_assert_cmpint(offer->action, ==, LF_SEA_OFFER_BUY);
		g_assert_cmpint(offer->klass, ==, (gint)i);
		g_assert_false(offer->available);
	}
	g_assert_false(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- buy a sloop: berthed here, gold gone --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 50000);
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD, LF_SHIP_CLASS_SLOOP, &error));
	g_assert_no_error(error);
	gold = 50000 - lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_SLOOP)->price;
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_sea_get_ships(t->sea);
	g_assert_cmpuint(offers->len, ==, 1);
	ship = (LfShip *)g_ptr_array_index(offers, 0);
	id = ship->id;
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_BERTHED);
	g_assert_cmpstr(ship->harbour, ==, "100,200");
	g_assert_cmpuint(ship->berth, ==, 0);
	g_assert_cmpstr(ship->name, ==, "Sloop of " LF_TS_TOWN_NAME);
	g_assert_cmpuint(lf_sea_berth_taken(t->sea, "100,200", 0), ==, id);
	g_clear_pointer(&offers, g_ptr_array_unref);

	/* --- the shipyard now also mends, refits and buys her --- */
	ship = lf_sea_find_ship(t->sea, id);
	ship->hull = 60.0;
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD);
	g_assert_cmpuint(offers->len, ==, LF_SHIP_CLASS_COUNT + 1 + LF_SHIP_UPGRADE_COUNT + 1);
	offer = (LfSeaOffer *)g_ptr_array_index(offers, LF_SHIP_CLASS_COUNT);
	g_assert_cmpint(offer->action, ==, LF_SEA_OFFER_REPAIR);
	g_assert_cmpint(offer->price, ==, lf_ship_get_repair_cost(table(), ship));
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD, LF_SHIP_CLASS_COUNT, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(ship->hull, ==, lf_ship_get_max_hull(table(), ship));
	g_clear_pointer(&offers, g_ptr_array_unref);
	/* a stouter hull: the first upgrade, its new planks whole */
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD);
	offer = (LfSeaOffer *)g_ptr_array_index(offers, LF_SHIP_CLASS_COUNT);
	g_assert_cmpint(offer->action, ==, LF_SEA_OFFER_UPGRADE);
	g_assert_cmpint(offer->upgrade, ==, LF_SHIP_UPGRADE_HULL);
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD, LF_SHIP_CLASS_COUNT, &error));
	g_assert_cmpuint(ship->upgrades[LF_SHIP_UPGRADE_HULL], ==, 1);
	g_assert_cmpfloat(ship->hull, ==, lf_ship_get_max_hull(table(), ship));
	g_assert_cmpfloat(ship->hull, ==, floor(120.0 * 1.2 + 0.5));
	g_clear_pointer(&offers, g_ptr_array_unref);

	/* --- the crew hall: hire one, hire up to five, pay one off --- */
	stand_at(t, LF_HARBOUR_PLACE_CREW_HALL, 0);
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL);
	g_assert_cmpuint(offers->len, ==, 3);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL, 0, &error));
	g_assert_cmpuint(ship->crew, ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - lf_ship_table_get_crew_fee(table()));
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL, 1, &error));
	g_assert_cmpuint(ship->crew, ==, 4);
	g_clear_pointer(&offers, g_ptr_array_unref);
	/* full: hiring is refused, the second hire offer is gone */
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL);
	g_assert_cmpuint(offers->len, ==, 2);
	g_assert_false(((LfSeaOffer *)g_ptr_array_index(offers, 0))->available);
	g_assert_false(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_sea_take_offer(t->sea, NULL, LF_SEA_SERVICE_CREW_HALL, 1, &error));
	g_assert_cmpuint(ship->crew, ==, 3);
	g_clear_pointer(&offers, g_ptr_array_unref);

	/* --- sell her: the resale paid, the berth free --- */
	stand_at(t, LF_HARBOUR_PLACE_SHIPYARD, 0);
	offers = lf_sea_get_offers(t->sea, NULL, LF_SEA_SERVICE_SHIPYARD);
	offer = (LfSeaOffer *)g_ptr_array_index(offers, offers->len - 1);
	g_assert_cmpint(offer->action, ==, LF_SEA_OFFER_SELL);
	/* a light purse, so the coins are carried (not a letter of credit) */
	lf_entity_set_gold(LF_ENTITY(t->player), 100);
	gold = 100;
	g_assert_true(lf_sea_take_offer(t->sea, "100,200", LF_SEA_SERVICE_SHIPYARD, offers->len - 1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - offer->price);
	g_assert_null(lf_sea_find_ship(t->sea, id));
	g_assert_cmpuint(lf_sea_berth_taken(t->sea, "100,200", 0), ==, 0);
	g_assert_cmpuint(t->changes, >, 5);

	/* --- the posts: activating them asks for the windows --- */
	stand_at(t, LF_HARBOUR_PLACE_CREW_HALL, 0);
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(t->services, ==, 1);
	g_assert_cmpint(t->last_service, ==, LF_SEA_SERVICE_CREW_HALL);
	stand_at(t, LF_HARBOUR_PLACE_SHIPYARD, 0);
	(void)activate(t);
	g_assert_cmpuint(t->services, ==, 2);
	g_assert_cmpint(t->last_service, ==, LF_SEA_SERVICE_SHIPYARD);
}

static void
test_session_voyage(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfShip) boat = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	LfMotorInput input;
	LfHarbour *harbour;
	LfShip *ship;
	gdouble x0;
	gdouble z0;
	gfloat feet[3];
	gfloat deck[3];
	gfloat sea_y;
	gfloat yaw;
	guint id;

	(void)data;
	harbour = lf_sea_find_harbour(t->sea, "100,200");
	g_assert_nonnull(harbour);
	boat = lf_ship_new(table(), LF_SHIP_CLASS_ROWBOAT, "Dinghy");
	id = lf_sea_own_ship(t->sea, boat, &error);
	g_assert_no_error(error);
	g_assert_true(lf_sea_berth_ship(t->sea, id, "100,200", 1, &error));
	g_assert_no_error(error);
	/* a taken berth is refused */
	{
		g_autoptr(LfShip) other = NULL;
		guint second;

		other = lf_ship_new(table(), LF_SHIP_CLASS_ROWBOAT, NULL);
		second = lf_sea_own_ship(t->sea, other, NULL);
		g_assert_false(lf_sea_berth_ship(t->sea, second, "100,200", 1, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		g_assert_false(lf_sea_berth_ship(t->sea, second, "100,200", 77, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
		g_assert_true(lf_sea_remove_ship(t->sea, second, NULL));
	}

	/* --- boarding: out of reach refused, at the quay's post taken --- */
	g_assert_false(lf_sea_board(t->sea, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	stand_at(t, LF_HARBOUR_PLACE_QUAY, 0);
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, id);
	ship = lf_sea_find_ship(t->sea, id);
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_SAILING);
	g_assert_null(ship->harbour);
	g_assert_true(lf_sea_get_deck_position(t->sea, id, deck));
	lf_session_get_player_position(t->session, feet);
	g_assert_cmpfloat(fabsf(feet[0] - deck[0]) + fabsf(feet[2] - deck[2]), <, 0.01f);
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	g_assert_cmpfloat(feet[1], >, sea_y);
	line = lf_sea_describe_helm(t->sea);
	g_assert_nonnull(strstr(line, "Dinghy"));
	g_assert_false(lf_sea_board(t->sea, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- rowing out along the quay under the player's own input --- */
	x0 = ship->world_x;
	z0 = ship->world_z;
	ship->heading = harbour->heading;
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_set_player_input(t->session, &input);
	ticks(t, 600);
	g_assert_cmpfloat(ship->speed, >, 1.5);
	g_assert_cmpfloat(hypot(ship->world_x - x0, ship->world_z - z0) / 40.0, >, 15.0);
	/* the player rides at the helm, the motor still */
	g_assert_true(lf_sea_get_deck_position(t->sea, id, deck));
	lf_session_get_player_position(t->session, feet);
	g_assert_cmpfloat(fabsf(feet[0] - deck[0]) + fabsf(feet[2] - deck[2]), <, 0.5f);
	/* the helm to starboard turns her, and the look with her */
	lf_session_get_player_look(t->session, &yaw, NULL);
	x0 = ship->heading;
	input.right = 1.0f;
	lf_session_set_player_input(t->session, &input);
	ticks(t, 60);
	g_assert_cmpfloat(ship->heading, !=, x0);
	{
		gfloat now;

		lf_session_get_player_look(t->session, &now, NULL);
		g_assert_cmpfloat(now, !=, yaw);
	}
	input.right = 0.0f;
	/* Jump drops the anchor: she stops */
	input.jump = TRUE;
	lf_session_set_player_input(t->session, &input);
	ticks(t, 1);
	g_assert_true(lf_sea_get_anchor(t->sea));
	input.jump = FALSE;
	lf_session_set_player_input(t->session, &input);
	ticks(t, 300);
	g_assert_cmpfloat(ship->speed, ==, 0.0);
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_ANCHORED);
	g_assert_true(lf_sea_set_anchor(t->sea, FALSE));
	lf_session_set_player_input(t->session, NULL);

	/* --- back to her berth: leaving the helm there docks her --- */
	g_assert_true(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, 1, &ship->world_x, &ship->world_z, NULL));
	ship->world_z += 80.0;     /* two metres off (berth 0 is 16 m away) */
	ticks(t, 1);
	g_assert_true(lf_sea_leave_helm(t->sea, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_BERTHED);
	g_assert_cmpstr(ship->harbour, ==, "100,200");
	g_assert_cmpuint(ship->berth, ==, 1);
	g_assert_cmpfloat(ship->speed, ==, 0.0);
	/* the player stands at the quay's foot */
	{
		LfHarbourPlace place;

		g_assert_true(lf_sea_find_place(t->sea, LF_SEA_REACH, NULL, &place, NULL));
		g_assert_cmpint(place, ==, LF_HARBOUR_PLACE_QUAY);
	}
	g_assert_false(lf_sea_leave_helm(t->sea, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- out at sea: leaving the helm anchors her, the player swims --- */
	g_assert_true(lf_sea_board(t->sea, 0, &error));
	g_assert_no_error(error);
	{
		gdouble x;
		gdouble z;

		/* far out in the open sea of the next pixel */
		x = (gdouble)LF_TS_TOWN_X * 32768.0 + 16384.0;
		z = (gdouble)(499 - (LF_TS_TOWN_Y + 1)) * 32768.0 + 8000.0;
		g_assert_true(lf_sea_place_ship(t->sea, id, x, z, 0.0, &error));
		g_assert_no_error(error);
	}
	ticks(t, 1);
	g_assert_true(lf_sea_leave_helm(t->sea, &error));
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_ANCHORED);
	lf_session_get_player_position(t->session, feet);
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	g_assert_cmpfloat(feet[1], <, sea_y);
	g_assert_cmpint(lf_sea_get_player_region(t->sea), >=, LF_SEA_REGION_DEEP);
	/* U15.4: M13's fishing knows the deep sea from the region API */
	if (lf_fishing_get_for_session(t->session) != NULL)
		g_assert_cmpint(lf_fishing_get_water(lf_fishing_get_for_session(t->session)), ==, LF_FISHING_WATER_DEEP);
	/* swimming beside her: activation takes her helm again */
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, id);
	/* a place too shallow is refused */
	{
		gdouble x;
		gdouble z;

		pixel_point(LF_TS_TOWN_X, LF_TS_TOWN_Y - 3, 0.5, 0.5, &x, &z);
		g_assert_false(lf_sea_place_ship(t->sea, id, x, z, 0.0, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}
	/* the helm's ship cannot be removed */
	g_assert_false(lf_sea_remove_ship(t->sea, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

static void
test_session_deep_water(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfSeabed) on_sampler = NULL;
	LfTerrainSampler *sampler;
	LfWater *water;
	gfloat feet[3];
	gfloat sea_y;
	gfloat surface;
	gint level;
	gboolean found;
	guint i;

	(void)data;
	sampler = lf_overworld_get_sampler(lf_world_get_overworld(lf_session_get_world(t->session)));
	ticks(t, 1);
	/* sea.deep-water (on by default): the seabed is on the terrain */
	on_sampler = lf_terrain_sampler_get_seabed(sampler);
	g_assert_true(on_sampler == lf_sea_get_seabed(t->sea));
	/* and the sea's surface is in the player's water */
	water = lf_movement_get_water(lf_session_get_movement(t->session));
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	found = FALSE;
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		if (lf_water_get_region(water, i, NULL, &surface, &level) && level == LF_SEA_SURFACE_LEVEL) {
			found = TRUE;
			g_assert_cmpfloat(surface, ==, sea_y);
		}
	}
	g_assert_true(found);
	lf_session_get_player_position(t->session, feet);
	feet[1] = sea_y - 5.0f;
	g_assert_true(lf_water_get_surface(water, feet, &surface));
	g_assert_cmpfloat(surface, ==, sea_y);

	/* off: the sampler goes flat again, the surface leaves the water */
	g_object_set(t->world.config, "sea-deep-water", FALSE, NULL);
	g_clear_object(&on_sampler);
	on_sampler = lf_terrain_sampler_get_seabed(sampler);
	g_assert_null(on_sampler);
	ticks(t, 1);
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		g_assert_true(lf_water_get_region(water, i, NULL, NULL, &level));
		g_assert_cmpint(level, !=, LF_SEA_SURFACE_LEVEL);
	}

	/* --- the lighthouses: lit at night, dark by day --- */
	{
		LfWorldTime *clock;
		gdouble bearing;
		gdouble distance;
		gdouble x;
		gdouble z;

		clock = lf_session_get_world_time(t->session);
		lf_world_time_set(clock, 405, 3, 10, 12, 0, 0);
		g_assert_false(lf_sea_lighthouses_lit(t->sea));
		lf_world_time_set(clock, 405, 3, 10, 23, 0, 0);
		g_assert_true(lf_sea_lighthouses_lit(t->sea));
		g_assert_true(lf_sea_get_player_world(t->sea, &x, &z));
		g_assert_nonnull(lf_sea_get_nearest_lighthouse(t->sea, x, z, &bearing, &distance));
		g_assert_cmpfloat(distance, >, 0.0);
		g_assert_cmpfloat(bearing, >=, 0.0);
		g_assert_cmpfloat(bearing, <, 360.0);
		g_object_set(t->world.config, "sea-lighthouses", FALSE, NULL);
		g_assert_false(lf_sea_lighthouses_lit(t->sea));
		g_assert_null(lf_sea_get_nearest_lighthouse(t->sea, x, z, NULL, NULL));
	}

	/* --- the wind: sampled, or fixed by an override --- */
	{
		LfWind a;
		LfWind b;
		LfWind fixed;

		lf_sea_get_wind(t->sea, &a);
		lf_sea_get_wind(t->sea, &b);
		g_assert_cmpfloat(a.towards, ==, b.towards);
		fixed.towards = 450.0;
		fixed.speed = -3.0;
		lf_sea_set_wind_override(t->sea, &fixed);
		lf_sea_get_wind(t->sea, &b);
		g_assert_cmpfloat(b.towards, ==, 90.0);
		g_assert_cmpfloat(b.speed, ==, 0.0);
		lf_sea_set_wind_override(t->sea, NULL);
		lf_sea_get_wind(t->sea, &b);
		g_assert_cmpfloat(b.towards, ==, a.towards);

		/* U15.4: with weather.wind the sails take the atmosphere's daily wind */
		if (lf_atmosphere_get_for_session(t->session) != NULL) {
			LfWorldTime *clock;
			gfloat wx;
			gfloat wz;
			gfloat speed;

			clock = lf_session_get_world_time(t->session);
			speed = lf_atmosphere_get_wind(lf_atmosphere_get_for_session(t->session),
			                               (gint64)(lf_world_time_to_classic(clock) / 1440u), &wx, &wz, NULL);
			g_object_set(t->world.config, "weather-wind", TRUE, NULL);
			lf_sea_get_wind(t->sea, &b);
			/* the gaps unit: the day's wind gusts over minutes and swings a
			 * little with them (lf_wind_get_gust()) */
			{
				gdouble gust;
				gdouble veer;
				gdouble hours;
				gdouble rad;
				LfWind later;

				hours = (gdouble)lf_world_time_get_hour(clock) + (gdouble)lf_world_time_get_minute(clock) / 60.0 +
				        (gdouble)lf_world_time_get_second(clock) / 3600.0;
				gust = lf_wind_get_gust((guint)lf_world_time_get_day_of_year(clock), hours, &veer);
				g_assert_cmpfloat(gust, >=, 0.8);
				g_assert_cmpfloat(gust, <=, 1.2);
				g_assert_cmpfloat(fabs(veer), <=, 9.0);
				g_assert_cmpfloat_with_epsilon(b.speed, (gdouble)speed * gust, 1e-6);
				rad = atan2((gdouble)wx, (gdouble)wz) + veer * G_PI / 180.0;
				g_assert_cmpfloat_with_epsilon(sin(b.towards * G_PI / 180.0), sin(rad), 1e-5);
				g_assert_cmpfloat_with_epsilon(cos(b.towards * G_PI / 180.0), cos(rad), 1e-5);
				/* minutes later, the same day: another gust */
				lf_world_time_raise_time(clock, 7.0 * 60.0);
				lf_sea_get_wind(t->sea, &later);
				g_assert_cmpfloat(fabs(later.speed - b.speed), >, 1e-6);
			}
			/* the override still wins */
			lf_sea_set_wind_override(t->sea, &fixed);
			lf_sea_get_wind(t->sea, &b);
			g_assert_cmpfloat(b.towards, ==, 90.0);
			lf_sea_set_wind_override(t->sea, NULL);
			g_object_set(t->world.config, "weather-wind", FALSE, NULL);
		}
	}
}

static void
test_session_save(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfShip) cog = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfShip *back;
	guint a;
	guint b;

	(void)data;
	cog = lf_ship_new(table(), LF_SHIP_CLASS_COG, "Wanderer");
	cog->crew = 6;
	cog->cargo = 1200.0;
	a = lf_sea_own_ship(t->sea, cog, &error);
	g_assert_true(lf_sea_berth_ship(t->sea, a, "100,200", 2, &error));
	cog->crew = 0;
	b = lf_sea_own_ship(t->sea, cog, &error);
	{
		gdouble x;
		gdouble z;

		pixel_point(LF_TS_TOWN_X, LF_TS_TOWN_Y + 2, 0.3, 0.6, &x, &z);
		g_assert_true(lf_sea_place_ship(t->sea, b, x, z, 123.0, &error));
	}
	state = g_variant_ref_sink(lf_sea_save_state(t->sea));
	lf_sea_reset(t->sea);
	g_assert_null(lf_sea_find_ship(t->sea, a));
	g_assert_true(lf_sea_restore_state(t->sea, state, &error));
	g_assert_no_error(error);
	back = lf_sea_find_ship(t->sea, a);
	g_assert_nonnull(back);
	g_assert_cmpstr(back->name, ==, "Wanderer");
	g_assert_cmpuint(back->crew, ==, 6);
	g_assert_cmpfloat(back->cargo, ==, 1200.0);
	g_assert_cmpint(back->state, ==, LF_SHIP_STATE_BERTHED);
	g_assert_cmpuint(back->berth, ==, 2);
	back = lf_sea_find_ship(t->sea, b);
	g_assert_cmpint(back->state, ==, LF_SHIP_STATE_ANCHORED);
	g_assert_cmpfloat(back->heading, ==, 123.0);
	/* new ids go on after the saved ones */
	{
		g_autoptr(LfShip) boat = NULL;

		boat = lf_ship_new(table(), LF_SHIP_CLASS_ROWBOAT, NULL);
		g_assert_cmpuint(lf_sea_own_ship(t->sea, boat, NULL), ==, b + 1);
	}

	/* --- broken states leave the fleet as it was --- */
	ships = lf_sea_get_ships(t->sea);
	broken = g_variant_ref_sink(g_variant_new_parsed(
		"{'ships': <[{'id': <uint32 1>, 'type': <'cog'>, 'state': <'berthed'>}, "
		"{'id': <uint32 1>, 'type': <'cog'>, 'state': <'berthed'>}]>}"));
	g_assert_false(lf_sea_restore_state(t->sea, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	broken = g_variant_ref_sink(g_variant_new_int32(9));
	g_assert_false(lf_sea_restore_state(t->sea, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		g_autoptr(GPtrArray) now = NULL;

		now = lf_sea_get_ships(t->sea);
		g_assert_cmpuint(now->len, ==, ships->len);
	}

	/* --- the voyage: saved at the helm, back at the helm --- */
	{
		g_autoptr(GVariant) voyage = NULL;

		stand_at(t, LF_HARBOUR_PLACE_QUAY, 0);
		g_assert_true(lf_sea_board(t->sea, 0, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, a);
		g_assert_true(lf_sea_set_anchor(t->sea, TRUE));
		voyage = g_variant_ref_sink(lf_sea_save_state(t->sea));
		g_assert_true(lf_sea_leave_helm(t->sea, NULL));
		g_assert_true(lf_sea_restore_state(t->sea, voyage, &error));
		g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, a);
		g_assert_true(lf_sea_get_anchor(t->sea));
	}

	/* --- through a real slot --- */
	{
		g_autofree gchar *saves = NULL;
		LfSaveGame *save;

		g_assert_true(lf_sea_leave_helm(t->sea, NULL));
		saves = g_build_filename(t->world.root, "saves", NULL);
		g_object_set(t->world.config, "saves-dir", saves, NULL);
		save = lf_session_get_save_game(t->session);
		if (!lf_save_game_save(save, "sea", LF_SAVE_KIND_MANUAL, "sea", &error)) {
			g_test_message("save refused: %s", error->message);
			g_clear_error(&error);
			return;
		}
		lf_sea_reset(t->sea);
		g_assert_true(lf_save_game_load(save, "sea", &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_sea_find_ship(t->sea, a));
		g_assert_nonnull(lf_sea_find_ship(t->sea, b));
		g_assert_cmpuint(lf_sea_find_ship(t->sea, a)->crew, ==, 6);
	}
}

static void
test_session_off(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfShip) boat = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(LfSeabed) on_sampler = NULL;
	LfMotorInput input;
	gfloat before[3];
	gfloat after[3];

	(void)data;
	g_assert_false(lf_sea_is_enabled(t->sea));
	boat = lf_ship_new(table(), LF_SHIP_CLASS_ROWBOAT, NULL);
	g_assert_cmpuint(lf_sea_own_ship(t->sea, boat, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_sea_board(t->sea, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	offers = lf_sea_get_offers(t->sea, "100,200", LF_SEA_SERVICE_SHIPYARD);
	g_assert_cmpuint(offers->len, ==, 0);
	ticks(t, 2);
	/* the terrain keeps Daggerfall's flat sea; the player walks as ever */
	on_sampler = lf_terrain_sampler_get_seabed(
		lf_overworld_get_sampler(lf_world_get_overworld(lf_session_get_world(t->session))));
	g_assert_null(on_sampler);
	g_assert_false(lf_sea_lighthouses_lit(t->sea));
	lf_session_get_player_position(t->session, before);
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_set_player_input(t->session, &input);
	ticks(t, 60);
	lf_session_get_player_position(t->session, after);
	g_assert_cmpfloat(fabsf(after[0] - before[0]) + fabsf(after[2] - before[2]), >, 1.0f);
	/* activation is not ours */
	(void)activate(t);
	g_assert_cmpuint(t->services, ==, 0);
	/* turned on: sailing starts */
	g_object_set(t->world.config, "sea-enabled", TRUE, NULL);
	g_assert_cmpuint(lf_sea_own_ship(t->sea, boat, &error), !=, 0);
	g_assert_no_error(error);
}

static void
test_session_window_and_lua(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_HARBOUR_WINDOW_NAME));

	/* --- the window: away refused, at the shipyard its offers --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 20000);
	stand_at(t, LF_HARBOUR_PLACE_SHIPYARD, 0);
	g_assert_true(lf_ui_harbour_window_open(ui, NULL, LF_SEA_SERVICE_SHIPYARD, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR));
	lines = lf_ui_harbour_window_get_lines(ui);
	g_assert_cmpuint(g_strv_length(lines), ==, LF_SHIP_CLASS_COUNT);
	g_assert_nonnull(strstr(lines[0], "Rowboat"));
	g_clear_pointer(&lines, g_strfreev);
	g_assert_true(lf_ui_harbour_window_take(ui, 0, &error));
	g_assert_no_error(error);
	lines = lf_ui_harbour_window_get_lines(ui);
	g_assert_cmpuint(g_strv_length(lines), >, LF_SHIP_CLASS_COUNT);
	g_clear_pointer(&lines, g_strfreev);
	g_assert_false(lf_ui_harbour_window_take(ui, 99, &error));
	g_clear_error(&error);
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HARBOUR));
	/* the crew hall through the post's signal */
	stand_at(t, LF_HARBOUR_PLACE_CREW_HALL, 0);
	(void)activate(t);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOUR));
	lines = lf_ui_harbour_window_get_lines(ui);
	g_assert_nonnull(strstr(lines[0], "hire one"));
	g_clear_pointer(&lines, g_strfreev);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HARBOUR);
	/* the sailing actions: not at a helm, then the helm itself */
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-anchor"));
	stand_at(t, LF_HARBOUR_PLACE_QUAY, 0);
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-helm"));
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), !=, 0);
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-anchor"));
	g_assert_true(lf_sea_get_anchor(t->sea));
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-sail-raise"));
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-helm"));
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);

	/* --- lf.sea from Lua --- */
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_autoptr(LfModHost) host = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;
		static const gchar source[] =
		"assert(lf.sea.enabled())\n"
		"assert(lf.sea.types() == 'rowboat,sloop,cog,caravel,carrack')\n"
		"assert(string.find(lf.sea.type('cog'), '^Cog\\t'))\n"
		"local h = lf.sea.harbour_at(100, 200)\n"
		"assert(h == '100,200')\n"
		"assert(string.find(lf.sea.harbour_info(h), '^Sentinel Docks\\t100\\t200\\t'))\n"
		"assert(lf.sea.go_to(h, 'shipyard'))\n"
		"assert(lf.sea.harbour() == h)\n"
		"local offers = lf.sea.offers('shipyard')\n"
		"assert(string.find(offers, '^buy\\t300\\ttrue\\t'))\n"
		"assert(lf.sea.take('shipyard', 1))\n"
		"assert(lf.sea.list() == '1')\n"
		"assert(string.find(lf.sea.ship(1), '^sloop\\tSloop of Sentinel Docks\\tberthed'))\n"
		"assert(lf.sea.set_crew(1, 99))\n"
		"assert(string.find(lf.sea.ship(1), '\\t4\\t'))\n"
		"assert(not pcall(lf.sea.ship, 77))\n"
		"local bx, bz = lf.sea.place_of(h, 'berth', 0):match('^([^,]+),([^,]+)')\n"
		"assert(lf.sea.depth(tonumber(bx), tonumber(bz)) > 4.5)\n"
		"assert(lf.sea.region(tonumber(bx), tonumber(bz)) ~= 'land')\n"
		"assert(lf.sea.coast(100, 200) == 'shore', lf.sea.coast(100, 200))\n"
		"assert(string.find(lf.sea.coast(100, 203), '-sea$'))\n"
		"assert(lf.sea.shore(100, 200) > 0)\n"
		"assert(lf.sea.region() == 'land')\n"
		"assert(lf.sea.go_to(h, 'quay'))\n"
		"assert(lf.sea.board())\n"
		"assert(lf.sea.helm() == 1)\n"
		"assert(lf.sea.describe() ~= nil)\n"
		"assert(lf.sea.anchor(true) == true)\n"
		"assert(lf.sea.anchor(false) == false)\n"
		"assert(lf.sea.sail(0.5) == 0.5)\n"
		"assert(lf.sea.leave())\n"
		"assert(lf.sea.helm() == 0)\n"
		"assert(lf.sea.set_wind(90, 6))\n"
		"assert(lf.sea.wind() == '90.00,6.000')\n"
		"assert(lf.sea.clear_wind())\n"
		"assert(lf.sea.sea_level() ~= nil)\n"
		"assert(lf.sea.world() ~= nil)\n"
		"assert(type(lf.sea.lit()) == 'boolean')\n"
		"assert(not pcall(lf.sea.add, 'galleon'))\n"
		"local id = lf.sea.add('caravel', 'Swift')\n"
		"assert(id == 2)\n"
		"assert(not pcall(lf.sea.sail, 0.5))\n"
		"assert(lf.sea.berth(id, h, 3))\n"
		"assert(lf.sea.remove(id))\n"
		"assert(not pcall(lf.sea.open, 'shipyard'))\n"
		"ok = true\n";

		g_assert_true(lf_sea_leave_helm(t->sea, NULL) || lf_sea_get_helm_ship(t->sea) == 0);
		lf_sea_reset(t->sea);
		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "sea.lua", NULL);
		g_assert_true(g_file_set_contents(path, source, -1, &error));
		host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
		lf_mod_host_set_session(host, t->session);
		owner = lf_mod_host_load_script_file(host, path, &error);
		g_assert_no_error(error);
		g_assert_nonnull(owner);
		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
	}
}

/* the gaps unit: the quay is walked on (it stands in the collision) */
static void
test_session_quay(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(LfCollisionWorld) alone = NULL;
	g_autoptr(LfSceneObject) copy = NULL;
	g_autoptr(GError) error = NULL;
	LfStreamingPlan *plan;
	LfCollisionHit hit;
	LfSceneObject *quay;
	LfHarbour *harbour;
	LfTransform transform;
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat sea_y;
	gdouble x;
	gdouble z;

	(void)data;
	stand_at(t, LF_HARBOUR_PLACE_QUAY, 0);
	ticks(t, 2);
	harbour = lf_sea_find_harbour(t->sea, "100,200");
	g_assert_nonnull(harbour);
	/* --- the quay stands in the exterior's collision --- */
	quay = lf_sea_get_quay(t->sea, harbour);
	g_assert_nonnull(quay);
	g_assert_cmpuint(lf_scene_object_get_load_id(quay), >=, LF_SEA_QUAY_LOAD_ID);
	/* --- its planks, out along it and at its head, at the drawn height
	 * (alone in a world: the synthetic town's shelf buries its foot) --- */
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	lf_scene_object_get_transform(quay, &transform);
	copy = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, 5, &transform);
	lf_scene_object_set_collision(copy, lf_scene_object_get_collision(quay));
	alone = lf_collision_world_new();
	g_assert_true(lf_collision_world_add_object(alone, copy, &error));
	g_assert_no_error(error);
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	x = harbour->quay[0] + (harbour->quay[2] - harbour->quay[0]) * 0.5;
	z = harbour->quay[1] + (harbour->quay[3] - harbour->quay[1]) * 0.5;
	lf_streaming_plan_world_to_engine(plan, x, z, origin);
	origin[1] = sea_y + 200.0f;
	g_assert_true(lf_collision_world_raycast(alone, origin, down, 400.0f, &hit));
	g_assert_cmpfloat(hit.position[1], >=, sea_y + 1.4f);
	g_assert_cmpfloat(fabsf(hit.normal[1] - 1.0f), <, 1e-3f);
	/* the head (the last metres: the berths lie along it) */
	x = harbour->quay[0] + (harbour->quay[2] - harbour->quay[0]) * 0.85;
	z = harbour->quay[1] + (harbour->quay[3] - harbour->quay[1]) * 0.85;
	lf_streaming_plan_world_to_engine(plan, x, z, origin);
	origin[0] += 4.0f;   /* off the 4 m planks, on the 12 m head */
	origin[1] = sea_y + 200.0f;
	g_assert_true(lf_collision_world_raycast(alone, origin, down, 400.0f, &hit));
	/* --- harbours off: the quays leave the collision --- */
	g_object_set(lf_session_get_config(t->session), "sea-harbours", FALSE, NULL);
	ticks(t, 2);
	g_assert_null(lf_sea_get_quay(t->sea, harbour));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/sea/table", test_table);
	g_test_add_func("/sea/wind", test_wind);
	g_test_add_func("/sea/points-of-sail", test_points_of_sail);
	g_test_add_func("/sea/buoyancy-and-crew", test_buoyancy_and_crew);
	g_test_add_func("/sea/step", test_step);
	g_test_add_func("/sea/sailing-and-crew", test_sailing_and_crew);
	g_test_add_func("/sea/ship-state", test_ship_state);
	g_test_add_func("/sea/seabed", test_seabed);
	g_test_add_func("/sea/coast", test_coast);
	g_test_add_func("/sea/lower-terrain", test_lower_terrain);
	g_test_add_func("/sea/seabed-props", test_seabed_props);
	g_test_add_func("/sea/shelf", test_shelf);
	g_test_add_func("/sea/world-sea", test_world_sea);
	g_test_add_func("/sea/harbour", test_harbour);
	g_test_add("/sea/session/shipyard", Se, NULL, se_setup, test_session_shipyard, se_teardown);
	g_test_add("/sea/session/voyage", Se, NULL, se_setup, test_session_voyage, se_teardown);
	g_test_add("/sea/session/deep-water", Se, NULL, se_setup, test_session_deep_water, se_teardown);
	g_test_add("/sea/session/save", Se, NULL, se_setup, test_session_save, se_teardown);
	g_test_add("/sea/session/off", Se, NULL, se_setup_off, test_session_off, se_teardown);
	g_test_add("/sea/session/quay", Se, NULL, se_setup, test_session_quay, se_teardown);
	g_test_add("/sea/session/window-and-lua", Se, NULL, se_setup, test_session_window_and_lua, se_teardown);
	return g_test_run();
}
