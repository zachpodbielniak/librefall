/*
 * test-travel.c - travel time, cost and fast travel (M8 lane travel, U8.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  The travel time goldens are classic Daggerfall's integer
 * arithmetic as Daggerfall Unity's TravelTimeCalculator computes it,
 * worked by hand in docs/travel/fast-travel.org, over a synthetic
 * CLIMATE.PAK.  Fast travel runs on the synthetic world of
 * lf-test-session: a new game outside Castle Test (101, 200) travels
 * one pixel west to Sentinel Docks (100, 200, a woodlands pixel there).
 */

#include <librefall.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-session.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* synthetic climates                                                  */
/* ------------------------------------------------------------------ */

/* one pixel of each climate at x = 31, y = 20 .. 29, woodlands elsewhere */
static const LfTmPakPoint climate_points[] = {
	{ 31, 20, LF_CLIMATE_OCEAN },
	{ 31, 21, LF_CLIMATE_DESERT },
	{ 31, 22, LF_CLIMATE_DESERT2 },
	{ 31, 23, LF_CLIMATE_MOUNTAIN },
	{ 31, 24, LF_CLIMATE_RAINFOREST },
	{ 31, 25, LF_CLIMATE_SWAMP },
	{ 31, 26, LF_CLIMATE_SUBTROPICAL },
	{ 31, 27, LF_CLIMATE_MOUNTAIN_WOODS },
	{ 31, 28, LF_CLIMATE_WOODLANDS },
	{ 31, 29, LF_CLIMATE_HAUNTED_WOODLANDS },
	/* a sea between x = 60 and x = 89 on row 40 */
	{ 60, 40, LF_CLIMATE_OCEAN }
};

static LfMapsFile *
open_maps(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) climate_bytes = NULL;
	g_autoptr(LfPakFile) climate = NULL;
	g_autoptr(GError) error = NULL;
	GArray *points;
	LfMapsFile *maps;
	gint x;

	bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	/* MapsFile.GetClimateIndex reads the PAK one column to the east */
	points = g_array_new(FALSE, FALSE, sizeof(LfTmPakPoint));
	for (x = 0; x < (gint)G_N_ELEMENTS(climate_points); x++) {
		LfTmPakPoint p;

		p = climate_points[x];
		p.x++;
		g_array_append_val(points, p);
	}
	for (x = 61; x < 90; x++) {
		LfTmPakPoint p;

		p.x = x + 1;
		p.y = 40;
		p.value = LF_CLIMATE_OCEAN;
		g_array_append_val(points, p);
	}
	climate_bytes = lf_tm_build_pak(LF_CLIMATE_WOODLANDS, (const LfTmPakPoint *)points->data,
	                                points->len);
	g_array_unref(points);
	climate = lf_pak_file_new_from_bytes(climate_bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	lf_maps_file_set_climate_pak(maps, climate);
	return maps;
}

/* the options of the popup with one change each */
static LfTravelOptions
options_with(
	gboolean cautious,
	gboolean inn,
	gboolean ship
){
	LfTravelOptions o;

	lf_travel_options_init(&o);
	o.speed_cautious = cautious;
	o.sleep_inn = inn;
	o.travel_ship = ship;
	return o;
}

/* ------------------------------------------------------------------ */
/* travel time                                                         */
/* ------------------------------------------------------------------ */

/* one step into each climate: ((102 x 256) >> 8) x (512 - modifier) >> 8 */
static void
test_time_climates(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	LfTravelOptions inn;
	LfTravelOptions camp;
	LfTravelOptions swim;
	LfTravelOptions swim_camp;
	static const gint expected[10] = { 51, 108, 108, 116, 124, 124, 112, 104, 104, 104 };
	gint ocean;
	guint i;

	maps = open_maps();
	inn = options_with(TRUE, TRUE, TRUE);
	camp = options_with(TRUE, FALSE, TRUE);
	swim = options_with(TRUE, TRUE, FALSE);
	swim_camp = options_with(TRUE, FALSE, FALSE);

	for (i = 0; i < 10; i++) {
		gint y;

		y = 20 + (gint)i;
		g_assert_cmpint(lf_travel_time_calculate(maps, 30, y, 31, y, &inn, &ocean), ==,
		                expected[i]);
		g_assert_cmpint(ocean, ==, i == 0 ? 1 : 0);
		/* camping: 300/256 of each step */
		g_assert_cmpint(lf_travel_time_calculate(maps, 30, y, 31, y, &camp, NULL), ==,
		                (300 * expected[i]) >> 8);
	}

	/* the ocean on foot is five times slower */
	g_assert_cmpint(lf_travel_time_calculate(maps, 30, 20, 31, 20, &swim, NULL), ==, 255);
	g_assert_cmpint(lf_travel_time_calculate(maps, 30, 20, 31, 20, &swim_camp, NULL), ==, 298);
	g_assert_cmpint(lf_travel_time_calculate(maps, 30, 20, 31, 20, &camp, NULL), ==, 59);
}

