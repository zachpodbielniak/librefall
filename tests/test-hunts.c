/*
 * test-hunts.c - hunts: prey, signs, torment, ambush, rewards (M13, U13.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the rule cases need no session; the session cases use the
 * synthetic world (fixtures/lf-test-session.c, fixtures/lf-test-m3.c)
 * with a seeded session and hunts.enabled.  Covered: prey generation
 * per difficulty (seeded: the level, rank, powers and the naming rule),
 * the sign geometry and the narrowing area, the torment schedule, the
 * ambush roll and blow, the rewards per difficulty; the board (seeded
 * offers, the place, taking one, refusals); the walk that finds signs
 * (the pins, the reveal) and the rumours; the torment run on the game
 * clock (minions, curses on the formulas, theft); the ambush when
 * tracking close and the stand at the lair; kills at every difficulty
 * and their rewards; a revenant as prey (killed and spared); abandon and
 * the nightmare death; the vendor; the state round trip, its refusals
 * and a save game; lf.hunts from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Rules
 * ========================================================================= */

static void
test_prey_per_difficulty(void)
{
	LfHuntDifficulty difficulty;
	guint32 seed;

	for (difficulty = LF_HUNT_DIFFICULTY_NORMAL; difficulty <= LF_HUNT_DIFFICULTY_NIGHTMARE; difficulty++) {
		for (seed = 1; seed < 60; seed++) {
			g_autoptr(LfPrey) prey = lf_prey_new(seed * 7919u, 7, "Orc", FALSE, 6, difficulty);
			g_autoptr(LfPrey) again = lf_prey_new(seed * 7919u, 7, "Orc", FALSE, 6, difficulty);
			g_autofree gchar *rule = NULL;

			/* --- seeded: the same seed, the same prey --- */
			g_assert_cmpstr(lf_prey_get_name(prey), ==, lf_prey_get_name(again));
			g_assert_cmpuint(lf_prey_get_affixes(prey), ==, lf_prey_get_affixes(again));
			/* --- the special foes' naming rule --- */
			rule = lf_foe_make_name(lf_prey_get_rank(prey), lf_prey_get_affixes(prey), FALSE, seed * 7919u);
			g_assert_cmpstr(lf_prey_get_name(prey), ==, rule);
			g_assert_nonnull(strstr(lf_prey_get_name(prey), " the "));
			/* --- strength by difficulty --- */
			g_assert_cmpint(lf_prey_get_level(prey), ==, lf_hunt_prey_level(6, difficulty));
			g_assert_cmpint(lf_prey_get_rank(prey), ==, lf_hunt_prey_rank(difficulty));
			g_assert_cmpuint(lf_foe_affixes_count(lf_prey_get_affixes(prey)), ==,
			                 lf_hunt_prey_affix_count(lf_prey_get_level(prey), difficulty));
			g_assert_cmpint(lf_prey_get_difficulty(prey), ==, difficulty);
			g_assert_cmpuint(lf_prey_get_revenant_id(prey), ==, 0);
		}
	}
	g_assert_cmpint(lf_hunt_prey_level(6, LF_HUNT_DIFFICULTY_NORMAL), ==, 7);
	g_assert_cmpint(lf_hunt_prey_level(6, LF_HUNT_DIFFICULTY_HARD), ==, 9);
	g_assert_cmpint(lf_hunt_prey_level(6, LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 11);
	g_assert_cmpint(lf_hunt_prey_level(99, LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 100);
	g_assert_cmpint(lf_hunt_prey_rank(LF_HUNT_DIFFICULTY_NORMAL), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpint(lf_hunt_prey_rank(LF_HUNT_DIFFICULTY_NIGHTMARE), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpuint(lf_hunt_prey_affix_count(5, LF_HUNT_DIFFICULTY_NORMAL), ==, 0);
	g_assert_cmpuint(lf_hunt_prey_affix_count(5, LF_HUNT_DIFFICULTY_HARD), ==, 1);
	g_assert_cmpuint(lf_hunt_prey_affix_count(5, LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 2);
	g_assert_cmpuint(lf_hunt_prey_affix_count(30, LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 3);
	g_assert_cmpfloat(lf_hunt_health_scale(LF_HUNT_DIFFICULTY_NIGHTMARE), >,
	                  lf_hunt_health_scale(LF_HUNT_DIFFICULTY_HARD));
	g_assert_cmpfloat(lf_hunt_damage_scale(LF_HUNT_DIFFICULTY_HARD), >,
	                  lf_hunt_damage_scale(LF_HUNT_DIFFICULTY_NORMAL));

	/* --- a different seed, mostly a different name --- */
	{
		g_autoptr(GHashTable) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

		for (seed = 0; seed < 50; seed++) {
			g_autoptr(LfPrey) prey = lf_prey_new(seed, 7, "Orc", TRUE, 3, LF_HUNT_DIFFICULTY_NORMAL);

			g_hash_table_add(names, g_strdup(lf_prey_get_name(prey)));
		}
		g_assert_cmpuint(g_hash_table_size(names), >, 20);
	}
}

static void
test_prey_state(void)
{
	g_autoptr(LfPrey) prey = lf_prey_new(4242, 7, "Orc", FALSE, 8, LF_HUNT_DIFFICULTY_NIGHTMARE);
	g_autoptr(LfPrey) revenant = lf_prey_new_revenant(3, 99, "Grushnak the Butcher", 7, "Orc", FALSE, 9,
	                                                  LF_FOE_RANK_ELITE, LF_HUNT_DIFFICULTY_HARD);
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) other = NULL;
	g_autoptr(LfPrey) back = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;

	state = lf_prey_save_state(prey);
	back = lf_prey_new_from_state(state, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_prey_get_name(back), ==, lf_prey_get_name(prey));
	g_assert_cmpuint(lf_prey_get_affixes(back), ==, lf_prey_get_affixes(prey));
	g_assert_cmpint(lf_prey_get_level(back), ==, lf_prey_get_level(prey));
	g_assert_cmpint(lf_prey_get_difficulty(back), ==, LF_HUNT_DIFFICULTY_NIGHTMARE);
	g_clear_pointer(&back, lf_prey_unref);
	g_clear_pointer(&state, g_variant_unref);
	state = lf_prey_save_state(revenant);
	back = lf_prey_new_from_state(state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_prey_get_revenant_id(back), ==, 3);
	g_assert_cmpstr(lf_prey_get_name(back), ==, "Grushnak the Butcher");
	g_assert_cmpint(lf_prey_get_rank(back), ==, LF_FOE_RANK_ELITE);
	g_clear_pointer(&back, lf_prey_unref);

	/* --- refusals --- */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "difficulty", "s", "impossible");
	other = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_null(lf_prey_new_from_state(other, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&other, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "seed");
	other = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_null(lf_prey_new_from_state(other, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		/* a floating value is never sunk by a (transfer none) reader */
		g_autoptr(GVariant) not_a_record = g_variant_ref_sink(g_variant_new_string("prey"));

		g_assert_null(lf_prey_new_from_state(not_a_record, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_sign_rules(void)
{
	LfHuntDifficulty difficulty;
	guint32 seed;

	g_assert_cmpuint(lf_hunt_signs_needed(LF_HUNT_DIFFICULTY_NORMAL), ==, 3);
	g_assert_cmpuint(lf_hunt_signs_needed(LF_HUNT_DIFFICULTY_HARD), ==, 4);
	g_assert_cmpuint(lf_hunt_signs_needed(LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 5);
	for (seed = 0; seed < 100; seed++) {
		gdouble dx;
		gdouble dz;
		gdouble metres;
		gdouble last;
		guint i;

		/* --- the lair: within its band of the board --- */
		lf_hunt_lair_offset(seed, &dx, &dz);
		metres = sqrt(dx * dx + dz * dz) / LF_HUNT_WORLD_UNITS_PER_METRE;
		g_assert_cmpfloat(metres, >=, LF_HUNT_LAIR_MIN_METRES - 0.01);
		g_assert_cmpfloat(metres, <=, LF_HUNT_LAIR_MAX_METRES + 0.01);

		/* --- each sign nearer the lair, the area shrinking --- */
		last = metres * 2.0;
		for (i = 0; i < 5; i++) {
			gdouble x;
			gdouble z;
			gdouble to_lair;

			lf_hunt_sign_position(seed, i, 0.0, 0.0, dx, dz, &x, &z);
			to_lair = sqrt((x - dx) * (x - dx) + (z - dz) * (z - dz)) / LF_HUNT_WORLD_UNITS_PER_METRE;
			g_assert_cmpfloat(to_lair, <, last);
			g_assert_cmpfloat(to_lair, <=, metres * pow(LF_HUNT_SIGN_SHRINK, i + 1) * 1.02);
			last = to_lair;
			g_assert_cmpfloat(lf_hunt_search_radius(metres, i + 1, 5), <, lf_hunt_search_radius(metres, i, 5));
		}
		g_assert_cmpfloat(lf_hunt_search_radius(metres, 5, 5), ==, 0.0);
	}

	/* --- kinds: the last sign is its kill --- */
	for (difficulty = LF_HUNT_DIFFICULTY_NORMAL; difficulty <= LF_HUNT_DIFFICULTY_NIGHTMARE; difficulty++) {
		guint needed = lf_hunt_signs_needed(difficulty);

		for (seed = 0; seed < 20; seed++) {
			g_assert_cmpint(lf_hunt_sign_kind(seed, needed - 1, needed), ==, LF_HUNT_SIGN_REMAINS);
			g_assert_cmpint(lf_hunt_sign_kind(seed, 0, needed), !=, LF_HUNT_SIGN_RUMOUR);
		}
	}

	/* --- bearings and words --- */
	g_assert_cmpstr(lf_hunt_bearing(1.0, 0.0), ==, "east");
	g_assert_cmpstr(lf_hunt_bearing(0.0, 5.0), ==, "north");
	g_assert_cmpstr(lf_hunt_bearing(-3.0, -3.0), ==, "south-west");
	g_assert_cmpstr(lf_hunt_bearing(0.0, 0.0), ==, "here");
	{
		g_autoptr(LfPrey) prey = lf_prey_new(5, 7, "Orc", FALSE, 3, LF_HUNT_DIFFICULTY_NORMAL);
		LfHuntSignKind kind;

		for (kind = LF_HUNT_SIGN_TRACKS; kind <= LF_HUNT_SIGN_RUMOUR; kind++) {
			g_autofree gchar *text = lf_hunt_make_sign_text(prey, kind, 1, "north-east");
			g_autofree gchar *close = lf_hunt_make_sign_text(prey, kind, 1, "here");

			g_assert_true(g_str_has_prefix(text, lf_hunt_sign_kind_get_label(kind)));
			g_assert_nonnull(strstr(text, "north-east"));
			g_assert_null(strstr(text, "%s"));
			g_assert_nonnull(strstr(close, "close"));
		}
	}
}

static void
test_torment_schedule(void)
{
	guint32 seed;
	guint counts[4] = { 0, 0, 0, 0 };
	guint i;

	/* --- normal: never --- */
	g_assert_cmpuint(lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_NORMAL, 3, 0), ==, 0);
	g_assert_cmpuint(lf_hunt_minion_count(LF_HUNT_DIFFICULTY_NORMAL), ==, 0);
	g_assert_cmpint(lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_NORMAL, 1000, 5), ==, 0);
	for (seed = 0; seed < 200; seed++) {
		for (i = 0; i < 6; i++) {
			guint64 hard = lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_HARD, seed, i);
			guint64 nightmare = lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_NIGHTMARE, seed, i);

			/* --- the schedule's windows, seeded --- */
			g_assert_cmpuint(hard, >=, 3 * 3600);
			g_assert_cmpuint(hard, <=, 5 * 3600);
			g_assert_cmpuint(nightmare, >=, 5400);
			g_assert_cmpuint(nightmare, <=, 9000);
			g_assert_cmpuint(hard, ==, lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_HARD, seed, i));
			g_assert_cmpint(lf_hunt_torment_kind(LF_HUNT_DIFFICULTY_HARD, seed, i), ==,
			                lf_hunt_torment_kind(LF_HUNT_DIFFICULTY_HARD, seed, i));
			counts[lf_hunt_torment_kind(LF_HUNT_DIFFICULTY_NIGHTMARE, seed, i)]++;
		}
	}
	/* every torment shows up, minions most */
	for (i = 0; i < 4; i++)
		g_assert_cmpuint(counts[i], >, 0);
	g_assert_cmpuint(counts[LF_HUNT_TORMENT_MINIONS], >, counts[LF_HUNT_TORMENT_THEFT]);
	g_assert_cmpuint(lf_hunt_minion_count(LF_HUNT_DIFFICULTY_NIGHTMARE), ==, 3);
	g_assert_cmpint(lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_HARD, 1000, 5), ==, 50);
	g_assert_cmpint(lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_NIGHTMARE, 1000, 5), ==, 100);
	g_assert_cmpint(lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_NIGHTMARE, 100000, 5), ==, 200);
	g_assert_cmpint(lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_HARD, 0, 5), ==, 0);
}

static void
test_ambush_and_rewards(void)
{
	LfHuntDifficulty difficulty;
	gint last_marks;
	gint last_gold;

	/* --- the roll: about its per mille over many seeds --- */
	for (difficulty = LF_HUNT_DIFFICULTY_NORMAL; difficulty <= LF_HUNT_DIFFICULTY_NIGHTMARE; difficulty++) {
		guint hits = 0;
		guint32 seed;

		for (seed = 0; seed < 4000; seed++)
			if (lf_hunt_ambush_roll(difficulty, seed, 0))
				hits++;
		g_assert_cmpint(ABS((gint)hits - lf_hunt_ambush_per_mille(difficulty) * 4), <, 160);
	}
	g_assert_cmpint(lf_hunt_ambush_blow(LF_HUNT_DIFFICULTY_NORMAL, 100), ==, 5);
	g_assert_cmpint(lf_hunt_ambush_blow(LF_HUNT_DIFFICULTY_NIGHTMARE, 100), ==, 15);
	g_assert_cmpint(lf_hunt_ambush_blow(LF_HUNT_DIFFICULTY_HARD, 3), ==, 1);

	/* --- rewards: better at every step up --- */
	last_marks = 0;
	last_gold = 0;
	for (difficulty = LF_HUNT_DIFFICULTY_NORMAL; difficulty <= LF_HUNT_DIFFICULTY_NIGHTMARE; difficulty++) {
		gint marks = lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_SLAIN, 0);
		gint gold = lf_hunt_reward_gold(difficulty, 10);

		g_assert_cmpint(marks, >, last_marks);
		g_assert_cmpint(gold, >, last_gold);
		g_assert_cmpint(lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_SPARED, 0), ==, marks / 2);
		g_assert_cmpint(lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_ABANDONED, 0), ==, 0);
		g_assert_cmpint(lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_FAILED, 3), ==, 0);
		g_assert_cmpint(lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_SLAIN, 2), ==, marks + 10);
		last_marks = marks;
		last_gold = gold;
	}
	g_assert_cmpint(lf_hunt_reward_tier(LF_HUNT_DIFFICULTY_NORMAL), ==, LF_ITEM_TIER_RARE);
	g_assert_cmpint(lf_hunt_reward_tier(LF_HUNT_DIFFICULTY_HARD), ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpint(lf_hunt_reward_tier(LF_HUNT_DIFFICULTY_NIGHTMARE), ==, LF_ITEM_TIER_LEGENDARY);
	g_assert_cmpuint(lf_hunt_vendor_get_count(), >=, 4);
	g_assert_cmpint(lf_hunt_vendor_get_cost(0), >, 0);
	g_assert_null(lf_hunt_vendor_get_label(99));
	g_assert_cmpint(lf_hunt_vendor_get_cost(99), ==, -1);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfHunts   *hunts;
	guint      started;
	guint      ended;
	gchar     *last_outcome;
	gchar     *last_tier;
	gint64     last_currency;
	gint64     last_gold;
	guint      signs;
	guint      revealed;
	guint      tormented;
	guint      ambushed;
	guint      stood;
} Fx;

