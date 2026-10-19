/*
 * test-big-content-sea.c - the offline sea serpent on M15's sea (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: test-sea.c's synthetic coast and harbour (included with its
 * main renamed).  Covered: a serpent only under a ship at the helm
 * (summoned with none: refused), rising near the ship and untouchable
 * while it rises, the harpoon (a level's damage, its cooldown, out of
 * reach), the strikes on the hull on the serpent's own pace and a hull
 * that is never sunk by one, the crew's harpoons, the slaying with its
 * reward, the dive when its time runs out, the scheduler drawing a
 * serpent only while a ship sails deep water, and the saved fight; and
 * a realm serpent's strike taking the ship's hull the same way.
 */

#include <librefall.h>

gint lf_test_sea_main(gint argc, gchar **argv);
#define main lf_test_sea_main
#include "test-sea.c"
#undef main

/* the serpent adds its own Spy; the sea fixture's Se is ours */
typedef struct {
	GString *kinds;
} Kinds;

static gboolean
on_kind(
	LfHookEvent *event,
	gpointer     user_data
){
	g_string_append_printf(((Kinds *)user_data)->kinds, "%s:%s;", lf_hook_event_get_string(event, "kind"),
	                       lf_hook_event_get_string(event, "id"));
	return FALSE;
}

/* a sloop of the player's at the helm in the open sea south of the town */
static guint
sail_out(
	Se *t,
	LfShip **out_ship
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfShip) boat = NULL;
	gdouble x;
	gdouble z;
	guint id;

	boat = lf_ship_new(table(), LF_SHIP_CLASS_SLOOP, "Wavecutter");
	id = lf_sea_own_ship(t->sea, boat, &error);
	g_assert_no_error(error);
	g_assert_true(lf_sea_berth_ship(t->sea, id, "100,200", 0, &error));
	stand_at(t, LF_HARBOUR_PLACE_QUAY, 0);
	g_assert_true(lf_sea_board(t->sea, id, &error));
	g_assert_no_error(error);
	x = (gdouble)LF_TS_TOWN_X * 32768.0 + 16384.0;
	z = (gdouble)(499 - (LF_TS_TOWN_Y + 1)) * 32768.0 + 8000.0;
	g_assert_true(lf_sea_place_ship(t->sea, id, x, z, 0.0, &error));
	g_assert_no_error(error);
	ticks(t, 1);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, id);
	g_assert_cmpint(lf_sea_get_player_region(t->sea), >=, LF_SEA_REGION_DEEP);
	*out_ship = lf_sea_find_ship(t->sea, id);
	return id;
}

static void
bc_on(Se *t)
{
	g_object_set(t->world.config, "bigcontent-enabled", TRUE, NULL);
	lf_entity_set_level(LF_ENTITY(t->player), 10);
}

static LfBigContent *
bcontent(Se *t)
{
	LfBigContent *bc;

	bc = lf_big_content_get_for_session(t->session);
	g_assert_nonnull(bc);
	return bc;
}

