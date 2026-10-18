/*
 * test-fishing.c - fishing: the cast, the bite's timing act, catches, auto-repeat (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the shipped data/tables/professions.yaml; standalone
 * fishing with its water and conditions set by the test, and a
 * session of the synthetic world (fixtures/lf-test-session.c) for the
 * macro loop (lf.fish.cast() and lf.wait() in a /run line).  Every roll
 * uses a seeded LfRandom.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#define STEP (0.01)

typedef struct {
	LfProfessions *professions;
	LfFishing     *fishing;
	LfRandom      *random;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->professions = lf_professions_new(NULL);
	g_assert_nonnull(f->professions);
	g_assert_true(lf_professions_learn(f->professions, "fishing", NULL));
	f->fishing = lf_fishing_new(f->professions);
	f->random = lf_random_new(17);
	lf_fishing_set_random(f->fishing, f->random);
	lf_fishing_set_water(f->fishing, LF_FISHING_WATER_RIVER);
	lf_fishing_set_conditions(f->fishing, LF_WEATHER_CLIMATE_WOODLANDS, 12);
	lf_fishing_set_repeat_mode(f->fishing, LF_FISHING_REPEAT_OFF);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->fishing);
	g_clear_object(&f->professions);
	g_clear_object(&f->random);
}

/* steps until the state changes (or @limit seconds pass); the seconds taken */
static gdouble
until_change(
	Fx      *f,
	gdouble  limit
){
	LfFishingState state;
	gdouble t;

	state = lf_fishing_get_state(f->fishing);
	for (t = 0.0; t < limit; t += STEP) {
		lf_fishing_update(f->fishing, STEP);
		if (lf_fishing_get_state(f->fishing) != state)
			return t + STEP;
	}
	return t;
}

/* steps until a bite and its marker inside the zone */
static void
until_marker_in_zone(Fx *f)
{
	LfTimingAct *act;
	gdouble start;
	gdouble width;
	gdouble perfect;
	guint i;

	act = lf_fishing_get_act(f->fishing);
	g_assert_nonnull(act);
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	for (i = 0; i < 1000; i++) {
		gdouble at = lf_timing_act_get_position(act);

		if (fabs(at - (start + width / 2.0)) < perfect / 4.0)
			return;
		lf_fishing_update(f->fishing, 0.002);
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_BITE);
	}
	g_assert_not_reached();
}

/* =========================================================================
 * The tests
 * ========================================================================= */