static gboolean
on_started_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->started++;
	g_assert_nonnull(lf_hook_event_get_string(event, "name"));
	g_assert_nonnull(lf_hook_event_get_string(event, "difficulty"));
	g_assert_cmpint(lf_hook_event_get_int(event, "id", 0), >, 0);
	g_assert_cmpint(lf_hook_event_get_int(event, "signs", 0), >=, 3);
	return FALSE;
}

static gboolean
on_ended_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->ended++;
	g_free(f->last_outcome);
	f->last_outcome = g_strdup(lf_hook_event_get_string(event, "outcome"));
	g_free(f->last_tier);
	f->last_tier = g_strdup(lf_hook_event_get_string(event, "tier"));
	f->last_currency = lf_hook_event_get_int(event, "currency", -1);
	f->last_gold = lf_hook_event_get_int(event, "gold", -1);
	return FALSE;
}

static void
on_sign(
	LfHunts        *hunts,
	LfPrey         *prey,
	LfHuntSignKind  kind,
	guint           index,
	const gchar    *text,
	gpointer        user_data
){
	(void)hunts;
	(void)prey;
	(void)kind;
	(void)index;
	g_assert_nonnull(text);
	((Fx *)user_data)->signs++;
}

static void
on_revealed(
	LfHunts  *hunts,
	LfPrey   *prey,
	gpointer  user_data
){
	(void)hunts;
	(void)prey;
	((Fx *)user_data)->revealed++;
}

