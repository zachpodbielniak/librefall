/*
 * test-law.c - law and standing: bounties, challenges, sentences that pay the debt, community service, timed banishment, pardons, penance, guild probation, stolen goods and fences, the save section, lf.law, the law page
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  Hermetic: the session fixture's town
 * "Sentinel Docks" (region 0) with the society data (guilds), the
 * dungeon cell for "away", and "castle TEST" (region 2) as another
 * region.  The law ticks on post-update; the tests emit it directly
 * after moving the clock, so nothing else of a session step runs.
 *
 *   /law/off               law.enabled off: nothing recorded, refused
 *   /law/bounty            crimes add the court's penalty, the worst
 *                          crime names it, a sentence pays it
 *   /law/challenge         pay, surrender, resist, cooldown and grace,
 *                          a guard who sees the player, the timeout
 *   /law/service           community service instead of prison: done
 *                          in the region, failed outside it
 *   /law/banishment        the court's term, the end of it, entering a
 *                          town of a banishing region
 *   /law/pardon            bought (venue, gold, rising price), earned
 *                          by a quest
 *   /law/penance           gold and deeds, the price, once a day
 *   /law/probation         a forbidden crime, a second breach, the
 *                          rank check's expulsion, the end of it
 *   /law/stolen            the mark, stacks, merchants refusing and
 *                          reporting, fences and their prices, venues,
 *                          the court taking stolen goods
 *   /law/save              the state round trip, broken states, a save
 *                          slot, the old-layout fixture (no section, a
 *                          classic banishment)
 *   /law/script            lf.law.* from Lua
 *   /law/window            the law page and the challenge box
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define TOWN_REGION  (0)
#define OTHER_REGION (2)

typedef struct {
	LfHookPoint  point;
	gchar       *reason;
	gchar       *state;
	gint         region;
	gint         value;
} Seen;

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	GPtrArray  *seen;
	guint       hook_ids[8];
	guint       challenges;   /* LfLaw::challenged */
	guint       courts;       /* LfCrimeSystem::court */
} Fixture;

static void
seen_free(gpointer data)
{
	Seen *seen;

	seen = (Seen *)data;
	g_free(seen->reason);
	g_free(seen->state);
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
	seen->reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	seen->state = g_strdup(lf_hook_event_has_field(event, "state")
	                       ? lf_hook_event_get_string(event, "state")
	                       : lf_hook_event_get_string(event, "answer"));
	seen->region = (gint)lf_hook_event_get_int(event, "region", -2);
	seen->value = (gint)(lf_hook_event_has_field(event, "bounty")
	                     ? lf_hook_event_get_int(event, "bounty", 0)
	                     : lf_hook_event_get_int(event, "fine", 0));
	g_ptr_array_add(f->seen, seen);
	return FALSE;
}

static void
on_challenged(
	LfLaw    *law,
	gint      region,
	gint      fine,
	gpointer  user_data
){
	(void)law;
	(void)region;
	(void)fine;
	((Fixture *)user_data)->challenges++;
}

static void
on_court(
	LfCrimeSystem *crime,
	LfCrime        charge,
	gpointer       user_data
){
	(void)crime;
	(void)charge;
	((Fixture *)user_data)->courts++;
}

static LfLaw *
law(Fixture *f)
{
	return lf_law_get_for_session(f->session);
}

static LfCrimeSystem *
crime(Fixture *f)
{
	return lf_session_get_crime(f->session);
}

static LfEntity *
player(Fixture *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static Seen *
last_seen(
	Fixture     *f,
	LfHookPoint  point
){
	guint i;

	for (i = f->seen->len; i > 0; i--) {
		Seen *seen;

		seen = (Seen *)g_ptr_array_index(f->seen, i - 1);
		if (seen->point == point)
			return seen;
	}
	return NULL;
}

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

/* the law's tick (post-update) after @seconds of game time */
static void
tick(
	Fixture *f,
	gdouble  seconds
){
	g_autoptr(LfHookEvent) event = NULL;

	if (seconds > 0.0)
		lf_world_time_raise_time(lf_session_get_world_time(f->session), seconds);
	event = lf_hook_event_new(LF_HOOK_POST_UPDATE);
	lf_hook_event_set_double(event, "delta", 1.0 / 60.0);
	lf_hook_bus_emit(f->world.hooks, event);
}

static void
teleport(
	Fixture *f,
	gint     map_x,
	gint     map_y
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, map_x, map_y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	lf_crime_system_attach(crime(f), f->session);
}

static void
go_to_town(Fixture *f)
{
	teleport(f, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpint(lf_crime_get_player_region(f->session), ==, TOWN_REGION);
}

static void
set_legal(
	Fixture *f,
	gint     region,
	gint     legal
){
	lf_crime_system_change_legal_reputation(crime(f), region,
		legal - lf_crime_system_get_legal_reputation(crime(f), region), "test");
}

static void
enable(
	Fixture  *f,
	gboolean  on
){
	g_object_set(f->world.config, "law-enabled", on, NULL);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	static const LfHookPoint points[] = {
		LF_HOOK_BOUNTY_CHANGED, LF_HOOK_LAW_CHALLENGED, LF_HOOK_LAW_ANSWERED,
		LF_HOOK_BANISHMENT_CHANGED, LF_HOOK_PENANCE_DONE, LF_HOOK_GUILD_PROBATION,
		LF_HOOK_ITEM_FENCED, LF_HOOK_COMMUNITY_SERVICE
	};
	guint i;

	(void)data;
	lf_ts_world_setup(&f->world);
	g_free(lf_tl_make_spaces_world(f->world.root));
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_society_data(f->world.arena2);
	g_object_set(f->world.config, "debug-seed", 4242, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	f->seen = g_ptr_array_new_with_free_func(seen_free);
	for (i = 0; i < G_N_ELEMENTS(points); i++)
		f->hook_ids[i] = lf_hook_bus_connect(f->world.hooks, points[i], on_hook, f, NULL,
		                                     LF_HOOK_PRIORITY_LATE);
	g_assert_nonnull(law(f));
	g_signal_connect(law(f), "challenged", G_CALLBACK(on_challenged), f);
	g_signal_connect(crime(f), "court", G_CALLBACK(on_court), f);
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

static void
test_off(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;

	(void)data;
	go_to_town(f);
	g_assert_false(lf_law_is_enabled(law(f)));

	/* a witnessed crime: the classic pursuit, no bounty */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_THEFT, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_THEFT);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpuint(count_seen(f, LF_HOOK_BOUNTY_CHANGED), ==, 0);
	lf_crime_system_clear_crime(crime(f));

	/* the services are refused */
	set_legal(f, TOWN_REGION, -30);
	g_assert_false(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a court's banishment stays for ever */
	lf_crime_system_set_banished(crime(f), TOWN_REGION, TRUE);
	tick(f, 40.0 * 86400.0);
	g_assert_true(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), TOWN_REGION), ==, -1.0);
	g_assert_cmpuint(f->challenges, ==, 0);

	/* the page says so */
	lines = lf_law_describe(law(f), f->session);
	g_assert_nonnull(lines[0]);
	g_assert_nonnull(strstr(lines[0], "law.enabled"));
}

static void
test_bounty(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSentence sentence;
	Seen *seen;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);

	/* a theft at a clean name: 40 x the court's penalty */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_THEFT, TRUE);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==,
	                40 * lf_crime_get_penalty(LF_CRIME_THEFT, -8));
	g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_THEFT);
	seen = last_seen(f, LF_HOOK_BOUNTY_CHANGED);
	g_assert_nonnull(seen);
	g_assert_cmpint(seen->region, ==, TOWN_REGION);
	g_assert_cmpstr(seen->reason, ==, "crime");
	g_assert_true(lf_law_is_known(law(f), TOWN_REGION));
	g_assert_false(lf_law_is_known(law(f), OTHER_REGION));

	/* unseen crimes cost nothing; a worse crime names the bounty */
	{
		gint before;

		before = lf_law_get_bounty(law(f), TOWN_REGION);
		lf_crime_system_commit(crime(f), f->session, LF_CRIME_PICKPOCKETING, FALSE);
		g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, before);
		lf_crime_system_commit(crime(f), f->session, LF_CRIME_ASSAULT, TRUE);
		g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), >, before);
		g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_ASSAULT);
		lf_crime_system_commit(crime(f), f->session, LF_CRIME_VAGRANCY, TRUE);
		g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_ASSAULT);
	}

	/* the sentence pays the debt */
	g_assert_true(lf_crime_system_arrest(crime(f), f->session, &error));
	g_assert_no_error(error);
	memset(&sentence, 0, sizeof(sentence));
	sentence.crime = LF_CRIME_ASSAULT;
	sentence.region = TOWN_REGION;
	sentence.punishment = LF_PUNISHMENT_FINE;
	sentence.fine = 80;
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_NONE);
	seen = last_seen(f, LF_HOOK_BOUNTY_CHANGED);
	g_assert_cmpstr(seen->reason, ==, "sentence");
	g_assert_cmpint(seen->value, ==, 0);

	/* loan defaults are no bounty; a script adds and clears */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_LOAN_DEFAULT, TRUE);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	lf_law_add_bounty(law(f), OTHER_REGION, 120, LF_CRIME_SMUGGLING, "script");
	lf_law_add_bounty(law(f), OTHER_REGION, -5, LF_CRIME_SMUGGLING, "script");
	lf_law_add_bounty(law(f), 999, 5, LF_CRIME_SMUGGLING, "script");
	g_assert_cmpint(lf_law_get_bounty(law(f), OTHER_REGION), ==, 120);
	lf_law_clear_bounty(law(f), OTHER_REGION, "script");
	g_assert_cmpint(lf_law_get_bounty(law(f), OTHER_REGION), ==, 0);
}

