/*
 * test-serpent-fight.c - the sea serpent's fight, no ship and no network
 *                        (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the rise (nothing can strike or be struck), damage and its
 * refusals (reach, a dead or risen-from-nothing fight, a blow past the
 * health left), the phases at thirds of the health, the strike timer and
 * its pace in each phase, the nearest target struck and a second one when
 * enraged, a ship that sails into reach waiting a whole interval, a
 * volley after a long pause capped, expiry, who is paid (the share rule),
 * the group scaling of the health, and the saved state with its refusals.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

static const LfSerpentDef *
wyrm(void)
{
	return lf_content_catalogue_find_serpent(lf_content_catalogue_get_builtin(), "tide-wyrm");
}

/* a fight that has risen */
static LfSerpentFight *
risen(const LfGroupScale *scale)
{
	LfSerpentFight *fight;

	fight = lf_serpent_fight_new(wyrm(), scale, 1000);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_RISING);
	g_ptr_array_unref(lf_serpent_fight_update(fight, LF_SERPENT_RISE_SECONDS + 0.01, NULL, 0));
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_SURFACED);
	return fight;
}

static void
test_rise(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	LfSerpentTarget ship = { "Wavecutter", 10.0 };

	fight = lf_serpent_fight_new(wyrm(), NULL, 1000);
	g_assert_cmpstr(lf_serpent_fight_get_id(fight), ==, "tide-wyrm");
	g_assert_cmpstr(lf_serpent_fight_get_name(fight), ==, "The Tide Wyrm");
	g_assert_cmpuint(lf_serpent_fight_get_health(fight), ==, 2400);
	g_assert_cmpuint(lf_serpent_fight_get_max_health(fight), ==, 2400);
	g_assert_cmpfloat(lf_serpent_fight_get_reach(fight), ==, 70.0);

	/* while it rises it cannot be hurt and strikes nobody, however long the strike timer */
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 100, 5.0), ==, 0);
	strikes = lf_serpent_fight_update(fight, 2.0, &ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_RISING);
	g_clear_pointer(&strikes, g_ptr_array_unref);
	strikes = lf_serpent_fight_update(fight, 0.6, &ship, 1);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_SURFACED);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 100, 5.0), ==, 100);
}

static void
test_damage(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;

	fight = risen(NULL);
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 0, 5.0), ==, 0);
	/* past its reach, or a distance that is no number */
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 50, 70.5), ==, 0);
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 50, INFINITY), ==, 0);
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 50, 70.0), ==, 50);
	g_assert_cmpuint(lf_serpent_fight_get_health(fight), ==, 2350);

	/* the phases at thirds of the health */
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 2350 - 1600, 1.0), ==, 750);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_THRASHING);
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 1600 - 800, 1.0), ==, 800);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_ENRAGED);

	/* a blow takes no more than is left; then it is slain and nothing more happens */
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 10000, 1.0), ==, 800);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_SLAIN);
	g_assert_true(lf_serpent_fight_is_over(fight));
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 10, 1.0), ==, 0);
	g_assert_false(lf_serpent_fight_expire(fight, 5000));
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_SLAIN);
}

static void
test_strikes(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	LfSerpentTarget near_ship[] = { { "Far", 60.0 }, { "Near", 20.0 }, { "Out", 500.0 } };
	LfSerpentTarget lone[] = { { "Wavecutter", 10.0 } };
	guint i;
	guint total;

	fight = risen(NULL);

	/* the strike timer is six seconds in the surfaced phase: nothing at 5.9, one at 6 */
	strikes = lf_serpent_fight_update(fight, 5.9, near_ship, 3);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_clear_pointer(&strikes, g_ptr_array_unref);
	strikes = lf_serpent_fight_update(fight, 0.2, near_ship, 3);
	g_assert_cmpuint(strikes->len, ==, 1);
	/* the nearest in reach, never the one out of reach */
	g_assert_cmpstr(((LfSerpentStrike *)g_ptr_array_index(strikes, 0))->who, ==, "Near");
	g_assert_cmpuint(((LfSerpentStrike *)g_ptr_array_index(strikes, 0))->hull, ==, 24);
	g_assert_cmpuint(lf_serpent_fight_get_strikes(fight), ==, 1);
	g_clear_pointer(&strikes, g_ptr_array_unref);

	/* thrashing: 4.5 seconds */
	lf_serpent_fight_damage(fight, "Kit", 900, 1.0);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_THRASHING);
	total = 0;
	for (i = 0; i < 4; i++) {
		strikes = lf_serpent_fight_update(fight, 4.5, lone, 1);
		total += strikes->len;
		g_clear_pointer(&strikes, g_ptr_array_unref);
	}
	/* the first call spent the leftover of the surfaced interval; four calls of 4.5 s: at least 3 */
	g_assert_cmpuint(total, >=, 3);
	g_assert_cmpuint(total, <=, 5);

	/* enraged: two targets a strike, a third more hull */
	lf_serpent_fight_damage(fight, "Kit", 800, 1.0);
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_ENRAGED);
	strikes = lf_serpent_fight_update(fight, 3.1, near_ship, 3);
	g_assert_cmpuint(strikes->len, >=, 2);
	g_assert_cmpuint(((LfSerpentStrike *)g_ptr_array_index(strikes, 0))->hull, ==, 32);
	g_assert_cmpstr(((LfSerpentStrike *)g_ptr_array_index(strikes, 0))->who, ==, "Near");
	g_assert_cmpstr(((LfSerpentStrike *)g_ptr_array_index(strikes, 1))->who, ==, "Far");
}