/* ten woodland pixels: speed, sleep and transport */
static void
test_time_options(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	LfTravelOptions o;

	maps = open_maps();

	o = options_with(TRUE, TRUE, TRUE);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 1040);
	o = options_with(FALSE, TRUE, TRUE);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 520);
	o = options_with(TRUE, FALSE, TRUE);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 1210);
	o = options_with(FALSE, FALSE, TRUE);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 605);

	/* a horse (128): 51 x 262 >> 8 = 52; a cart (192): 76 x 262 >> 8 = 77 */
	o = options_with(TRUE, TRUE, TRUE);
	o.has_horse = TRUE;
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 520);
	o.has_cart = TRUE;
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 520);
	o.has_horse = FALSE;
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, &o, NULL), ==, 770);

	/* the line is symmetric in length and the start pixel is free */
	o = options_with(TRUE, TRUE, TRUE);
	g_assert_cmpint(lf_travel_time_calculate(maps, 20, 13, 10, 10, &o, NULL), ==, 1040);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 10, 10, &o, NULL), ==, 0);
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 10, 17, &o, NULL), ==, 7 * 104);

	/* defaults, and pixels without climate data count as woodlands */
	g_assert_cmpint(lf_travel_time_calculate(maps, 10, 10, 20, 13, NULL, NULL), ==, 1040);
	g_assert_cmpint(lf_travel_time_calculate(NULL, 0, 0, 2, 0, &o, NULL), ==, 208);
	g_assert_cmpint(lf_travel_time_calculate(maps, 998, 0, 1005, 0, &o, NULL), ==, 7 * 104);

	/* across the sea of row 40: 30 ocean pixels by ship */
	{
		gint ocean;

		g_assert_cmpint(lf_travel_time_calculate(maps, 59, 40, 91, 40, &o, &ocean), ==,
		                30 * 51 + 2 * 104);
		g_assert_cmpint(ocean, ==, 30);
	}
}

static void
test_cost(void)
{
	LfTravelOptions o;
	gint pieces;
	gint total;

	/* 1040 minutes: 18 hours, no full day, one night: 5 */
	o = options_with(TRUE, TRUE, TRUE);
	lf_travel_time_calculate_cost(1040, 0, &o, &pieces, &total);
	g_assert_cmpint(pieces, ==, 5);
	g_assert_cmpint(total, ==, 5);

	/* 3000 minutes: 50 hours, two days and the first night: 15 */
	lf_travel_time_calculate_cost(3000, 0, &o, &pieces, &total);
	g_assert_cmpint(pieces, ==, 15);
	g_assert_cmpint(total, ==, 15);

	/* sea days are not inn nights; 30 ocean pixels of passage: 25 x 2 */
	lf_travel_time_calculate_cost(3000, 30, &o, &pieces, &total);
	g_assert_cmpint(pieces, ==, 5);
	g_assert_cmpint(total, ==, 55);

	/* more ocean pixels than hours: the inn cost is clamped */
	lf_travel_time_calculate_cost(60, 300, &o, &pieces, &total);
	g_assert_cmpint(pieces, ==, 5);
	g_assert_cmpint(total, ==, 5 + 25 * 13);

	/* an owned ship sails free, walking pays no passage */
	o.has_ship = TRUE;
	lf_travel_time_calculate_cost(3000, 30, &o, &pieces, &total);
	g_assert_cmpint(total, ==, 5);
	o.has_ship = FALSE;
	o.travel_ship = FALSE;
	lf_travel_time_calculate_cost(3000, 30, &o, &pieces, &total);
	g_assert_cmpint(total, ==, 5);

	/* camping and free tavern rooms cost nothing */
	o = options_with(TRUE, FALSE, TRUE);
	lf_travel_time_calculate_cost(3000, 0, &o, &pieces, &total);
	g_assert_cmpint(total, ==, 0);
	o = options_with(TRUE, TRUE, TRUE);
	o.free_tavern_rooms = TRUE;
	lf_travel_time_calculate_cost(3000, 0, &o, &pieces, &total);
	g_assert_cmpint(total, ==, 0);

	/* the popup's days */
	g_assert_cmpint(lf_travel_time_days(0), ==, 0);
	g_assert_cmpint(lf_travel_time_days(1), ==, 1);
	g_assert_cmpint(lf_travel_time_days(1440), ==, 1);
	g_assert_cmpint(lf_travel_time_days(1441), ==, 2);
}