static void
test_refusals(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfProfessions) none = NULL;
	g_autoptr(LfFishing) unlearned = NULL;

	(void)data;
	/* off */
	lf_fishing_set_enabled(f->fishing, FALSE);
	g_assert_false(lf_fishing_cast(f->fishing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_fishing_press(f->fishing);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	lf_fishing_set_enabled(f->fishing, TRUE);
	/* no water */
	lf_fishing_set_water(f->fishing, LF_FISHING_WATER_NONE);
	g_assert_cmpint(lf_fishing_get_water(f->fishing), ==, LF_FISHING_WATER_NONE);
	g_assert_false(lf_fishing_cast(f->fishing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "water"));
	g_clear_error(&error);
	/* without a session nothing is detected */
	lf_fishing_set_water(f->fishing, -1);
	g_assert_cmpint(lf_fishing_get_water(f->fishing), ==, LF_FISHING_WATER_NONE);
	lf_fishing_set_water(f->fishing, LF_FISHING_WATER_RIVER);
	/* not learned */
	none = lf_professions_new(NULL);
	unlearned = lf_fishing_new(none);
	lf_fishing_set_water(unlearned, LF_FISHING_WATER_RIVER);
	g_assert_false(lf_fishing_cast(unlearned, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "Fishing"));
	g_clear_error(&error);
	/* a line already out */
	g_assert_true(lf_fishing_cast(f->fishing, &error));
	g_assert_no_error(error);
	g_assert_false(lf_fishing_cast(f->fishing, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* reeling before the bite pulls an empty line */
	g_assert_cmpint(lf_fishing_reel(f->fishing), ==, LF_TIMING_GRADE_NONE);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	g_assert_cmpuint(lf_fishing_get_catch_count(f->fishing), ==, 0);
	/* nonsense steps do nothing */
	lf_fishing_update(f->fishing, NAN);
	lf_fishing_update(f->fishing, -1.0);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
}

static void
test_bite_timing(
	Fx            *f,
	gconstpointer  data
){
	gdouble total_wait;
	guint casts;

	(void)data;
	total_wait = 0.0;
	for (casts = 0; casts < 40; casts++) {
		gdouble cast;
		gdouble wait;
		gdouble window;

		g_assert_true(lf_fishing_cast(f->fishing, NULL));
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_CASTING);
		g_assert_cmpfloat_with_epsilon(lf_fishing_get_time_left(f->fishing), 1.0, 1e-9);
		/* the cast flies 1 s, the bite comes 2 .. 7 s later, the window lasts 1.6 s */
		cast = until_change(f, 30.0);
		g_assert_cmpfloat(fabs(cast - 1.0), <, 2 * STEP);
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_WAITING);
		wait = until_change(f, 30.0);
		g_assert_cmpfloat(wait, >=, 2.0 - STEP);
		g_assert_cmpfloat(wait, <=, 7.0 + 2 * STEP);
		total_wait += wait;
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_BITE);
		g_assert_nonnull(lf_fishing_get_act(f->fishing));
		window = until_change(f, 30.0);
		g_assert_cmpfloat(fabs(window - 1.6), <, 2 * STEP);
		/* unreeled: the skill decided */
		g_assert_true(lf_fishing_get_state(f->fishing) == LF_FISHING_STATE_CAUGHT ||
		              lf_fishing_get_state(f->fishing) == LF_FISHING_STATE_ESCAPED);
		g_assert_null(lf_fishing_get_act(f->fishing));
		/* the result shows a moment, then idle (no repeat) */
		g_assert_cmpfloat(fabs(until_change(f, 30.0) - LF_FISHING_RESULT_SECONDS), <, 2 * STEP);
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	}
	/* the bites spread over the window: the mean near 4.5 s */
	g_test_message("mean wait %.2f s", total_wait / 40.0);
	g_assert_cmpfloat(total_wait / 40.0, >, 3.5);
	g_assert_cmpfloat(total_wait / 40.0, <, 5.5);
	/* skill 1 lands about 45 % of the unreeled bites */
	g_assert_cmpuint(lf_fishing_get_catch_count(f->fishing), >, 8);
	g_assert_cmpuint(lf_fishing_get_catch_count(f->fishing), <, 30);

	/* bait: the bite comes sooner (60 %), one bait per cast */
	lf_materials_bag_add(lf_professions_get_bag(f->professions), "grubs", LF_ITEM_TIER_COMMON, 2);
	g_assert_true(lf_professions_set_bait(f->professions, "grubs", NULL));
	total_wait = 0.0;
	for (casts = 0; casts < 3; casts++) {
		g_assert_true(lf_fishing_cast(f->fishing, NULL));
		until_change(f, 30.0);
		total_wait = until_change(f, 30.0);
		if (casts < 2)
			g_assert_cmpfloat(total_wait, <=, 7.0 * 0.6 + 2 * STEP);
		lf_fishing_cancel(f->fishing);
	}
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(f->professions), "grubs"), ==, 0);
}

static void
test_reel(
	Fx            *f,
	gconstpointer  data
){
	const gchar *material;
	LfItemTier tier;
	LfTimingGrade grade;
	guint i;

	(void)data;
	/* inside the perfect band: always a catch, a tier up */
	for (i = 0; i < 10; i++) {
		g_assert_true(lf_fishing_cast(f->fishing, NULL));
		until_change(f, 30.0);
		until_change(f, 30.0);
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_BITE);
		until_marker_in_zone(f);
		g_assert_cmpint(lf_fishing_reel(f->fishing), ==, LF_TIMING_GRADE_PERFECT);
		g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_CAUGHT);
		material = lf_fishing_get_last_catch(f->fishing, &tier, &grade);
		g_assert_nonnull(material);
		g_assert_cmpint(grade, ==, LF_TIMING_GRADE_PERFECT);
		g_assert_cmpint(tier, >=, LF_ITEM_TIER_UNCOMMON);
		/* a river at noon in the woods, skill 1: trout, perch or a boot */
		g_assert_true(g_strcmp0(material, "river-trout") == 0 || g_strcmp0(material, "silver-perch") == 0 ||
		              g_strcmp0(material, "old-boot") == 0);
		until_change(f, 30.0);
	}
	g_assert_cmpuint(lf_fishing_get_catch_count(f->fishing), ==, 10);
	g_assert_cmpint(lf_materials_bag_get_total(lf_professions_get_bag(f->professions), "river-trout") +
	                lf_materials_bag_get_total(lf_professions_get_bag(f->professions), "silver-perch") +
	                lf_materials_bag_get_total(lf_professions_get_bag(f->professions), "old-boot"), ==, 10);
	/* fishing teaches fishing */
	g_assert_cmpuint(lf_professions_get_skill(f->professions, "fishing"), >, 1);

	/* struck outside the zone: the fish gets away */
	g_assert_true(lf_fishing_cast(f->fishing, NULL));
	until_change(f, 30.0);
	until_change(f, 30.0);
	{
		LfTimingAct *act = lf_fishing_get_act(f->fishing);
		gdouble start;
		gdouble width;

		lf_timing_act_get_zone(act, &start, &width, NULL);
		while (lf_timing_act_get_position(act) >= start - 0.02 && lf_timing_act_get_position(act) <= start + width + 0.02)
			lf_fishing_update(f->fishing, 0.002);
	}
	g_assert_cmpint(lf_fishing_reel(f->fishing), ==, LF_TIMING_GRADE_MISS);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_ESCAPED);
	g_assert_cmpuint(lf_fishing_get_catch_count(f->fishing), ==, 10);
	g_assert_nonnull(strstr(lf_fishing_get_status(f->fishing), "got away"));
}

