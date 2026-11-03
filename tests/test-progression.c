/*
 * test-progression.c - progression, rest, character sheet and rest window (M4, U4.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on the synthetic world of lf-test-session
 * plus the synthetic M3 classes.  No new game is started: the player is
 * the quick-start class built by lf_player_new_quick() and handed to the
 * session, and the motor walks on its flat plane, so movement, fatigue
 * and the clock are deterministic.  The windows run on an LfUiManager
 * without a GPU at the 320x200 canvas; the lf.progression script API
 * runs from a Lua mod when libregnum has the backend.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#include <math.h>
#include <string.h>

#define TICK (1.0 / 60.0)

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPlayer  *player;    /* borrowed from the session */
} Prog;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

/* the quick-start class as the session's player */
static void
give_player(Prog *t)
{
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	classes = lf_session_get_classes(t->session);
	g_assert_nonnull(classes);
	g_assert_cmpuint(classes->len, >, LF_TM_QUICK_CLASS_INDEX);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Tester", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	g_assert_true(t->player == player);
}

/* @time_scale game seconds per real second (0: the default) */
static void
prog_open(
	Prog    *t,
	gdouble  time_scale
){
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	if (time_scale > 0.0)
		g_object_set(t->world.config, "world-time-scale", time_scale, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	/* no space is loaded: the motor walks on its flat plane */
	lf_player_motor_set_collision_world(lf_session_get_player_motor(t->session), NULL);
	give_player(t);
}

static void
prog_setup(
	Prog          *t,
	gconstpointer  data
){
	(void)data;
	prog_open(t, 0.0);
}

static void
prog_teardown(
	Prog          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static void
step_ticks(
	Prog  *t,
	guint  ticks
){
	guint i;

	for (i = 0; i < ticks; i++)
		lf_session_step(t->session, TICK);
}

/* steps until the rest ends (at most @max_hours hours of ticks) */
static void
rest_until_done(
	Prog *t,
	gint  max_hours
){
	LfRest *rest;
	guint guard;

	rest = lf_session_get_rest(t->session);
	guard = (guint)((gdouble)max_hours * LF_REST_HOUR_SECONDS / TICK) + 10;
	while (lf_rest_is_resting(rest) && guard-- > 0)
		lf_session_step(t->session, TICK);
	g_assert_false(lf_rest_is_resting(rest));
}

/* a hostile enemy with feet at (x, y, z), managed by the session
 * (transfer full: the caller holds a reference of its own) */
static LfEnemy *
add_enemy(
	Prog   *t,
	gfloat  x,
	gfloat  y,
	gfloat  z
){
	g_autoptr(LfEnemy) enemy = NULL;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), "Test Rat");
	lf_entity_set_load_id(LF_ENTITY(enemy), G_GUINT64_CONSTANT(4242));
	lf_entity_set_max_health(LF_ENTITY(enemy), 30);
	lf_entity_set_health(LF_ENTITY(enemy), 30);
	lf_entity_manager_add(lf_session_get_entities(t->session), LF_ENTITY(enemy));
	return (LfEnemy *)g_steal_pointer(&enemy);
}

/* uses the skill needs for its next point now */
static gint
uses_needed(
	LfPlayer *player,
	LfSkill   skill
){
	LfEntity *entity;
	LfCareer *career;

	entity = LF_ENTITY(player);
	career = lf_entity_get_career(entity);
	return lf_formulas_skill_uses_for_advancement(lf_entity_get_skill(entity, skill),
	                                              lf_formulas_skill_advancement_multiplier(skill),
	                                              career->advancement_multiplier,
	                                              lf_entity_get_level(entity));
}

/* what the level-up signal and hooks reported */
typedef struct {
	guint  signals;
	gint   level;
	gint   points;
	guint  hooks;
} LevelLog;

static void
on_level_up(
	LfProgression *progression,
	gint           level,
	gint           points,
	gpointer       user_data
){
	LevelLog *log;

	(void)progression;
	log = (LevelLog *)user_data;
	log->signals++;
	log->level = level;
	log->points = points;
}

static gboolean
on_level_up_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((LevelLog *)user_data)->hooks++;
	return FALSE;
}

/* what the rest hooks and the finished signal reported */
typedef struct {
	guint            starts;
	guint            ends;
	gchar           *start_mode;
	gint             start_hours;
	gchar           *end_reason;
	gint             end_hours;
	guint            finished;
	LfRestEndReason  reason;
	gint             hours;
	gboolean         deny;
} RestLog;

static void
rest_log_clear(RestLog *log)
{
	g_clear_pointer(&log->start_mode, g_free);
	g_clear_pointer(&log->end_reason, g_free);
}