static void
test_challenge(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gint region;
	gint fine;
	gint gold;
	Seen *seen;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);

	/* not known: refused */
	g_assert_false(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- pay: the bounty cleared, the gold taken, a day of grace --- */
	lf_law_add_bounty(law(f), TOWN_REGION, 200, LF_CRIME_THEFT, "test");
	set_legal(f, TOWN_REGION, -20);
	g_assert_true(lf_law_challenge(law(f), f->session, "test", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->challenges, ==, 1);
	g_assert_true(lf_law_get_challenge(law(f), &region, &fine));
	g_assert_cmpint(region, ==, TOWN_REGION);
	g_assert_cmpint(fine, ==, 200);
	seen = last_seen(f, LF_HOOK_LAW_CHALLENGED);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->reason, ==, "test");
	/* a second stop while one waits */
	g_assert_false(lf_law_challenge(law(f), f->session, NULL, &error));
	g_clear_error(&error);
	/* no gold: pay refused, the stop still waits */
	lf_entity_set_gold(player(f), 10);
	g_assert_false(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_PAY, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_law_get_challenge(law(f), NULL, NULL));
	lf_entity_set_gold(player(f), 1000);
	g_assert_true(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_PAY, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 800);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	/* the name mended a penance's step toward -10 */
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, -15);
	g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_ANSWERED)->state, ==, "pay");
	g_assert_false(lf_law_get_challenge(law(f), NULL, NULL));
	/* no answer without a stop */
	g_assert_false(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_PAY, &error));
	g_clear_error(&error);

	/* a guard next to a known criminal: no stop during the grace */
	{
		g_autoptr(GError) spawn = NULL;
		LfEnemy *guard;
		gfloat feet[3];

		lf_session_get_player_position(f->session, feet);
		feet[0] += 8.0f;
		guard = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session),
		                                      LF_CRIME_CITY_WATCH_MOBILE, feet, &spawn);
		if (guard != NULL) {
			tick(f, 60.0);
			g_assert_false(lf_law_get_challenge(law(f), NULL, NULL));
			/* after the day's grace the guard who sees the player stops them */
			tick(f, 86400.0);
			g_assert_true(lf_law_get_challenge(law(f), NULL, &fine));
			g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_CHALLENGED)->reason, ==, "seen");
			/* the conspiracy penalty for a known name without a bounty */
			g_assert_cmpint(fine, ==, 40 * lf_crime_get_penalty(LF_CRIME_CRIMINAL_CONSPIRACY, -15));
			/* unanswered for an hour: resisting */
			tick(f, 3601.0);
			g_assert_false(lf_law_get_challenge(law(f), NULL, NULL));
			g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_ANSWERED)->state, ==, "resist");
			g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_CRIMINAL_CONSPIRACY);
			/* a pursuit under way: no stop */
			g_assert_false(lf_law_challenge(law(f), f->session, NULL, &error));
			g_clear_error(&error);
			lf_entity_manager_remove(lf_session_get_entities(f->session), LF_ENTITY(guard));
		} else {
			g_test_message("no city watch: %s", spawn->message);
		}
	}
	lf_crime_system_clear_crime(crime(f));

	/* --- surrender: charged with the bounty's crime, the court, the debt paid --- */
	lf_law_clear_bounty(law(f), TOWN_REGION, "test");
	lf_law_add_bounty(law(f), TOWN_REGION, 400, LF_CRIME_ASSAULT, "test");
	tick(f, 2.0 * 86400.0);
	if (!lf_law_get_challenge(law(f), NULL, NULL))
		g_assert_true(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_true(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_SURRENDER, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_arrested(crime(f)));
	g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_ASSAULT);
	g_assert_cmpuint(f->courts, >=, 1);
	{
		LfSentence sentence;

		g_assert_true(lf_court_sentence(f->session, LF_COURT_PLEA_GUILTY, &sentence, &error));
		g_assert_no_error(error);
		/* the court judges the region's crime */
		g_assert_cmpint(sentence.crime, ==, LF_CRIME_ASSAULT);
		g_assert_true(lf_court_apply(f->session, &sentence, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_false(lf_crime_system_is_arrested(crime(f)));

	/* --- resist: the watch comes, the bounty grows --- */
	tick(f, 2.0 * 86400.0);
	lf_law_add_bounty(law(f), TOWN_REGION, 40, LF_CRIME_THEFT, "test");
	if (!lf_law_get_challenge(law(f), NULL, NULL))
		g_assert_true(lf_law_challenge(law(f), f->session, NULL, &error));
	gold = lf_law_get_bounty(law(f), TOWN_REGION);
	g_assert_true(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_RESIST, &error));
	g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_CRIMINAL_CONSPIRACY);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), >, gold);
	lf_crime_system_clear_crime(crime(f));

	/* --- the cooldown: two hours between stops --- */
	tick(f, 2.0 * 86400.0);
	if (!lf_law_get_challenge(law(f), NULL, NULL))
		g_assert_true(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_true(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_RESIST, &error));
	lf_crime_system_clear_crime(crime(f));
	{
		guint before;
		guint i;

		before = f->challenges;
		for (i = 0; i < 100; i++)
			tick(f, 60.0);
		/* 100 minutes: within the cooldown no stop is rolled */
		g_assert_cmpuint(f->challenges, ==, before);
	}

	/* --- law.challenge off: refused --- */
	g_object_set(f->world.config, "law-challenge", FALSE, NULL);
	g_assert_false(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* a bad answer */
	g_object_set(f->world.config, "law-challenge", TRUE, NULL);
	tick(f, 3.0 * 86400.0);
	if (!lf_law_get_challenge(law(f), NULL, NULL))
		g_assert_true(lf_law_challenge(law(f), f->session, NULL, &error));
	g_assert_false(lf_law_answer_challenge(law(f), f->session, (LfLawAnswer)42, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_law_get_challenge(law(f), NULL, NULL));
}

/* a prison sentence of @days for theft, the player arrested */
static void
prison_sentence(
	Fixture    *f,
	gint        days,
	LfSentence *out
){
	g_autoptr(GError) error = NULL;

	lf_crime_system_clear_crime(crime(f));
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_THEFT, TRUE);
	g_assert_true(lf_crime_system_arrest(crime(f), f->session, &error));
	g_assert_no_error(error);
	memset(out, 0, sizeof(*out));
	out->crime = LF_CRIME_THEFT;
	out->region = TOWN_REGION;
	out->punishment = LF_PUNISHMENT_PRISON;
	out->fine = 40;
	out->days = days;
}

