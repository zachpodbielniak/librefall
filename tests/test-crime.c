/*
 * test-crime.c - the law: crimes, legal reputation, guards, arrests, the court, lock picking, pickpocketing, theft, vagrancy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Hermetic: the session fixture's town "Sentinel
 * Docks" (region 0, a city) and its dungeon "Castle Test"; every number
 * the tests rely on is data/tables/crimes.yaml's (FALL.EXE values as
 * Daggerfall Unity carries them).
 *
 *   /crime/formulas            chances, lock texts, penalties, losses
 *   /crime/commit              hook order and fields, the loss once per
 *                              pursuit, the worse crime, unseen crimes,
 *                              loan defaults, reputation limits
 *   /crime/pursuit             leaving the town ends the pursuit
 *   /crime/arrest              the arrest hook and the court signal
 *   /crime/guards              a guard next to the player arrests or
 *                              fights on; hurting and killing guards
 *   /crime/court/sentence      the pleas' rules
 *   /crime/court/apply         fines, prison, banishment, execution
 *   /crime/court/window        the court window plays a trial
 *   /crime/pickpocket          the steal click on people
 *   /crime/theft               house furniture
 *   /crime/vagrancy            camping in town, the warning
 *   /crime/doors               building locks and lock picking (needs
 *                              the building directory's locks)
 *   /crime/save                the save section and broken states
 *   /crime/script              lf.crime.* headless
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-interact.h"

/* the fixture town's region */
#define TOWN_REGION (0)

/* a recorded hook event */
typedef struct {
	LfHookPoint  point;
	gchar       *crime;
	gchar       *kind;
	gint         region;
	gboolean     witnessed;
	gint         legal;
	gint         delta;
	gchar       *punishment;
	gint         fine;
	gint         days;
} Seen;

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	GPtrArray   *seen;       /* Seen */
	guint        hook_ids[5];
	guint        courts;     /* LfCrimeSystem::court emissions */
	LfCrime      court_crime;
} Fixture;

static void
seen_free(gpointer data)
{
	Seen *seen;

	seen = (Seen *)data;
	g_free(seen->crime);
	g_free(seen->kind);
	g_free(seen->punishment);
	g_free(seen);
}

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	Seen *seen;

	f = (Fixture *)user_data;
	seen = g_new0(Seen, 1);
	seen->point = lf_hook_event_get_point(event);
	seen->crime = g_strdup(lf_hook_event_get_string(event, "crime"));
	seen->kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	seen->region = (gint)lf_hook_event_get_int(event, "region", -2);
	seen->witnessed = lf_hook_event_get_boolean(event, "witnessed", FALSE);
	seen->legal = (gint)lf_hook_event_get_int(event, "legal-reputation", 0);
	seen->delta = (gint)lf_hook_event_get_int(event, "delta", 0);
	seen->punishment = g_strdup(lf_hook_event_get_string(event, "punishment"));
	seen->fine = (gint)lf_hook_event_get_int(event, "fine", -1);
	seen->days = (gint)lf_hook_event_get_int(event, "days", -1);
	g_ptr_array_add(f->seen, seen);
	return FALSE;
}

static void
on_court(
	LfCrimeSystem *crime,
	LfCrime        charge,
	gpointer       user_data
){
	Fixture *f;

	(void)crime;
	f = (Fixture *)user_data;
	f->courts++;
	f->court_crime = charge;
}

static LfCrimeSystem *
law(Fixture *f)
{
	return lf_session_get_crime(f->session);
}