static gboolean
on_rest_start(
	LfHookEvent *event,
	gpointer     user_data
){
	RestLog *log;

	log = (RestLog *)user_data;
	log->starts++;
	g_free(log->start_mode);
	log->start_mode = g_strdup(lf_hook_event_get_string(event, "mode"));
	log->start_hours = (gint)lf_hook_event_get_int(event, "hours", -1);
	if (log->deny)
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static gboolean
on_rest_end(
	LfHookEvent *event,
	gpointer     user_data
){
	RestLog *log;

	log = (RestLog *)user_data;
	log->ends++;
	g_free(log->end_reason);
	log->end_reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	log->end_hours = (gint)lf_hook_event_get_int(event, "hours", -1);
	return FALSE;
}

static void
on_rest_finished(
	LfRest          *rest,
	LfRestEndReason  reason,
	gint             hours,
	gpointer         user_data
){
	RestLog *log;

	(void)rest;
	log = (RestLog *)user_data;
	log->finished++;
	log->reason = reason;
	log->hours = hours;
}

static void
watch_rest(
	Prog    *t,
	RestLog *log
){
	memset(log, 0, sizeof(*log));
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_REST_START, on_rest_start, log, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_REST_END, on_rest_end, log, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	g_signal_connect(lf_session_get_rest(t->session), "finished", G_CALLBACK(on_rest_finished), log);
}

/* ------------------------------------------------------------------ */
/* skill tallies and level ups                                         */
/* ------------------------------------------------------------------ */

static void
test_tallies_level_up(
	Prog          *t,
	gconstpointer  data
){
	LfProgression *progression;
	LfRandom *random;
	LfCareer *career;
	LfSkill skill;
	LevelLog log;
	gint value;
	gint needed;
	gint health;
	guint guard;

	(void)data;
	progression = lf_session_get_progression(t->session);
	random = lf_session_get_random(t->session);
	career = lf_entity_get_career(LF_ENTITY(t->player));
	g_assert_nonnull(career);
	skill = career->primary_skills[0];
	g_assert_cmpint(skill, >=, 0);
	memset(&log, 0, sizeof(log));
	g_signal_connect(progression, "level-up", G_CALLBACK(on_level_up), &log);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_LEVEL_UP, on_level_up_hook, &log, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(t->player)), ==, 1);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);

	/* --- one use short of the threshold counts; the skill rises only at
	 * the skill check once the last use came --- */
	value = lf_entity_get_skill(LF_ENTITY(t->player), skill);
	needed = uses_needed(t->player, skill);
	g_assert_cmpint(needed, >, 1);
	lf_player_tally_skill(t->player, skill, needed - 1);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, skill), ==, needed - 1);
	g_assert_false(lf_progression_check_skills(progression, random));
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, skill), ==, needed - 1);
	lf_player_tally_skill(t->player, skill, 1);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value);
	g_assert_false(lf_progression_check_skills(progression, random));
	g_assert_cmpint(lf_player_get_skill_uses(t->player, skill), ==, 0);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value + 1);

	/* --- tallies and raises until the level-up skill sum gives level 2 --- */
	health = lf_entity_get_max_health(LF_ENTITY(t->player));
	guard = 0;
	while (lf_entity_get_level(LF_ENTITY(t->player)) < 2 && guard++ < 50) {
		lf_player_tally_skill(t->player, skill, uses_needed(t->player, skill));
		lf_player_raise_skills(t->player, random);
	}
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(t->player)), ==, 2);
	g_assert_cmpuint(log.hooks, ==, 1);
	g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(t->player)), >=, health);
	/* the reward waits for the progression to look */
	g_assert_cmpuint(log.signals, ==, 0);
	g_assert_true(lf_progression_check_skills(progression, random));
	g_assert_cmpuint(log.signals, ==, 1);
	g_assert_cmpint(log.level, ==, 2);
	g_assert_cmpint(log.points, >=, LF_PROGRESSION_BONUS_POINTS_MIN);
	g_assert_cmpint(log.points, <=, LF_PROGRESSION_BONUS_POINTS_MAX);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, log.points);
	/* nothing new: no second reward */
	g_assert_false(lf_progression_check_skills(progression, random));
	g_assert_cmpuint(log.signals, ==, 1);

	/* --- the step rewards level ups other code made --- */
	guard = 0;
	while (lf_entity_get_level(LF_ENTITY(t->player)) < 3 && guard++ < 50) {
		lf_player_tally_skill(t->player, skill, uses_needed(t->player, skill));
		lf_player_raise_skills(t->player, random);
	}
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(t->player)), ==, 3);
	step_ticks(t, 1);
	g_assert_cmpuint(log.signals, ==, 2);
	g_assert_cmpint(log.level, ==, 3);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), >=,
	                2 * LF_PROGRESSION_BONUS_POINTS_MIN);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), <=,
	                2 * LF_PROGRESSION_BONUS_POINTS_MAX);

	/* --- several levels at once: one reward per level --- */
	lf_entity_set_skill(LF_ENTITY(t->player), career->primary_skills[1],
	                    lf_entity_get_skill(LF_ENTITY(t->player), career->primary_skills[1]) + 30);
	g_assert_true(lf_progression_check_skills(progression, random));
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(t->player)), >=, 5);
	g_assert_cmpuint(log.signals, ==, (guint)lf_entity_get_level(LF_ENTITY(t->player)) - 1);

	/* --- a new player starts with nothing pending --- */
	give_player(t);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);
	g_assert_true(lf_progression_get_player(progression) == t->player);
}

static void
test_spend_bonus_points(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfProgression *progression;
	LfEntity *entity;
	gint deltas[LF_ATTRIBUTE_COUNT];
	gint before[LF_ATTRIBUTE_COUNT];
	gint pending;
	gint i;

	(void)data;
	progression = lf_session_get_progression(t->session);
	entity = LF_ENTITY(t->player);

	/* pending points come from a restored state (the save section) */
	state = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <5>}"));
	g_assert_true(lf_progression_restore_state(progression, state, &error));
	g_assert_no_error(error);
	pending = lf_progression_get_bonus_points(progression);
	g_assert_cmpint(pending, ==, 5);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		before[i] = lf_entity_get_permanent_attribute(entity, (LfAttribute)i);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_LUCK, 99);
	before[LF_ATTRIBUTE_LUCK] = 99;

	/* --- invalid requests change nothing --- */
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_STRENGTH] = -1;
	g_assert_false(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_STRENGTH] = 6;
	g_assert_false(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_STRENGTH] = 1;
	deltas[LF_ATTRIBUTE_LUCK] = 2;
	g_assert_false(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_entity_get_permanent_attribute(entity, (LfAttribute)i), ==, before[i]);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 5);

	/* --- valid: applied, the pool shrinks --- */
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_STRENGTH] = 2;
	deltas[LF_ATTRIBUTE_LUCK] = 1;
	g_assert_true(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH), ==,
	                before[LF_ATTRIBUTE_STRENGTH] + 2);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_LUCK), ==, 100);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 2);

	/* --- every attribute at the maximum: the rest of the pool goes --- */
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, 100);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_SPEED, 99);
	memset(deltas, 0, sizeof(deltas));
	deltas[LF_ATTRIBUTE_SPEED] = 1;
	g_assert_true(lf_progression_spend_bonus_points(progression, deltas, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);
}