static void
test_serpent_fight(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBigContent *bc;
	LfSerpentFight *serpent;
	LfShip *ship;
	Kinds kinds;
	guint hook;
	guint id;
	gdouble x;
	gdouble z;
	gdouble hull;
	gint gold;
	guint dealt;

	(void)data;
	bc = bcontent(t);
	kinds.kinds = g_string_new(NULL);
	hook = lf_hook_bus_connect_full(t->world.hooks, LF_HOOK_BIG_CONTENT_EVENT, "test", on_kind, &kinds, NULL, 0);

	/* off, and without a ship at the helm: refused */
	g_assert_false(lf_big_content_summon_serpent(bc, "tide-wyrm", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	bc_on(t);
	g_assert_false(lf_big_content_summon_serpent(bc, "tide-wyrm", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_summon_serpent(bc, "no-such-serpent", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- it rises beside the ship (sailed out with the content off: the
	 * session's seed is random here, and the serpents' own windows could
	 * raise one on the first tick in deep water) --- */
	g_object_set(t->world.config, "bigcontent-enabled", FALSE, NULL);
	id = sail_out(t, &ship);
	bc_on(t);
	g_assert_true(lf_big_content_summon_serpent(bc, "tide-wyrm", &error));
	g_assert_no_error(error);
	serpent = lf_big_content_get_serpent(bc);
	g_assert_nonnull(serpent);
	g_assert_cmpuint(lf_serpent_fight_get_max_health(serpent), ==, 2400);
	g_assert_cmpint(lf_serpent_fight_get_phase(serpent), ==, LF_SERPENT_PHASE_RISING);
	lf_serpent_fight_get_position(serpent, &x, &z);
	g_assert_cmpfloat(hypot(x - ship->world_x, z - ship->world_z) / LF_SHIP_DF_UNITS_PER_METRE, <, 70.0);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "rises"));
	g_assert_nonnull(strstr(kinds.kinds->str, "serpent-risen:tide-wyrm;"));
	/* one at a time */
	g_assert_false(lf_big_content_summon_serpent(bc, "abyssal-leviathan", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- untouchable while it rises, then a level's worth of harpoon, with a cooldown --- */
	g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_big_content_update(bc, 2.6);
	g_assert_cmpint(lf_serpent_fight_get_phase(serpent), ==, LF_SERPENT_PHASE_SURFACED);
	dealt = lf_big_content_harpoon(bc, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(dealt, ==, 30 + 3 * 10);
	g_assert_cmpuint(lf_serpent_fight_get_health(serpent), ==, 2400 - dealt);
	g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_big_content_update(bc, LF_BIG_CONTENT_HARPOON_SECONDS + 0.1);
	g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, dealt);
	g_assert_cmpstr(lf_serpent_fight_get_name(serpent), ==, "The Tide Wyrm");

	/* out of reach: the ship is far from it */
	{
		LfSerpentFight *far_one;

		far_one = serpent;
		lf_serpent_fight_set_position(far_one, x + 40.0 * 500.0, z);
		lf_big_content_update(bc, LF_BIG_CONTENT_HARPOON_SECONDS + 0.1);
		g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, 0);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		lf_serpent_fight_set_position(far_one, x, z);
	}

	/* --- the strikes: 24 hull every six seconds, never sinking her --- */
	hull = ship->hull;
	lf_big_content_update(bc, 1.0);
	g_assert_cmpfloat(ship->hull, ==, hull);
	lf_big_content_update(bc, 6.1);
	g_assert_cmpfloat(ship->hull, ==, hull - 24.0);
	ship->hull = 10.0;
	lf_big_content_update(bc, 6.5);
	g_assert_cmpfloat(ship->hull, ==, 1.0);
	lf_big_content_update(bc, 6.5);
	g_assert_cmpfloat(ship->hull, ==, 1.0);
	g_assert_cmpint(ship->state, !=, LF_SHIP_STATE_WRECKED);

	/* --- the crew's harpoons deal damage by the hand, in reach --- */
	ship->hull = 100.0;
	ship->crew = 3;
	{
		guint before;

		before = lf_serpent_fight_get_health(serpent);
		lf_big_content_update(bc, 1.0);
		g_assert_cmpuint(before - lf_serpent_fight_get_health(serpent), ==, 9);
	}
	ship->crew = 0;

	/* --- the realm's serpent strikes the ship the same way --- */
	g_assert_true(lf_big_content_apply_serpent_strike(bc, 30));
	g_assert_cmpfloat(ship->hull, ==, 70.0);
	g_assert_true(lf_big_content_apply_serpent_strike(bc, 500));
	g_assert_cmpfloat(ship->hull, ==, 1.0);

	/* --- the kill: by harpoons; the reward, the clear, the point --- */
	ship->hull = 100000.0;
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_object_set(t->world.config, "bigcontent-party-size", 1, NULL);
	{
		guint guard;

		for (guard = 0; guard < 200 && lf_serpent_fight_get_phase(serpent) != LF_SERPENT_PHASE_SLAIN; guard++) {
			lf_big_content_update(bc, LF_BIG_CONTENT_HARPOON_SECONDS + 0.05);
			(void)lf_big_content_harpoon(bc, NULL);
			ship->hull = 100000.0;
		}
	}
	g_assert_cmpint(lf_serpent_fight_get_phase(serpent), ==, LF_SERPENT_PHASE_SLAIN);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + 80 * 10);
	g_assert_cmpuint(lf_content_ledger_get_clears(lf_big_content_get_ledger(bc), "serpent:tide-wyrm"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(lf_big_content_get_ledger(bc)), ==, 2);
	g_assert_nonnull(strstr(kinds.kinds->str, "serpent-slain:tide-wyrm;"));
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "slain"));
	/* a slain serpent strikes nobody and cannot be harpooned again */
	hull = ship->hull;
	lf_big_content_update(bc, 30.0);
	g_assert_cmpfloat(ship->hull, ==, hull);
	g_assert_cmpuint(lf_big_content_harpoon(bc, &error), ==, 0);
	g_clear_error(&error);

	lf_hook_bus_disconnect(t->world.hooks, hook);
	g_string_free(kinds.kinds, TRUE);
	(void)id;
}

static void
test_serpent_expiry_and_scheduler(
	Se            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBigContent *bc;
	LfShip *ship;
	guint id;
	guint i;

	(void)data;
	bc = bcontent(t);
	/* out to sea with the content off (the random seed's own windows), then on */
	id = sail_out(t, &ship);
	bc_on(t);

	/* summoned, and it dives for good after its 45 minutes */
	g_assert_true(lf_big_content_summon_serpent(bc, "tide-wyrm", &error));
	lf_big_content_update(bc, 3.0);
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 44.0 * 60.0);
	lf_big_content_update(bc, 0.1);
	g_assert_cmpint(lf_serpent_fight_get_phase(lf_big_content_get_serpent(bc)), ==, LF_SERPENT_PHASE_SURFACED);
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 2.0 * 60.0);
	lf_big_content_update(bc, 0.1);
	g_assert_cmpint(lf_serpent_fight_get_phase(lf_big_content_get_serpent(bc)), ==, LF_SERPENT_PHASE_GONE);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "dives"));
	g_assert_cmpuint(lf_content_ledger_get_clears(lf_big_content_get_ledger(bc), "serpent:tide-wyrm"), ==, 0);

	/* the saved fight: health and place survive a round trip */
	{
		g_autoptr(GVariant) saved = NULL;
		g_autoptr(GVariant) again = NULL;

		lf_big_content_reset(bc);
		g_assert_null(lf_big_content_get_serpent(bc));
		g_assert_true(lf_big_content_summon_serpent(bc, "abyssal-leviathan", &error));
		lf_big_content_update(bc, 3.0);
		g_assert_cmpuint(lf_big_content_harpoon(bc, &error), >, 0);
		saved = lf_big_content_save_state(bc);
		lf_big_content_reset(bc);
		g_assert_null(lf_big_content_get_serpent(bc));
		g_assert_true(lf_big_content_restore_state(bc, saved, &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_big_content_get_serpent(bc));
		g_assert_cmpuint(lf_serpent_fight_get_health(lf_big_content_get_serpent(bc)), ==, 9000 - (30 + 3 * 10));
		again = lf_big_content_save_state(bc);
		if (!g_variant_equal(saved, again))
			g_error("saved %s\nagain %s", g_variant_print(saved, TRUE), g_variant_print(again, TRUE));
	}
	lf_big_content_reset(bc);

	/* the scheduler draws a serpent only while a ship sails deep water: a long
	 * time at the helm raises one, the same on every run of the seed */
	g_assert_null(lf_big_content_get_serpent(bc));
	for (i = 0; i < 24 * 120 && lf_big_content_get_serpent(bc) == NULL; i++) {
		lf_world_time_raise_time(lf_session_get_world_time(t->session), 3600.0);
		lf_big_content_update(bc, 0.1);
	}
	g_assert_nonnull(lf_big_content_get_serpent(bc));
	g_test_message("a serpent after %u hours", i);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "rises"));
	(void)id;
}