static LfEntity *
player(Fixture *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/* the n-th recorded event of @point, NULL when fewer */
static Seen *
nth_seen(
	Fixture     *f,
	LfHookPoint  point,
	guint        n
){
	guint i;

	for (i = 0; i < f->seen->len; i++) {
		Seen *seen;

		seen = (Seen *)g_ptr_array_index(f->seen, i);
		if (seen->point != point)
			continue;
		if (n == 0)
			return seen;
		n--;
	}
	return NULL;
}

/* how many events of @point were recorded */
static guint
count_seen(
	Fixture     *f,
	LfHookPoint  point
){
	guint i;
	guint n;

	n = 0;
	for (i = 0; i < f->seen->len; i++)
		if (((Seen *)g_ptr_array_index(f->seen, i))->point == point)
			n++;
	return n;
}

/* teleports to the fixture's town, outside, in its area */
static void
go_to_town(Fixture *f)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	lf_crime_system_attach(law(f), f->session);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	static const LfHookPoint points[] = {
		LF_HOOK_CRIME_COMMITTED, LF_HOOK_REPUTATION_CHANGED, LF_HOOK_ARRESTED, LF_HOOK_SENTENCED,
		LF_HOOK_ENTER_BUILDING
	};
	guint i;

	(void)data;
	lf_ts_world_setup(&f->world);
	/* every town block with building interiors (the same ARENA2) */
	g_free(lf_tl_make_spaces_world(f->world.root));
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	/* a fixed seed: the lockpicking, witness and court rolls repeat run
	 * after run, so a failure reproduces instead of flaking (debug.seed 0
	 * would derive a new seed from the clock every time) */
	g_object_set(f->world.config, "debug-seed", 4242, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	f->seen = g_ptr_array_new_with_free_func(seen_free);
	for (i = 0; i < G_N_ELEMENTS(points); i++)
		f->hook_ids[i] = lf_hook_bus_connect(f->world.hooks, points[i], on_hook, f, NULL,
		                                     LF_HOOK_PRIORITY_LATE);
	g_signal_connect(law(f), "court", G_CALLBACK(on_court), f);
	f->courts = 0;
	/* plenty of gold, average everything */
	lf_entity_set_gold(player(f), 100000);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	guint i;

	(void)data;
	for (i = 0; i < G_N_ELEMENTS(f->hook_ids); i++)
		lf_hook_bus_disconnect(f->world.hooks, f->hook_ids[i]);
	g_clear_object(&f->session);
	g_clear_pointer(&f->seen, g_ptr_array_unref);
	lf_ts_world_teardown(&f->world);
}

/* ------------------------------------------------------------------ */
/* formulas                                                            */

static void
test_formulas(void)
{
	/* the classic losses */
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_NONE), ==, 0);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING), ==, 10);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_TRESPASSING), ==, 5);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_MURDER), ==, 20);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_VAGRANCY), ==, 1);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_HIGH_TREASON), ==, 75);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_PICKPOCKETING), ==, 2);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_THEFT), ==, 8);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_TREASON), ==, 36);
	g_assert_cmpint(lf_crime_get_reputation_loss(LF_CRIME_LOAN_DEFAULT), ==, 10);
	g_assert_cmpint(lf_crime_get_reputation_loss((LfCrime)99), ==, 0);

	/* names and terms */
	g_assert_cmpstr(lf_crime_get_name(LF_CRIME_BREAKING_AND_ENTERING), ==, "Breaking and Entering");
	g_assert_cmpstr(lf_crime_get_name(LF_CRIME_NONE), ==, "None");
	g_assert_cmpstr(lf_crime_get_legal_term(0), ==, "an ordinary citizen");
	g_assert_cmpstr(lf_crime_get_legal_term(81), ==, "revered");
	g_assert_cmpstr(lf_crime_get_legal_term(-21), ==, "a criminal");
	g_assert_cmpstr(lf_crime_get_legal_term(-5), ==, "undependable");

	/* lock picking: clamped to 5 .. 95 */
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(5, 60), ==, 35);
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(10, 20), ==, 5);
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(0, 100), ==, 95);
	g_assert_cmpint(lf_crime_interior_lockpick_chance(10, 4, 30), ==, 60);
	g_assert_cmpint(lf_crime_interior_lockpick_chance(1, 19, 0), ==, 5);
	g_assert_cmpint(lf_crime_building_lock_value(17), ==, 8);
	g_assert_cmpint(lf_crime_building_lock_value(-3), ==, 0);

	/* LookAtInteriorLock's tiers */
	g_assert_cmpint(lf_crime_lock_tier(95, LF_ACTION_DOOR_MAGIC_LOCK), ==, 0);
	g_assert_cmpint(lf_crime_lock_tier(10, 1), ==, 1);
	g_assert_cmpint(lf_crime_lock_tier(30, 1), ==, 2);
	g_assert_cmpint(lf_crime_lock_tier(44, 1), ==, 3);
	g_assert_cmpint(lf_crime_lock_tier(45, 1), ==, 4);
	g_assert_cmpint(lf_crime_lock_tier(94, 1), ==, 13);
	g_assert_cmpint(lf_crime_lock_tier(95, 1), ==, 13);
	g_assert_nonnull(lf_crime_lock_description(0));
	g_assert_cmpstr(lf_crime_lock_description(99), ==, lf_crime_lock_description(1));

	/* pickpocketing, shoplifting, the court */
	g_assert_cmpint(lf_crime_pickpocket_chance(0), ==, 5);
	g_assert_cmpint(lf_crime_pickpocket_chance(50), ==, 50);
	g_assert_cmpint(lf_crime_shoplifting_chance(80, 10, 4), ==, 34);
	g_assert_cmpint(lf_crime_shoplifting_chance(0, 10, 4), ==, 95);
	g_assert_cmpint(lf_crime_court_chance(10, 40, 60), ==, 60);
	g_assert_cmpint(lf_crime_court_chance(-100, 40, 60), ==, 5);

	/* penalties: units of 40 gold / 3 days, FALL.EXE's ranges */
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_NONE, 0), ==, 0);
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_THEFT, 0), ==, 200 / 40);
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_MURDER, 0), ==, 10000 / 40);
	/* a good reputation adds to the base (classic) */
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_VAGRANCY, 50), ==, (3 * 50 + 100) / 40);
	/* a bad one too, clamped to the maximum */
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_ASSAULT, -100), ==, 1500 / 40);
	/* murder within its range */
	g_assert_cmpint(lf_crime_get_penalty(LF_CRIME_MURDER, -100), ==, (10000 + 10 * 100) / 40);
}

/* ------------------------------------------------------------------ */
/* commit                                                              */

static void
test_commit(
	Fixture       *f,
	gconstpointer  data
){
	Seen *seen;

	(void)data;
	go_to_town(f);
	g_assert_true(lf_crime_is_player_in_town(f->session, TRUE, TRUE));
	g_assert_cmpint(lf_crime_get_player_region(f->session), ==, TOWN_REGION);

	/* --- nothing pursued yet --- */
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_cmpint(lf_crime_system_get_region(law(f)), ==, -1);

	/* --- an unseen crime is only announced --- */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_THEFT, FALSE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	seen = nth_seen(f, LF_HOOK_CRIME_COMMITTED, 0);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->crime, ==, "theft");
	g_assert_false(seen->witnessed);
	g_assert_cmpint(seen->legal, ==, 0);
	g_assert_cmpuint(count_seen(f, LF_HOOK_REPUTATION_CHANGED), ==, 0);

	/* --- a witnessed one: hook, then the reputation, then the pursuit --- */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	seen = nth_seen(f, LF_HOOK_CRIME_COMMITTED, 1);
	g_assert_cmpstr(seen->crime, ==, "pickpocketing");
	g_assert_true(seen->witnessed);
	g_assert_cmpint(seen->region, ==, TOWN_REGION);
	g_assert_cmpint(seen->legal, ==, -2);
	seen = nth_seen(f, LF_HOOK_REPUTATION_CHANGED, 0);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->kind, ==, "legal");
	g_assert_cmpint(seen->region, ==, TOWN_REGION);
	g_assert_cmpint(seen->delta, ==, -2);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -2);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_PICKPOCKETING);
	g_assert_cmpint(lf_crime_system_get_region(law(f)), ==, TOWN_REGION);

	/* --- the same crime again costs nothing more --- */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -2);
	g_assert_cmpuint(count_seen(f, LF_HOOK_REPUTATION_CHANGED), ==, 1);

	/* --- a worse crime takes the difference and is pursued --- */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_MURDER, TRUE);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -20);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_MURDER);

	/* --- a lesser one leaves the murder pursued --- */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_VAGRANCY, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_MURDER);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -20);

	/* --- a loan default costs the reputation, nobody pursues --- */
	lf_crime_system_clear_crime(law(f));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	lf_crime_system_commit(law(f), f->session, LF_CRIME_LOAN_DEFAULT, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -30);

	/* --- none is nothing --- */
	g_ptr_array_set_size(f->seen, 0);
	lf_crime_system_commit(law(f), f->session, LF_CRIME_NONE, TRUE);
	g_assert_cmpuint(f->seen->len, ==, 0);

	/* --- limits --- */
	g_assert_cmpint(lf_crime_system_change_legal_reputation(law(f), TOWN_REGION, -500, "test"), ==,
	                LF_REPUTATION_MIN);
	g_assert_cmpint(lf_crime_system_change_legal_reputation(law(f), TOWN_REGION, 900, NULL), ==,
	                LF_REPUTATION_MAX);
	g_assert_cmpint(lf_crime_system_change_legal_reputation(law(f), LF_REGION_COUNT, 5, NULL), ==, 0);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), -1), ==, 0);
	g_assert_false(lf_crime_system_is_banished(law(f), 3));
	lf_crime_system_set_banished(law(f), 3, TRUE);
	g_assert_true(lf_crime_system_is_banished(law(f), 3));
	lf_crime_system_set_banished(law(f), 99, TRUE);
	g_assert_false(lf_crime_system_is_banished(law(f), 99));

	/* --- a new game forgets everything --- */
	lf_crime_system_reset(law(f));
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, 0);
	g_assert_false(lf_crime_system_is_banished(law(f), 3));
}

