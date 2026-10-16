/*
 * test-encounters.c - random encounters (M8 lane travel, U8.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  The table choice of RandomEncounters.ChooseRandomEnemy,
 * IntermittentEnemySpawn's timing and rolls, the enemy window, spawns
 * on the synthetic world of lf-test-session (with the synthetic M3
 * monsters), the minute catch-up, rest interruption and the travel
 * ambush roll.  The session seed is fixed (debug.seed).
 */

#include <librefall.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define LIBREFALL_INSIDE
#include "travel/lf-travel-time.h"
#include "travel/lf-encounters.h"
#undef LIBREFALL_INSIDE

#include <math.h>
#include <string.h>

static LfEncounterContext
context_in(
	LfSpace  space,
	gint     climate,
	gboolean in_location,
	gboolean is_day
){
	LfEncounterContext c;

	memset(&c, 0, sizeof(c));
	c.space = space;
	c.dungeon_type = -1;
	c.building_type = -1;
	c.world_climate = climate;
	c.in_location_rect = in_location;
	c.is_day = is_day;
	return c;
}

static void
test_tables(void)
{
	LfEncounterContext c;

	/* outside: location by night, wilderness by day, wilderness by night */
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_DESERT, TRUE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 20);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_DESERT2, FALSE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 21);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_MOUNTAIN, FALSE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 25);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_RAINFOREST, FALSE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 27);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_SUBTROPICAL, TRUE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 29);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_SWAMP, FALSE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 33);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_MOUNTAIN_WOODS, FALSE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 34);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_WOODLANDS, TRUE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 32);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_HAUNTED_WOODLANDS, FALSE, FALSE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 37);

	/* a town by day and the ocean are quiet */
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_WOODLANDS, TRUE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, -1);
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_OCEAN, FALSE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, -1);

	/* dungeons by type, water 19 */
	c = context_in(LF_SPACE_DUNGEON, LF_CLIMATE_WOODLANDS, FALSE, TRUE);
	c.dungeon_type = LF_DUNGEON_TYPE_VAMPIRE_HAUNT;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 8);
	c.dungeon_type = LF_DUNGEON_TYPE_NO_DUNGEON;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, -1);
	c.under_water = TRUE;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, LF_ENCOUNTERS_TABLE_UNDERWATER);

	/* buildings */
	c = context_in(LF_SPACE_INTERIOR, LF_CLIMATE_WOODLANDS, FALSE, TRUE);
	c.building_type = LF_BUILDING_TYPE_GUILD_HALL;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 40);
	c.building_type = LF_BUILDING_TYPE_TEMPLE;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 41);
	c.building_type = LF_BUILDING_TYPE_PALACE;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 42);
	c.building_type = LF_BUILDING_TYPE_HOUSE1;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 42);
	c.building_type = LF_BUILDING_TYPE_HOUSE2;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 43);
	c.building_type = LF_BUILDING_TYPE_HOUSE3;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 44);
	c.building_type = LF_BUILDING_TYPE_TAVERN;
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, 39);

	c = context_in(LF_SPACE_NONE, LF_CLIMATE_WOODLANDS, FALSE, TRUE);
	g_assert_cmpint(lf_encounters_choose_table(&c), ==, -1);
}