static void
test_serpent_ashore(
	Se            *t,
	gconstpointer  data
){
	LfBigContent *bc;
	guint i;

	(void)data;
	bc = bcontent(t);
	bc_on(t);

	/* a month on the quay, windows come and go: no serpent without a ship at the helm */
	for (i = 0; i < 24 * 90; i++) {
		lf_world_time_raise_time(lf_session_get_world_time(t->session), 3600.0);
		lf_big_content_update(bc, 0.1);
	}
	g_assert_null(lf_big_content_get_serpent(bc));
	/* off: not even at the helm */
	{
		LfShip *ship;

		g_object_set(t->world.config, "bigcontent-serpents", FALSE, NULL);
		sail_out(t, &ship);
		for (i = 0; i < 24 * 200; i++) {
			lf_world_time_raise_time(lf_session_get_world_time(t->session), 3600.0);
			lf_big_content_update(bc, 0.1);
		}
		g_assert_null(lf_big_content_get_serpent(bc));
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Se, NULL, se_setup, func, se_teardown)
	ADD("/big-content-sea/serpent-fight", test_serpent_fight);
	ADD("/big-content-sea/serpent-expiry-scheduler", test_serpent_expiry_and_scheduler);
	ADD("/big-content-sea/serpent-ashore", test_serpent_ashore);
#undef ADD

	return g_test_run();
}