/* ------------------------------------------------------------------ */
/* pursuit                                                             */

static void
test_pursuit(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;

	(void)data;
	go_to_town(f);
	lf_crime_system_commit(law(f), f->session, LF_CRIME_ASSAULT, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_ASSAULT);

	/* staying in town keeps it */
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_ASSAULT);

	/* another map pixel ends it (fast travel, walking away) */
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_false(lf_crime_is_player_in_town(f->session, FALSE, FALSE));
	/* the reputation stays lost */
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -8);
}

/* ------------------------------------------------------------------ */
/* arrest                                                              */

static void
test_arrest(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	Seen *seen;

	(void)data;
	go_to_town(f);

	/* nothing to answer for */
	g_assert_false(lf_crime_system_arrest(law(f), f->session, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->courts, ==, 0);

	/* a thief: arrested, then the court */
	lf_crime_system_commit(law(f), f->session, LF_CRIME_THEFT, TRUE);
	lf_entity_set_health(player(f), 0 + 1);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_arrested(law(f)));
	seen = nth_seen(f, LF_HOOK_ARRESTED, 0);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->crime, ==, "theft");
	g_assert_cmpint(seen->region, ==, TOWN_REGION);
	g_assert_cmpuint(f->courts, ==, 1);
	g_assert_cmpint(f->court_crime, ==, LF_CRIME_THEFT);
	g_assert_cmpint(lf_entity_get_health(player(f)), >=, 1);

	/* arrested inside a building: out first */
	lf_crime_system_clear_crime(law(f));
	{
		g_autoptr(LfLocation) town = NULL;
		LfWorld *world;
		guint r;
		guint l;

		world = lf_session_get_world(f->session);
		g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME,
		                                         &r, &l, &error));
		town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
		g_assert_no_error(error);
		g_assert_true(lf_world_enter_building(world, town, 0, 0, 1, -1, &error));
		g_assert_no_error(error);
		g_assert_true(lf_crime_is_player_in_town(f->session, TRUE, FALSE));
		g_assert_false(lf_crime_is_player_in_town(f->session, TRUE, TRUE));
		lf_crime_system_commit(law(f), f->session, LF_CRIME_TRESPASSING, TRUE);
		g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	}
}

/* ------------------------------------------------------------------ */
/* guards                                                              */

/* a city watch enemy @distance metres east of the player, NULL without enemy data */
static LfEntity *
spawn_guard(
	Fixture *f,
	gfloat   distance
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_session_get_player_position(f->session, feet);
	feet[0] += distance;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session),
	                                      LF_CRIME_CITY_WATCH_MOBILE, feet, &error);
	if (enemy == NULL) {
		g_test_message("no city watch: %s", error->message);
		return NULL;
	}
	g_assert_cmpint(lf_entity_get_team(LF_ENTITY(enemy)), ==, LF_MOBILE_TEAM_CITY_WATCH);
	return LF_ENTITY(enemy);
}

static void
test_guards(
	Fixture       *f,
	gconstpointer  data
){
	LfEntity *guard;
	guint i;

	(void)data;
	go_to_town(f);
	guard = spawn_guard(f, 10.0f);
	g_assert_nonnull(guard);

	/* a guard far away does nothing; no crime, nothing either */
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_false(lf_crime_system_is_arrested(law(f)));

	/* a good name: the guard next to the player takes them */
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION, 50, "test");
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	{
		gfloat feet[3];

		lf_session_get_player_position(f->session, feet);
		feet[0] += 1.0f;
		lf_entity_set_position(guard, feet);
	}
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_true(lf_crime_system_is_arrested(law(f)));
	g_assert_cmpuint(f->courts, ==, 1);

	/* a criminal's name: the guards fight on, once decided */
	lf_crime_system_clear_crime(law(f));
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION, -100, "test");
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	for (i = 0; i < 10; i++)
		lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	g_assert_cmpuint(f->courts, ==, 1);

	/* hurting a guard is assault, killing one murder */
	lf_crime_system_clear_crime(law(f));
	lf_entity_damage(guard, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_ASSAULT);
	lf_entity_die(guard, player(f));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_MURDER);
}

/* counts LfCrimeSystem::surrender-asked (a presenter listens) */
static void
on_surrender_asked(
	LfCrimeSystem *crime,
	LfCrime        charge,
	gpointer       user_data
){
	(void)crime;
	(void)charge;
	(*(guint *)user_data)++;
}

/* the guard @distance metres east of the player */
static void
guard_at(
	Fixture  *f,
	LfEntity *guard,
	gfloat    distance
){
	gfloat feet[3];

	lf_session_get_player_position(f->session, feet);
	feet[0] += distance;
	lf_entity_set_position(guard, feet);
}

/*
 * M7 parity (DFU EnemyAttack's surrender dialogue): with a presenter
 * the first reach asks once, yes is the court; after a no the guards
 * fight, and a fatal guard hit is the forced surrender rule (taken:
 * 1 health, the arrest on the next update; a criminal's name: the hit
 * kills).  The windows show the question as a yes / no box.
 */