static void
test_save_state(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) saved = NULL;
	g_autoptr(GVariant) empty = NULL;
	g_autoptr(GVariant) bad = NULL;
	LfProgression *progression;
	gint points;

	(void)data;
	progression = lf_session_get_progression(t->session);
	bad = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <7>}"));
	g_assert_true(lf_progression_restore_state(progression, bad, &error));
	g_assert_no_error(error);
	g_clear_pointer(&bad, g_variant_unref);
	step_ticks(t, 2);
	saved = lf_progression_save_state(progression);
	g_assert_true(g_variant_is_of_type(saved, G_VARIANT_TYPE_VARDICT));
	g_assert_true(g_variant_lookup(saved, "bonus-points", "i", &points));
	g_assert_cmpint(points, ==, 7);

	/* a fresh player clears it; the saved state brings it back */
	give_player(t);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);
	g_assert_true(lf_progression_restore_state(progression, saved, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 7);

	/* older (contract) states are empty: nothing pending */
	empty = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));
	g_assert_true(lf_progression_restore_state(progression, empty, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);

	/* malformed: refused, nothing changes */
	g_assert_true(lf_progression_restore_state(progression, saved, &error));
	bad = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <'many'>}"));
	g_assert_false(lf_progression_restore_state(progression, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <-3>}"));
	g_assert_false(lf_progression_restore_state(progression, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_parsed("{'run-timer': <9.0>}"));
	g_assert_false(lf_progression_restore_state(progression, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_progression_restore_state(progression, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 7);
}

/* ------------------------------------------------------------------ */
/* fatigue, movement tallies, exhaustion                               */
/* ------------------------------------------------------------------ */

static void
test_fatigue_and_running(void)
{
	Prog t;
	LfMotorInput input;
	LfCareer *career;
	gint before;
	gint loss;
	gint uses;
	gint skill;

	/* ten game seconds per tick: a game minute every six ticks */
	prog_open(&t, 600.0);
	career = lf_entity_get_career(LF_ENTITY(t.player));
	loss = lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_RUNNING, career->athleticism, FALSE);

	/* --- land on the motor's plane first --- */
	step_ticks(&t, 120);
	g_assert_true(lf_player_motor_is_grounded(lf_session_get_player_motor(t.session)));
	lf_entity_set_fatigue(LF_ENTITY(t.player), lf_entity_get_max_fatigue(LF_ENTITY(t.player)));

	/* --- a second of running: 9 or 10 minute changes at the running rate --- */
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.run = TRUE;
	lf_session_set_player_input(t.session, &input);
	step_ticks(&t, 1);
	g_assert_cmpint(lf_player_motor_get_state(lf_session_get_player_motor(t.session)), ==,
	                LF_MOTOR_STATE_RUN);
	before = lf_entity_get_fatigue(LF_ENTITY(t.player));
	uses = lf_player_get_skill_uses(t.player, LF_SKILL_RUNNING);
	skill = lf_entity_get_skill(LF_ENTITY(t.player), LF_SKILL_RUNNING);
	step_ticks(&t, 60);
	g_assert_cmpint(before - lf_entity_get_fatigue(LF_ENTITY(t.player)), >=, 9 * loss);
	g_assert_cmpint(before - lf_entity_get_fatigue(LF_ENTITY(t.player)), <=, 10 * loss);
	/* a running use every quarter second */
	g_assert_true(lf_player_get_skill_uses(t.player, LF_SKILL_RUNNING) - uses >= 3 ||
	              lf_entity_get_skill(LF_ENTITY(t.player), LF_SKILL_RUNNING) > skill);

	/* --- standing: the default rate --- */
	memset(&input, 0, sizeof(input));
	lf_session_set_player_input(t.session, &input);
	step_ticks(&t, 1);
	before = lf_entity_get_fatigue(LF_ENTITY(t.player));
	step_ticks(&t, 60);
	loss = lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_DEFAULT, career->athleticism, FALSE);
	g_assert_cmpint(before - lf_entity_get_fatigue(LF_ENTITY(t.player)), >=, 9 * loss);
	g_assert_cmpint(before - lf_entity_get_fatigue(LF_ENTITY(t.player)), <=, 10 * loss);

	/* --- a jump: one jumping use and the jump's fatigue --- */
	uses = lf_player_get_skill_uses(t.player, LF_SKILL_JUMPING);
	skill = lf_entity_get_skill(LF_ENTITY(t.player), LF_SKILL_JUMPING);
	input.jump = TRUE;
	lf_session_set_player_input(t.session, &input);
	step_ticks(&t, 30);
	g_assert_true(lf_player_get_skill_uses(t.player, LF_SKILL_JUMPING) == uses + 1 ||
	              lf_entity_get_skill(LF_ENTITY(t.player), LF_SKILL_JUMPING) == skill + 1);

	/* --- god mode keeps fatigue full --- */
	lf_player_set_god_mode(t.player, TRUE);
	before = lf_entity_get_fatigue(LF_ENTITY(t.player));
	step_ticks(&t, 60);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(t.player)), ==, before);

	g_clear_object(&t.session);
	lf_ts_world_teardown(&t.world);
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup(text));
}

static void
test_exhaustion(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) messages = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfWorldTime *clock;
	gdouble before;

	(void)data;
	messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), messages);
	clock = lf_session_get_world_time(t->session);
	step_ticks(t, 1);

	/* --- alone: an hour passes, the vitals recover as for an hour of rest --- */
	before = lf_world_time_to_seconds(clock);
	lf_entity_set_fatigue(LF_ENTITY(t->player), 0);
	g_assert_cmpfloat(lf_progression_get_speed_scale(lf_session_get_progression(t->session)), ==, 0.0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(t->player)), ==,
	                lf_formulas_fatigue_recovery_rate(lf_entity_get_max_fatigue(LF_ENTITY(t->player))));
	g_assert_cmpfloat(lf_world_time_to_seconds(clock) - before, >=, 3600.0);
	g_assert_false(lf_session_is_player_dead(t->session));
	g_assert_cmpuint(messages->len, >=, 1);

	/* --- god mode: fatigue put back, no hour lost --- */
	lf_player_set_god_mode(t->player, TRUE);
	before = lf_world_time_to_seconds(clock);
	lf_entity_set_fatigue(LF_ENTITY(t->player), 0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(t->player)), ==, lf_entity_get_max_fatigue(LF_ENTITY(t->player)));
	g_assert_cmpfloat(lf_world_time_to_seconds(clock) - before, <, 3600.0);
	lf_player_set_god_mode(t->player, FALSE);

	/* --- with an enemy near: fatal --- */
	enemy = add_enemy(t, 2.0f, 0.0f, 0.0f);
	lf_entity_set_fatigue(LF_ENTITY(t->player), 0);
	step_ticks(t, 1);
	g_assert_true(lf_session_is_player_dead(t->session));
}