static void
test_arrival_and_pause(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	LfSerpentTarget ship[] = { { "Wavecutter", 30.0 } };
	LfSerpentTarget far_ship[] = { { "Wavecutter", 300.0 } };

	fight = risen(NULL);

	/* a long time with nobody near: no strike is owed on arrival */
	strikes = lf_serpent_fight_update(fight, 50.0, far_ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_clear_pointer(&strikes, g_ptr_array_unref);
	strikes = lf_serpent_fight_update(fight, 1.0, ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_clear_pointer(&strikes, g_ptr_array_unref);

	/* a minute of one frame with the ship in reach: at most eight strikes, not ten */
	strikes = lf_serpent_fight_update(fight, 60.0, ship, 1);
	g_assert_cmpuint(strikes->len, ==, 8);
	g_clear_pointer(&strikes, g_ptr_array_unref);

	/* nonsense deltas and targets are ignored */
	strikes = lf_serpent_fight_update(fight, -4.0, ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
	g_clear_pointer(&strikes, g_ptr_array_unref);
	strikes = lf_serpent_fight_update(fight, INFINITY, ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
}

static void
test_expiry(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	LfSerpentTarget ship[] = { { "Wavecutter", 10.0 } };

	fight = risen(NULL);
	g_assert_cmpuint(lf_serpent_fight_get_expires_at(fight), ==, 1000);
	g_assert_false(lf_serpent_fight_expire(fight, 999));
	g_assert_true(lf_serpent_fight_expire(fight, 1000));
	g_assert_false(lf_serpent_fight_expire(fight, 1001));
	g_assert_cmpint(lf_serpent_fight_get_phase(fight), ==, LF_SERPENT_PHASE_GONE);
	g_assert_true(lf_serpent_fight_is_over(fight));
	g_assert_cmpuint(lf_serpent_fight_damage(fight, "Kit", 10, 1.0), ==, 0);
	strikes = lf_serpent_fight_update(fight, 30.0, ship, 1);
	g_assert_cmpuint(strikes->len, ==, 0);
}

static void
test_contributions(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GPtrArray) list = NULL;
	LfSerpentContribution *first;
	LfSerpentContribution *last;

	fight = risen(NULL);
	lf_serpent_fight_damage(fight, "Ann", 600, 1.0);
	lf_serpent_fight_damage(fight, "Bo", 300, 1.0);
	lf_serpent_fight_damage(fight, "Bo", 100, 1.0);
	/* 24 damage is exactly the 1 % of 2400 that pays */
	lf_serpent_fight_damage(fight, "Cy", 24, 1.0);
	lf_serpent_fight_damage(fight, "Di", 23, 1.0);
	/* out of reach: not a tagger at all */
	lf_serpent_fight_damage(fight, "Far", 2000, 900.0);

	list = lf_serpent_fight_get_contributions(fight);
	g_assert_cmpuint(list->len, ==, 4);
	first = (LfSerpentContribution *)g_ptr_array_index(list, 0);
	g_assert_cmpstr(first->who, ==, "Ann");
	g_assert_cmpuint(first->damage, ==, 600);
	g_assert_true(first->paid);
	g_assert_cmpfloat_with_epsilon(first->share, 600.0 / 1047.0, 1e-9);
	g_assert_cmpstr(((LfSerpentContribution *)g_ptr_array_index(list, 1))->who, ==, "Bo");
	g_assert_cmpuint(((LfSerpentContribution *)g_ptr_array_index(list, 1))->damage, ==, 400);
	g_assert_true(((LfSerpentContribution *)g_ptr_array_index(list, 2))->paid);
	last = (LfSerpentContribution *)g_ptr_array_index(list, 3);
	g_assert_cmpstr(last->who, ==, "Di");
	g_assert_false(last->paid);
}

static void
test_group_scaling(void)
{
	g_autoptr(LfSerpentFight) solo = NULL;
	g_autoptr(LfSerpentFight) group = NULL;
	LfGroupScale scale;

	lf_group_scale_compute(5, 1, &scale);
	solo = lf_serpent_fight_new(wyrm(), NULL, 1);
	group = lf_serpent_fight_new(wyrm(), &scale, 1);
	g_assert_cmpuint(lf_serpent_fight_get_max_health(solo), ==, 2400);
	g_assert_cmpuint(lf_serpent_fight_get_max_health(group), ==, 8160);
	g_assert_cmpuint(lf_serpent_fight_get_health(group), ==, 8160);
}

static void
test_state(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(LfSerpentFight) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) list = NULL;
	LfContentCatalogue *catalogue;
	gdouble x;
	gdouble z;

	catalogue = lf_content_catalogue_get_builtin();
	fight = risen(NULL);
	lf_serpent_fight_set_position(fight, 1234.5, -987.25);
	lf_serpent_fight_damage(fight, "Ann", 700, 1.0);
	state = lf_serpent_fight_save_state(fight);
	back = lf_serpent_fight_new_from_state(catalogue, state, &error);
	g_assert_no_error(error);
	g_assert_nonnull(back);
	g_assert_cmpuint(lf_serpent_fight_get_health(back), ==, 1700);
	g_assert_cmpint(lf_serpent_fight_get_phase(back), ==, lf_serpent_fight_get_phase(fight));
	lf_serpent_fight_get_position(back, &x, &z);
	g_assert_cmpfloat(x, ==, 1234.5);
	g_assert_cmpfloat(z, ==, -987.25);
	list = lf_serpent_fight_get_contributions(back);
	g_assert_cmpuint(list->len, ==, 1);
	g_assert_cmpuint(((LfSerpentContribution *)g_ptr_array_index(list, 0))->damage, ==, 700);
	again = lf_serpent_fight_save_state(back);
	g_assert_true(g_variant_equal(state, again));
}

static GVariant *
mutated(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	GVariantDict dict;

	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, key, value);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static void
test_state_refusals(void)
{
	g_autoptr(LfSerpentFight) fight = NULL;
	g_autoptr(GVariant) state = NULL;
	LfContentCatalogue *catalogue;
	GVariant *bad[8];
	guint i;

	catalogue = lf_content_catalogue_get_builtin();
	fight = risen(NULL);
	state = lf_serpent_fight_save_state(fight);
	bad[0] = g_variant_ref_sink(g_variant_new_string("no"));
	bad[1] = mutated(state, "id", g_variant_new_string("no-such-serpent"));
	bad[2] = mutated(state, "health", g_variant_new_uint32(99999));
	bad[3] = mutated(state, "max-health", g_variant_new_uint32(0));
	bad[4] = mutated(state, "rise-left", g_variant_new_double(-1.0));
	bad[5] = mutated(state, "reach", g_variant_new_double(0.0));
	bad[6] = mutated(state, "slain", g_variant_new_boolean(TRUE));
	bad[7] = mutated(state, "taggers", g_variant_new_parsed("@a{su} {'': uint32 5}"));
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;
		LfSerpentFight *back;

		back = lf_serpent_fight_new_from_state(catalogue, bad[i], &error);
		g_assert_null(back);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_variant_unref(bad[i]);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/serpent-fight/rise", test_rise);
	g_test_add_func("/serpent-fight/damage", test_damage);
	g_test_add_func("/serpent-fight/strikes", test_strikes);
	g_test_add_func("/serpent-fight/arrival-and-pause", test_arrival_and_pause);
	g_test_add_func("/serpent-fight/expiry", test_expiry);
	g_test_add_func("/serpent-fight/contributions", test_contributions);
	g_test_add_func("/serpent-fight/group-scaling", test_group_scaling);
	g_test_add_func("/serpent-fight/state", test_state);
	g_test_add_func("/serpent-fight/state-refusals", test_state_refusals);

	return g_test_run();
}