static void
test_surrender(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *guard;
	gulong handler;
	guint asked;
	guint i;

	(void)data;
	go_to_town(f);
	guard = spawn_guard(f, 10.0f);
	g_assert_nonnull(guard);
	asked = 0;
	handler = g_signal_connect(law(f), "surrender-asked", G_CALLBACK(on_surrender_asked), &asked);

	/* --- nobody asks without a pursuit --- */
	g_assert_false(lf_crime_system_answer_surrender(law(f), f->session, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the first reach asks, once; yes is the court --- */
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION, 50, "test");
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	guard_at(f, guard, 1.0f);
	for (i = 0; i < 5; i++)
		lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_cmpuint(asked, ==, 1);
	g_assert_true(lf_crime_system_is_surrender_asked(law(f)));
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	g_assert_true(lf_crime_system_answer_surrender(law(f), f->session, TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_arrested(law(f)));
	g_assert_cmpuint(f->courts, ==, 1);

	/* --- no: the guards fight; a survivable hit is a hit --- */
	lf_crime_system_clear_crime(law(f));
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	g_assert_false(lf_crime_system_is_surrender_asked(law(f)));
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_cmpuint(asked, ==, 2);
	g_assert_false(lf_crime_system_answer_surrender(law(f), f->session, FALSE, &error));
	g_assert_no_error(error);
	for (i = 0; i < 5; i++)
		lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	lf_entity_set_health(player(f), lf_entity_get_max_health(player(f)));
	lf_entity_damage(player(f), 2, LF_DAMAGE_SOURCE_MELEE, guard);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, lf_entity_get_max_health(player(f)) - 2);

	/* the asked flag is saved */
	state = lf_crime_system_save_state(law(f));
	lf_crime_system_reset(law(f));
	g_assert_true(lf_crime_system_restore_state(law(f), state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_surrender_asked(law(f)));

	/* --- a fatal hit, a good name: 1 health, then the court --- */
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION,
		50 - lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), "test");
	lf_entity_damage(player(f), 1000, LF_DAMAGE_SOURCE_MELEE, guard);
	g_assert_false(lf_entity_is_dead(player(f)));
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, 1);
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_true(lf_crime_system_is_arrested(law(f)));
	g_assert_cmpuint(f->courts, ==, 2);
	g_assert_cmpuint(asked, ==, 2);

	/* --- the windows ask with a yes / no box; Yes is the court --- */
	g_signal_handler_disconnect(law(f), handler);
	lf_crime_system_clear_crime(law(f));
	lf_entity_set_health(player(f), lf_entity_get_max_health(player(f)));
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_crime_system_commit(law(f), f->session, LF_CRIME_PICKPOCKETING, TRUE);
	guard_at(f, guard, 1.0f);
	lf_crime_system_update(law(f), f->session, 0.1);
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 1);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	g_assert_true(lf_crime_system_is_arrested(law(f)));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_cmpuint(f->courts, ==, 3);
	g_clear_object(&ui);
}

/* people: hurting and killing */
static void
test_people(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNpc) walker = NULL;
	g_autoptr(LfNpc) watch = NULL;

	(void)data;
	go_to_town(f);
	walker = lf_npc_new(LF_NPC_KIND_MOBILE, 9001);
	watch = lf_npc_new(LF_NPC_KIND_GUARD, 9002);

	lf_crime_system_person_attacked(law(f), f->session, walker, FALSE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_ASSAULT);
	lf_crime_system_clear_crime(law(f));
	lf_crime_system_person_attacked(law(f), f->session, watch, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_ASSAULT);
	lf_crime_system_person_attacked(law(f), f->session, walker, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_MURDER);
}

/* ------------------------------------------------------------------ */
/* court                                                               */

/* a fresh theft pursued in town with @legal reputation */
static void
charge_with(
	Fixture *f,
	LfCrime  crime,
	gint     legal
){
	lf_crime_system_clear_crime(law(f));
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION,
		legal - lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), "test");
	lf_crime_system_commit(law(f), f->session, crime, TRUE);
	/* the court judges with the reputation the test asked for */
	lf_crime_system_change_legal_reputation(law(f), TOWN_REGION,
		legal - lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), "test");
}