/* ------------------------------------------------------------------ */
/* encumbrance                                                         */
/* ------------------------------------------------------------------ */

static void
test_encumbrance_slows_motor(
	Prog          *t,
	gconstpointer  data
){
	LfProgression *progression;
	LfPlayerMotor *motor;
	LfEntity *entity;
	gdouble capacity;
	gfloat walk_free;
	gfloat run_free;
	gfloat walk;
	gfloat floor_walk;
	gfloat expected;

	(void)data;
	progression = lf_session_get_progression(t->session);
	motor = lf_session_get_player_motor(t->session);
	entity = LF_ENTITY(t->player);

	/* --- free: the motor takes the player's own Speed --- */
	lf_entity_set_gold(entity, 0);
	step_ticks(t, 1);
	g_assert_cmpfloat(lf_progression_get_encumbrance_ratio(progression), <, 1.0);
	g_assert_cmpfloat(lf_progression_get_speed_scale(progression), ==, 1.0);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(motor), ==,
	                CLAMP(lf_entity_get_attribute(entity, LF_ATTRIBUTE_SPEED), 1, 100));
	walk_free = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	run_free = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_RUN);

	/* --- 1.2 times the capacity in gold (400 pieces per kilogram) --- */
	capacity = (gdouble)lf_formulas_max_encumbrance(lf_entity_get_attribute(entity,
	                                                                        LF_ATTRIBUTE_STRENGTH));
	lf_entity_set_gold(entity, (gint)(capacity * 1.2 * 400.0) -
	                   (gint)(lf_player_get_encumbrance(t->player) * 400.0));
	g_assert_cmpfloat_with_epsilon(lf_progression_get_encumbrance_ratio(progression), 1.2, 0.01);
	g_assert_cmpfloat_with_epsilon(lf_progression_get_speed_scale(progression), 0.8, 0.01);
	step_ticks(t, 1);
	walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	lf_player_motor_set_speed_attribute(motor, 1);
	floor_walk = lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
	step_ticks(t, 1);
	expected = MAX(0.8f * walk_free, floor_walk);
	g_assert_cmpfloat(walk, <, walk_free);
	g_assert_cmpfloat(fabsf(walk - expected), <, 0.05f);
	g_assert_cmpfloat(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_RUN), <, run_free);

	/* --- twice the capacity: the slowest the motor goes --- */
	lf_entity_set_gold(entity, (gint)(capacity * 2.5 * 400.0));
	g_assert_cmpfloat(lf_progression_get_speed_scale(progression), ==, 0.0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(motor), ==, 1);

	/* --- unloading restores the speed --- */
	lf_entity_set_gold(entity, 0);
	step_ticks(t, 1);
	g_assert_cmpfloat(lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK), ==, walk_free);
}

/* ------------------------------------------------------------------ */
/* resting                                                             */
/* ------------------------------------------------------------------ */

static void
test_rest_heals(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRest *rest;
	LfEntity *entity;
	LfWorldTime *clock;
	LfMotorInput input;
	RestLog log;
	gdouble before;
	gfloat feet[3];
	gfloat after[3];
	gint medical;
	gint medical_uses;
	gint health;
	guint i;

	(void)data;
	rest = lf_session_get_rest(t->session);
	entity = LF_ENTITY(t->player);
	clock = lf_session_get_world_time(t->session);
	watch_rest(t, &log);

	/* --- until healed --- */
	lf_entity_set_health(entity, 1);
	lf_entity_set_fatigue(entity, 64);
	lf_entity_set_magicka(entity, 0);
	medical = lf_entity_get_skill(entity, LF_SKILL_MEDICAL);
	medical_uses = lf_player_get_skill_uses(t->player, LF_SKILL_MEDICAL);
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_rest_is_resting(rest));
	g_assert_cmpuint(log.starts, ==, 1);
	g_assert_cmpstr(log.start_mode, ==, "until-healed");
	g_assert_cmpint(log.start_hours, ==, 0);
	g_assert_cmpint(lf_rest_get_hours_requested(rest), ==, 0);

	/* the player does not move while resting */
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_set_player_input(t->session, &input);
	lf_session_get_player_position(t->session, feet);
	rest_until_done(t, 200);
	lf_session_get_player_position(t->session, after);
	g_assert_cmpfloat(feet[0], ==, after[0]);
	g_assert_cmpfloat(feet[2], ==, after[2]);
	memset(&input, 0, sizeof(input));
	lf_session_set_player_input(t->session, &input);

	g_assert_cmpint(lf_entity_get_health(entity), ==, lf_entity_get_max_health(entity));
	g_assert_cmpint(lf_entity_get_fatigue(entity), ==, lf_entity_get_max_fatigue(entity));
	g_assert_cmpuint(log.finished, ==, 1);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_HEALED);
	g_assert_cmpint(log.hours, >, 0);
	g_assert_cmpint(log.hours, ==, lf_rest_get_hours_passed(rest));
	g_assert_cmpuint(log.ends, ==, 1);
	g_assert_cmpstr(log.end_reason, ==, "healed");
	g_assert_cmpint(log.end_hours, ==, log.hours);
	g_assert_cmpfloat(lf_world_time_to_seconds(clock) - before, >=, 3600.0 * log.hours);
	/* one Medical use per hour */
	g_assert_true(lf_player_get_skill_uses(t->player, LF_SKILL_MEDICAL) > medical_uses ||
	              lf_entity_get_skill(entity, LF_SKILL_MEDICAL) > medical);

	/* already healed: ends at once */
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	step_ticks(t, 1);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_HEALED);
	g_assert_cmpint(log.hours, ==, 0);

	/* never healed (the health knocked back every hour): it ends after
	 * the rest window's hours all the same */
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	for (i = 0; i < LF_REST_MAX_HOURS + 10 && lf_rest_is_resting(rest); i++) {
		lf_entity_set_health(entity, 1);
		step_ticks(t, (guint)(LF_REST_HOUR_SECONDS / TICK) + 1);
	}
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_FINISHED);
	g_assert_cmpint(log.hours, ==, LF_REST_MAX_HOURS);

	/* --- for hours: exactly the hours, recovering --- */
	lf_entity_set_health(entity, 1);
	health = 1;
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 3, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(log.start_mode, ==, "for-hours");
	g_assert_cmpint(log.start_hours, ==, 3);
	rest_until_done(t, 5);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_FINISHED);
	g_assert_cmpint(log.hours, ==, 3);
	g_assert_cmpstr(log.end_reason, ==, "finished");
	g_assert_cmpint(lf_entity_get_health(entity), >=, health + 3);

	/* --- cancelled --- */
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 10, &error));
	step_ticks(t, (guint)(LF_REST_HOUR_SECONDS / TICK) + 1);
	g_assert_true(lf_rest_is_resting(rest));
	lf_rest_cancel(rest);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_CANCELLED);
	g_assert_cmpint(log.hours, ==, 1);
	g_assert_cmpstr(log.end_reason, ==, "cancelled");
	/* cancelling when nothing runs does nothing */
	lf_rest_cancel(rest);
	g_assert_cmpuint(log.finished, ==, 5);

	rest_log_clear(&log);
}