static void
test_catch_tables(
	Fx            *f,
	gconstpointer  data
){
	GHashTable *seen;
	guint trout;
	guint perch;
	guint boots;
	guint i;

	(void)data;
	/* nothing in no water; rolls out of range give nothing */
	g_assert_null(lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_NONE, 0, 12, NULL, 100, 0.5));
	g_assert_null(lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, 0, 12, NULL, 100, 1.0));
	g_assert_null(lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, 0, 12, NULL, 100, -0.1));

	/* a woodland river at dawn: trout 40, perch 30 (5 .. 11), boot 8 */
	trout = perch = boots = 0;
	for (i = 0; i < 780; i++) {
		const gchar *m = lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, LF_WEATHER_CLIMATE_WOODLANDS, 6,
		                                       NULL, 1, ((gdouble)i + 0.5) / 780.0);

		trout += g_strcmp0(m, "river-trout") == 0 ? 1 : 0;
		perch += g_strcmp0(m, "silver-perch") == 0 ? 1 : 0;
		boots += g_strcmp0(m, "old-boot") == 0 ? 1 : 0;
	}
	g_assert_cmpuint(trout, ==, 400);
	g_assert_cmpuint(perch, ==, 300);
	g_assert_cmpuint(boots, ==, 80);
	/* the perch keeps to its hours; mudfish to warm and wet climates */
	g_assert_cmpstr(lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, LF_WEATHER_CLIMATE_WOODLANDS, 20, NULL,
	                                      1, 0.999), ==, "old-boot");
	g_assert_cmpstr(lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, LF_WEATHER_CLIMATE_SWAMP, 20, NULL, 1,
	                                      0.5), ==, "mudfish");

	/* the dungeon's water: cavefish; glowfin at night once skilled */
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_DUNGEON, 0, 12, NULL, 1,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "blind-cavefish"));
	g_assert_true(g_hash_table_contains(seen, "old-boot"));
	g_assert_false(g_hash_table_contains(seen, "glowfin"));
	g_assert_cmpuint(g_hash_table_size(seen), ==, 2);
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_DUNGEON, 0, 22, NULL, 40,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "glowfin"));   /* 20 .. 4, past midnight */
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_DUNGEON, 0, 2, NULL, 40,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "glowfin"));
	/* the coast: bream; the snapper wants warm water and skill 30 */
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_COAST,
		                                                       LF_WEATHER_CLIMATE_SUBTROPICAL, 12, NULL, 1,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "sea-bream"));
	g_assert_false(g_hash_table_contains(seen, "reef-snapper"));
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_COAST,
		                                                       LF_WEATHER_CLIMATE_SUBTROPICAL, 12, NULL, 30,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "reef-snapper"));
	/* M15: the deep sea: bream and grey cod (skill 15); the lanternfish
	 * at night once skilled; nothing of the rivers or the coast's reefs */
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_DEEP,
		                                                       LF_WEATHER_CLIMATE_SUBTROPICAL, 12, NULL, 1,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "sea-bream"));
	g_assert_false(g_hash_table_contains(seen, "grey-cod"));
	g_assert_cmpuint(g_hash_table_size(seen), ==, 1);
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_DEEP,
		                                                       LF_WEATHER_CLIMATE_SUBTROPICAL, 23, NULL, 60,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "sea-bream"));
	g_assert_true(g_hash_table_contains(seen, "grey-cod"));
	g_assert_true(g_hash_table_contains(seen, "lanternfish"));
	g_assert_false(g_hash_table_contains(seen, "reef-snapper"));
	g_assert_false(g_hash_table_contains(seen, "river-trout"));
	/* the bait: a lure brings glowfin to a river by day */
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, 5, 12, "lure", 20,
		                                                       (gdouble)i / 200.0));
	g_assert_true(g_hash_table_contains(seen, "glowfin"));
	g_hash_table_remove_all(seen);
	for (i = 0; i < 200; i++)
		g_hash_table_add(seen, (gpointer)lf_fishing_pick_catch(f->fishing, LF_FISHING_WATER_RIVER, 5, 12, "grubs", 20,
		                                                       (gdouble)i / 200.0));
	g_assert_false(g_hash_table_contains(seen, "glowfin"));
	g_hash_table_unref(seen);
}