/* spawn minutes and the roll odds */
static void
test_rolls(void)
{
	g_autoptr(LfRandom) random = NULL;
	LfEncounterContext c;
	guint spawns;
	guint tries;
	guint32 minute;
	guint i;

	g_assert_true(lf_encounters_is_spawn_minute(0));
	g_assert_true(lf_encounters_is_spawn_minute(11));
	g_assert_false(lf_encounters_is_spawn_minute(12));
	g_assert_false(lf_encounters_is_spawn_minute(143));
	g_assert_true(lf_encounters_is_spawn_minute(144));

	random = lf_random_new(42);

	/* not a spawn minute: never */
	c = context_in(LF_SPACE_EXTERIOR, LF_CLIMATE_WOODLANDS, FALSE, TRUE);
	for (i = 0; i < 2000; i++)
		g_assert_false(lf_encounters_roll_spawn(&c, 12 + (i % 132), FALSE, FALSE, random));

	/* the wilderness by day: 1 in 36 (minute 720 + k, k < 12, is a spawn minute) */
	spawns = 0;
	tries = 36000;
	for (i = 0; i < tries; i++) {
		minute = 5 * 144 + (i % 12);
		if (lf_encounters_roll_spawn(&c, minute, FALSE, FALSE, random))
			spawns++;
	}
	g_assert_cmpfloat(fabs((gdouble)spawns / tries - 1.0 / 36.0), <, 0.004);

	/* the wilderness at night: 1 in 24 */
	spawns = 0;
	for (i = 0; i < tries; i++) {
		minute = 9 * 144 + (i % 12);   /* 21:36 */
		if (lf_encounters_roll_spawn(&c, minute, FALSE, FALSE, random))
			spawns++;
	}
	g_assert_cmpfloat(fabs((gdouble)spawns / tries - 1.0 / 24.0), <, 0.005);

	/* a location area: never by day, 1 in 24 at night */
	c.in_location_rect = TRUE;
	for (i = 0; i < 2000; i++)
		g_assert_false(lf_encounters_roll_spawn(&c, 5 * 144 + (i % 12), FALSE, FALSE, random));
	spawns = 0;
	for (i = 0; i < tries; i++)
		if (lf_encounters_roll_spawn(&c, i % 12, FALSE, FALSE, random))
			spawns++;
	g_assert_cmpuint(spawns, >, 0);

	/* dungeons: only a resting player under alert */
	c = context_in(LF_SPACE_DUNGEON, LF_CLIMATE_WOODLANDS, FALSE, TRUE);
	for (i = 0; i < 2000; i++) {
		g_assert_false(lf_encounters_roll_spawn(&c, i % 12, FALSE, TRUE, random));
		g_assert_false(lf_encounters_roll_spawn(&c, i % 12, TRUE, FALSE, random));
	}
	spawns = 0;
	for (i = 0; i < tries; i++)
		if (lf_encounters_roll_spawn(&c, i % 12, TRUE, TRUE, random))
			spawns++;
	g_assert_cmpfloat(fabs((gdouble)spawns / tries - 1.0 / 36.0), <, 0.004);

	/* buildings never */
	c = context_in(LF_SPACE_INTERIOR, LF_CLIMATE_WOODLANDS, FALSE, FALSE);
	for (i = 0; i < 2000; i++)
		g_assert_false(lf_encounters_roll_spawn(&c, i % 12, TRUE, TRUE, random));
}

/* the travel ambush */
static void
test_travel_interruption(void)
{
	LfTravelPlan plan;
	LfTravelOptions o;
	guint hits;
	guint i;

	/* a twelve-day camping walk over woodlands (no maps: woodlands everywhere) */
	lf_travel_options_init(&o);
	o.sleep_inn = FALSE;
	lf_travel_plan_compute(NULL, 0, 0, 140, 0, &o, &plan);
	g_assert_cmpint(plan.days, ==, 12);

	hits = 0;
	for (i = 0; i < 400; i++) {
		g_autoptr(LfRandom) random = lf_random_new(1000 + i);
		gint minutes;

		minutes = -1;
		if (!lf_encounters_roll_travel_interruption(&plan, NULL, random, &minutes))
			continue;
		hits++;
		g_assert_cmpint(minutes, >, 0);
		g_assert_cmpint(minutes, <, plan.minutes);
	}
	/* 1 - 0.9^12 = 72 % of the trips */
	g_assert_cmpfloat(fabs(hits / 400.0 - (1.0 - pow(0.9, 12))), <, 0.08);

	/* inns halve the chance: fewer ambushes */
	{
		guint inn_hits;

		o.sleep_inn = TRUE;
		lf_travel_plan_compute(NULL, 0, 0, 140, 0, &o, &plan);
		inn_hits = 0;
		for (i = 0; i < 400; i++) {
			g_autoptr(LfRandom) random = lf_random_new(1000 + i);

			if (lf_encounters_roll_travel_interruption(&plan, NULL, random, NULL))
				inn_hits++;
		}
		g_assert_cmpuint(inn_hits, <, hits);
	}

	/* a trip that goes nowhere is never interrupted */
	lf_travel_plan_compute(NULL, 7, 7, 7, 7, &o, &plan);
	{
		g_autoptr(LfRandom) random = lf_random_new(1);

		g_assert_false(lf_encounters_roll_travel_interruption(&plan, NULL, random, NULL));
	}
}

/* ------------------------------------------------------------------ */
/* in a session                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LfEncounters *encounters;  /* borrowed */
	guint         spawned;
	gint          table;
} Wild;

static void
on_spawned(
	LfEncounters *encounters,
	LfEnemy      *enemy,
	gint          table,
	gpointer      user_data
){
	Wild *t;

	(void)encounters;
	g_assert_true(LF_IS_ENEMY(enemy));
	t = (Wild *)user_data;
	t->spawned++;
	t->table = table;
}