static void
on_tormented(
	LfHunts       *hunts,
	LfPrey        *prey,
	LfHuntTorment  torment,
	const gchar   *text,
	gpointer       user_data
){
	(void)hunts;
	(void)prey;
	(void)torment;
	g_assert_nonnull(text);
	((Fx *)user_data)->tormented++;
}

static void
on_ambushed(
	LfHunts  *hunts,
	LfPrey   *prey,
	LfEnemy  *enemy,
	gpointer  user_data
){
	(void)hunts;
	(void)prey;
	(void)enemy;
	((Fx *)user_data)->ambushed++;
}

static void
on_stood(
	LfHunts  *hunts,
	LfPrey   *prey,
	LfEnemy  *enemy,
	gpointer  user_data
){
	(void)hunts;
	(void)prey;
	(void)enemy;
	((Fx *)user_data)->stood++;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 11, "saves-dir", saves, "foes-min-level", 1,
	             "hunts-enabled", TRUE, "hunts-board-anywhere", TRUE, "foes-revenant-return-chance", 0,
	             "foes-revenant-flee-chance", 0, "foes-revenant-lairs", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->hunts = lf_hunts_get_for_session(f->session);
	g_assert_nonnull(f->hunts);
	g_assert_true(lf_hunts_attach(f->session) == f->hunts);
	g_assert_true(lf_hunts_get_session(f->hunts) == f->session);
	g_assert_null(lf_hunts_get_prey(f->hunts));
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_HUNT_STARTED, "test", on_started_hook, f, NULL, 0);
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_HUNT_ENDED, "test", on_ended_hook, f, NULL, 0);
	g_signal_connect(f->hunts, "sign-found", G_CALLBACK(on_sign), f);
	g_signal_connect(f->hunts, "revealed", G_CALLBACK(on_revealed), f);
	g_signal_connect(f->hunts, "tormented", G_CALLBACK(on_tormented), f);
	g_signal_connect(f->hunts, "ambushed", G_CALLBACK(on_ambushed), f);
	g_signal_connect(f->hunts, "stood", G_CALLBACK(on_stood), f);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_hook_bus_disconnect_owner(f->world.hooks, "test");
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_free(f->last_outcome);
	g_free(f->last_tier);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static void
pass_time(
	Fx      *f,
	guint64  seconds
){
	LfWorldTime *time;

	time = lf_session_get_world_time(f->session);
	lf_world_time_from_seconds(time, lf_world_time_to_seconds(time) + seconds);
}

static guint64
now(Fx *f)
{
	return lf_world_time_to_seconds(lf_session_get_world_time(f->session));
}

/* takes offer @index at @difficulty */
static LfPrey *
take(
	Fx               *f,
	guint             index,
	LfHuntDifficulty  difficulty
){
	g_autoptr(GError) error = NULL;
	LfPrey *prey;

	prey = lf_hunts_accept(f->hunts, index, difficulty, &error);
	g_assert_no_error(error);
	g_assert_nonnull(prey);
	return prey;
}

/* outside, at the town's pixel */
static LfStreamingPlan *
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	return lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
}

/* the player stands at a world position (outside) */
static void
stand_at(
	Fx              *f,
	LfStreamingPlan *plan,
	gdouble          x,
	gdouble          z
){
	gfloat here[3];
	gfloat feet[3];

	lf_entity_get_position(player(f), here);
	lf_streaming_plan_world_to_engine(plan, x, z, feet);
	feet[1] = here[1];
	lf_entity_set_position(player(f), feet);
}

/* the prey's foe killed by the player */
static void
kill_prey(
	Fx      *f,
	LfEnemy *enemy
){
	lf_entity_damage(LF_ENTITY(enemy), lf_entity_get_health(LF_ENTITY(enemy)) + 1000, LF_DAMAGE_SOURCE_MELEE,
	                 player(f));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
}

/* =========================================================================
 * The board
 * ========================================================================= */

/* counts a signal's emissions */
static void
count_calls(guint *count)
{
	(*count)++;
}