static void
test_court_sentence(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSentence sentence;
	gboolean banished;
	gboolean freed;
	gboolean found;
	guint i;

	(void)data;
	go_to_town(f);

	/* --- no crime: nothing to judge --- */
	g_assert_false(lf_court_sentence(f->session, LF_COURT_PLEA_GUILTY, &sentence, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- guilty with a clean name: fine and prison, halved --- */
	for (i = 0; i < 20; i++) {
		gint fine_units;

		charge_with(f, LF_CRIME_THEFT, 0);
		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_GUILTY, &sentence, &error));
		g_assert_no_error(error);
		g_assert_cmpint(sentence.crime, ==, LF_CRIME_THEFT);
		g_assert_cmpint(sentence.region, ==, TOWN_REGION);
		g_assert_cmpint(sentence.rescued_by, ==, LF_GUILD_KIND_NONE);
		g_assert_cmpint(sentence.punishment, !=, LF_PUNISHMENT_BANISHMENT);
		/* 5 units: each 40 gold or 3 days, then halved */
		g_assert_cmpint(sentence.fine % 20, ==, 0);
		fine_units = sentence.fine / 20;
		g_assert_cmpint(fine_units, <=, 5);
		g_assert_cmpint(sentence.days, ==, (3 * (5 - fine_units)) >> 1);
		if (sentence.days > 0)
			g_assert_cmpint(sentence.punishment, ==, LF_PUNISHMENT_PRISON);
		else
			g_assert_cmpint(sentence.punishment, ==, LF_PUNISHMENT_FINE);
	}

	/* --- a hated name: banishment comes (75% + 50% chances) --- */
	banished = FALSE;
	for (i = 0; i < 20 && !banished; i++) {
		charge_with(f, LF_CRIME_THEFT, -100);
		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_GUILTY, &sentence, &error));
		g_assert_no_error(error);
		if (sentence.punishment == LF_PUNISHMENT_BANISHMENT) {
			banished = TRUE;
			g_assert_cmpint(sentence.fine, ==, 0);
			g_assert_cmpint(sentence.days, ==, 0);
		}
	}
	g_assert_true(banished);

	/* --- a debate with a silver tongue and a good name goes free (95%) --- */
	lf_entity_set_skill(player(f), LF_SKILL_ETIQUETTE, 100);
	lf_entity_set_permanent_attribute(player(f), LF_ATTRIBUTE_PERSONALITY, 100);
	freed = FALSE;
	for (i = 0; i < 10 && !freed; i++) {
		charge_with(f, LF_CRIME_PICKPOCKETING, 50);
		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_NOT_GUILTY_DEBATE, &sentence,
		                                &error));
		g_assert_no_error(error);
		if (sentence.punishment == LF_PUNISHMENT_NONE) {
			freed = TRUE;
			g_assert_cmpint(sentence.fine, ==, 0);
			g_assert_cmpint(sentence.days, ==, 0);
		}
	}
	g_assert_true(freed);

	/* --- a bribe that works costs gold --- */
	lf_entity_set_skill(player(f), LF_SKILL_MERCANTILE, 100);
	freed = FALSE;
	for (i = 0; i < 10 && !freed; i++) {
		charge_with(f, LF_CRIME_PICKPOCKETING, 50);
		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_NOT_GUILTY_BRIBE, &sentence,
		                                &error));
		g_assert_no_error(error);
		if (sentence.punishment == LF_PUNISHMENT_NONE) {
			freed = TRUE;
			g_assert_cmpint(sentence.fine, >=, 40);
		}
	}
	g_assert_true(freed);

	/* --- no gold for the bribe, a bad name, no skill: found guilty (95%) --- */
	lf_entity_set_gold(player(f), 0);
	lf_entity_set_skill(player(f), LF_SKILL_MERCANTILE, 0);
	lf_entity_set_permanent_attribute(player(f), LF_ATTRIBUTE_PERSONALITY, 1);
	found = FALSE;
	for (i = 0; i < 10 && !found; i++) {
		charge_with(f, LF_CRIME_PICKPOCKETING, -5);
		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_NOT_GUILTY_BRIBE, &sentence,
		                                &error));
		g_assert_no_error(error);
		if (sentence.punishment != LF_PUNISHMENT_NONE) {
			found = TRUE;
			/* without gold the fine became prison */
			if (sentence.punishment != LF_PUNISHMENT_BANISHMENT)
				g_assert_cmpint(sentence.days, >, 0);
		}
	}
	g_assert_true(found);

	/* --- a plea that does not exist --- */
	g_assert_false(lf_court_sentence(f->session, (LfCourtPlea)42, &sentence, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_court_apply(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSentence sentence;
	LfWorldTime *clock;
	guint64 before;
	Seen *seen;

	(void)data;
	go_to_town(f);
	clock = lf_session_get_world_time(f->session);

	/* --- not a sentence --- */
	memset(&sentence, 0, sizeof(sentence));
	g_assert_false(lf_court_apply(f->session, &sentence, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- a fine: paid, four hours pass, the reputation partly returns --- */
	charge_with(f, LF_CRIME_THEFT, 0);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
	lf_entity_set_health(player(f), 1);
	lf_entity_set_gold(player(f), 500);
	memset(&sentence, 0, sizeof(sentence));
	sentence.crime = LF_CRIME_THEFT;
	sentence.region = TOWN_REGION;
	sentence.punishment = LF_PUNISHMENT_FINE;
	sentence.fine = 120;
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 380);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, ==, 4 * 3600);
	/* theft: 8 lost at arrest time, half less one back */
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, 0 + 8 / 2 - 1);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, lf_entity_get_max_health(player(f)));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_false(lf_crime_system_is_arrested(law(f)));
	seen = nth_seen(f, LF_HOOK_SENTENCED, 0);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->crime, ==, "theft");
	g_assert_cmpstr(seen->punishment, ==, "fine");
	g_assert_cmpint(seen->fine, ==, 120);
	g_assert_cmpint(seen->days, ==, 0);
	g_assert_cmpint(seen->region, ==, TOWN_REGION);

	/* --- prison: the days pass; a fine without the gold is more days --- */
	charge_with(f, LF_CRIME_ASSAULT, 0);
	lf_entity_set_gold(player(f), 40);
	sentence.crime = LF_CRIME_ASSAULT;
	sentence.punishment = LF_PUNISHMENT_PRISON;
	sentence.fine = 120;
	sentence.days = 6;
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 0);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, ==, (6 + 2) * 86400 + 4 * 3600);
	seen = nth_seen(f, LF_HOOK_SENTENCED, 1);
	g_assert_cmpint(seen->fine, ==, 40);
	g_assert_cmpint(seen->days, ==, 8);

	/* --- banishment --- */
	charge_with(f, LF_CRIME_MURDER, -60);
	sentence.crime = LF_CRIME_MURDER;
	sentence.punishment = LF_PUNISHMENT_BANISHMENT;
	sentence.fine = 0;
	sentence.days = 0;
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_banished(law(f), TOWN_REGION));
	/* no reputation back for the banished */
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -60);

	/* --- execution --- */
	charge_with(f, LF_CRIME_HIGH_TREASON, -100);
	sentence.crime = LF_CRIME_HIGH_TREASON;
	sentence.punishment = LF_PUNISHMENT_EXECUTION;
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_true(lf_entity_is_dead(player(f)));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
}