static void
test_plan_points(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfTravelPlan) copy = NULL;
	LfTravelOptions o;
	LfTravelPlan plan;
	gint x;
	gint y;

	maps = open_maps();
	o = options_with(TRUE, TRUE, TRUE);
	lf_travel_plan_compute(maps, 10, 10, 20, 13, &o, &plan);
	g_assert_cmpint(plan.minutes, ==, 1040);
	g_assert_cmpint(plan.days, ==, 1);
	g_assert_cmpint(plan.total_cost, ==, 5);
	copy = lf_travel_plan_copy(&plan);
	g_assert_cmpint(copy->minutes, ==, 1040);

	/* the classic line: (11,10) (12,10) (13,10) (14,11) ... */
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 0, &x, &y), ==, 0);
	g_assert_cmpint(x, ==, 10);
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 103, &x, &y), ==, 0);
	g_assert_cmpint(x, ==, 10);
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 104, &x, &y), ==, 104);
	g_assert_cmpint(x, ==, 11);
	g_assert_cmpint(y, ==, 10);
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 4 * 104 + 50, &x, &y), ==, 4 * 104);
	g_assert_cmpint(x, ==, 14);
	g_assert_cmpint(y, ==, 11);
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 5000, &x, &y), ==, 1040);
	g_assert_cmpint(x, ==, 20);
	g_assert_cmpint(y, ==, 13);

	/* reckless minutes are halved along the way */
	o.speed_cautious = FALSE;
	lf_travel_plan_compute(maps, 10, 10, 20, 13, &o, &plan);
	g_assert_cmpint(plan.minutes, ==, 520);
	g_assert_cmpint(lf_travel_plan_get_point(&plan, maps, 52, &x, &y), ==, 52);
	g_assert_cmpint(x, ==, 11);

	/* NULL options are the popup's defaults */
	lf_travel_plan_compute(maps, 10, 10, 20, 13, NULL, &plan);
	g_assert_true(plan.options.speed_cautious);
	g_assert_cmpint(plan.minutes, ==, 1040);
}

/* ------------------------------------------------------------------ */
/* fast travel in a session                                            */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfTravel  *travel;     /* borrowed */
	guint      requests;
	gboolean   deny;
	gint       cut;      /* the gaps unit: "interrupt-minutes" to set, 0 none */
	gchar     *destination;
	gchar     *transport;
	gint       minutes;
} Trip;

static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	Trip *t;

	t = (Trip *)user_data;
	t->requests++;
	g_free(t->destination);
	t->destination = g_strdup(lf_hook_event_get_string(event, "destination"));
	g_free(t->transport);
	t->transport = g_strdup(lf_hook_event_get_string(event, "transport"));
	t->minutes = lf_hook_event_get_int(event, "minutes", -1);
	g_assert_cmpstr(lf_hook_event_get_string(event, "mode"), ==, "fast");
	if (t->deny)
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	g_assert_cmpint(lf_hook_event_get_int(event, "interrupt-minutes", 0), ==, -1);
	if (t->cut > 0)
		lf_hook_event_set_int(event, "interrupt-minutes", t->cut);
	return FALSE;
}

/* a new game (outside unless @in_dungeon) at Castle Test */
static void
trip_open(
	Trip     *t,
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
	t->travel = lf_travel_get_for_session(t->session);
	g_assert_true(lf_travel_get_for_session(t->session) == t->travel);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_TRAVEL_REQUEST, on_travel_request, t, NULL, 0);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(t->session)), 100);
}

static void
trip_setup(
	Trip          *t,
	gconstpointer  data
){
	(void)data;
	trip_open(t, FALSE);
}