static void
test_auto_repeat(
	Fx            *f,
	gconstpointer  data
){
	guint casts;
	guint i;

	(void)data;
	/* toggle: one press casts again and again */
	lf_fishing_set_repeat_mode(f->fishing, LF_FISHING_REPEAT_TOGGLE);
	lf_fishing_press(f->fishing);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_CASTING);
	g_assert_true(lf_fishing_is_repeating(f->fishing));
	casts = 0;
	for (i = 0; i < 6000; i++) {
		LfFishingState before = lf_fishing_get_state(f->fishing);

		lf_fishing_update(f->fishing, STEP);
		if (before != LF_FISHING_STATE_CASTING && lf_fishing_get_state(f->fishing) == LF_FISHING_STATE_CASTING)
			casts++;
		g_assert_cmpint(lf_fishing_get_state(f->fishing), !=, LF_FISHING_STATE_IDLE);
	}
	g_test_message("toggle: %u casts again in 60 s", casts);
	g_assert_cmpuint(casts, >=, 4);
	/* the next press while waiting stops it */
	while (lf_fishing_get_state(f->fishing) != LF_FISHING_STATE_WAITING)
		lf_fishing_update(f->fishing, STEP);
	lf_fishing_press(f->fishing);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	g_assert_false(lf_fishing_is_repeating(f->fishing));
	for (i = 0; i < 1000; i++)
		lf_fishing_update(f->fishing, STEP);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);

	/* a press during the bite reels and keeps the repeat */
	lf_fishing_press(f->fishing);
	until_change(f, 30.0);
	until_change(f, 30.0);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_BITE);
	until_marker_in_zone(f);
	lf_fishing_press(f->fishing);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_CAUGHT);
	g_assert_true(lf_fishing_is_repeating(f->fishing));
	until_change(f, 30.0);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_CASTING);
	/* cancel: in at once, no more casts */
	lf_fishing_cancel(f->fishing);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	g_assert_false(lf_fishing_is_repeating(f->fishing));

	/* hold: casts again while held; let go and the current cast is the last */
	lf_fishing_set_repeat_mode(f->fishing, LF_FISHING_REPEAT_HOLD);
	lf_fishing_press(f->fishing);
	lf_fishing_set_held(f->fishing, TRUE);
	g_assert_true(lf_fishing_is_repeating(f->fishing));
	casts = 0;
	for (i = 0; i < 3000; i++) {
		LfFishingState before = lf_fishing_get_state(f->fishing);

		lf_fishing_update(f->fishing, STEP);
		if (before != LF_FISHING_STATE_CASTING && lf_fishing_get_state(f->fishing) == LF_FISHING_STATE_CASTING)
			casts++;
	}
	g_assert_cmpuint(casts, >=, 2);
	lf_fishing_set_held(f->fishing, FALSE);
	g_assert_false(lf_fishing_is_repeating(f->fishing));
	for (i = 0; i < 2000; i++)
		lf_fishing_update(f->fishing, STEP);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);

	/* off: one cast per press */
	lf_fishing_set_repeat_mode(f->fishing, LF_FISHING_REPEAT_OFF);
	lf_fishing_press(f->fishing);
	g_assert_false(lf_fishing_is_repeating(f->fishing));
	for (i = 0; i < 2000; i++)
		lf_fishing_update(f->fishing, STEP);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);

	/* a repeat that cannot cast again (the water is gone) stops by itself */
	lf_fishing_set_repeat_mode(f->fishing, LF_FISHING_REPEAT_TOGGLE);
	lf_fishing_press(f->fishing);
	lf_fishing_set_water(f->fishing, LF_FISHING_WATER_NONE);
	for (i = 0; i < 2000; i++)
		lf_fishing_update(f->fishing, STEP);
	g_assert_cmpint(lf_fishing_get_state(f->fishing), ==, LF_FISHING_STATE_IDLE);
	g_assert_false(lf_fishing_is_repeating(f->fishing));
}