/* the court window: a guilty plea served through the window's steps */
static void
test_court_window(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfUiFrame *left;
	LfUiFrame *box;
	guint i;

	(void)data;
	go_to_town(f);
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, "CourtWindowImage"));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, "CourtWindowMessageText"));

	/* --- without a crime: a note, a click closes --- */
	g_assert_true(lf_ui_court_window_open(ui, LF_CRIME_NONE, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	box = lf_ui_manager_get_frame(ui, "CourtWindowMessage");
	g_assert_nonnull(box);
	g_assert_true(lf_ui_frame_run_script(box, LF_UI_SCRIPT_ON_CLICK, NULL));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));

	/* --- an arrest opens the court (the windows follow ::court) --- */
	charge_with(f, LF_CRIME_THEFT, 0);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_nonnull(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(ui, "CourtWindowMessageText"))), "Theft"));

	/* guilty; the verdict; prison counts down (or a fine ends it) */
	left = lf_ui_manager_get_frame(ui, "CourtWindowLeft");
	g_assert_true(lf_ui_frame_is_shown(left));
	g_assert_true(lf_ui_frame_run_script(left, LF_UI_SCRIPT_ON_CLICK, NULL));
	g_assert_false(lf_ui_frame_is_shown(left));
	g_assert_true(lf_ui_frame_run_script(box, LF_UI_SCRIPT_ON_CLICK, NULL));
	for (i = 0; i < 100 && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT); i++)
		lf_ui_manager_update(ui, 0.5);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_nonnull(nth_seen(f, LF_HOOK_SENTENCED, 0));

	/* --- closing before the plea pleads guilty --- */
	charge_with(f, LF_CRIME_VAGRANCY, 0);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_nonnull(nth_seen(f, LF_HOOK_SENTENCED, 1));

	/* --- not guilty, then the debate --- */
	charge_with(f, LF_CRIME_PICKPOCKETING, 0);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));
	g_assert_true(lf_ui_frame_run_script(lf_ui_manager_get_frame(ui, "CourtWindowRight"),
	                                     LF_UI_SCRIPT_ON_CLICK, NULL));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(left)), ==, "Debate");
	g_assert_true(lf_ui_frame_run_script(left, LF_UI_SCRIPT_ON_CLICK, NULL));
	g_assert_true(lf_ui_frame_run_script(box, LF_UI_SCRIPT_ON_CLICK, NULL));
	for (i = 0; i < 100 && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT); i++)
		lf_ui_frame_run_script(box, LF_UI_SCRIPT_ON_CLICK, NULL);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
}

/* ------------------------------------------------------------------ */
/* pickpocketing                                                       */

/* a person of @kind @distance metres east of the player */
static LfNpc *
person_near(
	Fixture   *f,
	LfNpcKind  kind,
	guint64    load_id,
	gfloat     distance
){
	LfNpc *npc;
	gfloat feet[3];

	npc = lf_npc_new(kind, load_id);
	lf_session_get_player_position(f->session, feet);
	feet[0] += distance;
	lf_npc_set_position(npc, feet);
	lf_npc_manager_add(lf_session_get_npcs(f->session), npc);
	return npc;
}

static void
on_activated(
	LfNpcManager  *npcs,
	LfNpc         *npc,
	LfNpcService   service,
	gpointer       user_data
){
	(void)npcs;
	(void)npc;
	(void)service;
	(*(guint *)user_data)++;
}

static void
test_pickpocket(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	LfNpc *npc;
	guint activated;
	gint gold;
	guint i;
	gboolean caught;

	(void)data;
	go_to_town(f);
	npcs = lf_session_get_npcs(f->session);
	activated = 0;
	g_signal_connect(npcs, "npc-activated", G_CALLBACK(on_activated), &activated);

	/* --- a master pickpocket: 95%; one try per person --- */
	lf_entity_set_skill(player(f), LF_SKILL_PICKPOCKET, 100);
	gold = lf_entity_get_gold(player(f));
	npc = person_near(f, LF_NPC_KIND_MOBILE, 7001, 1.0f);
	g_assert_true(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_STEAL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), >=, gold);
	g_assert_cmpint(lf_entity_get_gold(player(f)), <=, gold + 6);
	g_assert_false(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_STEAL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_unref(npc);

	/* --- too far --- */
	npc = person_near(f, LF_NPC_KIND_MOBILE, 7002, 10.0f);
	g_assert_false(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_STEAL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_unref(npc);

	/* --- a clumsy one is caught (95%) --- */
	lf_entity_set_skill(player(f), LF_SKILL_PICKPOCKET, 0);
	caught = FALSE;
	for (i = 0; i < 10 && !caught; i++) {
		npc = person_near(f, LF_NPC_KIND_MOBILE, 7100 + i, 1.0f);
		g_assert_true(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_STEAL,
		                                   &error));
		g_assert_no_error(error);
		caught = lf_crime_system_get_crime(law(f)) == LF_CRIME_PICKPOCKETING;
		g_object_unref(npc);
	}
	g_assert_true(caught);

	/* --- a static person answers a steal click as a talk --- */
	npc = person_near(f, LF_NPC_KIND_STATIC, 7200, 1.0f);
	g_assert_true(lf_npc_manager_click(npcs, f->session, npc, LF_ACTIVATION_MODE_STEAL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(activated, ==, 1);
	g_object_unref(npc);
}

/* ------------------------------------------------------------------ */
/* theft                                                               */

static void
test_theft(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) chest = NULL;
	LfItemTemplateTable *templates;
	LfLootSystem *loot;
	gfloat feet[3];
	guint i;
	gboolean caught;

	(void)data;
	go_to_town(f);
	templates = lf_session_get_item_templates(f->session);
	g_assert_nonnull(templates);
	loot = lf_session_get_loot(f->session);
	lf_session_get_player_position(f->session, feet);

	/* --- a corpse or a pile is not private property --- */
	{
		g_autoptr(LfContainer) pile = NULL;
		g_autoptr(LfItem) item = NULL;

		pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 8100, feet);
		item = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_container_get_items(pile), item);
		lf_loot_system_add(loot, pile);
		lf_entity_set_skill(player(f), LF_SKILL_PICKPOCKET, 0);
		g_assert_true(lf_loot_system_take(loot, pile, item));
		g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	}

	/* --- house furniture: a clumsy thief is seen (95%) --- */
	chest = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, 8101, feet);
	for (i = 0; i < 10; i++) {
		g_autoptr(LfItem) item = NULL;

		item = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_container_get_items(chest), item);
	}
	lf_loot_system_add(loot, chest);
	caught = FALSE;
	for (i = 0; i < 10 && !caught; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(lf_container_get_items(chest), 0);
		g_assert_nonnull(item);
		g_assert_true(lf_loot_system_take(loot, chest, item));
		caught = lf_crime_system_get_crime(law(f)) == LF_CRIME_THEFT;
	}
	g_assert_true(caught);

	/* --- the direct roll: a master thief at a poor shop is rarely seen --- */
	lf_crime_system_clear_crime(law(f));
	lf_entity_set_skill(player(f), LF_SKILL_PICKPOCKET, 100);
	caught = FALSE;
	for (i = 0; i < 3; i++)
		caught = lf_crime_system_attempt_theft(law(f), f->session, 1, 1) || caught;
	if (caught)
		g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_THEFT);
}