static void
test_board(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GPtrArray) after = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfPrey) hard = NULL;
	LfPrey *prey;
	guint i;

	(void)data;
	/* --- the place: anywhere (the option), else only taverns and guild halls --- */
	g_assert_true(lf_hunts_board_available(f->hunts));
	g_object_set(f->world.config, "hunts-board-anywhere", FALSE, NULL);
	g_assert_false(lf_hunts_board_available(f->hunts));
	/* gaps (G10): a town's bulletin board carries the hunters' notices: near it the board is there */
	{
		gfloat feet[3];
		guint requested = 0;
		gulong handler;

		handler = g_signal_connect_swapped(f->hunts, "board-requested", G_CALLBACK(count_calls), &requested);
		go_outside(f);
		lf_entity_get_position(player(f), feet);
		g_assert_false(lf_hunts_get_board_point(f->hunts, NULL));
		g_assert_false(lf_hunts_board_available(f->hunts));
		feet[0] += 1.5f;
		g_assert_true(lf_hunts_use_board(f->hunts, feet));
		g_assert_cmpuint(requested, ==, 1);
		g_assert_true(lf_hunts_board_available(f->hunts));
		feet[0] += 20.0f;
		lf_session_teleport_player(f->session, feet);
		g_assert_false(lf_hunts_board_available(f->hunts));
		g_object_set(f->world.config, "hunts-enabled", FALSE, NULL);
		g_assert_false(lf_hunts_use_board(f->hunts, feet));
		g_assert_cmpuint(requested, ==, 1);
		g_object_set(f->world.config, "hunts-enabled", TRUE, NULL);
		g_signal_handler_disconnect(f->hunts, handler);
	}
	g_object_set(f->world.config, "hunts-board-anywhere", TRUE, "hunts-enabled", FALSE, NULL);
	g_assert_false(lf_hunts_board_available(f->hunts));
	g_object_set(f->world.config, "hunts-enabled", TRUE, NULL);

	/* --- the day's offers: seeded, the same twice --- */
	offers = lf_hunts_list_board(f->hunts);
	again = lf_hunts_list_board(f->hunts);
	g_assert_cmpuint(offers->len, ==, LF_HUNTS_BOARD_PREY);
	for (i = 0; i < offers->len; i++) {
		LfPrey *a = (LfPrey *)g_ptr_array_index(offers, i);

		g_assert_cmpstr(lf_prey_get_name(a), ==, lf_prey_get_name((LfPrey *)g_ptr_array_index(again, i)));
		g_assert_cmpint(lf_prey_get_difficulty(a), ==, LF_HUNT_DIFFICULTY_NORMAL);
		g_assert_cmpint(lf_prey_get_mobile_id(a), !=, 146);
	}
	hard = lf_hunts_get_offer(f->hunts, 1, LF_HUNT_DIFFICULTY_HARD);
	g_assert_nonnull(hard);
	g_assert_cmpuint(lf_prey_get_seed(hard), ==, lf_prey_get_seed((LfPrey *)g_ptr_array_index(offers, 1)));
	g_assert_cmpint(lf_prey_get_rank(hard), ==, LF_FOE_RANK_CHAMPION);
	g_assert_null(lf_hunts_get_offer(f->hunts, 40, LF_HUNT_DIFFICULTY_HARD));

	/* --- a new day, a new board --- */
	pass_time(f, 86400);
	after = lf_hunts_list_board(f->hunts);
	g_assert_cmpuint(after->len, ==, LF_HUNTS_BOARD_PREY);
	g_assert_cmpuint(lf_prey_get_seed((LfPrey *)g_ptr_array_index(after, 0)), !=,
	                 lf_prey_get_seed((LfPrey *)g_ptr_array_index(offers, 0)));
	g_clear_pointer(&after, g_ptr_array_unref);

	/* --- taken: the hunt starts and the offer is gone --- */
	g_assert_null(lf_hunts_accept(f->hunts, 9, LF_HUNT_DIFFICULTY_NORMAL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	prey = take(f, 1, LF_HUNT_DIFFICULTY_HARD);
	g_assert_cmpuint(f->started, ==, 1);
	g_assert_true(lf_hunts_get_prey(f->hunts) == prey);
	g_assert_cmpint(lf_prey_get_difficulty(prey), ==, LF_HUNT_DIFFICULTY_HARD);
	g_assert_cmpuint(lf_hunts_get_hunt_id(f->hunts), ==, 1);
	g_assert_cmpuint(lf_hunts_get_signs_needed(f->hunts), ==, 4);
	g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 0);
	g_assert_false(lf_hunts_is_revealed(f->hunts));
	after = lf_hunts_list_board(f->hunts);
	g_assert_cmpuint(after->len, ==, LF_HUNTS_BOARD_PREY - 1);
	for (i = 0; i < after->len; i++)
		g_assert_cmpuint(lf_prey_get_seed((LfPrey *)g_ptr_array_index(after, i)), !=, lf_prey_get_seed(prey));
	g_assert_null(lf_hunts_accept(f->hunts, 0, LF_HUNT_DIFFICULTY_NORMAL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the lair: within its band of the board --- */
	{
		gdouble x;
		gdouble z;
		gdouble sx;
		gdouble sz;

		g_assert_true(lf_hunts_get_lair(f->hunts, &x, &z));
		g_assert_true(lf_hunts_get_next_sign(f->hunts, &sx, &sz));
		g_assert_cmpfloat(lf_hunts_get_search_radius(f->hunts), >, LF_HUNT_LAIR_MIN_METRES);
	}

	/* --- abandoned: gone, no rewards, refused twice --- */
	g_assert_true(lf_hunts_abandon(f->hunts, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f->ended, ==, 1);
	g_assert_cmpstr(f->last_outcome, ==, "abandoned");
	g_assert_cmpint(f->last_currency, ==, 0);
	g_assert_null(lf_hunts_get_prey(f->hunts));
	g_assert_false(lf_hunts_abandon(f->hunts, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* =========================================================================
 * Signs, the walk, the rumours
 * ========================================================================= */

/* the hunt's pin named @label exists; chosen when @chosen */
static gboolean
has_pin(
	Fx          *f,
	const gchar *label,
	gboolean     chosen
){
	g_autoptr(GPtrArray) pins = NULL;
	g_autofree gchar *name = NULL;
	LfMapPins *all;
	guint i;

	all = lf_map_pins_get_for_session(f->session);
	pins = lf_map_pins_list(all);
	name = g_strdup_printf("%s%s", LF_HUNTS_PIN_PREFIX, label);
	for (i = 0; i < pins->len; i++) {
		LfMapPin *pin = (LfMapPin *)g_ptr_array_index(pins, i);

		if (g_strcmp0(pin->name, name) == 0)
			return !chosen || lf_map_pins_get_chosen(all) == pin->id;
	}
	return FALSE;
}

static void
test_signs(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfStreamingPlan *plan;
	LfPrey *prey;
	gdouble last_radius;
	guint i;

	(void)data;
	prey = take(f, 0, LF_HUNT_DIFFICULTY_NORMAL);
	g_assert_true(has_pin(f, "next sign", TRUE));
	plan = go_outside(f);
	last_radius = lf_hunts_get_search_radius(f->hunts);

	/* --- a rumour once a day: gaps (G10), from a townsperson's "Any news?" (topic-asked) --- */
	{
		g_autoptr(LfHookEvent) asked = lf_hook_event_new(LF_HOOK_TOPIC_ASKED);
		g_autofree gchar *about = g_strdup_printf("About %s? ", lf_prey_get_name(prey));

		lf_hook_event_set_string(asked, "question", "where-am-i");
		lf_hook_event_set_string(asked, "answer", "You are in a town.");
		lf_hook_bus_emit(lf_session_get_hooks(f->session), asked);
		g_assert_cmpstr(lf_hook_event_get_string(asked, "answer"), ==, "You are in a town.");
		g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 0);
		lf_hook_event_set_string(asked, "question", "news");
		lf_hook_event_set_string(asked, "answer", "Nothing new.");
		lf_hook_bus_emit(lf_session_get_hooks(f->session), asked);
		g_assert_true(g_str_has_prefix(lf_hook_event_get_string(asked, "answer"), about));
		/* asked again the same day: the town's own news */
		lf_hook_event_set_string(asked, "answer", "Nothing new.");
		lf_hook_bus_emit(lf_session_get_hooks(f->session), asked);
		g_assert_cmpstr(lf_hook_event_get_string(asked, "answer"), ==, "Nothing new.");
	}
	g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 1);
	{
		LfHuntSignKind kind;

		g_assert_true(lf_hunts_get_sign(f->hunts, 0, &kind, NULL, NULL));
		g_assert_cmpint(kind, ==, LF_HUNT_SIGN_RUMOUR);
	}
	g_assert_false(lf_hunts_ask_rumour(f->hunts, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_hunts_get_search_radius(f->hunts), <, last_radius);
	last_radius = lf_hunts_get_search_radius(f->hunts);

	/* --- the walk: far from a sign nothing, at it the sign --- */
	for (i = 1; i < lf_hunts_get_signs_needed(f->hunts); i++) {
		gdouble x;
		gdouble z;

		g_assert_true(lf_hunts_get_next_sign(f->hunts, &x, &z));
		g_assert_false(lf_hunts_find_signs(f->hunts, x + 60.0 * LF_HUNT_WORLD_UNITS_PER_METRE, z));
		stand_at(f, plan, x + 5.0 * LF_HUNT_WORLD_UNITS_PER_METRE, z);
		lf_hunts_update(f->hunts, 0.016);
		g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, i + 1);
		if (i + 1 < lf_hunts_get_signs_needed(f->hunts)) {
			g_assert_cmpfloat(lf_hunts_get_search_radius(f->hunts), <, last_radius);
			last_radius = lf_hunts_get_search_radius(f->hunts);
			g_assert_true(has_pin(f, "next sign", TRUE));
		}
		g_assert_true(lf_hunts_get_sign(f->hunts, i, NULL, NULL, NULL));
	}
	g_assert_cmpuint(f->signs, ==, 3);

	/* --- revealed: the lair is the mark --- */
	g_assert_true(lf_hunts_is_revealed(f->hunts));
	g_assert_cmpuint(f->revealed, ==, 1);
	g_assert_cmpfloat(lf_hunts_get_search_radius(f->hunts), ==, 0.0);
	g_assert_false(lf_hunts_get_next_sign(f->hunts, NULL, NULL));
	g_assert_false(has_pin(f, "next sign", FALSE));
	g_assert_true(has_pin(f, lf_prey_get_name(prey), TRUE));
	g_assert_true(has_pin(f, "Remains 3", FALSE));
	g_assert_false(lf_hunts_ask_rumour(f->hunts, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	{
		g_auto(GStrv) lines = lf_hunts_describe(f->hunts);

		g_assert_nonnull(strstr(lines[0], lf_prey_get_name(prey)));
		g_assert_nonnull(strstr(lines[1], "Its lair"));
	}

	/* --- map marks off: no pins; the end clears ours --- */
	g_object_set(f->world.config, "hunts-map-marks", FALSE, NULL);
	name = g_strdup(lf_prey_get_name(prey));
	g_assert_true(lf_hunts_abandon(f->hunts, &error));
	g_assert_false(has_pin(f, name, FALSE));
	g_assert_cmpuint(lf_map_pins_get_count(lf_map_pins_get_for_session(f->session)), ==, 0);
}

/* =========================================================================
 * Torment
 * ========================================================================= */

static void
test_torment(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfPrey *prey;
	guint64 start;
	guint64 next;
	guint run;

	(void)data;
	/* --- normal: no torment --- */
	take(f, 0, LF_HUNT_DIFFICULTY_NORMAL);
	g_assert_cmpuint(lf_hunts_get_next_torment(f->hunts), ==, 0);
	lf_hunts_torment(f->hunts, &error);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_hunts_abandon(f->hunts, NULL));

	/* --- hard: on its schedule (in the dungeon: minions may stand) --- */
	start = now(f);
	prey = take(f, 1, LF_HUNT_DIFFICULTY_HARD);
	next = lf_hunts_get_next_torment(f->hunts);
	g_assert_cmpuint(next, ==, start + lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_HARD, lf_prey_get_seed(prey), 0));
	pass_time(f, next - now(f) - 60);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_cmpuint(lf_hunts_get_torment_count(f->hunts), ==, 0);
	entities = lf_session_get_entities(f->session);
	lf_entity_set_gold(player(f), 2000);
	for (run = 0; run < 6; run++) {
		LfHuntTorment expected;
		guint before;
		gint gold;
		gint stash;
		guint64 at;

		expected = lf_hunt_torment_kind(LF_HUNT_DIFFICULTY_HARD, lf_prey_get_seed(prey), run);
		before = lf_entity_manager_get_alive_count(entities);
		gold = lf_entity_get_gold(player(f));
		stash = lf_hunts_get_stash(f->hunts);
		pass_time(f, lf_hunts_get_next_torment(f->hunts) - now(f));
		at = now(f);
		lf_hunts_update(f->hunts, 0.016);
		g_assert_cmpuint(lf_hunts_get_torment_count(f->hunts), ==, run + 1);
		g_assert_cmpuint(f->tormented, ==, run + 1);
		g_assert_cmpuint(lf_hunts_get_next_torment(f->hunts), ==,
		                 at + lf_hunt_torment_interval(LF_HUNT_DIFFICULTY_HARD, lf_prey_get_seed(prey), run + 1));
		switch (expected) {
		case LF_HUNT_TORMENT_MINIONS:
			g_assert_cmpuint(lf_entity_manager_get_alive_count(entities), ==,
			                 before + lf_hunt_minion_count(LF_HUNT_DIFFICULTY_HARD));
			break;
		case LF_HUNT_TORMENT_HOBBLE: {
			LfHookEvent *event;

			g_assert_cmpuint(lf_hunts_get_curse_left(f->hunts, LF_HUNT_TORMENT_HOBBLE), ==, LF_HUNT_DEBUFF_SECONDS);
			event = lf_formula_hooks_begin(LF_HOOK_FORMULA_MOVE_SPEED);
			g_assert_nonnull(event);
			g_assert_cmpfloat(fabs(lf_formula_hooks_finish_double(event, 10.0) - 8.0), <, 1e-9);
			break;
		}
		case LF_HUNT_TORMENT_UNNERVE: {
			LfHookEvent *event;

			g_assert_cmpuint(lf_hunts_get_curse_left(f->hunts, LF_HUNT_TORMENT_UNNERVE), ==, LF_HUNT_DEBUFF_SECONDS);
			event = lf_formula_hooks_begin(LF_HOOK_FORMULA_TO_HIT);
			g_assert_nonnull(event);
			lf_hook_event_set_boolean(event, "player", TRUE);
			g_assert_cmpint(lf_formula_hooks_finish_int(event, 60), ==, 60 - LF_HUNT_UNNERVE_TO_HIT);
			break;
		}
		case LF_HUNT_TORMENT_THEFT:
		default:
			g_assert_cmpint(lf_entity_get_gold(player(f)), ==,
			                gold - lf_hunt_theft_amount(LF_HUNT_DIFFICULTY_HARD, gold, lf_prey_get_level(prey)));
			g_assert_cmpint(lf_hunts_get_stash(f->hunts), >, stash);
			break;
		}
	}

	/* --- curses run out on the clock --- */
	pass_time(f, LF_HUNT_DEBUFF_SECONDS + 1);
	g_assert_cmpuint(lf_hunts_get_curse_left(f->hunts, LF_HUNT_TORMENT_HOBBLE), ==, 0);
	g_assert_cmpuint(lf_hunts_get_curse_left(f->hunts, LF_HUNT_TORMENT_UNNERVE), ==, 0);

	/* --- hunts.torment off: the schedule waits --- */
	g_object_set(f->world.config, "hunts-torment", FALSE, NULL);
	g_assert_cmpuint(lf_hunts_get_next_torment(f->hunts), ==, 0);
	run = lf_hunts_get_torment_count(f->hunts);
	pass_time(f, 86400);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_cmpuint(lf_hunts_get_torment_count(f->hunts), ==, run);
}

/* =========================================================================
 * Ambush and the stand
 * ========================================================================= */

/* every sign found where it lies (the walk's own test is /hunts/signs:
 * walking to the last one would come close to the lair already) */
static void
reveal(Fx *f)
{
	while (!lf_hunts_is_revealed(f->hunts)) {
		gdouble x;
		gdouble z;

		g_assert_true(lf_hunts_get_next_sign(f->hunts, &x, &z));
		g_assert_true(lf_hunts_find_signs(f->hunts, x, z));
	}
}

/* gaps (G10): hunts.dungeon-lairs: the lair in the dungeon near it, the prey waiting inside */
static void
test_dungeon_lair(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) castle = NULL;
	g_auto(GStrv) lines = NULL;
	LfStreamingPlan *plan;
	LfArrivalPoint arrival;
	LfWorld *world;
	const gchar *name;
	gdouble x;
	gdouble z;
	gint mx;
	gint my;
	guint r;
	guint l;
	guint i;
	gboolean said;

	(void)data;
	plan = go_outside(f);
	(void)take(f, 0, LF_HUNT_DIFFICULTY_NORMAL);
	g_assert_false(lf_hunts_get_lair_dungeon(f->hunts, NULL, NULL, NULL));
	g_object_set(f->world.config, "hunts-dungeon-lairs", TRUE, NULL);
	reveal(f);
	g_assert_true(lf_hunts_get_lair_dungeon(f->hunts, &name, &mx, &my));
	g_assert_cmpstr(name, ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpint(mx, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(my, ==, LF_TS_DUNGEON_Y);
	/* the lair is the dungeon's pixel */
	g_assert_true(lf_hunts_get_lair(f->hunts, &x, &z));
	g_assert_cmpfloat_with_epsilon(x, LF_TS_DUNGEON_X * 32768.0 + 16384.0, 1.0);
	g_assert_cmpfloat_with_epsilon(z, (499 - LF_TS_DUNGEON_Y) * 32768.0 + 16384.0, 1.0);
	lines = lf_hunts_describe(f->hunts);
	said = FALSE;
	for (i = 0; lines[i] != NULL; i++)
		if (strstr(lines[i], "It lairs in " LF_TS_DUNGEON_NAME) != NULL)
			said = TRUE;
	g_assert_true(said);
	/* outside at the lair it does not stand */
	stand_at(f, plan, x, z);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_null(lf_hunts_get_prey_enemy(f->hunts));
	/* inside the dungeon it does, deep in it */
	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l, &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_nonnull(lf_hunts_get_prey_enemy(f->hunts));
	/* the option off: no dungeon */
	g_object_set(f->world.config, "hunts-dungeon-lairs", FALSE, NULL);
	g_assert_false(lf_hunts_get_lair_dungeon(f->hunts, NULL, NULL, NULL));
}

static void
test_ambush(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfStreamingPlan *plan;
	LfPrey *prey;
	LfEnemy *enemy;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gdouble x;
	gdouble z;
	gint health;
	gboolean ambush;

	(void)data;
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	prey = take(f, 2, LF_HUNT_DIFFICULTY_NIGHTMARE);
	plan = go_outside(f);
	reveal(f);
	g_assert_true(lf_hunts_get_lair(f->hunts, &x, &z));

	/* --- tracking close: the roll decides --- */
	ambush = lf_hunt_ambush_roll(LF_HUNT_DIFFICULTY_NIGHTMARE, lf_prey_get_seed(prey), 0);
	lf_entity_set_health(player(f), lf_entity_get_max_health(player(f)));
	health = lf_entity_get_health(player(f));
	stand_at(f, plan, x + 120.0 * LF_HUNT_WORLD_UNITS_PER_METRE, z);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_cmpuint(lf_hunts_get_ambush_attempts(f->hunts), ==, 1);
	enemy = lf_hunts_get_prey_enemy(f->hunts);
	if (ambush) {
		g_assert_nonnull(enemy);
		g_assert_cmpuint(f->ambushed, ==, 1);
		g_assert_cmpint(lf_entity_get_health(player(f)), ==,
		                health - lf_hunt_ambush_blow(LF_HUNT_DIFFICULTY_NIGHTMARE,
		                                             lf_entity_get_max_health(player(f))));
	} else {
		g_assert_null(enemy);
		/* --- closer: it stands at its lair --- */
		stand_at(f, plan, x + 40.0 * LF_HUNT_WORLD_UNITS_PER_METRE, z);
		lf_hunts_update(f->hunts, 0.016);
		/* the zone's roll is spent for this approach */
		g_assert_cmpuint(lf_hunts_get_ambush_attempts(f->hunts), ==, 1);
		enemy = lf_hunts_get_prey_enemy(f->hunts);
		g_assert_nonnull(enemy);
		g_assert_cmpuint(f->stood, ==, 1);
	}
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(enemy)), ==, lf_prey_get_name(prey));
	g_assert_cmpint(lf_enemy_get_rank(enemy), ==, LF_FOE_RANK_CHAMPION);
	g_assert_null(lf_hunts_stand_prey(f->hunts, origin, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	{
		g_auto(GStrv) lines = lf_hunts_describe(f->hunts);

		g_assert_nonnull(strstr(lines[1], "It is here"));
	}

	/* --- forced (scripts), after leaving the zone: it strikes again --- */
	g_assert_true(lf_hunts_abandon(f->hunts, &error));
	g_assert_null(lf_hunts_ambush(f->hunts, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	take(f, 0, LF_HUNT_DIFFICULTY_HARD);
	health = lf_entity_get_health(player(f));
	enemy = lf_hunts_ambush(f->hunts, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	g_assert_cmpint(lf_entity_get_health(player(f)), <, health);
	g_assert_cmpuint(f->ambushed, ==, ambush ? 2 : 1);

	/* --- hunts.ambush off: never rolled to strike --- */
	g_assert_true(lf_hunts_abandon(f->hunts, NULL));
	g_object_set(f->world.config, "hunts-ambush", FALSE, NULL);
	take(f, 1, LF_HUNT_DIFFICULTY_NIGHTMARE);
	reveal(f);
	g_assert_true(lf_hunts_get_lair(f->hunts, &x, &z));
	stand_at(f, plan, x + 120.0 * LF_HUNT_WORLD_UNITS_PER_METRE, z);
	lf_hunts_update(f->hunts, 0.016);
	g_assert_null(lf_hunts_get_prey_enemy(f->hunts));
}

/* =========================================================================
 * Kills and rewards
 * ========================================================================= */

static void
test_rewards(
	Fx            *f,
	gconstpointer  data
){
	LfHuntDifficulty difficulty;
	gint64 last_currency;

	(void)data;
	last_currency = 0;
	for (difficulty = LF_HUNT_DIFFICULTY_NORMAL; difficulty <= LF_HUNT_DIFFICULTY_NIGHTMARE; difficulty++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfPrey) prey = NULL;
		LfEnemy *enemy;
		gfloat feet[3];
		gint gold;
		gint marks;
		gint stash;

		prey = lf_prey_ref(take(f, 0, difficulty));
		/* a theft first: its stash comes back with the kill */
		if (difficulty != LF_HUNT_DIFFICULTY_NORMAL) {
			lf_entity_set_gold(player(f), 5000);
			while (lf_hunt_torment_kind(difficulty, lf_prey_get_seed(prey), lf_hunts_get_torment_count(f->hunts)) !=
			       LF_HUNT_TORMENT_THEFT && lf_hunts_get_torment_count(f->hunts) < 40)
				lf_hunts_torment(f->hunts, NULL);
			lf_hunts_torment(f->hunts, NULL);
		}
		stash = lf_hunts_get_stash(f->hunts);
		gold = lf_entity_get_gold(player(f));
		marks = lf_hunts_get_currency(f->hunts);

		/* --- it stands with the difficulty's strength --- */
		lf_entity_get_position(player(f), feet);
		feet[0] += 5.0f;
		enemy = lf_hunts_stand_prey(f->hunts, feet, &error);
		g_assert_no_error(error);
		g_assert_nonnull(enemy);
		g_assert_true(lf_hunts_get_prey_enemy(f->hunts) == enemy);
		g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(enemy)), ==, lf_prey_get_name(prey));
		g_assert_cmpint(lf_entity_get_level(LF_ENTITY(enemy)), ==, lf_prey_get_level(prey));
		g_assert_cmpint(lf_enemy_get_rank(enemy), ==, lf_prey_get_rank(prey));
		g_assert_cmpuint(lf_enemy_get_affixes(enemy), ==, lf_prey_get_affixes(prey));
		g_assert_true(lf_enemy_is_hostile(enemy));

		/* --- killed: the rewards of its difficulty --- */
		kill_prey(f, enemy);
		g_assert_null(lf_hunts_get_prey(f->hunts));
		g_assert_cmpstr(f->last_outcome, ==, "slain");
		g_assert_cmpint(f->last_currency, ==, lf_hunt_reward_currency(difficulty, LF_HUNT_OUTCOME_SLAIN, 0));
		g_assert_cmpint(f->last_currency, >, last_currency);
		last_currency = f->last_currency;
		g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, marks + f->last_currency);
		g_assert_cmpint(f->last_gold, ==, lf_hunt_reward_gold(difficulty, lf_prey_get_level(prey)) + stash);
		g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold + f->last_gold);
		g_assert_nonnull(f->last_tier);
		if (difficulty == LF_HUNT_DIFFICULTY_NIGHTMARE) {
			g_assert_true(g_strcmp0(f->last_tier, "legendary") == 0 || g_strcmp0(f->last_tier, "epic") == 0);
		} else {
			gint tier;

			g_assert_true(lf_enum_from_nick(LF_TYPE_ITEM_TIER, f->last_tier, &tier));
			g_assert_cmpint(tier, ==, lf_hunt_reward_tier(difficulty));
		}
		g_assert_cmpuint(lf_hunts_get_completed(f->hunts, difficulty), ==, 1);
	}
	g_assert_cmpuint(f->ended, ==, 3);
}

/* =========================================================================
 * Revenants as prey
 * ========================================================================= */

static LfRevenant *
make_revenant(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfEnemy *enemy;
	gfloat feet[3];

	g_object_set(f->world.config, "foes-revenants", TRUE, NULL);
	revenants = lf_revenants_get_for_session(f->session);
	lf_entity_get_position(player(f), feet);
	feet[0] += 6.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	revenant = lf_revenants_record(revenants, enemy, LF_REVENANT_DEED_FLED, &error);
	g_assert_no_error(error);
	g_assert_nonnull(revenant);
	lf_entity_manager_remove(lf_session_get_entities(f->session), LF_ENTITY(enemy));
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	return revenant;
}

/* the board's index of the revenant's offer */
static guint
revenant_offer(
	Fx         *f,
	LfRevenant *revenant
){
	g_autoptr(GPtrArray) offers = lf_hunts_list_board(f->hunts);
	guint i;

	for (i = 0; i < offers->len; i++)
		if (lf_prey_get_revenant_id((LfPrey *)g_ptr_array_index(offers, i)) == lf_revenant_get_id(revenant))
			return i;
	g_assert_not_reached();
	return 0;
}

static void
test_revenant_prey(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRevenants *revenants;
	LfRevenant *revenant;
	LfPrey *prey;
	LfEnemy *enemy;
	LfRevenantMercy mercy;
	gfloat feet[3];
	gint marks;

	(void)data;
	revenant = make_revenant(f);
	revenants = lf_revenants_get_for_session(f->session);

	/* --- on the board, as itself --- */
	prey = take(f, revenant_offer(f, revenant), LF_HUNT_DIFFICULTY_HARD);
	g_assert_cmpuint(lf_prey_get_revenant_id(prey), ==, lf_revenant_get_id(revenant));
	g_assert_cmpstr(lf_prey_get_name(prey), ==, lf_revenant_get_name(revenant));
	{
		/* taken: not offered twice */
		g_autoptr(GPtrArray) offers = lf_hunts_list_board(f->hunts);
		guint i;

		for (i = 0; i < offers->len; i++)
			g_assert_cmpuint(lf_prey_get_revenant_id((LfPrey *)g_ptr_array_index(offers, i)), ==, 0);
	}

	/* --- it stands through the ledger, beaten it yields, killed the hunt pays --- */
	lf_entity_get_position(player(f), feet);
	feet[0] += 5.0f;
	enemy = lf_hunts_stand_prey(f->hunts, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	g_assert_true(lf_revenants_find_for_enemy(enemy) == revenant);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_OUT);
	lf_entity_damage(LF_ENTITY(enemy), lf_entity_get_health(LF_ENTITY(enemy)) + 50, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_YIELDED);
	g_assert_nonnull(lf_hunts_get_prey(f->hunts));
	marks = lf_hunts_get_currency(f->hunts);
	g_assert_true(lf_revenants_kill(revenants, lf_revenant_get_id(revenant), NULL, &error));
	g_assert_no_error(error);
	g_assert_null(lf_hunts_get_prey(f->hunts));
	g_assert_cmpstr(f->last_outcome, ==, "slain");
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==,
	                marks + lf_hunt_reward_currency(LF_HUNT_DIFFICULTY_HARD, LF_HUNT_OUTCOME_SLAIN,
	                                                lf_revenant_get_grade(revenant)));
	g_assert_cmpuint(f->ended, ==, 1);

	/* --- another, spared: half the marks --- */
	revenant = make_revenant(f);
	take(f, revenant_offer(f, revenant), LF_HUNT_DIFFICULTY_NORMAL);
	lf_entity_get_position(player(f), feet);
	feet[0] += 5.0f;
	enemy = lf_hunts_stand_prey(f->hunts, feet, &error);
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(enemy), lf_entity_get_health(LF_ENTITY(enemy)) + 50, LF_DAMAGE_SOURCE_MELEE, player(f));
	marks = lf_hunts_get_currency(f->hunts);
	g_assert_true(lf_revenants_spare(revenants, lf_revenant_get_id(revenant), &mercy, &error));
	g_assert_no_error(error);
	if (mercy == LF_REVENANT_MERCY_ALLY) {
		g_assert_cmpstr(f->last_outcome, ==, "spared");
		g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==,
		                marks + lf_hunt_reward_currency(LF_HUNT_DIFFICULTY_NORMAL, LF_HUNT_OUTCOME_SPARED,
		                                                lf_revenant_get_grade(revenant)));
	} else {
		/* a nemesis bides: the feud and the hunt go on */
		g_assert_nonnull(lf_hunts_get_prey(f->hunts));
		g_assert_true(lf_hunts_abandon(f->hunts, &error));
		g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	}
}