static void
test_service(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSentence sentence;
	gdouble hours;
	gdouble days;
	gint region;
	gint gold;
	gint legal;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);

	/* --- offered for prison only --- */
	prison_sentence(f, 3, &sentence);
	g_assert_true(lf_law_offers_service(law(f), &sentence));
	sentence.punishment = LF_PUNISHMENT_FINE;
	g_assert_false(lf_law_offers_service(law(f), &sentence));
	g_assert_false(lf_law_serve_by_service(law(f), f->session, &sentence, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	sentence.punishment = LF_PUNISHMENT_PRISON;
	g_object_set(f->world.config, "law-community-service", FALSE, NULL);
	g_assert_false(lf_law_offers_service(law(f), &sentence));
	g_object_set(f->world.config, "law-community-service", TRUE, NULL);

	/* --- served: no prison days pass, the fine is paid, the debt too --- */
	gold = lf_entity_get_gold(player(f));
	{
		LfWorldTime *clock;
		guint64 before;

		clock = lf_session_get_world_time(f->session);
		before = lf_world_time_to_seconds(clock);
		g_assert_true(lf_law_serve_by_service(law(f), f->session, &sentence, &error));
		g_assert_no_error(error);
		/* only the release's four hours, not the three days */
		g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, ==, 4 * 3600);
	}
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold - 40);
	g_assert_false(lf_crime_system_is_arrested(crime(f)));
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_true(lf_law_get_service(law(f), &region, &hours, &days));
	g_assert_cmpint(region, ==, TOWN_REGION);
	g_assert_cmpfloat_with_epsilon(hours, 3.0 * LF_LAW_SERVICE_HOURS_PER_DAY, 0.01);
	g_assert_cmpfloat_with_epsilon(days, 6.0, 0.01);
	g_assert_cmpstr(last_seen(f, LF_HOOK_COMMUNITY_SERVICE)->state, ==, "started");
	/* one at a time */
	g_assert_false(lf_law_offers_service(law(f), &sentence));

	/* the hours pass in the region */
	legal = lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION);
	tick(f, 0.0);
	tick(f, 10.0 * 3600.0);
	g_assert_true(lf_law_get_service(law(f), NULL, &hours, NULL));
	g_assert_cmpfloat_with_epsilon(hours, 14.0, 0.01);
	tick(f, 15.0 * 3600.0);
	g_assert_false(lf_law_get_service(law(f), NULL, NULL, NULL));
	g_assert_cmpstr(last_seen(f, LF_HOOK_COMMUNITY_SERVICE)->state, ==, "done");
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, legal + 3);

	/* --- failed: away from the region past the deadline, the debt is back --- */
	prison_sentence(f, 2, &sentence);
	g_assert_true(lf_law_serve_by_service(law(f), f->session, &sentence, &error));
	g_assert_no_error(error);
	teleport(f, 5, 5);
	g_assert_cmpint(lf_crime_get_player_region(f->session), ==, OTHER_REGION);
	tick(f, 0.0);
	tick(f, 3.0 * 86400.0);
	g_assert_true(lf_law_get_service(law(f), NULL, &hours, NULL));
	g_assert_cmpfloat_with_epsilon(hours, 16.0, 0.01);
	tick(f, 1.5 * 86400.0);
	g_assert_false(lf_law_get_service(law(f), NULL, NULL, NULL));
	g_assert_cmpstr(last_seen(f, LF_HOOK_COMMUNITY_SERVICE)->state, ==, "failed");
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), >, 0);
	g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_THEFT);
}

static void
test_banishment(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSentence sentence;
	gdouble days;
	Seen *seen;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);

	/* --- the court's banishment: thirty days --- */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_MURDER, TRUE);
	g_assert_true(lf_crime_system_arrest(crime(f), f->session, &error));
	memset(&sentence, 0, sizeof(sentence));
	sentence.crime = LF_CRIME_MURDER;
	sentence.region = TOWN_REGION;
	sentence.punishment = LF_PUNISHMENT_BANISHMENT;
	g_assert_true(lf_court_apply(f->session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	days = lf_law_get_banishment_days(law(f), TOWN_REGION);
	/* the court's release took four hours */
	g_assert_cmpfloat(days, >, 29.8);
	g_assert_cmpfloat(days, <=, 30.0);
	seen = last_seen(f, LF_HOOK_BANISHMENT_CHANGED);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->reason, ==, "court");
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);

	/* --- entering a town of the region: the watch stops the player --- */
	teleport(f, 5, 5);
	tick(f, 0.0);
	tick(f, 2.0 * 86400.0);
	g_assert_false(lf_law_get_challenge(law(f), NULL, NULL));
	go_to_town(f);
	tick(f, 1.0);
	g_assert_true(lf_law_get_challenge(law(f), NULL, NULL));
	g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_CHALLENGED)->reason, ==, "entered");
	/* the banished pay twice */
	{
		gint fine;

		lf_law_get_challenge(law(f), NULL, &fine);
		g_assert_cmpint(fine, ==, 2 * 40 * lf_crime_get_penalty(LF_CRIME_CRIMINAL_CONSPIRACY,
			MIN(0, lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION))));
	}
	g_assert_true(lf_law_answer_challenge(law(f), f->session, LF_LAW_ANSWER_PAY, &error));
	g_assert_no_error(error);
	/* paying does not lift the banishment */
	g_assert_true(lf_crime_system_is_banished(crime(f), TOWN_REGION));

	/* without challenges, entering calls the watch */
	g_object_set(f->world.config, "law-challenge", FALSE, NULL);
	teleport(f, 5, 5);
	tick(f, 60.0);
	go_to_town(f);
	tick(f, 1.0);
	g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_CRIMINAL_CONSPIRACY);
	lf_crime_system_clear_crime(crime(f));
	g_object_set(f->world.config, "law-challenge", TRUE, NULL);

	/* --- the term runs out --- */
	teleport(f, 5, 5);
	tick(f, 30.0 * 86400.0);
	g_assert_false(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), TOWN_REGION), ==, 0.0);
	seen = last_seen(f, LF_HOOK_BANISHMENT_CHANGED);
	g_assert_cmpstr(seen->reason, ==, "expired");

	/* --- a classic banishment (no term yet) is given one --- */
	lf_crime_system_set_banished(crime(f), OTHER_REGION, TRUE);
	tick(f, 60.0);
	days = lf_law_get_banishment_days(law(f), OTHER_REGION);
	g_assert_cmpfloat(days, >, 29.9);

	/* --- banish-days 0: for ever; a script's banishment --- */
	g_object_set(f->world.config, "law-banish-days", 0, NULL);
	lf_law_banish(law(f), 7, 0.0, "script");
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), 7), ==, -1.0);
	tick(f, 400.0 * 86400.0);
	g_assert_true(lf_crime_system_is_banished(crime(f), 7));
	lf_law_banish(law(f), 8, 2.0, "script");
	g_assert_cmpfloat_with_epsilon(lf_law_get_banishment_days(law(f), 8), 2.0, 0.01);
	lf_law_banish(law(f), 8, -1.0, "bad");
	lf_law_banish(law(f), 999, 2.0, "bad");
	g_assert_cmpfloat_with_epsilon(lf_law_get_banishment_days(law(f), 8), 2.0, 0.01);
}