/* ------------------------------------------------------------------ */
/* vagrancy                                                            */

static void
test_vagrancy(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRest *rest;

	(void)data;
	rest = lf_session_get_rest(f->session);

	/* --- in the dungeon: no law against sleeping --- */
	g_assert_true(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 1, &error));
	g_assert_no_error(error);
	lf_rest_cancel(rest);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);

	go_to_town(f);

	/* --- loitering is fine --- */
	g_assert_true(lf_rest_start(rest, f->session, LF_REST_MODE_LOITER, 1, &error));
	g_assert_no_error(error);
	lf_rest_cancel(rest);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);

	/* --- the warning first, then camping anyway is vagrancy --- */
	g_object_set(f->world.config, "ui-illegal-rest-warning", TRUE, NULL);
	g_assert_false(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
	g_assert_true(lf_rest_start(rest, f->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_no_error(error);
	lf_rest_cancel(rest);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_VAGRANCY);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), TOWN_REGION), ==, -1);

	/* --- without the warning: refused and a crime --- */
	lf_crime_system_clear_crime(law(f));
	g_object_set(f->world.config, "ui-illegal-rest-warning", FALSE, NULL);
	g_assert_false(lf_rest_start(rest, f->session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_VAGRANCY);
	g_assert_false(lf_rest_is_resting(rest));
}

/* ------------------------------------------------------------------ */
/* doors                                                               */

static gboolean
deny_lock(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static gboolean
allow_lock(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_vote(event, LF_HOOK_DECISION_ALLOW);
	return FALSE;
}

/* a static door of the town's tavern (record 1) in the pixel scene */
static LfSceneObject *
tavern_door(Fixture *f)
{
	g_autoptr(LfSceneObject) door = NULL;
	LfOverworld *overworld;
	LfScene *scene;
	LfBuildingKey key;
	LfTransform transform;
	gfloat min[3] = { -0.1f, -1.0f, -0.5f };
	gfloat max[3] = { 0.1f, 1.0f, 0.5f };

	overworld = lf_world_get_overworld(lf_session_get_world(f->session));
	scene = lf_overworld_get_pixel_scene(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_nonnull(scene);
	/* the pixel scene outlives a visit inside: reuse the door added before */
	if (lf_scene_find_object(scene, 99001) != NULL)
		return lf_scene_find_object(scene, 99001);
	lf_transform_identity(&transform);
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 99001, &transform);
	lf_scene_object_set_local_bounds(door, min, max);
	key.block_x = 0;
	key.block_y = 0;
	key.record = 1;
	key.door_index = 0;
	lf_scene_object_set_building(door, &key);
	lf_scene_add_object(scene, door);
	return door;
}

static void
test_doors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivation *activation;
	LfActivationResult result;
	LfSceneObject *door;
	guint deny_id;
	guint allow_id;
	gint key;
	guint i;

	(void)data;
	go_to_town(f);
	activation = lf_session_get_activation(f->session);
	door = tavern_door(f);
	key = lf_building_directory_make_key(0, 0, 1);

	/* --- an open building: in, with the enter-building hook --- */
	allow_id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_BUILDING_LOCKED, allow_lock, NULL, NULL, 0);
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
	g_assert_nonnull(nth_seen(f, LF_HOOK_ENTER_BUILDING, 0));
	lf_hook_bus_disconnect(f->world.hooks, allow_id);
	g_assert_true(lf_world_exit_interior(lf_session_get_world(f->session), &error));
	g_assert_no_error(error);

	/* --- locked: the directory's building-locked decision denies --- */
	deny_id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_BUILDING_LOCKED, deny_lock, NULL, NULL, 0);
	g_assert_true(lf_building_directory_is_door_locked(lf_session_get_buildings(f->session), f->world.hooks,
	                                                   key, lf_session_get_world_time(f->session)));
	door = tavern_door(f);

	/* grab: the lock is described, the door stays shut */
	lf_activation_set_mode(activation, LF_ACTIVATION_MODE_GRAB);
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_LOCKED);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);

	/* steal with no skill: fails, then no second try at the same level */
	lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
	lf_entity_set_skill(player(f), LF_SKILL_LOCKPICKING, 0);
	/* DFU clamps every lockpicking chance to 5 .. 95, so a try with no
	 * skill still opens the door one time in twenty (this used to make
	 * the test fail about once in twenty runs); a success records
	 * nothing, so walk back out and try again until a try fails */
	for (i = 0; i < 100; i++) {
		g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
		g_assert_no_error(error);
		if (result.outcome == LF_ACTIVATION_OUTCOME_DOOR_LOCKED)
			break;
		g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
		g_assert_true(lf_world_exit_interior(lf_session_get_world(f->session), &error));
		g_assert_no_error(error);
		door = tavern_door(f);
	}
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_LOCKED);
	/* the failed level is remembered: the next try is refused unrolled */
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_LOCKED);

	/* a rising skill: one try per level (the chance is the skill minus
	 * five times the tavern's lock, quality / 2), picked and in; from 60
	 * up the 41 tries all fail one time in millions */
	for (i = 0; i <= 40 && result.outcome != LF_ACTIVATION_OUTCOME_ENTERED_BUILDING; i++) {
		lf_entity_set_skill(player(f), LF_SKILL_LOCKPICKING, 60 + (gint)i);
		g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_INTERIOR);
	lf_hook_bus_disconnect(f->world.hooks, deny_id);
}