static void
test_rest_refusals(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfRest *rest;
	RestLog log;

	(void)data;
	rest = lf_session_get_rest(t->session);
	watch_rest(t, &log);

	/* --- hours out of range --- */
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, LF_REST_MAX_HOURS + 1,
	                             &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_LOITER, -2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(log.starts, ==, 0);

	/* --- a handler refuses --- */
	log.deny = TRUE;
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(log.starts, ==, 1);
	g_assert_false(lf_rest_is_resting(rest));
	log.deny = FALSE;

	/* --- already resting --- */
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- an enemy arriving interrupts at the next hour --- */
	step_ticks(t, (guint)(LF_REST_HOUR_SECONDS / TICK) + 1);
	g_assert_cmpint(lf_rest_get_hours_passed(rest), ==, 1);
	enemy = add_enemy(t, 5.0f, 0.0f, 5.0f);
	rest_until_done(t, 2);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_INTERRUPTED);
	g_assert_cmpstr(log.end_reason, ==, "interrupted");
	g_assert_cmpint(log.hours, ==, 2);

	/* --- enemies near: refused; far away or dead: allowed --- */
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	{
		gfloat far[3] = { 100.0f, 0.0f, 0.0f };

		lf_entity_set_position(LF_ENTITY(enemy), far);
		g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_LOITER, 1, &error));
		g_assert_no_error(error);
		rest_until_done(t, 2);
		g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_FINISHED);
	}
	{
		gfloat near[3] = { 1.0f, 0.0f, 0.0f };

		lf_entity_set_position(LF_ENTITY(enemy), near);
		lf_enemy_set_hostile(enemy, FALSE);
		g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_LOITER, 1, &error));
		g_assert_no_error(error);
		rest_until_done(t, 2);
		lf_enemy_set_hostile(enemy, TRUE);
	}

	/* --- a dead player cannot rest --- */
	lf_entity_die(LF_ENTITY(t->player), NULL);
	g_assert_false(lf_rest_start(rest, t->session, LF_REST_MODE_FOR_HOURS, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	rest_log_clear(&log);
}

static void
test_loiter_limit(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRest *rest;
	LfEntity *entity;
	RestLog log;

	(void)data;
	rest = lf_session_get_rest(t->session);
	entity = LF_ENTITY(t->player);
	watch_rest(t, &log);
	g_object_set(t->world.config, "enhancements-loiter-limit-hours", 2, NULL);

	/* --- more than the limit: shortened, no recovery --- */
	lf_entity_set_health(entity, 3);
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_LOITER, 5, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_rest_get_mode(rest), ==, LF_REST_MODE_LOITER);
	g_assert_cmpint(lf_rest_get_hours_requested(rest), ==, 2);
	g_assert_cmpint(log.start_hours, ==, 2);
	rest_until_done(t, 4);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_LOITER_LIMIT);
	g_assert_cmpstr(log.end_reason, ==, "loiter-limit");
	g_assert_cmpint(log.hours, ==, 2);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 3);

	/* --- within the limit: finished --- */
	g_assert_true(lf_rest_start(rest, t->session, LF_REST_MODE_LOITER, 1, &error));
	rest_until_done(t, 2);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_FINISHED);
	g_assert_cmpint(log.hours, ==, 1);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 3);
	rest_log_clear(&log);
}

/*
 * Skills rise at the skill check, not at the tally: the step checks
 * every LF_PROGRESSION_SKILL_CHECK_MINUTES game minutes (DFU RaiseSkills'
 * six-hour gate), with the tallies kept in between.
 */
