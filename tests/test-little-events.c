/*
 * test-little-events.c - a weather roll, a week in one city, the option off
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the decision takes a city, hamlet or village, a gap
 * of at least 9 plus the drawn hours, and a die of 1 or 2, and names the
 * weather's event. The option off does not apply or poll. A 0.25 s tick
 * does not start one. The week needs level 5, one settlement, and lasts
 * 7 days; a second city is refused while it runs.
 */

#include <librefall.h>

#include "fixtures/lf-test-session.h"

static void
start_game(
	LfSession *session,
	LfConfig  *config
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
}

static LfSession *
open_session(
	LfTsWorld *world,
	gboolean   events
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "quests-little-events", events, "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
test_decide(void)
{
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG,
	                                        14, 5, 1), ==, "lostlane");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_HAMLET, LF_WEATHER_TYPE_SNOW,
	                                        9, 0, 2), ==, "quietdrift");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_VILLAGE, LF_WEATHER_TYPE_RAIN,
	                                        12, 3, 1), ==, "undereaves");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_THUNDER,
	                                        14, 5, 2), ==, "undereaves");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_CLOUDY,
	                                        10, 1, 1), ==, "greymarket");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_OVERCAST,
	                                        10, 1, 1), ==, "greymarket");
	g_assert_cmpstr(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_SUNNY,
	                                        9, 0, 2), ==, "opensquare");
	g_assert_null(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG, 8, 0, 1));
	g_assert_null(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG, 13, 5, 1));
	g_assert_null(lf_little_events_decide(LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG, 14, 5, 3));
	g_assert_null(lf_little_events_decide(255, LF_WEATHER_TYPE_SUNNY, 14, 0, 1));
}

static void
test_off_and_tick(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfLittleEvents *events;
	LfQuestMachine *machine;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	start_game(session, world.config);
	events = lf_little_events_get_for_session(session);
	machine = lf_session_get_quest_machine(session);
	g_assert_nonnull(events);
	g_assert_false(lf_little_events_poll(events));
	g_assert_false(lf_little_events_apply(events, LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG,
	                                      14, 5, 1, &error));
	g_assert_no_error(error);
	g_assert_false(lf_little_events_begin_plague(events, 10, LF_LOCATION_TYPE_TOWN_CITY,
	                                             "Sentinel", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "lostlane"), ==, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "weekinthecity"), ==, 0);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_apply_and_week(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfLittleEvents *events;
	LfQuestMachine *machine;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	events = lf_little_events_get_for_session(session);
	machine = lf_session_get_quest_machine(session);
	g_assert_nonnull(events);
	g_assert_false(lf_little_events_poll(events));
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "lostlane"), ==, 0);
	g_assert_true(lf_little_events_apply(events, LF_LOCATION_TYPE_TOWN_CITY, LF_WEATHER_TYPE_FOG,
	                                     14, 5, 1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "lostlane"), !=, 0);

	g_assert_false(lf_little_events_begin_plague(events, 4, LF_LOCATION_TYPE_TOWN_CITY,
	                                             "Sentinel", &error));
	g_assert_false(lf_little_events_begin_plague(events, 5, 255, "Sentinel", &error));
	g_assert_false(lf_little_events_begin_plague(events, 5, LF_LOCATION_TYPE_TOWN_CITY, "", &error));
	g_assert_no_error(error);
	g_assert_true(lf_little_events_begin_plague(events, LF_LITTLE_EVENTS_PLAGUE_LEVEL,
	                                            LF_LOCATION_TYPE_TOWN_CITY, "Sentinel", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_little_events_plague_city(events), ==, "Sentinel");
	g_assert_cmpint(lf_little_events_plague_days(events), ==, LF_LITTLE_EVENTS_PLAGUE_DAYS);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "weekinthecity"), !=, 0);
	g_assert_false(lf_little_events_begin_plague(events, 8, LF_LOCATION_TYPE_TOWN_HAMLET,
	                                             "Wayrest", &error));
	g_assert_nonnull(error);
	g_assert_cmpstr(lf_little_events_plague_city(events), ==, "Sentinel");
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/little-events/decide", test_decide);
	g_test_add_func("/little-events/off", test_off_and_tick);
	g_test_add_func("/little-events/week", test_apply_and_week);
	return g_test_run();
}
