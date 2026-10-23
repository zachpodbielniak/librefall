/*
 * test-journey.c - U10.2: real-time journeys, the road autopilot, the
 * Portal Stone, the gate carriages, the travel view and their save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A new game outside Castle Test (101, 200) on the synthetic world, a
 * road network built over its WOODS.WLD with cities at 98, 101 and 104
 * on row 200 (Sentinel Docks, a city, stands on the road at 100).  The
 * journeys: the rate and the clock, the stop at a place on the way and
 * the arrival, the stop rules (a foe, wounds, a movement key), a night
 * at the inn; the autopilot walking the road; the Portal Stone's
 * places, holds and item; the carriages' fares, ride, driver click and
 * gate patch; the travel view's camera and pick; the save section
 * through a real save (docs/travel/00_index.org).
 */

#include <librefall.h>
#include "look/lf-world-look-private.h"
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#define W (LF_MAP_PIXEL_WIDTH)
#define H (LF_MAP_PIXEL_HEIGHT)
#define DT (1.0 / 60.0)

typedef struct {
	LfTsWorld  world;
	gchar     *saves;
	LfSession *session;
	LfJourney *journey;
	guint      started;
	guint      stopped;
	gchar     *reason;
} Fixture;

static gboolean
on_started(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((Fixture *)user_data)->started++;
	return FALSE;
}

static gboolean
on_stopped(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	f = (Fixture *)user_data;
	f->stopped++;
	g_free(f->reason);
	f->reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	return FALSE;
}

/* the network: cities on row 200 at 98, 101 and 104 */
static LfRoadNetwork *
row_network(LfSession *session)
{
	static const LfRoadNode nodes[] = {
		{ 98, 200, LF_LOCATION_TYPE_TOWN_CITY },
		{ 101, 200, LF_LOCATION_TYPE_TOWN_CITY },
		{ 104, 200, LF_LOCATION_TYPE_TOWN_CITY }
	};
	g_autofree guint8 *heights = NULL;
	g_autofree guint8 *water = NULL;
	g_autoptr(GError) error = NULL;
	LfWoodsFile *woods;
	LfRoadNetwork *net;
	gint x;
	gint y;

	woods = lf_world_get_woods(lf_session_get_world(session));
	g_assert_nonnull(woods);
	heights = g_new(guint8, W * H);
	water = g_new0(guint8, W * H);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++)
			heights[y * W + x] = lf_woods_file_get_height_value(woods, x, y);
	}
	/* the fixture's ground is low: say where the sea is ourselves */
	for (x = 0; x < 50; x++)
		water[150 * W + x] = 1;
	net = lf_road_network_build(nodes, G_N_ELEMENTS(nodes), heights, water, &error);
	g_assert_no_error(error);
	for (x = 98; x <= 104; x++)
		g_assert_cmpint(lf_road_network_get_kind(net, x, 200), ==, LF_ROAD_KIND_ROAD);
	return net;
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfRoadNetwork) net = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "saves-dir", f->saves, "start-in-dungeon", FALSE,
	             "start-tutorial", FALSE, "travel-roads", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->journey = lf_journey_get_for_session(f->session);
	g_assert_nonnull(f->journey);
	net = row_network(f->session);
	lf_journey_set_roads(f->journey, net);
	g_assert_true(lf_journey_get_roads(f->journey) == net);
	/* travel.roads on: the world paints it */
	g_assert_true(lf_world_get_roads(lf_session_get_world(f->session)) == net);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_TRAVEL_STARTED, on_started, f, NULL, 0);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_TRAVEL_STOPPED, on_stopped, f, NULL, 0);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 100);
	/* no slipping past foes in these tests */
	lf_entity_set_permanent_attribute(LF_ENTITY(lf_session_get_player(f->session)), LF_ATTRIBUTE_LUCK, 1);
	lf_entity_set_skill(LF_ENTITY(lf_session_get_player(f->session)), LF_SKILL_STEALTH, 1);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_free(f->saves);
	g_free(f->reason);
	lf_ts_world_teardown(&f->world);
}

/* ticks while the journey travels, at most @limit */
static guint
run_journey(
	Fixture *f,
	guint    limit
){
	guint i;

	for (i = 0; i < limit && lf_journey_get_state(f->journey) == LF_JOURNEY_STATE_TRAVELLING; i++)
		lf_session_step(f->session, DT);
	return i;
}

static void
player_pixel(
	Fixture *f,
	gint    *x,
	gint    *y
){
	g_assert_true(lf_travel_get_player_pixel(f->session, x, y));
}

/* into Castle Test's dungeon */
static void
enter_dungeon(Fixture *f)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint r;
	guint l;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
}

/* --- laws --- */

static void
test_laws(void)
{
	g_assert_cmpint(lf_journey_avoid_chance(50, 50), ==, 50);
	g_assert_cmpint(lf_journey_avoid_chance(60, 20), ==, 30);
	g_assert_cmpint(lf_journey_avoid_chance(10, 10), ==, 0);
	g_assert_cmpint(lf_journey_avoid_chance(100, 100), ==, LF_JOURNEY_MAX_AVOID);
	g_assert_cmpfloat_with_epsilon(lf_journey_road_rate(100.0, TRUE, FALSE), 100.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_journey_road_rate(100.0, FALSE, FALSE), 60.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_journey_road_rate(100.0, TRUE, TRUE), LF_JOURNEY_THREAT_RATE, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_journey_road_rate(1.0, FALSE, FALSE), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_journey_road_rate(500.0, TRUE, FALSE), 100.0, 1e-9);
}