static void
test_skill_check_gate(
	Prog          *t,
	gconstpointer  data
){
	LfWorldTime *clock;
	LfSkill skill;
	gint value;
	gint needed;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	g_assert_nonnull(clock);
	step_ticks(t, 1);

	skill = LF_SKILL_JUMPING;
	value = lf_entity_get_skill(LF_ENTITY(t->player), skill);
	needed = uses_needed(t->player, skill);
	lf_player_tally_skill(t->player, skill, needed);
	step_ticks(t, 2);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, skill), ==, needed);

	/* ten minutes short of six hours: still waiting */
	lf_world_time_raise_time(clock, (gdouble)(LF_PROGRESSION_SKILL_CHECK_MINUTES - 10) * 60.0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value);

	/* past six hours: the check raises the skill and restarts its tally */
	lf_world_time_raise_time(clock, 20.0 * 60.0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value + 1);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, skill), ==, 0);

	/* the next check is six hours later again */
	lf_player_tally_skill(t->player, skill, uses_needed(t->player, skill));
	lf_world_time_raise_time(clock, 60.0 * 60.0);
	step_ticks(t, 1);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), skill), ==, value + 1);
}

/* a rest long enough for the rest skill check turns level ups into points */
static void
test_rest_skill_check(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfProgression *progression;
	LfCareer *career;
	LevelLog log;
	gint jumping;

	(void)data;
	progression = lf_session_get_progression(t->session);
	career = lf_entity_get_career(LF_ENTITY(t->player));
	memset(&log, 0, sizeof(log));
	g_signal_connect(progression, "level-up", G_CALLBACK(on_level_up), &log);
	step_ticks(t, 1);

	/* a skill raised behind the tallies' back: the level waits for a check */
	lf_entity_set_skill(LF_ENTITY(t->player), career->primary_skills[2],
	                    lf_entity_get_skill(LF_ENTITY(t->player), career->primary_skills[2]) + 5);
	/* tallied uses wait for it too (DFU raises skills after the rest) */
	jumping = lf_entity_get_skill(LF_ENTITY(t->player), LF_SKILL_JUMPING);
	lf_player_tally_skill(t->player, LF_SKILL_JUMPING, uses_needed(t->player, LF_SKILL_JUMPING));
	g_assert_true(lf_rest_start(lf_session_get_rest(t->session), t->session,
	                            LF_REST_MODE_FOR_HOURS, 8, &error));
	g_assert_no_error(error);
	rest_until_done(t, 10);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(t->player)), ==, 2);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(t->player), LF_SKILL_JUMPING), ==, jumping + 1);
	g_assert_cmpuint(log.signals, ==, 1);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), >=,
	                LF_PROGRESSION_BONUS_POINTS_MIN);
}

/* ------------------------------------------------------------------ */
/* windows                                                             */
/* ------------------------------------------------------------------ */

static LfUiManager *
install_windows(Prog *t)
{
	g_autoptr(GError) error = NULL;
	LfUiManager *ui;

	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	return ui;
}

static LfUiFrame *
frame_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static const gchar *
text_of(
	LfUiManager *ui,
	const gchar *name
){
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(ui, name)));
}

static void
click(
	LfUiManager *ui,
	const gchar *name,
	gint         button
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame_of(ui, name)), button));
}

static gboolean
shown(
	LfUiManager *ui,
	const gchar *name
){
	return lf_ui_frame_is_shown(frame_of(ui, name));
}

static void
test_character_sheet(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *level = NULL;
	g_autofree gchar *strength = NULL;
	LfProgression *progression;
	LfEntity *entity;
	LfCareer *career;
	gint base;
	gint i;

	(void)data;
	ui = install_windows(t);
	progression = lf_session_get_progression(t->session);
	entity = LF_ENTITY(t->player);
	career = lf_entity_get_career(entity);

	/* --- the labels --- */
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_cmpstr(text_of(ui, "CharacterSheetName"), ==, "Tester");
	g_assert_cmpstr(text_of(ui, "CharacterSheetClass"), ==, career->name);
	g_assert_cmpstr(text_of(ui, "CharacterSheetLevel"), ==, "1");
	level = g_strdup_printf("%d", lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH));
	g_assert_cmpstr(text_of(ui, "CharacterSheetAttribute0"), ==, level);
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetHealth"), "/"));
	g_assert_false(shown(ui, "CharacterSheetBonus"));

	/* --- the portrait: the shared paper doll at DFU's 200,8 --- */
	g_assert_nonnull(frame_of(ui, "CharacterSheetPaperDoll"));
	g_assert_true(g_str_has_prefix(lf_ui_texture_get_source(
		LF_UI_TEXTURE(frame_of(ui, "CharacterSheetDollBackground"))), "classic:SCBG"));
	g_assert_nonnull(frame_of(ui, "CharacterSheetDollBody"));
	g_assert_nonnull(frame_of(ui, "CharacterSheetDollItem0"));

	/* --- the info buttons: a modal box closed by a click --- */
	click(ui, "CharacterSheetPrimarySkills", 0);
	g_assert_true(shown(ui, "CharacterSheetInfo"));
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetInfoText"), "Primary"));
	click(ui, "CharacterSheetLevelButton", 0);
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetInfoText"), "Primary"));
	click(ui, "CharacterSheetInfo", 0);
	g_assert_false(shown(ui, "CharacterSheetInfo"));
	click(ui, "CharacterSheetMiscSkills", 0);
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetInfoText"), "Miscellaneous"));
	click(ui, "CharacterSheetInfo", 0);
	click(ui, "CharacterSheetAffiliations", 0);
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetInfoText"), "Merchants"));
	click(ui, "CharacterSheetInfo", 0);
	click(ui, "CharacterSheetExit", 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));

	/* --- a level up opens the sheet in level-up mode --- */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	lf_entity_set_skill(entity, career->primary_skills[0],
	                    lf_entity_get_skill(entity, career->primary_skills[0]) + 3);
	g_assert_true(lf_progression_check_skills(progression, lf_session_get_random(t->session)));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(shown(ui, "CharacterSheetBonus"));
	g_assert_cmpstr(text_of(ui, "CharacterSheetLevel"), ==, "2");

	/* fix the pool to 5 for the clicks below */
	state = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <5>, 'known-level': <2>}"));
	g_assert_true(lf_progression_restore_state(progression, state, &error));
	g_assert_no_error(error);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_cmpstr(text_of(ui, "CharacterSheetBonus"), ==, "Bonus 5");

	/* left click adds, right click takes back */
	base = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH);
	click(ui, "CharacterSheetAttributeButton0", 0);
	click(ui, "CharacterSheetAttributeButton0", 0);
	click(ui, "CharacterSheetAttributeButton0", 1);
	strength = g_strdup_printf("%d", base + 1);
	g_assert_cmpstr(text_of(ui, "CharacterSheetAttribute0"), ==, strength);
	g_assert_cmpstr(text_of(ui, "CharacterSheetBonus"), ==, "Bonus 4");
	/* the points are not spent yet */
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH), ==, base);

	/* exit with points left: refused with a message */
	click(ui, "CharacterSheetExit", 0);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_true(shown(ui, "CharacterSheetInfo"));
	g_assert_nonnull(strstr(text_of(ui, "CharacterSheetInfoText"), "bonus points"));
	click(ui, "CharacterSheetInfo", 0);

	/* the rest on endurance: spent at exit */
	for (i = 0; i < 4; i++)
		click(ui, "CharacterSheetAttributeButton4", 0);
	/* a further click with nothing left does nothing */
	click(ui, "CharacterSheetAttributeButton4", 0);
	g_assert_cmpstr(text_of(ui, "CharacterSheetBonus"), ==, "Bonus 0");
	base = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_ENDURANCE);
	click(ui, "CharacterSheetExit", 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_ENDURANCE), ==, base + 4);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);

	/* --- closing otherwise keeps pending points --- */
	g_clear_pointer(&state, g_variant_unref);
	state = g_variant_ref_sink(g_variant_new_parsed("{'bonus-points': <4>, 'known-level': <2>}"));
	g_assert_true(lf_progression_restore_state(progression, state, &error));
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	click(ui, "CharacterSheetAttributeButton1", 0);
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 4);
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_cmpstr(text_of(ui, "CharacterSheetBonus"), ==, "Bonus 4");

	/* the inventory button switches windows */
	click(ui, "CharacterSheetInventory", 0);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));

	/* so do the spellbook and the logbook buttons (DFU's
	 * dfuiOpenSpellBookWindow and dfuiOpenQuestJournalWindow) */
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	click(ui, "CharacterSheetSpellbook", 0);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_false(shown(ui, "CharacterSheetInfo"));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	click(ui, "CharacterSheetLogbook", 0);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
}