/* =========================================================================
 * The session: a macro loop fishes until stopped
 * ========================================================================= */

static guint fish_hooks;

static gboolean
on_fish_caught(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_nonnull(lf_hook_event_get_string(event, "material"));
	g_assert_cmpstr(lf_hook_event_get_string(event, "water"), ==, "river");
	fish_hooks++;
	return FALSE;
}

static void
test_session_macro(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfFishing *fishing;
	LfProfessions *professions;
	LfMacroRunner *runner;
	guint id;
	guint i;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, "debug-seed", 3, NULL);
	session = lf_ts_world_new_session(&world);
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(world.config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	fishing = lf_fishing_get_for_session(session);
	professions = lf_professions_get_for_session(session);
	g_assert_nonnull(fishing);
	g_assert_false(lf_fishing_is_enabled(fishing));   /* off by default */
	g_object_set(world.config, "fishing-enabled", TRUE, "professions-enabled", TRUE, NULL);
	g_assert_true(lf_fishing_is_enabled(fishing));
	g_assert_true(lf_professions_learn(professions, "fishing", NULL));
	/* the synthetic world has no water at the start: stand at a river */
	lf_fishing_set_water(fishing, LF_FISHING_WATER_RIVER);
	fish_hooks = 0;
	lf_hook_bus_connect_full(lf_session_get_hooks(session), LF_HOOK_FISH_CAUGHT, "test", on_fish_caught, NULL, NULL, 0);

	runner = lf_macro_runner_get_for_session(session);
	g_assert_nonnull(runner);
	if (!lf_macro_runner_runtime_is_available(runner, "lua")) {
		g_test_skip("no Lua runtime in the linked libregnum");
		g_clear_object(&session);
		lf_ts_world_teardown(&world);
		return;
	}
	id = lf_macro_runner_run_text(runner, "fishing",
	                              "/run while not lf.cancelled() do\n"
	                              "  lf.fish.cast()\n"
	                              "  lf.wait(1)\n"
	                              "end\n", NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	for (i = 0; i < 60 * 120 && lf_fishing_get_catch_count(fishing) < 5; i++)
		lf_session_step(session, 1.0 / 60.0);
	g_test_message("5 catches in %u frames", i);
	g_assert_cmpuint(lf_fishing_get_catch_count(fishing), >=, 5);
	g_assert_cmpuint(fish_hooks, ==, lf_fishing_get_catch_count(fishing));
	g_assert_cmpuint(lf_macro_runner_get_running_count(runner), >, 0);
	/* /stop ends the loop at its next round; the line stays where it is */
	g_assert_cmpuint(lf_macro_runner_stop(runner, NULL), >, 0);
	for (i = 0; i < 120; i++)
		lf_session_step(session, 1.0 / 60.0);
	g_assert_cmpuint(lf_macro_runner_get_running_count(runner), ==, 0);
	/* the catches are in the bag */
	{
		const gchar *material;
		guint total;

		total = 0;
		for (i = 0; lf_materials_bag_get_stack(lf_professions_get_bag(professions), i, &material, NULL, NULL); i++)
			total += (guint)lf_materials_bag_get_total(lf_professions_get_bag(professions), material);
		g_assert_cmpuint(total, >=, 5);
	}
	/* a new space pulls the line in */
	lf_fishing_cast(fishing, NULL);
	lf_hook_bus_emit_simple(lf_session_get_hooks(session), LF_HOOK_SPACE_CHANGED);
	g_assert_cmpint(lf_fishing_get_state(fishing), ==, LF_FISHING_STATE_IDLE);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/fishing/refusals", Fx, NULL, fx_setup, test_refusals, fx_teardown);
	g_test_add("/fishing/bite-timing", Fx, NULL, fx_setup, test_bite_timing, fx_teardown);
	g_test_add("/fishing/reel", Fx, NULL, fx_setup, test_reel, fx_teardown);
	g_test_add("/fishing/catch-tables", Fx, NULL, fx_setup, test_catch_tables, fx_teardown);
	g_test_add("/fishing/auto-repeat", Fx, NULL, fx_setup, test_auto_repeat, fx_teardown);
	g_test_add_func("/fishing/session-macro", test_session_macro);
	return g_test_run();
}