static void
test_pardon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	enable(f, TRUE);
	teleport(f, 5, 5);
	lf_law_banish(law(f), TOWN_REGION, 30.0, "test");

	/* outside a temple or palace: refused */
	g_assert_cmpint(lf_law_get_venue(law(f), f->session), ==, LF_LAW_VENUE_NONE);
	g_assert_false(lf_law_buy_pardon(law(f), f->session, TOWN_REGION, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the law page's services anywhere: the price, the gold */
	g_object_set(f->world.config, "law-services-anywhere", TRUE, NULL);
	g_assert_cmpint(lf_law_get_pardon_price(law(f), TOWN_REGION), ==, LF_LAW_PARDON_PRICE);
	lf_entity_set_gold(player(f), 100);
	g_assert_false(lf_law_buy_pardon(law(f), f->session, TOWN_REGION, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_law_buy_pardon(law(f), f->session, OTHER_REGION, &error));
	g_clear_error(&error);
	lf_entity_set_gold(player(f), 10000);
	lf_law_add_bounty(law(f), TOWN_REGION, 300, LF_CRIME_MURDER, "test");
	g_assert_true(lf_law_buy_pardon(law(f), f->session, TOWN_REGION, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 10000 - LF_LAW_PARDON_PRICE);
	g_assert_false(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpstr(last_seen(f, LF_HOOK_BANISHMENT_CHANGED)->reason, ==, "pardon");
	/* the next one costs twice */
	g_assert_cmpint(lf_law_get_pardon_price(law(f), TOWN_REGION), ==, 2 * LF_LAW_PARDON_PRICE);

	/* earned: a quest for the region's law */
	lf_law_banish(law(f), TOWN_REGION, 30.0, "test");
	lf_crime_system_change_legal_reputation(crime(f), TOWN_REGION, -3, "crime");
	g_assert_true(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	lf_crime_system_change_legal_reputation(crime(f), TOWN_REGION, 5, "quest");
	g_assert_false(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	g_assert_cmpstr(last_seen(f, LF_HOOK_BANISHMENT_CHANGED)->reason, ==, "quest");
	g_assert_false(lf_law_pardon(law(f), TOWN_REGION, "script"));
}

static void
test_penance(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	guint64 before;
	Seen *seen;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);
	clock = lf_session_get_world_time(f->session);

	/* the temple only */
	set_legal(f, TOWN_REGION, -12);
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "law-services-anywhere", TRUE, NULL);

	/* nothing to atone for */
	g_assert_false(lf_law_do_penance(law(f), f->session, OTHER_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* gold: five points, the bounty halved, the price rises */
	lf_law_add_bounty(law(f), TOWN_REGION, 300, LF_CRIME_THEFT, "test");
	lf_entity_set_gold(player(f), 1000);
	g_assert_cmpint(lf_law_get_penance_price(law(f), TOWN_REGION), ==, LF_LAW_PENANCE_PRICE);
	g_assert_true(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 1000 - LF_LAW_PENANCE_PRICE);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, -7);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 150);
	seen = last_seen(f, LF_HOOK_PENANCE_DONE);
	g_assert_nonnull(seen);
	g_assert_cmpint(seen->region, ==, TOWN_REGION);
	g_assert_cmpint(lf_law_get_penance_price(law(f), TOWN_REGION), ==, 2 * LF_LAW_PENANCE_PRICE);
	/* the next gold penance needs its gold */
	lf_entity_set_gold(player(f), 100);
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_clear_error(&error);

	/* a deed: eight hours of work, never past 0, once a day */
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_DEED, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, ==, 8 * 3600);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, -2);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 75);
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_DEED, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_world_time_raise_time(clock, 86400.0);
	g_assert_true(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_DEED, &error));
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, 0);
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, (LfLawPenance)9, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the player a member of the Fighters Guild at rank 0 */
static void
join_fighters(Fixture *f)
{
	g_autoptr(GError) error = NULL;

	lf_entity_set_skill(player(f), LF_SKILL_AXE, 40);
	lf_entity_set_skill(player(f), LF_SKILL_ARCHERY, 40);
	lf_faction_table_set_reputation(lf_session_get_factions(f->session), LF_TM6S_FIGHTERS, 0, NULL);
	g_assert_true(lf_guild_manager_join(lf_session_get_guilds(f->session), f->session,
	                                    LF_TM6S_FIGHTERS, &error));
	g_assert_no_error(error);
}