static void
test_rest_window(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfRest *rest;
	LfEntity *entity;
	RestLog log;
	guint guard;

	(void)data;
	ui = install_windows(t);
	rest = lf_session_get_rest(t->session);
	entity = LF_ENTITY(t->player);
	watch_rest(t, &log);

	/* --- the selection --- */
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));
	g_assert_true(shown(ui, "RestWindowMain"));
	g_assert_false(shown(ui, "RestWindowCounter"));
	g_assert_false(shown(ui, "RestWindowPrompt"));

	/* --- for hours: the prompt, digits and + / - --- */
	click(ui, "RestWindowForHours", 0);
	g_assert_true(shown(ui, "RestWindowPrompt"));
	g_assert_cmpstr(text_of(ui, "RestWindowPromptText"), ==, "1_");
	click(ui, "RestWindowPromptPlus", 0);
	click(ui, "RestWindowPromptPlus", 0);
	g_assert_cmpstr(text_of(ui, "RestWindowPromptText"), ==, "3_");
	click(ui, "RestWindowPromptMinus", 0);
	g_assert_cmpstr(text_of(ui, "RestWindowPromptText"), ==, "2_");
	/* the selection buttons are dead while the prompt shows */
	click(ui, "RestWindowUntilHealed", 0);
	g_assert_false(lf_rest_is_resting(rest));
	click(ui, "RestWindowPromptOk", 0);
	g_assert_true(lf_rest_is_resting(rest));
	g_assert_cmpint(lf_rest_get_hours_requested(rest), ==, 2);
	g_assert_false(shown(ui, "RestWindowMain"));
	g_assert_true(shown(ui, "RestWindowCounter"));
	g_assert_cmpstr(text_of(ui, "RestWindowCounterText"), ==, "2");

	/* the counter follows the hours (OnUpdate), the window closes at the end */
	step_ticks(t, (guint)(LF_REST_HOUR_SECONDS / TICK) + 1);
	lf_ui_manager_update(ui, TICK);
	g_assert_cmpstr(text_of(ui, "RestWindowCounterText"), ==, "1");
	rest_until_done(t, 2);
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_FINISHED);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));

	/* --- until healed, stopped by the stop button --- */
	lf_entity_set_health(entity, 1);
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	click(ui, "RestWindowUntilHealed", 0);
	g_assert_true(lf_rest_is_resting(rest));
	g_assert_cmpstr(text_of(ui, "RestWindowCounterText"), ==, "0");
	/* the game holds the session behind the window: the window runs it */
	for (guard = 0; guard < (guint)(LF_REST_HOUR_SECONDS / TICK) + 1; guard++)
		lf_ui_manager_update(ui, TICK);
	g_assert_true(lf_rest_is_resting(rest));
	g_assert_cmpint(lf_rest_get_hours_passed(rest), ==, 1);
	g_assert_cmpstr(text_of(ui, "RestWindowCounterText"), ==, "1");
	click(ui, "RestWindowStop", 0);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_CANCELLED);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));

	/* --- closing the window stops the rest --- */
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	click(ui, "RestWindowUntilHealed", 0);
	g_assert_true(lf_rest_is_resting(rest));
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(log.reason, ==, LF_REST_END_REASON_CANCELLED);

	/* --- loiter over the limit: refused by the prompt --- */
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	click(ui, "RestWindowLoiter", 0);
	for (guard = 0; guard < 10; guard++)
		click(ui, "RestWindowPromptPlus", 0);
	click(ui, "RestWindowPromptOk", 0);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_nonnull(strstr(text_of(ui, "RestWindowNote"), "loiter"));
	click(ui, "RestWindowPromptCancel", 0);
	g_assert_false(shown(ui, "RestWindowPrompt"));

	/* --- enemies near: the refusal shows in the window --- */
	enemy = add_enemy(t, 3.0f, 0.0f, 0.0f);
	click(ui, "RestWindowUntilHealed", 0);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));
	g_assert_nonnull(strstr(text_of(ui, "RestWindowNote"), "enemies"));

	/* --- reopening clears the note --- */
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_null(text_of(ui, "RestWindowNote"));
	rest_log_clear(&log);
}