/* --- an accelerated journey: the place on the way, the arrival, the clock --- */

static void
test_journey(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	guint64 before;
	guint64 after;
	gdouble travelled;
	gint x;
	gint y;
	guint ran;

	(void)data;
	clock = lf_session_get_world_time(f->session);
	player_pixel(f, &x, &y);
	g_assert_cmpint(x, ==, 101);

	/* off the map, then a real trip west to 98 */
	g_assert_false(lf_journey_travel_to(f->journey, 5000, 5, LF_JOURNEY_MODE_RIDE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_journey_travel_to(f->journey, 98, 200, LF_JOURNEY_MODE_RIDE, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->started, ==, 1);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_TRAVELLING);
	g_assert_true(lf_journey_is_accelerated(f->journey));
	lf_session_step(f->session, DT);
	g_assert_cmpfloat_with_epsilon(lf_journey_get_rate(f->journey), 100.0, 1e-9);
	g_assert_true(lf_journey_is_on_road(f->journey));
	g_assert_cmpfloat(lf_journey_get_remaining(f->journey), >, 0.0);

	/* Sentinel Docks stands on the road: it stops the journey once */
	ran = run_journey(f, 3000);
	g_assert_cmpuint(ran, <, 3000);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_STOPPED);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_PLACE);
	g_assert_cmpstr(lf_journey_get_stop_place(f->journey), ==, LF_TS_TOWN_NAME);
	g_assert_cmpstr(f->reason, ==, "place");
	player_pixel(f, &x, &y);
	g_assert_cmpint(x, ==, 100);

	/* on to the end of the road */
	g_assert_true(lf_journey_resume(f->journey, &error));
	g_assert_no_error(error);
	ran = run_journey(f, 6000);
	g_assert_cmpuint(ran, <, 6000);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_ARRIVED);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_ARRIVED);
	g_assert_cmpstr(f->reason, ==, "arrived");
	player_pixel(f, &x, &y);
	g_assert_cmpint(x, ==, 98);
	g_assert_cmpint(y, ==, 200);
	g_assert_cmpfloat(lf_journey_get_distance(f->journey), >, 1500.0);

	/* the clock moved by the journey's own game seconds (the session's
	 * ticks included), whole seconds apart at most */
	after = lf_world_time_to_seconds(clock);
	travelled = lf_journey_get_travelled_seconds(f->journey);
	g_assert_cmpfloat(fabs((gdouble)(after - before) - travelled), <=, 2.0);
	/* riding at x100 covers the distance about a hundred times as fast */
	g_assert_cmpfloat(travelled, <, lf_journey_get_distance(f->journey) /
	                  lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE) *
	                  lf_world_time_get_time_scale(clock) * 1.05);
	g_assert_cmpfloat(travelled, >, lf_journey_get_distance(f->journey) /
	                  lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE) *
	                  lf_world_time_get_time_scale(clock) * 0.95);
	g_assert_cmpfloat(lf_journey_get_rate(f->journey), ==, 0.0);
	/* nothing to resume after an arrival */
	g_assert_false(lf_journey_resume(f->journey, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* gaps (G10): travel.journey-collide sweeps the traveller through the capsule: the open road still takes it a
 * good way, step by step, on the same clock */
static void
test_journey_collide(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfJourneyStop stop;
	guint ran;

	(void)data;
	g_object_set(f->world.config, "travel-journey-collide", TRUE, NULL);
	g_assert_true(lf_journey_travel_to(f->journey, 98, 200, LF_JOURNEY_MODE_RIDE, &error));
	g_assert_no_error(error);
	ran = run_journey(f, 3000);
	g_assert_cmpuint(ran, >, 5);
	g_assert_cmpfloat(lf_journey_get_distance(f->journey), >, 300.0);
	/* it ended at the place on the way, the end, or a wall it met - never still travelling or in an error */
	stop = lf_journey_get_stop(f->journey);
	g_assert_true(stop == LF_JOURNEY_STOP_PLACE || stop == LF_JOURNEY_STOP_ARRIVED || stop == LF_JOURNEY_STOP_BLOCKED);
	g_test_message("collide journey stopped: %s after %.0f m", lf_enum_to_nick(LF_TYPE_JOURNEY_STOP, (gint)stop),
	               lf_journey_get_distance(f->journey));
}

/* --- the stop rules --- */

static void
test_stops(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) press = NULL;
	LfEntity *player;
	LfEnemy *foe;
	gfloat feet[3];

	(void)data;
	player = LF_ENTITY(lf_session_get_player(f->session));

	/* a foe: the first tick it is in range stops the journey */
	g_assert_true(lf_journey_travel_to(f->journey, 104, 200, LF_JOURNEY_MODE_WALK, &error));
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, feet);
	feet[0] += 40.0f;
	foe = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(foe);
	lf_enemy_set_hostile(foe, TRUE);
	lf_session_step(f->session, DT);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_ENCOUNTER);
	g_assert_cmpstr(f->reason, ==, "encounter");
	/* the same foe does not stop it again; it slows it while near */
	g_assert_true(lf_journey_resume(f->journey, &error));
	lf_session_step(f->session, DT);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_TRAVELLING);
	g_assert_cmpfloat(lf_journey_get_rate(f->journey), <=, LF_JOURNEY_THREAT_RATE);
	lf_entity_die(LF_ENTITY(foe), NULL);

	/* wounds */
	lf_entity_set_health(player, 1);
	lf_session_step(f->session, DT);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_HEALTH);
	lf_entity_set_health(player, lf_entity_get_max_health(player));

	/* a movement key takes the controls back */
	g_assert_true(lf_journey_resume(f->journey, &error));
	press = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(press, "action", "move-forward");
	lf_hook_event_set_boolean(press, "pressed", TRUE);
	lf_hook_bus_emit(f->world.hooks, press);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_INPUT);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_STOPPED);

	/* a cancel ends it; nothing is resumed after */
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_IDLE);
	g_assert_false(lf_journey_resume(f->journey, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* indoors no journey sets out */
	enter_dungeon(f);
	g_assert_false(lf_journey_travel_to(f->journey, 104, 200, LF_JOURNEY_MODE_WALK, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* --- a night on the road: the inn of the town beside --- */

static void
test_night(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	LfEntity *player;

	(void)data;
	clock = lf_session_get_world_time(f->session);
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_world_time_set(clock, lf_world_time_get_year(clock), lf_world_time_get_month(clock),
	                  lf_world_time_get_day(clock), 22, 30, 0.0);
	lf_entity_set_health(player, lf_entity_get_max_health(player) / 2);
	g_assert_true(lf_journey_travel_to(f->journey, 104, 200, LF_JOURNEY_MODE_WALK, &error));
	g_assert_no_error(error);
	lf_session_step(f->session, DT);
	/* Sentinel Docks is a pixel away: a room for ten gold, up at seven */
	g_assert_cmpuint(lf_journey_get_inn_nights(f->journey), ==, 1);
	g_assert_cmpuint(lf_journey_get_camp_nights(f->journey), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 100 - LF_JOURNEY_INN_COST);
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, LF_JOURNEY_WAKE_HOUR);
	g_assert_cmpfloat(lf_journey_get_rested_seconds(f->journey), >=, 8.0 * 3600.0);
	g_assert_cmpint(lf_entity_get_health(player), ==, lf_entity_get_max_health(player));
	/* once a night */
	lf_session_step(f->session, DT);
	g_assert_cmpuint(lf_journey_get_inn_nights(f->journey), ==, 1);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
}

/* --- the autopilot: the motor walks the road east --- */

static void
test_autopilot(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRoadRoute *route;
	gfloat start[3];
	gfloat now[3];
	gfloat yaw;
	gint x;
	guint i;

	(void)data;
	/* facing east (yaw 90) on the road: east to the road's end at 104 */
	lf_session_set_player_look(f->session, 90.0f, 0.0f);
	g_assert_true(lf_journey_follow_road(f->journey, &error));
	g_assert_no_error(error);
	g_assert_false(lf_journey_is_accelerated(f->journey));
	route = lf_journey_get_route(f->journey);
	g_assert_cmpuint(lf_road_route_get_length(route), ==, 4);
	lf_road_route_get_point(route, 3, &x, NULL);
	g_assert_cmpint(x, ==, 104);
	lf_session_get_player_position(f->session, start);
	for (i = 0; i < 60 * 20; i++)
		lf_session_step(f->session, DT);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_TRAVELLING);
	g_assert_cmpfloat(lf_journey_get_rate(f->journey), ==, 1.0);
	lf_session_get_player_position(f->session, now);
	/* the motor carried the player east (engine +X) */
	g_assert_cmpfloat(now[0] - start[0], >, 30.0f);
	lf_session_get_player_look(f->session, &yaw, NULL);
	g_assert_cmpfloat(fabsf(yaw - 90.0f), <, 45.0f);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_CANCELLED);

	/* facing north, across the road: nothing to follow that way */
	lf_session_set_player_look(f->session, 180.0f, 0.0f);
	g_assert_false(lf_journey_follow_road(f->journey, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/*
 * --- M10 (U10.5): owned steeds on a journey ---
 * The pace of a ride is the ridden steed's (U10.3's ride speed, care and
 * scale included), the autopilot rides when the player does, and a
 * following horse keeps its place behind the player at x100.
 */
static void
test_steeds(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(LfSteed) second = NULL;
	LfTransport *transport;
	LfSteeds *steeds;
	gdouble classic;
	gfloat feet[3];
	gfloat where[3];
	gfloat dx;
	gfloat dz;
	guint follower;
	guint ridden;

	(void)data;
	transport = lf_transport_get_for_session(f->session);
	steeds = lf_steeds_get_for_session(f->session);
	g_assert_nonnull(transport);
	g_assert_nonnull(steeds);
	/* nothing owned: the classic horse's pace */
	classic = lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE);
	g_assert_cmpfloat(classic, >, 0.0);

	g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
	horse = lf_steed_new_horse("Bess", LF_HORSE_COAT_BAY);
	ridden = lf_steeds_add(steeds, horse, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(ridden, !=, 0);
	g_assert_true(lf_transport_has_horse(transport));
	/* owned, not ridden: the journey still rides that horse */
	g_assert_cmpfloat_with_epsilon(lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE),
	                               (gdouble)lf_transport_get_ride_speed(transport, LF_TRANSPORT_MODE_HORSE),
	                               1e-4);
	/* a tired horse is slower, and the journey knows it */
	lf_transport_set_ride_scale(transport, LF_TRANSPORT_MODE_HORSE, 0.5f);
	g_assert_cmpfloat(lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE), <, classic * 0.8);
	g_assert_cmpfloat_with_epsilon(lf_journey_get_speed(f->journey, LF_JOURNEY_MODE_RIDE),
	                               (gdouble)lf_transport_get_ride_speed(transport, LF_TRANSPORT_MODE_HORSE),
	                               1e-4);
	lf_transport_set_ride_scale(transport, LF_TRANSPORT_MODE_HORSE, 1.0f);

	/* mounted, the autopilot rides */
	g_assert_true(lf_transport_set_mode(transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_no_error(error);
	lf_session_set_player_look(f->session, 90.0f, 0.0f);
	g_assert_true(lf_journey_follow_road(f->journey, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_journey_get_mode(f->journey), ==, LF_JOURNEY_MODE_RIDE);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
	g_assert_true(lf_transport_set_mode(transport, LF_TRANSPORT_MODE_FOOT, &error));
	g_assert_no_error(error);

	/* a second horse follows on foot; an accelerated walk keeps it close */
	second = lf_steed_new_horse("Dusk", LF_HORSE_COAT_BLACK);
	follower = lf_steeds_add(steeds, second, &error);
	g_assert_no_error(error);
	g_assert_true(lf_journey_travel_to(f->journey, 98, 200, LF_JOURNEY_MODE_WALK, &error));
	g_assert_no_error(error);
	g_assert_true(lf_journey_is_accelerated(f->journey));
	(void)run_journey(f, 300);
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_steeds_get_position(steeds, follower, where));
	dx = where[0] - feet[0];
	dz = where[2] - feet[2];
	g_assert_cmpfloat(sqrtf(dx * dx + dz * dz), <, 15.0f);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
}

/* --- the Portal Stone --- */

static guint use_requests;

static void
on_use_requested(
	LfPortalStone *stone,
	gpointer       user_data
){
	(void)stone;
	(void)user_data;
	use_requests++;
}

static void
test_portal(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfPortalStone *stone;
	LfItem *item;
	const gchar *what;
	gfloat bound[3];
	gfloat now[3];
	gint x;
	gint y;

	(void)data;
	stone = lf_portal_stone_get_for_session(f->session);
	g_assert_nonnull(stone);

	/* the item, once */
	item = lf_portal_stone_give(stone, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	g_assert_true(lf_portal_stone_is_item(item));
	g_assert_true(lf_portal_stone_give(stone, NULL) == item);

	/* bind here; the same pixel twice is refused */
	g_assert_cmpint(lf_portal_stone_bind_here(stone, &error), ==, 0);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_portal_stone_get_bind(stone, 0, &x, &y), ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(lf_portal_stone_bind_here(stone, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_session_get_player_position(f->session, bound);
	g_assert_null(lf_portal_stone_get_bind(stone, 5, NULL, NULL));

	/* used from the pack: the menu is asked for */
	use_requests = 0;
	g_signal_connect(stone, "use-requested", G_CALLBACK(on_use_requested), NULL);
	what = lf_player_actions_use_item(f->session, item, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(what, ==, "use");
	g_assert_cmpuint(use_requests, ==, 1);

	/* away, then back */
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), LF_TS_EMPTY_X,
	                                          LF_TS_EMPTY_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_portal_stone_bind_here(stone, &error), ==, 1);
	g_assert_true(lf_portal_stone_travel(stone, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_travel_get_player_pixel(f->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
	lf_session_get_player_position(f->session, now);
	g_assert_cmpfloat(hypotf(now[0] - bound[0], now[2] - bound[2]), <, 1.0f);
	g_assert_false(lf_portal_stone_travel(stone, 7, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the holds: a journey, then a dungeon */
	g_assert_true(lf_journey_travel_to(f->journey, 104, 200, LF_JOURNEY_MODE_WALK, &error));
	g_assert_false(lf_portal_stone_travel(stone, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);
	enter_dungeon(f);
	g_assert_cmpint(lf_portal_stone_bind_here(stone, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* forgetting a place */
	g_assert_true(lf_portal_stone_unbind(stone, 1));
	g_assert_false(lf_portal_stone_unbind(stone, 1));
	g_assert_cmpuint(lf_portal_stone_get_count(stone), ==, 1);
}

/* --- carriages --- */

static guint fare_requests;

static void
on_fare_requested(
	LfCarriages *carriages,
	gpointer     user_data
){
	(void)carriages;
	(void)user_data;
	fare_requests++;
}

static void
test_carriages(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) fares = NULL;
	g_autoptr(LfHookEvent) click = NULL;
	g_autoptr(LfHookEvent) other = NULL;
	g_autoptr(LfRmbBlock) patched = NULL;
	g_autoptr(LfRmbBlock) source = NULL;
	LfCarriages *carriages;
	LfBlocksFile *blocks;
	LfWorldData *wd;
	const LfRmbFlatRecord *flats;
	const LfCarriageFare *fare;
	guint n_before;
	guint n_flats;
	guint index;
	gint x;
	gint y;

	(void)data;
	carriages = lf_carriages_get_for_session(f->session);
	g_assert_nonnull(carriages);
	g_assert_true(lf_carriages_is_gate_block("wallaa09.rmb"));
	g_assert_false(lf_carriages_is_gate_block("WALLAA03.RMB"));

	/* no gate block in the synthetic BLOCKS.BSA: nothing to patch */
	g_assert_cmpint(lf_carriages_install(carriages, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a gate block from a mod (a copy of a town block): patched */
	blocks = lf_world_get_blocks(lf_session_get_world(f->session));
	g_assert_true(lf_blocks_file_find_block(blocks, "GENRAA05.RMB", &index));
	source = lf_blocks_file_get_rmb(blocks, index, &error);
	g_assert_no_error(error);
	wd = lf_world_data_get_for_vfs(f->world.vfs);
	if (lf_blocks_file_get_world_data(blocks) == NULL)
		lf_blocks_file_set_world_data(blocks, wd);
	{
		g_autofree gchar *json = NULL;
		g_autoptr(LfRmbBlock) gate = NULL;

		json = lf_world_data_dump_rmb(source, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
		g_assert_no_error(error);
		gate = lf_world_data_parse_rmb(json, -1, LF_WORLD_DATA_FORMAT_JSON, "WALLAA08.RMB", &error);
		g_assert_no_error(error);
		lf_world_data_add_rmb_block(lf_blocks_file_get_world_data(blocks), gate, "test-mod", 5);
	}
	g_assert_true(lf_blocks_file_find_block(blocks, "WALLAA08.RMB", &index));
	g_clear_pointer(&source, lf_rmb_block_unref);
	source = lf_blocks_file_get_rmb(blocks, index, &error);
	(void)lf_rmb_block_get_misc_flats(source, &n_before);
	g_assert_cmpint(lf_carriages_install(carriages, &error), ==, 1);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_carriages_get_installed(carriages), ==, 1);
	patched = lf_blocks_file_get_rmb(blocks, index, &error);
	g_assert_no_error(error);
	flats = lf_rmb_block_get_misc_flats(patched, &n_flats);
	g_assert_cmpuint(n_flats, ==, n_before + 2);
	g_assert_cmpint(flats[n_flats - 2].faction_id, ==, LF_CARRIAGE_DRIVER_FACTION);
	/* installing again replaces, never doubles */
	g_assert_cmpint(lf_carriages_install(carriages, &error), ==, 1);
	g_clear_pointer(&patched, lf_rmb_block_unref);
	patched = lf_blocks_file_get_rmb(blocks, index, &error);
	(void)lf_rmb_block_get_misc_flats(patched, &n_flats);
	g_assert_cmpuint(n_flats, ==, n_before + 2);
	lf_carriages_uninstall(carriages);
	g_clear_pointer(&patched, lf_rmb_block_unref);
	patched = lf_blocks_file_get_rmb(blocks, index, &error);
	(void)lf_rmb_block_get_misc_flats(patched, &n_flats);
	g_assert_cmpuint(n_flats, ==, n_before);

	/* the driver's click is the fare menu; another person's is not */
	fare_requests = 0;
	g_signal_connect(carriages, "fare-requested", G_CALLBACK(on_fare_requested), NULL);
	click = lf_hook_event_new(LF_HOOK_NPC_CLICKED);
	lf_hook_event_set_int(click, "faction", LF_CARRIAGE_DRIVER_FACTION);
	lf_hook_event_set_string(click, "mode", "talk");
	g_assert_true(lf_hook_bus_emit(f->world.hooks, click));
	g_assert_cmpuint(fare_requests, ==, 1);
	other = lf_hook_event_new(LF_HOOK_NPC_CLICKED);
	lf_hook_event_set_int(other, "faction", 1);
	lf_hook_event_set_string(other, "mode", "talk");
	(void)lf_hook_bus_emit(f->world.hooks, other);
	g_assert_cmpuint(fare_requests, ==, 1);

	/* the fares from Castle Test: Sentinel Docks, the one city */
	fares = lf_carriages_list_fares(carriages, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(fares->len, ==, 1);
	fare = (const LfCarriageFare *)g_ptr_array_index(fares, 0);
	g_assert_cmpstr(fare->name, ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(fare->days, ==, 1);
	/* the inn night (5) and the fee for the day and one */
	g_assert_cmpint(fare->gold, ==, 5 + LF_CARRIAGE_DAILY_FEE * 2);

	/* short of gold: refused, nothing paid */
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), fare->gold - 1);
	g_assert_false(lf_carriages_ride(carriages, fare, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), ==, fare->gold - 1);

	/* the fast ride: paid, arrived */
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 100);
	g_assert_true(lf_carriages_ride(carriages, fare, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), ==, 100 - fare->gold);
	g_assert_true(lf_travel_get_player_pixel(f->session, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);

	/* back by carriage in real time: the journey sets out by carriage */
	g_clear_pointer(&fares, g_ptr_array_unref);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), 102, 200,
	                                          LF_ARRIVAL_ORIGIN, &error));
	fares = lf_carriages_list_fares(carriages, &error);
	g_assert_no_error(error);
	fare = (const LfCarriageFare *)g_ptr_array_index(fares, 0);
	g_assert_true(lf_carriages_ride(carriages, fare, TRUE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_journey_get_mode(f->journey), ==, LF_JOURNEY_MODE_CARRIAGE);
	g_assert_cmpstr(lf_journey_get_destination(f->journey, NULL, NULL), ==, LF_TS_TOWN_NAME);
	(void)run_journey(f, 4000);
	g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_ARRIVED);
}

/* --- the travel view's geometry and discovery on approach --- */

static gboolean
flat_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out_height,
	gpointer  user_data
){
	(void)x;
	(void)z;
	(void)user_data;
	*out_height = 10.0f;
	return TRUE;
}

static void
test_view(
	Fixture       *f,
	gconstpointer  data
){
	static const gfloat feet[3] = { 100.0f, 10.0f, 50.0f };
	g_autoptr(GPtrArray) places = NULL;
	gfloat eye[3];
	gfloat target[3];
	gfloat dir[3];
	gfloat hit[3];
	guint found;

	(void)data;
	/* facing east: the camera behind (west of) and over the player */
	lf_travel_view_camera(feet, 90.0f, eye, target);
	g_assert_cmpfloat_with_epsilon(eye[0], feet[0] - LF_TRAVEL_VIEW_BACK, 1e-3f);
	g_assert_cmpfloat_with_epsilon(eye[1], feet[1] + LF_TRAVEL_VIEW_HEIGHT, 1e-3f);
	g_assert_cmpfloat_with_epsilon(target[0], feet[0] + LF_TRAVEL_VIEW_AHEAD, 1e-3f);
	g_assert_cmpfloat_with_epsilon(target[2], feet[2], 1e-3f);
	/* the screen's centre picks the point looked at, ahead of the player */
	g_assert_true(lf_travel_view_pick_ray(eye, target, 60.0f, 800.0f, 600.0f, 400.0f, 300.0f, dir));
	g_assert_true(lf_travel_view_pick_ground(eye, dir, flat_ground, NULL, hit));
	g_assert_cmpfloat(fabsf(hit[0] - target[0]), <, 0.1f);
	g_assert_cmpfloat(fabsf(hit[2] - target[2]), <, 0.1f);
	/* lower on the screen is nearer the camera; the right side is south (+Z) */
	g_assert_true(lf_travel_view_pick_ray(eye, target, 60.0f, 800.0f, 600.0f, 400.0f, 500.0f, dir));
	g_assert_true(lf_travel_view_pick_ground(eye, dir, flat_ground, NULL, hit));
	g_assert_cmpfloat(hit[0], <, target[0]);
	g_assert_true(lf_travel_view_pick_ray(eye, target, 60.0f, 800.0f, 600.0f, 700.0f, 300.0f, dir));
	g_assert_true(lf_travel_view_pick_ground(eye, dir, flat_ground, NULL, hit));
	g_assert_cmpfloat(hit[2], >, target[2]);
	g_assert_false(lf_travel_view_pick_ray(eye, eye, 60.0f, 800.0f, 600.0f, 1.0f, 1.0f, dir));
	g_assert_false(lf_travel_view_pick_ray(eye, target, 60.0f, 0.0f, 600.0f, 1.0f, 1.0f, dir));

	/* the far places: (5, 5) lies past the grid but beyond the radius */
	places = lf_travel_view_far_places(f->session, LF_TRAVEL_VIEW_FAR_RADIUS);
	g_assert_nonnull(places);
	g_assert_cmpuint(places->len, ==, 0);
	g_clear_pointer(&places, g_ptr_array_unref);
	/* only what the travel map shows: undiscovered, then discovered */
	places = lf_travel_view_far_places(f->session, 300);
	g_assert_cmpuint(places->len, ==, 0);
	g_clear_pointer(&places, g_ptr_array_unref);
	lf_travel_discover(lf_session_get_travel(f->session), 5, 5);
	places = lf_travel_view_far_places(f->session, 300);
	g_assert_cmpuint(places->len, ==, 1);
	g_assert_cmpstr(((LfTravelViewPlace *)g_ptr_array_index(places, 0))->name, ==, "castle TEST");
	/* gaps G8: it stands on the far ground the horizon ring is built from */
	{
		LfTravelViewPlace *p = (LfTravelViewPlace *)g_ptr_array_index(places, 0);
		LfOverworld *ov = lf_world_get_overworld(lf_session_get_world(f->session));
		LfTerrainSampler *sampler = lf_overworld_get_sampler(ov);
		gdouble origin[3];
		gfloat ground;

		lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(ov), origin);
		ground = lf_world_look_far_ground(lf_terrain_sampler_get_woods(sampler),
		                                  lf_terrain_sampler_get_terrain_scale(sampler),
		                                  (gdouble)p->position[0] + origin[0],
		                                  (gdouble)p->position[2] + origin[2]) - (gfloat)origin[1];
		g_assert_cmpfloat_with_epsilon(p->position[1], ground, 1e-3f);
	}

	/* the click on the ground sets out to the spot */
	{
		g_autoptr(GError) error = NULL;
		gfloat spot[3];

		lf_session_get_player_position(f->session, spot);
		spot[0] += 1200.0f;
		g_assert_true(lf_travel_view_click(f->session, spot, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_TRAVELLING);
		(void)run_journey(f, 3000);
		/* the areas the walk streams in spawn their placed foes on worker
		 * threads, so whether one is in range as the walk passes depends
		 * on timing: an encounter stops the journey and, as a player
		 * would, the test resumes it (the same foe never stops it twice) */
		{
			guint k;

			for (k = 0; k < 8 && lf_journey_get_stop(f->journey) == LF_JOURNEY_STOP_ENCOUNTER; k++) {
				g_assert_true(lf_journey_resume(f->journey, &error));
				g_assert_no_error(error);
				(void)run_journey(f, 3000);
			}
		}
		g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_ARRIVED);
		lf_session_get_player_position(f->session, spot);
	}

	/* dungeons on approach: Castle Test is a keep */
	g_object_set(f->world.config, "travel-discovery-radius", 5000.0, NULL);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), LF_TS_DUNGEON_X,
	                                          LF_TS_DUNGEON_Y, LF_ARRIVAL_ORIGIN, NULL));
	found = lf_journey_discover_nearby(f->journey);
	g_assert_cmpuint(found, ==, 1);
	g_assert_cmpuint(lf_journey_get_discovered_count(f->journey), ==, 1);
	g_assert_cmpuint(lf_journey_discover_nearby(f->journey), ==, 0);

	/* G7: inside a dungeon (the quick start in Privateer's Hold) the
	 * search runs from where the location lies on the map */
	lf_journey_clear(f->journey);
	enter_dungeon(f);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	g_assert_cmpuint(lf_journey_discover_nearby(f->journey), ==, 1);
	g_assert_cmpuint(lf_journey_get_discovered_count(f->journey), ==, 1);
}

/* --- the save section --- */

static void
test_save(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) broken = NULL;
	LfPortalStone *stone;
	LfSaveGame *save;
	GVariantDict d;

	(void)data;
	stone = lf_portal_stone_get_for_session(f->session);
	g_assert_cmpint(lf_portal_stone_bind_here(stone, &error), ==, 0);
	g_object_set(f->world.config, "travel-discovery-radius", 5000.0, NULL);
	(void)lf_journey_discover_nearby(f->journey);
	g_assert_true(lf_journey_travel_to(f->journey, 104, 200, LF_JOURNEY_MODE_RIDE, &error));
	lf_session_step(f->session, DT);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_TRAVELLING);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_INPUT);
	state = lf_journey_save_state(f->journey);

	/* through a real save and load */
	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "journey", LF_SAVE_KIND_MANUAL, "journey", &error));
	g_assert_no_error(error);
	lf_journey_clear(f->journey);
	g_assert_cmpuint(lf_portal_stone_get_count(stone), ==, 0);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_IDLE);
	g_assert_true(lf_save_game_load(save, "journey", &error));
	g_assert_no_error(error);
	again = lf_journey_save_state(f->journey);
	g_assert_true(g_variant_equal(state, again));
	g_assert_cmpuint(lf_portal_stone_get_count(stone), ==, 1);
	g_assert_cmpuint(lf_journey_get_discovered_count(f->journey), ==, 1);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_STOPPED);
	g_assert_cmpstr(lf_journey_get_destination(f->journey, NULL, NULL), ==, NULL);
	g_assert_cmpuint(lf_road_route_get_length(lf_journey_get_route(f->journey)), ==, 4);
	/* a stopped journey goes on after the load */
	g_assert_true(lf_journey_resume(f->journey, &error));
	g_assert_no_error(error);
	lf_journey_cancel(f->journey, LF_JOURNEY_STOP_CANCELLED);

	/* a travelling journey comes back paused */
	{
		g_autoptr(GVariant) moving = NULL;

		g_variant_dict_init(&d, state);
		g_variant_dict_insert(&d, "state", "s", "travelling");
		moving = g_variant_ref_sink(g_variant_dict_end(&d));
		g_assert_true(lf_journey_restore_state(f->journey, moving, &error));
		g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_STOPPED);
		g_assert_cmpint(lf_journey_get_stop(f->journey), ==, LF_JOURNEY_STOP_LOADED);
	}

	/* broken states change nothing */
	g_variant_dict_init(&d, state);
	g_variant_dict_insert(&d, "mode", "s", "flying");
	broken = g_variant_ref_sink(g_variant_dict_end(&d));
	g_assert_false(lf_journey_restore_state(f->journey, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	{
		GVariantBuilder route;

		g_variant_builder_init(&route, G_VARIANT_TYPE("a(iiy)"));
		g_variant_builder_add(&route, "(iiy)", 1, 1, 0);
		g_variant_builder_add(&route, "(iiy)", 9, 9, 0);
		g_variant_dict_init(&d, state);
		g_variant_dict_insert_value(&d, "route", g_variant_builder_end(&route));
		broken = g_variant_ref_sink(g_variant_dict_end(&d));
	}
	g_assert_false(lf_journey_restore_state(f->journey, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	{
		GVariantBuilder binds;
		guint i;

		g_variant_builder_init(&binds, G_VARIANT_TYPE("a(siidd)"));
		for (i = 0; i < 6; i++)
			g_variant_builder_add(&binds, "(siidd)", "x", 1, 1, 0.0, 0.0);
		g_variant_dict_init(&d, state);
		g_variant_dict_insert_value(&d, "portal", g_variant_builder_end(&binds));
		broken = g_variant_ref_sink(g_variant_dict_end(&d));
	}
	g_assert_false(lf_journey_restore_state(f->journey, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_portal_stone_get_count(stone), ==, 1);

	/* a new game forgets everything */
	lf_hook_bus_emit_simple(f->world.hooks, LF_HOOK_NEW_GAME);
	g_assert_cmpint(lf_journey_get_state(f->journey), ==, LF_JOURNEY_STATE_IDLE);
	g_assert_cmpuint(lf_journey_get_discovered_count(f->journey), ==, 0);
	g_assert_cmpuint(lf_portal_stone_get_count(stone), ==, 0);
}

/* --- lf.roads and lf.travel in Lua --- */

static void
test_lua(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(lf.roads.ready() == true)\n"
		"assert(lf.roads.kind(100, 200) == 'road')\n"
		"assert(lf.roads.kind(5, 400) == 'none')\n"
		"assert(lf.roads.mask(100, 200) > 0)\n"
		"assert(lf.roads.nearest(100, 203, 5) == '100,200')\n"
		"assert(lf.roads.route(101, 200, 98, 200) ~= nil)\n"
		"assert(lf.roads.painted() == true)\n"
		"assert(string.match(lf.roads.stats(), '^%d+,%d+,%d+$'))\n"
		"assert(lf.travel.journey() == 'idle')\n"
		"assert(lf.travel.realtime(5000, 1) ~= true)\n"
		"assert(not pcall(lf.travel.realtime, 98, 200, 'flying'))\n"
		"assert(lf.travel.realtime_to('" LF_TS_TOWN_NAME "', 'ride') == true)\n"
		"assert(lf.travel.journey() == 'travelling')\n"
		"assert(lf.travel.mode() == 'ride')\n"
		"assert(lf.travel.destination() == '" LF_TS_TOWN_NAME "')\n"
		"assert(lf.travel.remaining() > 0)\n"
		"lf.travel.cancel()\n"
		"assert(lf.travel.stopped_by() == 'cancelled')\n"
		"assert(lf.travel.resume() == true)\n"
		"lf.travel.cancel()\n"
		"assert(lf.travel.portal_give() == true)\n"
		"assert(lf.travel.portal_bind() == 0)\n"
		"assert(lf.travel.portal_count() == 1)\n"
		"assert(lf.travel.portal_place(0) == '" LF_TS_DUNGEON_NAME "')\n"
		"assert(lf.travel.portal_go(4) ~= true)\n"
		"assert(lf.travel.carriages() == 0)\n"
		"assert(string.find(lf.travel.fares(), '" LF_TS_TOWN_NAME "') == 1)\n"
		"assert(lf.travel.nights() == '0,0')\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "journey.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

/* gaps G8: the impostors' sizes by type and their pictures (opaque
 * silhouettes, transparent around them; no picture for an unknown kind) */
static void
test_impostors(void)
{
	gfloat w;
	gfloat h;
	guint k;

	g_assert_cmpuint(lf_travel_view_impostor_size(LF_LOCATION_TYPE_TOWN_CITY, &w, &h), ==, 0);
	g_assert_cmpfloat(w, ==, 220.0f);
	g_assert_cmpfloat(h, ==, 110.0f);
	g_assert_cmpuint(lf_travel_view_impostor_size(LF_LOCATION_TYPE_TOWN_VILLAGE, &w, NULL), ==, 1);
	g_assert_cmpfloat(w, ==, 80.0f);
	g_assert_cmpuint(lf_travel_view_impostor_size(LF_LOCATION_TYPE_DUNGEON_RUIN, &w, NULL), ==, 2);
	for (k = 0; k < LF_TRAVEL_VIEW_IMPOSTOR_KINDS; k++) {
		g_autoptr(GrlImage) image = lf_travel_view_impostor_image(k);
		const guint8 *px;
		gsize size;
		guint opaque;
		gsize i;

		g_assert_nonnull(image);
		g_assert_cmpint(grl_image_get_width(image), ==, 64);
		g_assert_cmpint(grl_image_get_height(image), ==, 32);
		size = 0;
		px = grl_image_get_pixels(image, &size);
		g_assert_cmpuint(size, ==, 64 * 32 * 4);
		g_assert_cmpuint(px[3], ==, 0);                     /* the top-left corner is sky */
		g_assert_cmpuint(px[(31 * 64 + 32) * 4 + 3], ==, 255);   /* the bottom middle is built */
		opaque = 0;
		for (i = 0; i < size / 4; i++)
			opaque += px[i * 4 + 3] == 255;
		g_assert_cmpuint(opaque, >, 200);
	}
	g_assert_null(lf_travel_view_impostor_image(LF_TRAVEL_VIEW_IMPOSTOR_KINDS));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/journey/laws", test_laws);
	g_test_add("/journey/accelerated", Fixture, NULL, fixture_setup, test_journey, fixture_teardown);
	g_test_add("/journey/collide", Fixture, NULL, fixture_setup, test_journey_collide, fixture_teardown);
	g_test_add("/journey/stops", Fixture, NULL, fixture_setup, test_stops, fixture_teardown);
	g_test_add("/journey/night", Fixture, NULL, fixture_setup, test_night, fixture_teardown);
	g_test_add("/journey/autopilot", Fixture, NULL, fixture_setup, test_autopilot, fixture_teardown);
	g_test_add("/journey/steeds", Fixture, NULL, fixture_setup, test_steeds, fixture_teardown);
	g_test_add("/journey/portal-stone", Fixture, NULL, fixture_setup, test_portal, fixture_teardown);
	g_test_add("/journey/carriages", Fixture, NULL, fixture_setup, test_carriages, fixture_teardown);
	g_test_add("/journey/view", Fixture, NULL, fixture_setup, test_view, fixture_teardown);
	g_test_add("/journey/save", Fixture, NULL, fixture_setup, test_save, fixture_teardown);
	g_test_add("/journey/lua", Fixture, NULL, fixture_setup, test_lua, fixture_teardown);
	g_test_add_func("/journey/impostors", test_impostors);
	return g_test_run();
}