static void
wild_open(
	Wild     *t,
	gboolean  in_dungeon
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	g_object_set(t->world.config, "start-in-dungeon", in_dungeon, "start-tutorial", FALSE,
	             "debug-seed", 4242, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	t->encounters = lf_encounters_get_for_session(t->session);
	g_assert_true(lf_encounters_get_for_session(t->session) == t->encounters);
	g_signal_connect(t->encounters, "spawned", G_CALLBACK(on_spawned), t);
}

static void
wild_close(Wild *t)
{
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static void
step(Wild *t)
{
	lf_session_step(t->session, 1.0 / 60.0);
}

/* a forced spawn: the place's table, out of reach, managed by the session */
static void
test_session_spawn(void)
{
	g_autoptr(GError) error = NULL;
	LfEncounterContext context;
	LfEnemy *enemy;
	Wild t;
	gfloat feet[3];
	gfloat at[3];
	gfloat d;
	guint before;

	memset(&t, 0, sizeof(t));
	wild_open(&t, FALSE);
	g_assert_true(lf_encounters_get_context(t.session, &context));
	g_assert_cmpint(context.space, ==, LF_SPACE_EXTERIOR);

	before = lf_entity_manager_get_count(lf_session_get_entities(t.session));
	enemy = lf_encounters_spawn(t.encounters, t.session, 33, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	g_assert_cmpuint(t.spawned, ==, 1);
	g_assert_cmpint(t.table, ==, 33);
	g_assert_cmpuint(lf_encounters_get_spawn_count(t.encounters), ==, 1);
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(t.session)), ==,
	                 before + 1);

	lf_session_get_player_position(t.session, feet);
	lf_entity_get_position(LF_ENTITY(enemy), at);
	d = hypotf(at[0] - feet[0], at[2] - feet[2]);
	g_assert_cmpfloat(d, >=, LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE - 0.01f);
	g_assert_cmpfloat(d, <=, 2.0f * LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE + 0.01f);

	/* a bad table */
	g_assert_null(lf_encounters_spawn(t.encounters, t.session, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	wild_close(&t);
}

/* the minute catch-up, prevention and the switch */
static void
test_session_update(void)
{
	Wild t;
	LfWorldTime *clock;

	memset(&t, 0, sizeof(t));
	wild_open(&t, FALSE);
	clock = lf_session_get_world_time(t.session);
	lf_encounters_set_enabled(t.encounters, FALSE);
	g_assert_false(lf_encounters_get_enabled(t.encounters));

	/* disabled: a week passes quietly */
	step(&t);
	lf_world_time_raise_time(clock, 7.0 * 86400.0);
	step(&t);
	g_assert_cmpuint(t.spawned, ==, 0);

	/* prevented: the jump is skipped once */
	lf_encounters_set_enabled(t.encounters, TRUE);
	lf_world_time_raise_time(clock, 7.0 * 86400.0);
	lf_encounters_prevent_spawns(t.encounters, t.session);
	step(&t);
	g_assert_cmpuint(t.spawned, ==, 0);

	/* enabled: a week of minutes outside (night included) finds the player */
	lf_world_time_raise_time(clock, 7.0 * 86400.0);
	step(&t);
	g_assert_cmpuint(t.spawned, ==, 1);
	g_assert_cmpuint(lf_encounters_get_spawn_count(t.encounters), ==, 1);
	wild_close(&t);
}

/* a spawn while resting ends the rest the next hour */
static void
test_session_rest(void)
{
	g_autoptr(GError) error = NULL;
	Wild t;
	LfRest *rest;
	guint guard;

	memset(&t, 0, sizeof(t));
	wild_open(&t, FALSE);
	lf_encounters_set_enabled(t.encounters, FALSE);
	rest = lf_session_get_rest(t.session);
	g_assert_true(lf_rest_start(rest, t.session, LF_REST_MODE_FOR_HOURS, 8, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_encounters_spawn(t.encounters, t.session, 33, &error));
	g_assert_no_error(error);

	guard = (guint)(2.0 * LF_REST_HOUR_SECONDS * 60.0) + 10;
	while (lf_rest_is_resting(rest) && guard-- > 0)
		step(&t);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(lf_rest_get_hours_passed(rest), <=, 1);
	wild_close(&t);
}

/* dungeons only spawn on a resting player who is already noticed */
static void
test_session_dungeon(void)
{
	Wild t;
	LfEncounterContext context;

	memset(&t, 0, sizeof(t));
	wild_open(&t, TRUE);
	g_assert_true(lf_encounters_get_context(t.session, &context));
	g_assert_cmpint(context.space, ==, LF_SPACE_DUNGEON);
	g_assert_cmpint(lf_encounters_choose_table(&context), ==, context.dungeon_type);

	/* awake and alone: a week passes without a wandering monster */
	step(&t);
	lf_world_time_raise_time(lf_session_get_world_time(t.session), 7.0 * 86400.0);
	step(&t);
	g_assert_cmpuint(t.spawned, ==, 0);
	wild_close(&t);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/encounters/tables", test_tables);
	g_test_add_func("/encounters/rolls", test_rolls);
	g_test_add_func("/encounters/travel-interruption", test_travel_interruption);
	g_test_add_func("/encounters/session/spawn", test_session_spawn);
	g_test_add_func("/encounters/session/update", test_session_update);
	g_test_add_func("/encounters/session/rest", test_session_rest);
	g_test_add_func("/encounters/session/dungeon", test_session_dungeon);
	return g_test_run();
}