static void
test_probation(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GArray) ids = NULL;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	Seen *seen;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);
	guilds = lf_session_get_guilds(f->session);
	factions = lf_session_get_factions(f->session);
	join_fighters(f);

	/* the rules */
	g_assert_true(lf_law_guild_forbids(LF_GUILD_KIND_FIGHTERS_GUILD, LF_CRIME_MURDER));
	g_assert_false(lf_law_guild_forbids(LF_GUILD_KIND_FIGHTERS_GUILD, LF_CRIME_THEFT));
	g_assert_true(lf_law_guild_forbids(LF_GUILD_KIND_TEMPLE, LF_CRIME_THEFT));
	g_assert_true(lf_law_guild_forbids(LF_GUILD_KIND_KNIGHTLY_ORDER, LF_CRIME_PICKPOCKETING));
	g_assert_false(lf_law_guild_forbids(LF_GUILD_KIND_KNIGHTLY_ORDER, LF_CRIME_VAGRANCY));
	g_assert_false(lf_law_guild_forbids(LF_GUILD_KIND_THIEVES_GUILD, LF_CRIME_MURDER));

	/* a theft breaks no rule of the Fighters Guild */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_THEFT, TRUE);
	g_assert_cmpfloat(lf_law_get_probation(law(f), LF_TM6S_FIGHTERS), ==, 0.0);
	lf_crime_system_clear_crime(crime(f));

	/* a murder: probation, the guild thinks less of the player */
	lf_crime_system_commit(crime(f), f->session, LF_CRIME_MURDER, TRUE);
	lf_crime_system_clear_crime(crime(f));
	g_assert_cmpfloat_with_epsilon(lf_law_get_probation(law(f), LF_TM6S_FIGHTERS), 14.0, 0.01);
	g_assert_cmpint(lf_faction_table_get_reputation(factions, LF_TM6S_FIGHTERS), <, 0);
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	seen = last_seen(f, LF_HOOK_GUILD_PROBATION);
	g_assert_nonnull(seen);
	g_assert_cmpstr(seen->state, ==, "started");
	g_assert_cmpstr(seen->reason, ==, "murder");
	ids = lf_law_get_probations(law(f));
	g_assert_cmpuint(ids->len, ==, 1);
	g_assert_cmpint(g_array_index(ids, gint, 0), ==, LF_TM6S_FIGHTERS);

	/* the probation ends with a rank: cleared (the reputation mended first) */
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, 5, NULL);
	tick(f, 0.0);
	tick(f, 15.0 * 86400.0);
	g_assert_cmpfloat(lf_law_get_probation(law(f), LF_TM6S_FIGHTERS), ==, 0.0);
	g_assert_cmpstr(last_seen(f, LF_HOOK_GUILD_PROBATION)->state, ==, "cleared");
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));

	/* the rank check's expulsion becomes probation; a second breach expels */
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, -5, NULL);
	lf_world_time_raise_time(lf_session_get_world_time(f->session), 29.0 * 86400.0);
	lf_guild_manager_update(guilds, f->session);
	g_assert_true(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_assert_cmpfloat(lf_law_get_probation(law(f), LF_TM6S_FIGHTERS), >, 0.0);
	g_assert_cmpstr(last_seen(f, LF_HOOK_GUILD_PROBATION)->reason, ==, "rank");
	/* gaps: law.probation-effects - on probation the guild withholds its services */
	{
		g_autoptr(GError) service_error = NULL;

		g_object_set(f->world.config, "law-probation-effects", TRUE, NULL);
		g_assert_false(lf_guild_manager_check_service(guilds, f->session, LF_TM6S_FIGHTERS,
		                                              LF_GUILD_SERVICE_TRAINING, &service_error));
		g_assert_error(service_error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_assert_nonnull(strstr(service_error->message, "probation"));
		g_object_set(f->world.config, "law-probation-effects", FALSE, NULL);
		g_clear_error(&service_error);
		/* off: the services answer by rank as before (the same call no longer names the probation) */
		(void)lf_guild_manager_check_service(guilds, f->session, LF_TM6S_FIGHTERS, LF_GUILD_SERVICE_TRAINING,
		                                     &service_error);
		if (service_error != NULL)
			g_assert_null(strstr(service_error->message, "probation"));
	}
	g_assert_true(lf_law_breach_guild(law(f), f->session, LF_TM6S_FIGHTERS, "script"));
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_assert_cmpstr(last_seen(f, LF_HOOK_GUILD_PROBATION)->state, ==, "expelled");
	g_assert_false(lf_law_breach_guild(law(f), f->session, LF_TM6S_FIGHTERS, "script"));

	/* the end of a probation still below the lowest rank expels */
	join_fighters(f);
	g_assert_true(lf_law_breach_guild(law(f), f->session, LF_TM6S_FIGHTERS, "script"));
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, -20, NULL);
	tick(f, 15.0 * 86400.0);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
	g_assert_cmpstr(last_seen(f, LF_HOOK_GUILD_PROBATION)->reason, ==, "probation");

	/* law.guild-probation off: the classic expulsion */
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, 0, NULL);
	join_fighters(f);
	g_object_set(f->world.config, "law-guild-probation", FALSE, NULL);
	g_assert_false(lf_law_breach_guild(law(f), f->session, LF_TM6S_FIGHTERS, "script"));
	lf_faction_table_set_reputation(factions, LF_TM6S_FIGHTERS, -5, NULL);
	lf_world_time_raise_time(lf_session_get_world_time(f->session), 29.0 * 86400.0);
	lf_guild_manager_update(guilds, f->session);
	g_assert_false(lf_guild_manager_is_member(guilds, LF_TM6S_FIGHTERS));
}

/* a fresh item of the test templates */
static LfItem *
make_item(
	Fixture     *f,
	LfItemGroup  group,
	gint         index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(lf_session_get_item_templates(f->session), group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static void
test_stolen(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) chest = NULL;
	g_autoptr(GPtrArray) items = NULL;
	LfLootSystem *loot;
	LfItem *stolen;
	gfloat feet[3];
	gint price;
	gint fence;
	gint gold;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);
	loot = lf_session_get_loot(f->session);
	lf_session_get_player_position(f->session, feet);

	/* --- the venues --- */
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_TEMPLE, 10, LF_GUILD_KIND_NONE), ==,
	                LF_LAW_VENUE_TEMPLE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_PALACE, 10, LF_GUILD_KIND_NONE), ==,
	                LF_LAW_VENUE_PALACE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_GUILD_HALL, 10,
	                                          LF_GUILD_KIND_THIEVES_GUILD), ==, LF_LAW_VENUE_FENCE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_GUILD_HALL, 10,
	                                          LF_GUILD_KIND_MAGES_GUILD), ==, LF_LAW_VENUE_NONE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_TAVERN, 5, LF_GUILD_KIND_NONE), ==,
	                LF_LAW_VENUE_FENCE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_TAVERN, 15, LF_GUILD_KIND_NONE), ==,
	                LF_LAW_VENUE_NONE);
	g_assert_cmpint(lf_law_venue_for_building(LF_BUILDING_TYPE_ARMORER, 15, LF_GUILD_KIND_NONE), ==,
	                LF_LAW_VENUE_NONE);

	/* --- taken from a house's furniture: marked --- */
	lf_entity_set_skill(player(f), LF_SKILL_PICKPOCKET, 100);
	chest = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, 8101, feet);
	{
		g_autoptr(LfItem) item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 0);

		lf_item_collection_add(lf_container_get_items(chest), item);
	}
	lf_loot_system_add(loot, chest);
	stolen = lf_item_collection_get_item(lf_container_get_items(chest), 0);
	g_object_ref(stolen);
	g_assert_true(lf_loot_system_take(loot, chest, stolen));
	g_assert_true(lf_law_is_stolen(law(f), stolen));
	g_assert_cmpuint(lf_law_get_stolen_count(law(f)), ==, 1);
	lf_crime_system_clear_crime(crime(f));

	/* a pile in a dungeon is no theft */
	{
		g_autoptr(LfContainer) pile = NULL;
		g_autoptr(LfItem) item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 1);

		pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 8102, feet);
		lf_item_collection_add(lf_container_get_items(pile), item);
		lf_loot_system_add(loot, pile);
		g_assert_true(lf_loot_system_take(loot, pile, item));
		g_assert_false(lf_law_is_stolen(law(f), item));
	}

	/* a piece that merges into a stack of the player's marks the stack */
	{
		g_autoptr(LfContainer) box = NULL;
		g_autoptr(LfItem) mine = make_item(f, LF_ITEM_GROUP_BOOKS, 0);
		g_autoptr(LfItem) taken = make_item(f, LF_ITEM_GROUP_BOOKS, 0);
		LfItemCollection *carried;
		LfItem *stack;

		carried = lf_entity_get_items(player(f));
		if (lf_item_is_stackable_with(mine, taken)) {
			stack = lf_item_collection_add(carried, mine);
			g_assert_false(lf_law_is_stolen(law(f), stack));
			box = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, 8104, feet);
			lf_item_collection_add(lf_container_get_items(box), taken);
			lf_loot_system_add(loot, box);
			g_assert_true(lf_loot_system_take(loot, box, taken));
			g_assert_false(lf_item_collection_contains(carried, taken));
			g_assert_true(lf_law_is_stolen(law(f), stack));
			lf_law_clear_stolen(law(f), stack);
			lf_crime_system_clear_crime(crime(f));
		} else {
			g_test_message("the test item does not stack; the merge is not checked");
		}
	}

	/* --- a merchant refuses (and with law.report-chance 100 reports) --- */
	items = g_ptr_array_new();
	g_ptr_array_add(items, stolen);
	{
		LfBuildingInfo info;
		g_autoptr(LfShop) shop = NULL;

		memset(&info, 0, sizeof(info));
		info.key = 77;
		info.building_type = LF_BUILDING_TYPE_PAWN_SHOP;
		info.quality = 10;
		shop = lf_shop_new(&info);
		/* noon: the pawn shop is open */
		lf_world_time_raise_time(lf_session_get_world_time(f->session),
			(gdouble)((((12 * 60) - (gint)lf_world_time_get_minute_of_day(
				lf_session_get_world_time(f->session))) + 1440) % 1440) * 60.0);
		g_assert_true(lf_shop_is_open(shop, f->session));
		g_object_set(f->world.config, "law-report-chance", 0, NULL);
		g_assert_false(lf_shop_sell(shop, f->session, items, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_assert_nonnull(strstr(error->message, "stolen"));
		g_clear_error(&error);
		g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_NONE);
		g_assert_true(lf_item_collection_contains(lf_entity_get_items(player(f)), stolen));
		g_object_set(f->world.config, "law-report-chance", 100, NULL);
		g_assert_false(lf_shop_sell(shop, f->session, items, &error));
		g_clear_error(&error);
		g_assert_cmpint(lf_crime_system_get_crime(crime(f)), ==, LF_CRIME_THEFT);
		lf_crime_system_clear_crime(crime(f));
		g_object_set(f->world.config, "law-report-chance", 0, NULL);
	}

	/* --- fences: refused outside, the rate of a shop's price --- */
	g_assert_false(lf_law_fence(law(f), f->session, items, &gold, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "law-services-anywhere", TRUE, NULL);
	price = lf_trade_get_price(f->session, stolen, LF_TRADE_MODE_SELL, 10, 0);
	fence = lf_law_get_fence_price(law(f), f->session, stolen);
	g_assert_cmpint(fence, ==, price * 50 / 100);
	g_object_set(f->world.config, "law-fence-rate", 20, NULL);
	g_assert_cmpint(lf_law_get_fence_price(law(f), f->session, stolen), ==, price * 20 / 100);
	g_object_set(f->world.config, "law-fence-rate", 50, NULL);
	/* only stolen goods */
	{
		g_autoptr(GPtrArray) clean = g_ptr_array_new();
		g_autoptr(LfItem) item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 1);
		LfItem *held;

		held = lf_item_collection_add(lf_entity_get_items(player(f)), item);
		g_ptr_array_add(clean, held);
		if (!lf_law_is_stolen(law(f), held)) {
			g_assert_false(lf_law_fence(law(f), f->session, clean, NULL, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
			g_clear_error(&error);
		}
	}
	gold = lf_entity_get_gold(player(f));
	{
		gint paid;

		g_assert_true(lf_law_fence(law(f), f->session, items, &paid, &error));
		g_assert_no_error(error);
		g_assert_cmpint(paid, ==, fence);
	}
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold + fence);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), stolen));
	g_assert_false(lf_law_is_stolen(law(f), stolen));
	g_assert_cmpstr(last_seen(f, LF_HOOK_ITEM_FENCED) != NULL ? "fenced" : NULL, ==, "fenced");
	g_object_unref(stolen);

	/* --- the court takes what is stolen --- */
	{
		g_autoptr(LfItem) item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 2);
		LfSentence sentence;
		LfItem *held;

		held = lf_item_collection_add(lf_entity_get_items(player(f)), item);
		lf_law_mark_stolen(law(f), held, TOWN_REGION);
		g_object_ref(held);
		lf_crime_system_commit(crime(f), f->session, LF_CRIME_THEFT, TRUE);
		g_assert_true(lf_crime_system_arrest(crime(f), f->session, &error));
		memset(&sentence, 0, sizeof(sentence));
		sentence.crime = LF_CRIME_THEFT;
		sentence.region = TOWN_REGION;
		sentence.punishment = LF_PUNISHMENT_FINE;
		sentence.fine = 40;
		g_assert_true(lf_court_apply(f->session, &sentence, &error));
		g_assert_no_error(error);
		g_assert_false(lf_item_collection_contains(lf_entity_get_items(player(f)), held));
		g_assert_cmpuint(lf_law_get_stolen_count(law(f)), ==, 0);
		g_object_unref(held);
	}

	/* law.stolen-goods off: nothing is marked */
	g_object_set(f->world.config, "law-stolen-goods", FALSE, NULL);
	{
		g_autoptr(LfContainer) box = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, 8103, feet);
		g_autoptr(LfItem) item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 3);

		lf_item_collection_add(lf_container_get_items(box), item);
		lf_loot_system_add(loot, box);
		g_assert_true(lf_loot_system_take(loot, box, item));
		g_assert_false(lf_law_is_stolen(law(f), item));
	}
}