/* =========================================================================
 * Nightmare deaths, the vendor
 * ========================================================================= */

static void
test_death(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *killer;
	gfloat feet[3];

	(void)data;
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	take(f, 0, LF_HUNT_DIFFICULTY_NIGHTMARE);
	lf_entity_get_position(player(f), feet);
	feet[0] += 3.0f;
	killer = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, NULL);
	g_assert_nonnull(killer);
	lf_entity_set_health(player(f), 5);
	lf_entity_damage(player(f), 1000, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(killer));
	g_assert_true(lf_entity_is_dead(player(f)));
	g_assert_null(lf_hunts_get_prey(f->hunts));
	g_assert_cmpstr(f->last_outcome, ==, "failed");
}

/* gaps: hunts.nightmare-permanent - the death sticks through a load of the save from before it */
static void
test_death_permanent(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) load = NULL;
	LfEnemy *killer;
	gfloat feet[3];

	(void)data;
	g_object_set(f->world.config, "debug-god-mode", FALSE, "hunts-nightmare-permanent", TRUE, NULL);
	take(f, 0, LF_HUNT_DIFFICULTY_NIGHTMARE);
	before = lf_hunts_save_state(f->hunts);
	g_variant_ref_sink(before);
	lf_entity_get_position(player(f), feet);
	feet[0] += 3.0f;
	killer = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, NULL);
	g_assert_nonnull(killer);
	lf_entity_set_health(player(f), 5);
	lf_entity_damage(player(f), 1000, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(killer));
	g_assert_null(lf_hunts_get_prey(f->hunts));

	/* the classic reload brings the hunt back from the older save ... */
	g_assert_true(lf_hunts_restore_state(f->hunts, before, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_hunts_get_prey(f->hunts));
	/* ... and the load's hook fails it again: the account remembers */
	load = lf_hook_event_new(LF_HOOK_LOAD);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), load);
	g_assert_null(lf_hunts_get_prey(f->hunts));
	g_assert_cmpstr(f->last_outcome, ==, "failed");

	/* off, the load brings it back as before */
	g_object_set(f->world.config, "hunts-nightmare-permanent", FALSE, NULL);
	g_assert_true(lf_hunts_restore_state(f->hunts, before, &error));
	{
		g_autoptr(LfHookEvent) again = lf_hook_event_new(LF_HOOK_LOAD);

		lf_hook_bus_emit(lf_session_get_hooks(f->session), again);
	}
	g_assert_nonnull(lf_hunts_get_prey(f->hunts));
}