static void
trip_teardown(
	Trip          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	g_free(t->destination);
	g_free(t->transport);
}

static void
test_session_travel(
	Trip          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;
	LfTravelResult result;
	LfWorldTime *clock;
	LfPlayer *player;
	gfloat feet[3];
	gfloat yaw;
	guint discovered;
	gint x;
	gint y;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	player = lf_session_get_player(t->session);
	g_assert_true(lf_travel_get_player_pixel(t->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
	g_assert_true(lf_travel_check_can_travel(t->session, &error));

	/* one woodlands pixel west: 104 minutes, one night at an inn */
	g_assert_cmpint(lf_maps_file_get_climate_index(lf_world_get_maps(lf_session_get_world(t->session)),
	                                               LF_TS_TOWN_X, LF_TS_TOWN_Y), ==,
	                LF_CLIMATE_WOODLANDS);
	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL,
	                             &plan, &error));
	g_assert_no_error(error);
	g_assert_cmpint(plan.minutes, ==, 104);
	g_assert_cmpint(plan.days, ==, 1);
	g_assert_cmpint(plan.total_cost, ==, 5);
	g_assert_true(lf_travel_can_afford(t->session, &plan));

	/* the session already knows the start (location-enter discovers) */
	discovered = lf_travel_get_discovered_count(t->travel);

	/* hurt the player: a cautious traveller arrives rested */
	lf_entity_set_health(LF_ENTITY(player), 1);
	g_assert_true(lf_travel_execute(t->travel, t->session, &plan, &result, &error));
	g_assert_no_error(error);

	/* the hook saw the trip */
	g_assert_cmpuint(t->requests, ==, 1);
	g_assert_cmpstr(t->destination, ==, LF_TS_TOWN_NAME);
	g_assert_cmpstr(t->transport, ==, "ship");
	g_assert_cmpint(t->minutes, ==, 104);

	/* arrived beside the town, coming from the east, facing west */
	g_assert_false(result.interrupted);
	g_assert_true(result.at_location);
	g_assert_cmpint(result.side, ==, 2);
	g_assert_cmpint(result.to_x, ==, LF_TS_TOWN_X);
	g_assert_true(lf_travel_get_player_pixel(t->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	lf_session_get_player_look(t->session, &yaw, NULL);
	g_assert_cmpfloat_with_epsilon(yaw, 270.0f, 1e-3f);
	lf_session_get_player_position(t->session, feet);
	g_assert_true(isfinite(feet[0]) && isfinite(feet[1]) && isfinite(feet[2]));

	/* 13:30 + 104 minutes = 15:14, paid, rested, discovered */
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, 15);
	g_assert_cmpint(lf_world_time_get_minute(clock), ==, 14);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 95);
	g_assert_cmpint(result.gold_paid, ==, 5);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==,
	                lf_entity_get_max_health(LF_ENTITY(player)));
	g_assert_cmpuint(lf_travel_get_discovered_count(t->travel), ==, discovered + 1);

	/* the next ticks run normally */
	lf_session_step(t->session, 1.0 / 60.0);

	/* and back, recklessly camping: half of 300/256 of 104, no cost, no rest */
	{
		LfTravelOptions o;

		lf_travel_options_init(&o);
		o.speed_cautious = FALSE;
		o.sleep_inn = FALSE;
		lf_entity_set_health(LF_ENTITY(player), 1);
		g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
		                             &o, &plan, &error));
		g_assert_cmpint(plan.minutes, ==, ((300 * 104) >> 8) >> 1);
		g_assert_cmpint(plan.total_cost, ==, 0);
		g_assert_true(lf_travel_execute(t->travel, t->session, &plan, &result, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 1);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 95);
		/* the popup remembers the choices */
		lf_travel_get_choices(t->travel, &o);
		g_assert_false(o.speed_cautious);
		g_assert_false(o.sleep_inn);
	}
}

/* a cautious arrival at night waits for 07:10 */
static void
test_session_morning(
	Trip          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;
	LfWorldTime *clock;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	lf_world_time_set(clock, lf_world_time_get_year(clock), lf_world_time_get_month(clock),
	                  lf_world_time_get_day(clock), 22, 0, 0.0);

	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL,
	                             &plan, &error));
	g_assert_true(lf_travel_execute(t->travel, t->session, &plan, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, 7);
	g_assert_cmpint(lf_world_time_get_minute(clock), ==, 10);
}