/* ------------------------------------------------------------------ */
/* save                                                                */

static void
test_save(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autofree gchar *dir = NULL;
	LfSentence sentence;
	LfSaveGame *save;
	LfItem *held;
	guint64 uid;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);
	join_fighters(f);

	/* --- a law with everything in it --- */
	lf_law_add_bounty(law(f), TOWN_REGION, 320, LF_CRIME_THEFT, "test");
	lf_law_add_bounty(law(f), OTHER_REGION, 80, LF_CRIME_PICKPOCKETING, "test");
	lf_law_banish(law(f), 5, 12.0, "test");
	g_object_set(f->world.config, "law-services-anywhere", TRUE, NULL);
	set_legal(f, TOWN_REGION, -20);
	g_assert_true(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_GOLD, &error));
	g_assert_true(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_DEED, &error));
	g_assert_true(lf_law_breach_guild(law(f), f->session, LF_TM6S_FIGHTERS, "test"));
	prison_sentence(f, 2, &sentence);
	g_assert_true(lf_law_serve_by_service(law(f), f->session, &sentence, &error));
	g_assert_no_error(error);
	/* after the court, which takes stolen goods */
	item = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 0);
	held = lf_item_collection_add(lf_entity_get_items(player(f)), item);
	lf_law_mark_stolen(law(f), held, TOWN_REGION);
	uid = lf_item_get_uid(held);
	lf_law_add_bounty(law(f), TOWN_REGION, 100, LF_CRIME_ASSAULT, "test");

	/* --- the state round trip --- */
	state = lf_law_save_state(law(f));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	lf_law_reset(law(f));
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpuint(lf_law_get_stolen_count(law(f)), ==, 0);
	g_assert_true(lf_law_restore_state(law(f), state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 100);
	g_assert_cmpint(lf_law_get_bounty_crime(law(f), TOWN_REGION), ==, LF_CRIME_ASSAULT);
	g_assert_cmpint(lf_law_get_bounty(law(f), OTHER_REGION), ==, 80);
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), 5), >, 11.0);
	g_assert_cmpint(lf_law_get_penance_price(law(f), TOWN_REGION), ==, 2 * LF_LAW_PENANCE_PRICE);
	g_assert_cmpfloat(lf_law_get_probation(law(f), LF_TM6S_FIGHTERS), >, 13.0);
	g_assert_true(lf_law_is_stolen(law(f), held));
	g_assert_true(lf_law_get_service(law(f), NULL, NULL, NULL));
	/* the deed is remembered: no second one today */
	g_assert_false(lf_law_do_penance(law(f), f->session, TOWN_REGION, LF_LAW_PENANCE_DEED, &error));
	g_clear_error(&error);
	again = lf_law_save_state(law(f));
	g_assert_true(g_variant_equal(state, again));

	/* --- broken states change nothing --- */
	{
		static const gchar *const broken[] = {
			"{'version': <uint32 0>}",
			"{'version': <uint32 3>}",
			"{'version': <uint32 1>, 'bounties': <[(99, 10, 1)]>}",
			"{'version': <uint32 1>, 'bounties': <[(1, -10, 1)]>}",
			"{'version': <uint32 1>, 'bounties': <[(1, 10, 99)]>}",
			"{'version': <uint32 1>, 'bounties': <'nope'>}",
			"{'version': <uint32 1>, 'service': <[(1, 1, 2.0, uint64 5), (1, 1, 2.0, uint64 5)]>}",
			"{'version': <uint32 1>, 'service': <[(1, 1, -2.0, uint64 5)]>}",
			"{'version': <uint32 1>, 'probation': <[(0, uint64 5)]>}",
			"{'version': <uint32 1>, 'stolen': <[(uint64 0, 1)]>}",
			"{'version': <uint32 1>, 'regions': <[(1, uint64 1, uint64 1, -1, 0)]>}",
			"{'version': <uint32 2>, 'stock': <[(<'not an item'>, 5)]>}",
			"{'version': <uint32 2>, 'stock': <'nope'>}",
			NULL
		};
		guint i;

		for (i = 0; broken[i] != NULL; i++) {
			g_autoptr(GVariant) bad = NULL;

			/* g_variant_parse() returns a full (not floating) reference */
			bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			g_assert_false(lf_law_restore_state(law(f), bad, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 100);
		}
		{
			g_autoptr(GVariant) not_a_dict = g_variant_ref_sink(g_variant_new_int32(1));

			g_assert_false(lf_law_restore_state(law(f), not_a_dict, &error));
			g_clear_error(&error);
		}
	}
	/* an empty state of version 1 is the empty law */
	{
		g_autoptr(GVariant) empty = NULL;

		empty = g_variant_parse(NULL, "{'version': <uint32 1>}", NULL, NULL, &error);
		g_assert_true(lf_law_restore_state(law(f), empty, &error));
		g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
		g_assert_true(lf_law_restore_state(law(f), state, &error));
	}

	/* --- a save slot keeps the section --- */
	dir = g_build_filename(g_get_user_data_dir(), "law-saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	save = lf_session_get_save_game(f->session);
	lf_save_game_set_directory(save, dir);
	g_assert_true(lf_save_game_save(save, "lawful", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_law_reset(law(f));
	g_assert_true(lf_save_game_load(save, "lawful", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 100);
	g_assert_cmpint(lf_law_get_bounty(law(f), OTHER_REGION), ==, 80);
	g_assert_true(lf_law_get_service(law(f), NULL, NULL, NULL));
	{
		LfItem *loaded;

		loaded = lf_item_collection_find(lf_entity_get_items(player(f)), uid);
		g_assert_nonnull(loaded);
		g_assert_true(lf_law_is_stolen(law(f), loaded));
	}
}

/* the old-layout fixture: a format 2 save older than the law, banished by a classic court */
static void
test_migration(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *text = NULL;
	LfSaveGame *save;
	gdouble days;

	(void)data;
	enable(f, TRUE);
	/* something the save must replace */
	lf_law_add_bounty(law(f), TOWN_REGION, 999, LF_CRIME_MURDER, "test");

	dir = g_build_filename(g_get_user_data_dir(), "law-old-saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	source = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", "v2",
	                          "wren-banished.yaml", NULL);
	target = g_build_filename(dir, "wren-banished.yaml", NULL);
	g_assert_true(g_file_get_contents(source, &text, NULL, &error));
	g_assert_true(g_file_set_contents(target, text, -1, &error));
	save = lf_session_get_save_game(f->session);
	lf_save_game_set_directory(save, dir);
	g_assert_true(lf_save_game_load(save, "wren-banished", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_session_get_player_name(f->session), ==, "Wren");

	/* no law section: the law starts empty; the classic banishment and
	 * reputation are the crime section's */
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpuint(lf_law_get_stolen_count(law(f)), ==, 0);
	g_assert_true(lf_crime_system_is_banished(crime(f), TOWN_REGION));
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime(f), TOWN_REGION), ==, -30);
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), TOWN_REGION), ==, -1.0);
	g_assert_true(lf_law_is_known(law(f), TOWN_REGION));
	/* the first look gives it law.banish-days */
	tick(f, 0.0);
	days = lf_law_get_banishment_days(law(f), TOWN_REGION);
	g_assert_cmpfloat(days, >, 29.9);
	g_assert_cmpfloat(days, <=, 30.0);
	tick(f, 31.0 * 86400.0);
	g_assert_false(lf_crime_system_is_banished(crime(f), TOWN_REGION));
}