static void
test_vendor(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	guint i;

	(void)data;
	/* --- short of marks --- */
	g_assert_false(lf_hunts_vendor_buy(f->hunts, 1, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_hunts_vendor_buy(f->hunts, 99, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a rare weapon for 20 --- */
	lf_hunts_set_currency(f->hunts, 100);
	g_assert_true(lf_hunts_vendor_buy(f->hunts, 1, &item, &error));
	g_assert_no_error(error);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_RARE);
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 100 - lf_hunt_vendor_get_cost(1));
	{
		LfItemCollection *items = lf_entity_get_items(player(f));
		gboolean found = FALSE;

		for (i = 0; i < lf_item_collection_get_count(items); i++)
			if (lf_item_collection_get_item(items, i) == item)
				found = TRUE;
		g_assert_true(found);
	}

	/* --- gaps: armour in the slot chosen --- */
	{
		g_autoptr(LfItem) helm = NULL;
		g_autoptr(LfItem) boots = NULL;
		g_autoptr(LfItem) shield = NULL;

		g_assert_cmpint(lf_hunts_get_vendor_slot(f->hunts), ==, LF_HUNT_ARMOR_ANY);
		lf_hunts_set_vendor_slot(f->hunts, LF_HUNT_ARMOR_HELM);
		g_assert_true(lf_hunts_vendor_buy(f->hunts, 2, &helm, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_item_get_group(helm), ==, LF_ITEM_GROUP_ARMOR);
		g_assert_cmpint(lf_item_get_equip_slot(helm), ==, LF_EQUIP_SLOT_HEAD);
		g_assert_cmpint(lf_item_get_tier(helm), ==, LF_ITEM_TIER_RARE);
		lf_hunts_set_vendor_slot(f->hunts, LF_HUNT_ARMOR_BOOTS);
		g_assert_true(lf_hunts_vendor_buy(f->hunts, 2, &boots, &error));
		g_assert_cmpint(lf_item_get_equip_slot(boots), ==, LF_EQUIP_SLOT_FEET);
		lf_hunts_set_vendor_slot(f->hunts, LF_HUNT_ARMOR_SHIELD);
		g_assert_true(lf_hunts_vendor_buy(f->hunts, 2, &shield, &error));
		g_assert_true(lf_item_get_equip_slot(shield) == LF_EQUIP_SLOT_LEFT_HAND ||
		              lf_item_get_equip_slot(shield) == LF_EQUIP_SLOT_RIGHT_HAND);
		/* a weapon ware ignores the slot */
		{
			g_autoptr(LfItem) sword = NULL;

			g_assert_true(lf_hunts_vendor_buy(f->hunts, 1, &sword, &error));
			g_assert_cmpint(lf_item_get_group(sword), ==, LF_ITEM_GROUP_WEAPONS);
		}
		lf_hunts_set_vendor_slot(f->hunts, LF_HUNT_ARMOR_ANY);
		g_assert_cmpstr(lf_hunt_armor_slot_get_label(LF_HUNT_ARMOR_ANY), ==, "Any piece");
		lf_hunts_set_currency(f->hunts, 100);
	}

	/* --- the lure: a hunt with signs left --- */
	g_assert_false(lf_hunts_vendor_buy(f->hunts, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	take(f, 0, LF_HUNT_DIFFICULTY_NORMAL);
	g_assert_true(lf_hunts_vendor_buy(f->hunts, 0, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 1);
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 100 - lf_hunt_vendor_get_cost(0));
}

/* =========================================================================
 * Saved state
 * ========================================================================= */

static void
test_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autofree gchar *name = NULL;
	LfSaveGame *save;
	LfPrey *prey;
	guint64 next;
	gint stash;
	GVariantDict dict;

	(void)data;
	prey = take(f, 2, LF_HUNT_DIFFICULTY_NIGHTMARE);
	name = g_strdup(lf_prey_get_name(prey));
	lf_hunts_set_currency(f->hunts, 37);
	g_assert_true(lf_hunts_ask_rumour(f->hunts, &error));
	lf_entity_set_gold(player(f), 3000);
	while (lf_hunt_torment_kind(LF_HUNT_DIFFICULTY_NIGHTMARE, lf_prey_get_seed(prey),
	                            lf_hunts_get_torment_count(f->hunts)) != LF_HUNT_TORMENT_THEFT &&
	       lf_hunts_get_torment_count(f->hunts) < 40)
		lf_hunts_torment(f->hunts, NULL);
	lf_hunts_torment(f->hunts, NULL);
	stash = lf_hunts_get_stash(f->hunts);
	g_assert_cmpint(stash, >, 0);
	next = lf_hunts_get_next_torment(f->hunts);

	/* --- the state round trip --- */
	state = lf_hunts_save_state(f->hunts);
	lf_hunts_clear(f->hunts);
	g_assert_null(lf_hunts_get_prey(f->hunts));
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 0);
	g_assert_true(lf_hunts_restore_state(f->hunts, state, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_prey_get_name(lf_hunts_get_prey(f->hunts)), ==, name);
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 37);
	g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 1);
	g_assert_cmpint(lf_hunts_get_stash(f->hunts), ==, stash);
	g_assert_cmpuint(lf_hunts_get_next_torment(f->hunts), ==, next);
	g_assert_false(lf_hunts_ask_rumour(f->hunts, NULL));

	/* --- a bad state changes nothing --- */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "currency", "i", -5);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_hunts_restore_state(f->hunts, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	{
		GVariantBuilder signs;
		GVariant *hunt;
		GVariantDict inner;

		hunt = g_variant_lookup_value(state, "hunt", G_VARIANT_TYPE_VARDICT);
		g_variant_dict_init(&inner, hunt);
		g_variant_unref(hunt);
		g_variant_builder_init(&signs, G_VARIANT_TYPE("a(sdd)"));
		g_variant_builder_add(&signs, "(sdd)", "footprints", 0.0, 0.0);
		g_variant_dict_insert_value(&inner, "signs", g_variant_builder_end(&signs));
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "hunt", g_variant_dict_end(&inner));
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	}
	g_assert_false(lf_hunts_restore_state(f->hunts, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 37);
	g_assert_cmpuint(lf_hunts_get_signs_found(f->hunts), ==, 1);

	/* --- a save game: the section round trip --- */
	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "hunt", LF_SAVE_KIND_MANUAL, "Hunt", &error));
	g_assert_no_error(error);
	g_assert_true(lf_hunts_abandon(f->hunts, NULL));
	lf_hunts_set_currency(f->hunts, 0);
	g_assert_true(lf_save_game_load(save, "hunt", &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_hunts_get_prey(f->hunts));
	g_assert_cmpstr(lf_prey_get_name(lf_hunts_get_prey(f->hunts)), ==, name);
	g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 37);
	g_assert_cmpint(lf_hunts_get_stash(f->hunts), ==, stash);
	g_assert_true(has_pin(f, "next sign", FALSE));

	/* --- a save from before hunts (no section): the empty state --- */
	{
		g_autofree gchar *saves = g_build_filename(f->world.root, "saves", NULL);
		g_autofree gchar *source = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", "v2",
		                                            "brood.yaml", NULL);
		g_autofree gchar *target = g_build_filename(saves, "brood.yaml", NULL);
		g_autofree gchar *text = NULL;

		g_assert_true(g_file_get_contents(source, &text, NULL, &error));
		g_assert_true(g_file_set_contents(target, text, -1, &error));
		lf_hunts_clear(f->hunts);
		g_assert_true(lf_save_game_load(save, "brood", &error));
		g_assert_no_error(error);
		g_assert_null(lf_hunts_get_prey(f->hunts));
		g_assert_cmpint(lf_hunts_get_currency(f->hunts), ==, 0);
	}
}