/* interior action doors: steal mode picks the lock */
static void
test_action_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	LfActivation *activation;
	LfActionSystem *actions;
	LfActivationResult result;
	LfSceneObject *door;
	LfScene *scene;
	guint i;

	(void)data;
	/* the new game starts in the fixture's dungeon */
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	lf_crime_system_attach(law(f), f->session);
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	g_assert_nonnull(scene);
	/* the interaction fixture's doors in the dungeon's scene */
	lf_ti_fill_scene(scene);
	door = lf_ti_object(scene, LF_TI_LOCKED_DOOR);
	g_assert_nonnull(door);
	actions = lf_session_get_action_system(f->session);
	activation = lf_session_get_activation(f->session);
	g_assert_false(lf_action_system_is_open(actions, door));

	/* magically held: never */
	lf_action_system_set_door_lock(actions, door, LF_ACTION_DOOR_MAGIC_LOCK);
	lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
	lf_entity_set_skill(player(f), LF_SKILL_LOCKPICKING, 100);
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_LOCKED);
	g_assert_cmpint(lf_action_system_get_door_lock(actions, door), ==, LF_ACTION_DOOR_MAGIC_LOCK);

	/* an easy lock for a master (95%) */
	lf_action_system_set_door_lock(actions, door, 1);
	for (i = 0; i < 5 && lf_action_system_get_door_lock(actions, door) != 0; i++) {
		lf_entity_set_skill(player(f), LF_SKILL_LOCKPICKING, 95 + (gint)i);
		g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(lf_action_system_get_door_lock(actions, door), ==, 0);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_DOOR_TOGGLED);
	/* no crime for doors inside */
	g_assert_cmpint(lf_crime_system_get_crime(law(f)), ==, LF_CRIME_NONE);
}

/* ------------------------------------------------------------------ */
/* saves                                                               */

static void
test_save(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfCrimeSystem) other = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;

	(void)data;
	go_to_town(f);
	lf_crime_system_commit(law(f), f->session, LF_CRIME_MURDER, TRUE);
	lf_crime_system_change_legal_reputation(law(f), 7, 33, NULL);
	lf_crime_system_set_banished(law(f), 12, TRUE);
	g_assert_true(lf_crime_system_arrest(law(f), f->session, &error));

	state = lf_crime_system_save_state(law(f));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	other = lf_crime_system_new(f->world.config, f->world.hooks);
	g_assert_true(lf_crime_system_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_crime_system_get_crime(other), ==, LF_CRIME_MURDER);
	g_assert_cmpint(lf_crime_system_get_region(other), ==, TOWN_REGION);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(other, TOWN_REGION), ==, -20);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(other, 7), ==, 33);
	g_assert_true(lf_crime_system_is_banished(other, 12));
	g_assert_false(lf_crime_system_is_banished(other, 11));
	g_assert_true(lf_crime_system_is_arrested(other));

	/* broken states reset and fail */
	broken = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_crime_system_restore_state(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_crime_system_get_crime(other), ==, LF_CRIME_NONE);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(other, 7), ==, 0);

	g_clear_pointer(&broken, g_variant_unref);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_CRIME_SYSTEM_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "crime", g_variant_new_int32(77));
	broken = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_crime_system_restore_state(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	g_clear_pointer(&broken, g_variant_unref);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(99));
	broken = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_crime_system_restore_state(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the session's save section round trip */
	g_assert_true(lf_save_game_save(lf_session_get_save_game(f->session), "crime",
	                                LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_crime_system_reset(law(f));
	g_assert_true(lf_save_game_load(lf_session_get_save_game(f->session), "crime", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law(f), 7), ==, 33);
	g_assert_true(lf_crime_system_is_banished(law(f), 12));
}

/* ------------------------------------------------------------------ */
/* script                                                              */

static const gchar crime_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('crime: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.crime.current() == 'none', 'current')\n"
	"  check(lf.crime.reputation_loss('murder') == 20, 'loss')\n"
	"  check(lf.crime.legal_reputation(0) == 0, 'legal')\n"
	"  check(lf.crime.change_legal_reputation(-5, 0) == -5, 'change')\n"
	"  check(lf.crime.banished(4) == false, 'banished')\n"
	"  lf.crime.set_banished(true, 4)\n"
	"  check(lf.crime.banished(4) == true, 'set banished')\n"
	"  check(lf.crime.arrest() == false, 'arrest without crime')\n"
	"  lf.crime.commit('theft')\n"
	"  check(lf.crime.current() == 'theft', 'commit')\n"
	"  check(lf.crime.arrest() == true, 'arrest')\n"
	"  check(lf.crime.arrested() == true, 'arrested')\n"
	"  local p = lf.crime.court('guilty')\n"
	"  check(p ~= nil, 'court')\n"
	"  check(lf.crime.current() == 'none', 'served')\n"
	"  lf.crime.commit('vagrancy', false)\n"
	"  check(lf.crime.current() == 'none', 'unseen')\n"
	"  check(lf.crime.in_town() == false, 'in town')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "20",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "crime.lua", NULL);
	g_assert_true(g_file_set_contents(script, crime_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/crime/formulas", test_formulas);
	g_test_add("/crime/commit", Fixture, NULL, fixture_setup, test_commit, fixture_teardown);
	g_test_add("/crime/pursuit", Fixture, NULL, fixture_setup, test_pursuit, fixture_teardown);
	g_test_add("/crime/arrest", Fixture, NULL, fixture_setup, test_arrest, fixture_teardown);
	g_test_add("/crime/guards", Fixture, NULL, fixture_setup, test_guards, fixture_teardown);
	g_test_add("/crime/people", Fixture, NULL, fixture_setup, test_people, fixture_teardown);
	g_test_add("/crime/surrender", Fixture, NULL, fixture_setup, test_surrender, fixture_teardown);
	g_test_add("/crime/court/sentence", Fixture, NULL, fixture_setup, test_court_sentence,
	           fixture_teardown);
	g_test_add("/crime/court/apply", Fixture, NULL, fixture_setup, test_court_apply, fixture_teardown);
	g_test_add("/crime/court/window", Fixture, NULL, fixture_setup, test_court_window,
	           fixture_teardown);
	g_test_add("/crime/pickpocket", Fixture, NULL, fixture_setup, test_pickpocket, fixture_teardown);
	g_test_add("/crime/theft", Fixture, NULL, fixture_setup, test_theft, fixture_teardown);
	g_test_add("/crime/vagrancy", Fixture, NULL, fixture_setup, test_vagrancy, fixture_teardown);
	g_test_add("/crime/doors", Fixture, NULL, fixture_setup, test_doors, fixture_teardown);
	g_test_add("/crime/action-door", Fixture, NULL, fixture_setup, test_action_door,
	           fixture_teardown);
	g_test_add("/crime/save", Fixture, NULL, fixture_setup, test_save, fixture_teardown);
	g_test_add_func("/crime/script", test_script);
	return g_test_run();
}