/* ------------------------------------------------------------------ */
/* lf.law from Lua                                                     */

static void
test_script(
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
		"assert(lf.law.enabled() == false)\n"
		"lf.config_set('law.enabled', true)\n"
		"assert(lf.law.enabled())\n"
		"assert(lf.law.bounty() == 0)\n"
		"assert(lf.law.known() == false)\n"
		"assert(lf.law.challenge() == false)\n"
		"assert(lf.law.add_bounty(200, 'theft') == 200)\n"
		"assert(lf.law.bounty_crime() == 'theft')\n"
		"assert(lf.law.known())\n"
		"assert(lf.law.fine() == 200)\n"
		"assert(lf.law.challenge())\n"
		"assert(lf.law.challenged() == 0)\n"
		"assert(not pcall(lf.law.answer, 'dance'))\n"
		"assert(lf.law.answer('pay'))\n"
		"assert(lf.law.bounty() == 0)\n"
		"assert(lf.law.challenged() == -1)\n"
		"assert(lf.law.answer('pay') == false)\n"
		"assert(lf.law.banish(10, 2))\n"
		"assert(lf.law.banished(2) > 9.9)\n"
		"assert(lf.law.pardon_price(2) == 2500)\n"
		"assert(lf.law.buy_pardon(2) == false)\n"
		"lf.config_set('law.services-anywhere', true)\n"
		"assert(lf.law.buy_pardon(2))\n"
		"assert(lf.law.banished(2) == 0)\n"
		"assert(lf.law.pardon(2) == false)\n"
		"assert(lf.law.penance('gold') == false)\n"
		"lf.law.add_bounty(100, 'assault')\n"
		"assert(lf.law.penance_price() == 200)\n"
		"assert(lf.law.penance('gold'))\n"
		"assert(lf.law.bounty() == 50)\n"
		"assert(lf.law.clear_bounty())\n"
		"assert(lf.law.service() == nil)\n"
		"assert(lf.law.probations() == '')\n"
		"assert(lf.law.probation(41) == 0)\n"
		"assert(lf.law.stolen_count() == 0)\n"
		"assert(lf.law.venue() == 'none')\n"
		"assert(string.find(lf.law.lines(), 'Laws:'))\n"
		"assert(not pcall(lf.law.add_bounty, -5))\n"
		"assert(not pcall(lf.law.banish, -1))\n"
		"assert(lf.law.confiscate() == 0)\n"
		"assert(lf.law.fence('12345') == -1)\n"
		"assert(not pcall(lf.law.open))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	go_to_town(f);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "law.lua", NULL);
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

/* ------------------------------------------------------------------ */
/* the law page and the challenge box                                  */

static void
test_window(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	gboolean found;
	guint row;

	(void)data;
	enable(f, TRUE);
	go_to_town(f);
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);

	/* --- the page: the region, its laws, the bounty --- */
	lf_law_add_bounty(law(f), TOWN_REGION, 240, LF_CRIME_THEFT, "test");
	lf_law_banish(law(f), OTHER_REGION, 9.5, "test");
	g_assert_true(lf_ui_windows_handle_action(ui, "law"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW));
	first = lf_ui_law_window_get_line(ui, 0);
	g_assert_nonnull(first);
	g_assert_nonnull(strstr(first, "(here)"));
	found = FALSE;
	for (row = 0; row < LF_UI_LAW_WINDOW_ROWS; row++) {
		g_autofree gchar *line = lf_ui_law_window_get_line(ui, row);

		if (line != NULL && strstr(line, "Bounty: 240 gold") != NULL)
			found = TRUE;
	}
	g_assert_true(found);
	found = FALSE;
	for (row = 0; row < LF_UI_LAW_WINDOW_ROWS; row++) {
		g_autofree gchar *line = lf_ui_law_window_get_line(ui, row);

		if (line != NULL && strstr(line, "Banished: 10 more days") != NULL)
			found = TRUE;
	}
	g_assert_true(found);
	/* no services in the street */
	g_assert_false(lf_ui_law_window_click(ui, "Penance"));

	/* --- services anywhere: penance from the page --- */
	g_object_set(f->world.config, "law-services-anywhere", TRUE, NULL);
	g_assert_true(lf_ui_windows_handle_action(ui, "law"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW));
	g_assert_true(lf_ui_law_window_open(ui));
	g_assert_true(lf_ui_law_window_click(ui, "Penance"));
	g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "Your penance is accepted.");
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 120);
	/* fencing with nothing stolen: the reason */
	g_assert_true(lf_ui_law_window_click(ui, "Fence"));
	g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "You carry no stolen goods.");
	/* gaps (G10): no stock, no wares to show */
	g_assert_false(lf_ui_law_window_click(ui, "Ware"));

	/* gaps (G10): a pardon is asked for in words: the clerk names the price; Not now keeps the banishment */
	lf_entity_set_gold(player(f), 100000);
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 0);
	g_assert_true(lf_ui_law_window_click(ui, "Pardon"));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 1);
	{
		g_auto(GStrv) lines = lf_ui_message_box_get_lines(ui);
		g_autofree gchar *price = g_strdup_printf("%d gold", lf_law_get_pardon_price(law(f), OTHER_REGION));

		g_assert_nonnull(strstr(lines[0], "The clerk reads the writ of your banishment"));
		g_assert_nonnull(strstr(lines[1], price));
	}
	g_assert_true(lf_ui_message_box_answer(ui, 1));
	g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "You keep your gold, and your banishment.");
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), OTHER_REGION), !=, 0.0);
	g_assert_true(lf_ui_law_window_click(ui, "Pardon"));
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "You are pardoned.");
	g_assert_cmpfloat(lf_law_get_banishment_days(law(f), OTHER_REGION), ==, 0.0);
	/* with nothing to pardon there is no box */
	g_assert_true(lf_ui_law_window_click(ui, "Pardon"));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 0);
	g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "You are not banished from there.");

	/* gaps (G10): the fence's stock: a stolen piece fenced shows as a ware and is bought back */
	g_object_set(f->world.config, "law-stolen-goods", TRUE, NULL);
	{
		g_autoptr(LfItem) loot = make_item(f, LF_ITEM_GROUP_USELESS_ITEMS2, 1);
		LfItem *piece;

		piece = lf_item_collection_add(lf_entity_get_items(player(f)), loot);
		g_assert_nonnull(piece);
		lf_law_mark_stolen(law(f), piece, TOWN_REGION);
		g_assert_true(lf_ui_law_window_click(ui, "Fence"));
		g_assert_cmpuint(lf_law_get_fence_stock_count(law(f)), ==, 1);
		g_assert_true(lf_ui_law_window_click(ui, "Ware"));
		g_assert_nonnull(strstr(lf_ui_law_window_get_status(ui), "For sale (1 of 1)"));
		g_assert_true(lf_ui_law_window_click(ui, "Buy"));
		g_assert_cmpuint(lf_law_get_fence_stock_count(law(f)), ==, 0);
		g_assert_cmpstr(lf_ui_law_window_get_status(ui), ==, "The fence has nothing for sale.");
		g_assert_false(lf_ui_law_window_click(ui, "Buy"));
	}
	g_assert_true(lf_ui_law_window_click(ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW));
	g_assert_null(lf_ui_law_window_get_line(ui, 0));

	/* --- the challenge box: pay --- */
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 0);
	g_assert_true(lf_law_challenge(law(f), f->session, "test", &error));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 1);
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	g_assert_false(lf_law_get_challenge(law(f), NULL, NULL));
	g_assert_cmpint(lf_law_get_bounty(law(f), TOWN_REGION), ==, 0);
	g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_ANSWERED)->state, ==, "pay");

	/* without the gold the box offers come quietly first */
	lf_law_add_bounty(law(f), TOWN_REGION, 5000, LF_CRIME_MURDER, "test");
	lf_entity_set_gold(player(f), 0);
	tick(f, 2.0 * 86400.0);
	if (!lf_law_get_challenge(law(f), NULL, NULL))
		g_assert_true(lf_law_challenge(law(f), f->session, "test", &error));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), >=, 1);
	while (lf_ui_message_box_get_count(ui) > 1)
		lf_ui_message_box_answer(ui, -1);
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	g_assert_cmpstr(last_seen(f, LF_HOOK_LAW_ANSWERED)->state, ==, "surrender");
	g_assert_true(lf_crime_system_is_arrested(crime(f)));

	/* --- the court offers community service for prison --- */
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
	{
		LfUiFrame *left;
		LfUiFrame *box;

		/* guilty; without gold the whole penalty is prison */
		left = lf_ui_manager_get_frame(ui, "CourtWindowLeft");
		box = lf_ui_manager_get_frame(ui, "CourtWindowMessage");
		g_assert_true(lf_ui_frame_run_script(left, LF_UI_SCRIPT_ON_CLICK, NULL));
		g_assert_true(lf_ui_frame_run_script(box, LF_UI_SCRIPT_ON_CLICK, NULL));
		if (lf_law_get_banishment_days(law(f), TOWN_REGION) == 0.0 && lf_ui_message_box_get_count(ui) > 0) {
			g_auto(GStrv) lines = NULL;

			lines = lf_ui_message_box_get_lines(ui);
			g_assert_nonnull(lines);
			g_assert_nonnull(strstr(lines[0], "community service"));
			g_assert_true(lf_ui_message_box_answer(ui, 0));
			g_assert_true(lf_law_get_service(law(f), NULL, NULL, NULL));
			g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT));
			g_assert_false(lf_crime_system_is_arrested(crime(f)));
		} else {
			g_test_message("the court banished instead of prison");
		}
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/law/off", Fixture, NULL, fixture_setup, test_off, fixture_teardown);
	g_test_add("/law/bounty", Fixture, NULL, fixture_setup, test_bounty, fixture_teardown);
	g_test_add("/law/challenge", Fixture, NULL, fixture_setup, test_challenge, fixture_teardown);
	g_test_add("/law/service", Fixture, NULL, fixture_setup, test_service, fixture_teardown);
	g_test_add("/law/banishment", Fixture, NULL, fixture_setup, test_banishment, fixture_teardown);
	g_test_add("/law/pardon", Fixture, NULL, fixture_setup, test_pardon, fixture_teardown);
	g_test_add("/law/penance", Fixture, NULL, fixture_setup, test_penance, fixture_teardown);
	g_test_add("/law/probation", Fixture, NULL, fixture_setup, test_probation, fixture_teardown);
	g_test_add("/law/stolen", Fixture, NULL, fixture_setup, test_stolen, fixture_teardown);
	g_test_add("/law/save", Fixture, NULL, fixture_setup, test_save, fixture_teardown);
	g_test_add("/law/save/migration", Fixture, NULL, fixture_setup, test_migration, fixture_teardown);
	g_test_add("/law/script", Fixture, NULL, fixture_setup, test_script, fixture_teardown);
	g_test_add("/law/window", Fixture, NULL, fixture_setup, test_window, fixture_teardown);
	return g_test_run();
}