static void
test_session_refusals(
	Trip          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;
	LfTravelOptions o;
	LfPlayer *player;
	LfWorldTime *clock;
	gint hour;

	(void)data;
	player = lf_session_get_player(t->session);
	clock = lf_session_get_world_time(t->session);

	/* off the map */
	g_assert_false(lf_travel_plan(t->travel, t->session, 1000, 3, NULL, &plan, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a ship that may not sail */
	lf_travel_set_ship_passage(t->travel, FALSE);
	g_assert_false(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL,
	                              &plan, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_travel_set_owns_ship(t->travel, TRUE);
	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL,
	                             &plan, &error));
	g_assert_true(plan.options.has_ship);
	lf_travel_set_owns_ship(t->travel, FALSE);
	lf_travel_set_ship_passage(t->travel, TRUE);
	lf_travel_options_init(&o);
	o.travel_ship = FALSE;
	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, &o, &plan,
	                             &error));

	/* G9: Roleplay and Realism's ship ports: no ship from a place that is
	 * no port town (the player's pixel here); on land as before; off by
	 * default */
	{
		g_autoptr(LfLocation) docks = NULL;
		LfMapsFile *maps;
		gint from_x;
		gint from_y;
		guint r;
		guint l;

		maps = lf_world_get_maps(lf_session_get_world(t->session));
		g_assert_true(lf_maps_file_find_location_at_map_pixel(maps, LF_TS_TOWN_X, LF_TS_TOWN_Y, &r, &l, &error));
		docks = lf_maps_file_get_location(maps, r, l, &error);
		g_assert_no_error(error);
		g_assert_true(lf_location_is_port_town(docks));
		g_assert_true(lf_travel_get_player_pixel(t->session, &from_x, &from_y));
		g_object_set(lf_session_get_config(t->session), "travel-ship-ports", TRUE, NULL);
		lf_travel_options_init(&o);
		o.travel_ship = TRUE;
		if (!(from_x == LF_TS_TOWN_X && from_y == LF_TS_TOWN_Y)) {
			g_assert_false(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, &o, &plan, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
			g_assert_nonnull(strstr(error->message, "port town"));
			g_clear_error(&error);
		}
		/* never to a place that is no port town (the region's empty pixel) */
		g_assert_false(lf_travel_plan(t->travel, t->session, 3, 7, &o, &plan, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		o.travel_ship = FALSE;
		g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, &o, &plan, &error));
		g_assert_no_error(error);
		g_object_set(lf_session_get_config(t->session), "travel-ship-ports", FALSE, NULL);
		o.travel_ship = TRUE;
		g_assert_true(lf_travel_plan(t->travel, t->session, 3, 7, &o, &plan, &error));
		g_assert_no_error(error);
		lf_travel_options_init(&o);
		o.travel_ship = FALSE;
		g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, &o, &plan, &error));
	}

	/* a handler says no: nothing changes */
	hour = lf_world_time_get_hour(clock);
	t->deny = TRUE;
	g_assert_false(lf_travel_execute(t->travel, t->session, &plan, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	t->deny = FALSE;
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, hour);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 100);

	/* not enough gold */
	lf_entity_set_gold(LF_ENTITY(player), 2);
	g_assert_false(lf_travel_can_afford(t->session, &plan));
	g_assert_false(lf_travel_execute(t->travel, t->session, &plan, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 2);

	/* a plan from elsewhere */
	lf_entity_set_gold(LF_ENTITY(player), 100);
	plan.from_x = 3;
	g_assert_false(lf_travel_execute(t->travel, t->session, &plan, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* by name; unknown names are NOT_FOUND */
	g_assert_false(lf_travel_to_location(t->travel, t->session, NULL, "Nowhere At All", NULL,
	                                     NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_travel_to_location(t->travel, t->session, NULL, "sentinel docks", NULL,
	                                    NULL, &error));
	g_assert_no_error(error);
}

/* a title that is not a location travels by the pixel beside it */
static void
test_place_pixel(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *with_pixel = NULL;
	g_autofree gchar *name_only = NULL;
	g_autofree gchar *pixel_only = NULL;
	g_autofree gchar *expect_pixel = NULL;
	g_autofree gchar *pelt = NULL;
	g_autofree gchar *docks = NULL;
	g_autofree gchar *pixel = NULL;
	Trip t;
	LfTravelOptions options;
	LfTravelResult result;
	gint x;
	gint y;

	with_pixel = lf_travel_format_destination("The Grey Pelt", 170, 192);
	g_assert_cmpstr(with_pixel, ==, "The Grey Pelt @170,192");
	name_only = lf_travel_format_destination("Daggerfall", -1, -1);
	g_assert_cmpstr(name_only, ==, "Daggerfall");
	pixel_only = lf_travel_format_destination(NULL, LF_TS_EMPTY_X, LF_TS_EMPTY_Y);
	expect_pixel = g_strdup_printf("@%d,%d", LF_TS_EMPTY_X, LF_TS_EMPTY_Y);
	g_assert_cmpstr(pixel_only, ==, expect_pixel);

	memset(&t, 0, sizeof(t));
	trip_open(&t, FALSE);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(t.session)), 1000000);
	lf_travel_options_init(&options);
	options.speed_cautious = FALSE;
	options.sleep_inn = FALSE;
	options.travel_ship = FALSE;
	memset(&result, 0, sizeof(result));

	/* the quest title alone is not a location */
	g_assert_false(lf_travel_to_place(t.travel, t.session, NULL, "The Grey Pelt", &options, &result,
	                                  &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a real location wins over a different pixel written beside it */
	docks = g_strdup_printf("%s @%d,%d", LF_TS_TOWN_NAME, LF_TS_EMPTY_X, LF_TS_EMPTY_Y);
	g_assert_true(lf_travel_to_place(t.travel, t.session, NULL, docks, &options, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.to_x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(result.to_y, ==, LF_TS_TOWN_Y);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(t.session), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);

	/* the name with its own pixel: that location (a name several regions
	 * share goes to the one at the pixel) */
	g_free(docks);
	docks = g_strdup_printf("%s @%d,%d", LF_TS_TOWN_NAME, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_true(lf_travel_to_place(t.travel, t.session, NULL, docks, &options, &result, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(t.session), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);

	pelt = g_strdup_printf("The Grey Pelt @%d,%d", LF_TS_EMPTY_X, LF_TS_EMPTY_Y);
	g_assert_true(lf_travel_to_place(t.travel, t.session, NULL, pelt, &options, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.to_x, ==, LF_TS_EMPTY_X);
	g_assert_cmpint(result.to_y, ==, LF_TS_EMPTY_Y);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(t.session), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_EMPTY_X);
	g_assert_cmpint(y, ==, LF_TS_EMPTY_Y);

	pixel = g_strdup_printf("%d,%d", LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_true(lf_travel_to_place(t.travel, t.session, NULL, pixel, &options, &result, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(t.session), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);

	g_assert_false(lf_travel_to_place(t.travel, t.session, NULL, "@1000,0", &options, &result, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	trip_teardown(&t, NULL);
}

/* indoors nobody travels */
static void
test_session_indoors(void)
{
	g_autoptr(GError) error = NULL;
	Trip t;
	LfTravelPlan plan;

	memset(&t, 0, sizeof(t));
	trip_open(&t, TRUE);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(t.session)), ==, LF_SPACE_DUNGEON);
	g_assert_false(lf_travel_check_can_travel(t.session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_travel_plan(t.travel, t.session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL, &plan,
	                             &error));
	g_assert_false(lf_travel_execute(t.travel, t.session, &plan, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpuint(t.requests, ==, 0);
	trip_teardown(&t, NULL);
}

static void
on_discovered(
	LfTravel *travel,
	gint      map_x,
	gint      map_y,
	gpointer  user_data
){
	(void)travel;
	(void)map_x;
	(void)map_y;
	(*(guint *)user_data)++;
}

static void
test_discovery_state(void)
{
	guint found = 0;

	g_autoptr(LfTravel) travel = NULL;
	g_autoptr(LfTravel) other = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfLocationSummary summary;
	LfTravelOptions o;

	travel = lf_travel_new();
	memset(&summary, 0, sizeof(summary));
	summary.name = "Somewhere";
	summary.map_pixel_x = 12;
	summary.map_pixel_y = 34;

	g_assert_false(lf_travel_is_discovered(travel, &summary));
	summary.discovered = TRUE;
	g_assert_true(lf_travel_is_discovered(travel, &summary));
	summary.discovered = FALSE;
	lf_travel_set_reveal_all(travel, TRUE);
	g_assert_true(lf_travel_is_discovered(travel, &summary));
	lf_travel_set_reveal_all(travel, FALSE);
	/* G7: "discovered" fires for a new pixel only, and a restored set fires nothing */
	g_signal_connect(travel, "discovered", G_CALLBACK(on_discovered), &found);
	lf_travel_discover(travel, 12, 34);
	lf_travel_discover(travel, 12, 34);
	lf_travel_discover(travel, 0, 0);
	lf_travel_discover(travel, -1, 0);
	g_assert_cmpuint(found, ==, 2);
	g_signal_handlers_disconnect_by_data(travel, &found);
	g_assert_true(lf_travel_is_discovered(travel, &summary));
	g_assert_cmpuint(lf_travel_get_discovered_count(travel), ==, 2);

	lf_travel_options_init(&o);
	o.sleep_inn = FALSE;
	lf_travel_set_choices(travel, &o);
	lf_travel_set_owns_ship(travel, TRUE);
	state = lf_travel_save_state(travel);

	other = lf_travel_new();
	g_signal_connect(other, "discovered", G_CALLBACK(on_discovered), &found);
	g_assert_true(lf_travel_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(found, ==, 2);
	g_assert_true(lf_travel_is_discovered(other, &summary));
	g_assert_cmpuint(lf_travel_get_discovered_count(other), ==, 2);
	g_assert_true(lf_travel_get_owns_ship(other));
	lf_travel_get_choices(other, &o);
	g_assert_false(o.sleep_inn);

	/* a broken state changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"{'discovered': <@au [600000]>, 'owns-ship': <false>, 'speed-cautious': <true>, "
		"'sleep-inn': <true>, 'travel-ship': <true>}"));
	g_assert_false(lf_travel_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(lf_travel_get_discovered_count(other), ==, 2);
	g_assert_true(lf_travel_get_owns_ship(other));
}

/* the gaps unit: a travel-request handler cuts the journey on its way */
static void
test_session_cut(
	Trip          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;
	LfTravelResult result;
	LfWorldTime *clock;
	gint64 before;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL, &plan, &error));
	g_assert_no_error(error);
	g_assert_cmpint(plan.minutes, ==, 104);
	t->cut = 30;
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_travel_execute(t->travel, t->session, &plan, &result, &error));
	g_assert_no_error(error);
	/* interrupted on the way: the handler's minute (on the path's grid),
	 * charged as booked, no arrival at the town */
	g_assert_true(result.interrupted);
	g_assert_false(result.at_location);
	g_assert_cmpint(result.minutes, <=, 30);
	g_assert_cmpint(result.minutes, <, plan.minutes);
	g_assert_cmpint(result.gold_paid, ==, plan.total_cost);
	g_assert_cmpint(lf_world_time_to_seconds(clock) - before, >=, (gint64)result.minutes * 60);
	g_assert_cmpint(lf_world_time_to_seconds(clock) - before, <, (gint64)plan.minutes * 60);
	/* a cut past the end is no cut */
	t->cut = 1000;
	g_assert_true(lf_travel_plan(t->travel, t->session, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL, &plan, &error));
	g_assert_true(lf_travel_execute(t->travel, t->session, &plan, &result, &error));
	g_assert_no_error(error);
	g_assert_false(result.interrupted);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/travel/time/climates", test_time_climates);
	g_test_add_func("/travel/time/options", test_time_options);
	g_test_add_func("/travel/time/cost", test_cost);
	g_test_add_func("/travel/time/plan-points", test_plan_points);
	g_test_add_func("/travel/discovery-state", test_discovery_state);
	g_test_add("/travel/session/travel", Trip, NULL, trip_setup, test_session_travel,
	           trip_teardown);
	g_test_add("/travel/session/cut", Trip, NULL, trip_setup, test_session_cut, trip_teardown);
	g_test_add("/travel/session/morning", Trip, NULL, trip_setup, test_session_morning,
	           trip_teardown);
	g_test_add("/travel/session/refusals", Trip, NULL, trip_setup, test_session_refusals,
	           trip_teardown);
	g_test_add_func("/travel/session/place-pixel", test_place_pixel);
	g_test_add_func("/travel/session/indoors", test_session_indoors);
	return g_test_run();
}