/* the windows' connections end with the manager; the session lives on */
static void
test_windows_outlive(
	Prog          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiManager *ui;

	(void)data;
	ui = install_windows(t);
	g_object_unref(ui);
	/* a level up and a finished rest without the windows */
	lf_entity_set_skill(LF_ENTITY(t->player),
	                    lf_entity_get_career(LF_ENTITY(t->player))->primary_skills[0], 99);
	g_assert_true(lf_progression_check_skills(lf_session_get_progression(t->session),
	                                          lf_session_get_random(t->session)));
	g_assert_true(lf_rest_start(lf_session_get_rest(t->session), t->session,
	                            LF_REST_MODE_LOITER, 1, &error));
	g_assert_no_error(error);
	rest_until_done(t, 2);
}

/* ------------------------------------------------------------------ */
/* lf.progression                                                      */
/* ------------------------------------------------------------------ */

static gboolean
lua_boolean(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;
	gboolean result;

	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner)),
	                                       name, &value, &error));
	g_assert_no_error(error);
	if (!G_VALUE_HOLDS_BOOLEAN(&value))
		g_error("lua global %s is not a boolean", name);
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

/* PRIMARY is set to the quick-start class's first primary skill */
static const gchar script_progression[] =
	"function run(ev)\n"
	"  level_one = lf.progression.level() == 1\n"
	"  no_points = lf.progression.bonus_points() == 0\n"
	"  bad_attribute = not pcall(lf.progression.spend, 'charm', 1)\n"
	"  overspend = not pcall(lf.progression.spend, 'strength', 1)\n"
	"  uses = lf.progression.skill_uses('running') >= 0\n"
	"  bad_skill = not pcall(lf.progression.skill_uses, 'flying')\n"
	"  no_level = lf.progression.check_skills() == false\n"
	"  local before = lf.progression.skill_uses('running')\n"
	"  tallied = lf.progression.tally('running', 1) == before + 1 and\n"
	"            lf.progression.skill_uses('running') == before + 1\n"
	"  bad_tally = not pcall(lf.progression.tally, 'flying', 1) and\n"
	"              not pcall(lf.progression.tally, 'running', 0)\n"
	"  free = lf.progression.encumbrance() < 1 and lf.progression.speed_scale() == 1\n"
	"  fatigue = lf.progression.fatigue() > 0\n"
	"  bad_mode = not pcall(lf.progression.rest, 'nap', 2)\n"
	"  bad_hours = not pcall(lf.progression.rest, 'for-hours', 0)\n"
	"  rested = lf.progression.rest('for-hours', 2) and lf.progression.resting()\n"
	"  twice = not pcall(lf.progression.rest, 'loiter', 1)\n"
	"  cancelled = lf.progression.cancel_rest() and not lf.progression.resting()\n"
	"  hours = lf.progression.hours_rested() == 0\n"
	"  local leveled, guard = false, 0\n"
	"  while not leveled and guard < 50 do\n"
	"    lf.progression.tally(PRIMARY, 20000)\n"
	"    leveled = lf.progression.check_skills()\n"
	"    guard = guard + 1\n"
	"  end\n"
	"  level_two = leveled and lf.progression.level() == 2 and\n"
	"              lf.progression.bonus_points() > 0\n"
	"end\n"
	"lf.on('shutdown', 'run')\n";

static void
test_script_api(
	Prog          *t,
	gconstpointer  data
){
	static const gchar *const flags[] = {
		"level_one", "no_points", "bad_attribute", "overspend", "uses", "bad_skill",
		"no_level", "tallied", "bad_tally", "free", "fatigue", "bad_mode", "bad_hours", "rested", "twice",
		"cancelled", "hours", "level_two"
	};
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) shutdown = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *script = NULL;
	LfCareer *career;
	guint i;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	/* tally() levels the player up through a primary skill */
	career = lf_entity_get_career(LF_ENTITY(t->player));
	g_assert_nonnull(career);
	script = g_strdup_printf("PRIMARY = '%s'\n%s",
	                         lf_enum_to_nick(LF_TYPE_SKILL, (gint)career->primary_skills[0]),
	                         script_progression);
	path = g_build_filename(t->world.root, "progression.lua", NULL);
	g_assert_true(g_file_set_contents(path, script, -1, &error));
	g_assert_no_error(error);
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);

	shutdown = lf_hook_event_new(LF_HOOK_SHUTDOWN);
	lf_hook_bus_emit(t->world.hooks, shutdown);
	for (i = 0; i < G_N_ELEMENTS(flags); i++)
		if (!lua_boolean(host, owner, flags[i]))
			g_error("lf.progression check %s failed", flags[i]);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Prog, NULL, prog_setup, func, prog_teardown)
	ADD("/progression/tallies-level-up", test_tallies_level_up);
	ADD("/progression/spend-bonus-points", test_spend_bonus_points);
	ADD("/progression/save-state", test_save_state);
	ADD("/progression/exhaustion", test_exhaustion);
	ADD("/progression/encumbrance-slows-motor", test_encumbrance_slows_motor);
	ADD("/progression/rest/heals", test_rest_heals);
	ADD("/progression/rest/refusals", test_rest_refusals);
	ADD("/progression/rest/loiter-limit", test_loiter_limit);
	ADD("/progression/rest/skill-check", test_rest_skill_check);
	ADD("/progression/skill-check-gate", test_skill_check_gate);
	ADD("/progression/windows/character-sheet", test_character_sheet);
	ADD("/progression/windows/rest", test_rest_window);
	ADD("/progression/windows/outlive", test_windows_outlive);
	ADD("/progression/script-api", test_script_api);
#undef ADD
	g_test_add_func("/progression/fatigue-running", test_fatigue_and_running);

	return g_test_run();
}