/* =========================================================================
 * Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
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
		"assert(lf.hunts.enabled())\n"
		"assert(lf.hunts.available())\n"
		"assert(lf.hunts.board() == 4)\n"
		"assert(not lf.hunts.active())\n"
		"local name = lf.hunts.offer(0, 'name', 'hard')\n"
		"assert(string.find(name, ' the ', 1, true))\n"
		"assert(lf.hunts.offer(0, 'rank', 'hard') == 'champion')\n"
		"assert(lf.hunts.offer(0, 'rank') == 'elite')\n"
		"assert(not pcall(lf.hunts.offer, 0, 'colour'))\n"
		"assert(not pcall(lf.hunts.offer, 0, 'name', 'impossible'))\n"
		"assert(not pcall(lf.hunts.get, 'name'))\n"
		"assert(lf.hunts.accept(0, 'hard') == name)\n"
		"assert(lf.hunts.active())\n"
		"assert(lf.hunts.get('difficulty') == 'hard')\n"
		"assert(lf.hunts.get('needed') == 4)\n"
		"assert(lf.hunts.get('signs') == 0)\n"
		"assert(lf.hunts.get('next-torment') > 0)\n"
		"assert(lf.hunts.get('load-id') == nil)\n"
		"assert(type(lf.hunts.mark('x')) == 'number')\n"
		"assert(lf.hunts.find(lf.hunts.mark('x'), lf.hunts.mark('z')))\n"
		"assert(lf.hunts.get('signs') == 1)\n"
		"assert(lf.hunts.sign(0) ~= nil)\n"
		"assert(lf.hunts.sign(3) == nil)\n"
		"assert(lf.hunts.rumour())\n"
		"assert(lf.hunts.sign(1) == 'rumour')\n"
		"assert(not pcall(lf.hunts.rumour))\n"
		"assert(type(lf.hunts.torment()) == 'string')\n"
		"assert(lf.hunts.get('torments') == 1)\n"
		"assert(string.find(lf.hunts.tracker(), name, 1, true))\n"
		"assert(lf.hunts.vendor() >= 4)\n"
		"assert(string.find(lf.hunts.vendor(1), ':', 1, true))\n"
		"assert(not pcall(lf.hunts.buy, 1))\n"
		"assert(lf.hunts.currency(30) == 30)\n"
		"assert(lf.hunts.buy(1) ~= nil)\n"
		"assert(lf.hunts.currency() == 10)\n"
		"local foe = lf.hunts.stand(5)\n"
		"assert(lf.hunts.get('load-id') == foe)\n"
		"assert(lf.entity.name(foe) == name)\n"
		"assert(not pcall(lf.hunts.stand))\n"
		"assert(lf.hunts.abandon())\n"
		"assert(not lf.hunts.active())\n"
		"assert(not pcall(lf.hunts.abandon))\n"
		"assert(lf.hunts.completed('hard') == 0)\n"
		"assert(lf.hunts.board() == 3)\n"
		"assert(not pcall(lf.hunts.open_board))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "hunts.lua", NULL);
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

/* =========================================================================
 * main
 * ========================================================================= */

#define FX_TEST(path, func) \
	g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/hunts/prey-per-difficulty", test_prey_per_difficulty);
	g_test_add_func("/hunts/prey-state", test_prey_state);
	g_test_add_func("/hunts/sign-rules", test_sign_rules);
	g_test_add_func("/hunts/torment-schedule", test_torment_schedule);
	g_test_add_func("/hunts/ambush-and-rewards", test_ambush_and_rewards);
	FX_TEST("/hunts/board", test_board);
	FX_TEST("/hunts/signs", test_signs);
	FX_TEST("/hunts/torment", test_torment);
	FX_TEST("/hunts/ambush", test_ambush);
	FX_TEST("/hunts/dungeon-lair", test_dungeon_lair);
	FX_TEST("/hunts/rewards", test_rewards);
	FX_TEST("/hunts/revenant-prey", test_revenant_prey);
	FX_TEST("/hunts/death", test_death);
	FX_TEST("/hunts/death-permanent", test_death_permanent);
	FX_TEST("/hunts/vendor", test_vendor);
	FX_TEST("/hunts/state", test_state);
	FX_TEST("/hunts/script", test_script);
	return g_test_run();
}
