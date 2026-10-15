/*
 * test-session.c - LfSession, the new game and the headless loop (U2.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every test runs on the synthetic world of fixtures/lf-test-session.h
 * (lf_tl_make_overworld()): MAPS.BSA, BLOCKS.BSA, WOODS.WLD and a town
 * with a dungeon standing in for Privateer's Hold.  Nothing reads the
 * real data or the developer's home (G_TEST_OPTION_ISOLATE_DIRS).
 *
 * The world's transitions (U2.4), the motor (U2.3) and the activation
 * (U2.5) are written in parallel with this unit.  Where a test needs
 * them it accepts their contract stub (LF_ERROR_NOT_IMPLEMENTED naming
 * the expected function, which still proves which transition the start
 * rule chose), checks the failure path, and is reported as skipped; the
 * same test checks the full behaviour once the units are merged.
 */

#include <librefall.h>
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-data.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define EPS (1e-9)

/* main.c's exit codes */
#define EXIT_OK    (0)
#define EXIT_USAGE (1)
#define EXIT_DATA  (2)
#define EXIT_GAME  (4)

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	GPtrArray *events;     /* LfHookEvent references, in order */
	GPtrArray *messages;   /* gchar *, LfSession::message texts */
	guint      quit_at;    /* post-update count requesting a quit, 0 never */
	guint      post;       /* post-update count */
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	f->events = g_ptr_array_new_with_free_func(g_object_unref);
	f->messages = g_ptr_array_new_with_free_func(g_free);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->session);
	g_ptr_array_unref(f->events);
	g_ptr_array_unref(f->messages);
	lf_ts_world_teardown(&f->world);
}

/* the session on the fixture's world, created on demand */
static LfSession *
session(Fixture *f)
{
	if (f->session == NULL)
		f->session = lf_ts_world_new_session(&f->world);
	return f->session;
}

/* ------------------------------------------------------------------ */
/* Recording                                                            */

static gboolean
record_event(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	f = (Fixture *)user_data;
	g_ptr_array_add(f->events, g_object_ref(event));
	return FALSE;
}

static void
record(
	Fixture     *f,
	LfHookPoint  point
){
	lf_hook_bus_connect(f->world.hooks, point, record_event, f, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
}

/* events of @point recorded so far */
static guint
count_events(
	Fixture     *f,
	LfHookPoint  point
){
	guint i;
	guint n;

	n = 0;
	for (i = 0; i < f->events->len; i++) {
		if (lf_hook_event_get_point((LfHookEvent *)g_ptr_array_index(f->events, i)) == point)
			n++;
	}
	return n;
}

/* the last recorded event of @point, or NULL */
static LfHookEvent *
last_event(
	Fixture     *f,
	LfHookPoint  point
){
	guint i;

	for (i = f->events->len; i > 0; i--) {
		LfHookEvent *event;

		event = (LfHookEvent *)g_ptr_array_index(f->events, i - 1);
		if (lf_hook_event_get_point(event) == point)
			return event;
	}
	return NULL;
}

static void
on_message(
	LfSession   *s,
	const gchar *text,
	gpointer     user_data
){
	Fixture *f;

	(void)s;
	f = (Fixture *)user_data;
	g_ptr_array_add(f->messages, g_strdup(text));
}

/* post-update handler: counts ticks and quits at f->quit_at with 7 */
static gboolean
quit_on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	(void)event;
	f = (Fixture *)user_data;
	f->post++;
	if (f->quit_at != 0 && f->post == f->quit_at)
		lf_session_request_quit(f->session, 7);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Construction                                                         */

static void
test_new(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;

	(void)data;

	g_object_set(f->world.config, "debug-seed", 42, "debug-fixed-dt", 0.02, NULL);
	s = session(f);

	/* borrowed collaborators, the ones it was given and the ones it made */
	g_assert_true(lf_session_get_config(s) == f->world.config);
	g_assert_true(lf_session_get_hooks(s) == f->world.hooks);
	g_assert_true(lf_session_get_vfs(s) == f->world.vfs);
	g_assert_true(LF_IS_ASSETS(lf_session_get_assets(s)));
	g_assert_true(LF_IS_WORLD(lf_session_get_world(s)));
	g_assert_true(LF_IS_WORLD_TIME(lf_session_get_world_time(s)));
	g_assert_true(LF_IS_PLAYER_MOTOR(lf_session_get_player_motor(s)));
	g_assert_true(LF_IS_ACTION_SYSTEM(lf_session_get_action_system(s)));
	g_assert_true(LF_IS_ACTIVATION(lf_session_get_activation(s)));

	/* the world shares the session clock; the motor collides with the
	 * world's collision (the same object across transitions) */
	g_assert_true(lf_world_get_clock(lf_session_get_world(s)) == lf_session_get_world_time(s));
	g_assert_true(lf_player_motor_get_collision_world(lf_session_get_player_motor(s)) ==
	              lf_world_get_collision(lf_session_get_world(s)));
	g_assert_nonnull(lf_world_get_maps(lf_session_get_world(s)));
	g_assert_nonnull(lf_world_get_blocks(lf_session_get_world(s)));

	/* nothing started yet */
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(s)), ==, LF_SPACE_NONE);
	g_assert_null(lf_session_get_player_name(s));
	g_assert_null(lf_session_get_player_class(s));
	g_assert_null(lf_session_get_pending_quests(s)[0]);
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 0);
	g_assert_cmpfloat(lf_session_get_time(s), ==, 0.0);
	g_assert_false(lf_session_get_quit_requested(s, NULL));
	lf_session_get_player_position(s, feet);
	g_assert_cmpfloat(feet[0], ==, 0.0f);
	lf_session_get_player_look(s, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 180.0f);
	g_assert_cmpfloat(pitch, ==, 0.0f);

	/* debug.seed and debug.fixed-dt */
	g_assert_cmpuint(lf_session_get_seed(s), ==, 42);
	g_assert_cmpfloat_with_epsilon(lf_session_get_fixed_dt(s), 0.02, EPS);
}

/* a missing MAPS.BSA or BLOCKS.BSA is NOT_FOUND, corrupt data an error */
static void
test_new_missing_data(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *s;

	(void)data;

	blocks = g_build_filename(f->world.arena2, "BLOCKS.BSA", NULL);
	g_assert_cmpint(g_unlink(blocks), ==, 0);
	s = lf_session_new(f->world.config, f->world.hooks, f->world.vfs, &error);
	g_assert_null(s);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "BLOCKS.BSA"));
	g_clear_error(&error);

	maps = g_build_filename(f->world.arena2, "MAPS.BSA", NULL);
	g_assert_true(g_file_set_contents(maps, "not a BSA", -1, NULL));
	s = lf_session_new(f->world.config, f->world.hooks, f->world.vfs, &error);
	g_assert_null(s);
	g_assert_nonnull(error);
	g_clear_error(&error);

	g_assert_cmpint(g_unlink(maps), ==, 0);
	s = lf_session_new(f->world.config, f->world.hooks, f->world.vfs, &error);
	g_assert_null(s);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "MAPS.BSA"));
}

/* without WOODS.WLD the session still opens (dungeons need no terrain);
 * a damaged WOODS.WLD is an error */
static void
test_new_woods(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *woods = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *s;

	(void)data;

	woods = g_build_filename(f->world.arena2, "WOODS.WLD", NULL);
	g_assert_true(g_file_set_contents(woods, "short", -1, NULL));
	s = lf_session_new(f->world.config, f->world.hooks, f->world.vfs, &error);
	g_assert_null(s);
	g_assert_nonnull(error);
	g_clear_error(&error);

	g_assert_cmpint(g_unlink(woods), ==, 0);
	g_assert_true(LF_IS_SESSION(session(f)));
}

/* ------------------------------------------------------------------ */
/* Randomness                                                           */

static void
test_seed(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfSession) a = NULL;
	g_autoptr(LfSession) b = NULL;
	g_autoptr(LfSession) c = NULL;
	g_autoptr(LfSession) again = NULL;
	gint32 values[16];
	gboolean differs;
	guint32 seed;
	guint i;

	(void)data;

	/* --- the same seed gives the same sequence --- */
	g_object_set(f->world.config, "debug-seed", 7, NULL);
	a = lf_ts_world_new_session(&f->world);
	b = lf_ts_world_new_session(&f->world);
	for (i = 0; i < G_N_ELEMENTS(values); i++) {
		gint32 v;

		values[i] = lf_session_random_int_range(a, -5, 1000);
		v = lf_session_random_int_range(b, -5, 1000);
		g_assert_cmpint(values[i], ==, v);
		g_assert_cmpint(values[i], >=, -5);
		g_assert_cmpint(values[i], <, 1000);
		g_assert_cmpfloat(lf_session_random_double(a), ==, lf_session_random_double(b));
	}

	/* an empty range yields its start and does not consume a draw */
	g_assert_cmpint(lf_session_random_int_range(a, 3, 3), ==, 3);
	g_assert_cmpint(lf_session_random_int_range(a, 9, 2), ==, 9);
	g_assert_cmpint(lf_session_random_int_range(a, 0, 1 << 30), ==,
	                lf_session_random_int_range(b, 0, 1 << 30));

	/* --- a different seed differs somewhere --- */
	g_object_set(f->world.config, "debug-seed", 8, NULL);
	c = lf_ts_world_new_session(&f->world);
	differs = FALSE;
	for (i = 0; i < G_N_ELEMENTS(values); i++)
		differs |= lf_session_random_int_range(c, -5, 1000) != values[i];
	g_assert_true(differs);

	/* --- seed 0: drawn from the clock, reported, and reproducible --- */
	g_clear_object(&c);
	g_object_set(f->world.config, "debug-seed", 0, NULL);
	c = lf_ts_world_new_session(&f->world);
	seed = lf_session_get_seed(c);
	g_assert_cmpuint(seed, !=, 0);
	g_assert_cmpuint(seed, <=, (guint32)G_MAXINT);
	g_object_set(f->world.config, "debug-seed", (gint)seed, NULL);
	again = lf_ts_world_new_session(&f->world);
	for (i = 0; i < 8; i++)
		g_assert_cmpfloat(lf_session_random_double(c), ==, lf_session_random_double(again));
}

/* ------------------------------------------------------------------ */
/* Ticks                                                                */

/* fixed dt: accumulator, at most LF_SESSION_MAX_TICKS_PER_STEP per step */
static void
test_step_fixed(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;
	LfHookEvent *event;
	guint i;

	(void)data;

	g_object_set(f->world.config, "debug-fixed-dt", 0.01, NULL);
	s = session(f);
	record(f, LF_HOOK_PRE_UPDATE);
	record(f, LF_HOOK_POST_UPDATE);

	g_assert_cmpuint(lf_session_step(s, 0.025), ==, 2);
	g_assert_cmpuint(lf_session_step(s, 0.004), ==, 0);     /* 0.009 banked */
	g_assert_cmpuint(lf_session_step(s, 0.001), ==, 1);     /* exactly 0.010 */
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 3);
	g_assert_cmpfloat_with_epsilon(lf_session_get_time(s), 0.03, 1e-6);

	/* every tick: pre-update then post-update, each with the fixed dt */
	g_assert_cmpuint(f->events->len, ==, 6);
	for (i = 0; i < f->events->len; i++) {
		event = (LfHookEvent *)g_ptr_array_index(f->events, i);
		g_assert_cmpint(lf_hook_event_get_point(event), ==,
		                (i % 2) == 0 ? LF_HOOK_PRE_UPDATE : LF_HOOK_POST_UPDATE);
		g_assert_cmpfloat_with_epsilon(lf_hook_event_get_double(event, "delta", -1.0),
		                               0.01, EPS);
	}

	/* a long stall runs the cap and forgets the backlog */
	g_assert_cmpuint(lf_session_step(s, 10.0), ==, LF_SESSION_MAX_TICKS_PER_STEP);
	g_assert_cmpuint(lf_session_step(s, 0.0), ==, 0);
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 3 + LF_SESSION_MAX_TICKS_PER_STEP);

	/* junk deltas add nothing */
	g_assert_cmpuint(lf_session_step(s, -1.0), ==, 0);
	g_assert_cmpuint(lf_session_step(s, NAN), ==, 0);
	g_assert_cmpuint(lf_session_step(s, INFINITY), ==, 0);

	/* switching the tick length forgets the partial tick */
	lf_session_step(s, 0.009);
	lf_session_set_fixed_dt(s, 0.02);
	g_assert_cmpuint(lf_session_step(s, 0.011), ==, 0);
	g_assert_cmpuint(lf_session_step(s, 0.009), ==, 1);

	/* negative and non-finite fixed dt mean variable ticks */
	lf_session_set_fixed_dt(s, -3.0);
	g_assert_cmpfloat(lf_session_get_fixed_dt(s), ==, 0.0);
	lf_session_set_fixed_dt(s, NAN);
	g_assert_cmpfloat(lf_session_get_fixed_dt(s), ==, 0.0);
}

/* variable ticks: exactly one per step, clamped to LF_SESSION_MAX_DELTA */
static void
test_step_variable(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;

	(void)data;

	s = session(f);
	g_assert_cmpfloat(lf_session_get_fixed_dt(s), ==, 0.0);
	record(f, LF_HOOK_POST_UPDATE);

	g_assert_cmpuint(lf_session_step(s, 0.1), ==, 1);
	g_assert_cmpuint(lf_session_step(s, 5.0), ==, 1);
	g_assert_cmpuint(lf_session_step(s, -2.0), ==, 1);
	g_assert_cmpfloat_with_epsilon(lf_session_get_time(s), 0.1 + LF_SESSION_MAX_DELTA, 1e-9);
	g_assert_cmpfloat_with_epsilon(
		lf_hook_event_get_double(last_event(f, LF_HOOK_POST_UPDATE), "delta", -1.0), 0.0, EPS);
	g_assert_cmpuint(count_events(f, LF_HOOK_POST_UPDATE), ==, 3);
}

/* the clock runs with the ticks (world.time-scale) and time-of-day
 * fires when the hour turns */
static void
test_step_clock(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;
	LfWorldTime *clock;
	LfHookEvent *event;
	guint64 before;

	(void)data;

	g_object_set(f->world.config, "world-time-scale", 12.0, "debug-fixed-dt", 0.5, NULL);
	s = session(f);
	clock = lf_session_get_world_time(s);
	record(f, LF_HOOK_TIME_OF_DAY);

	lf_world_time_set(clock, 405, 0, 3, 13, 59, 55.0);
	lf_world_time_poll_changes(clock);
	before = lf_world_time_to_seconds(clock);

	/* 12x: one half-second tick is 6 game seconds, past 14:00 */
	g_assert_cmpuint(lf_session_step(s, 0.5), ==, 1);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, ==, 6);
	g_assert_cmpuint(count_events(f, LF_HOOK_TIME_OF_DAY), ==, 1);
	event = last_event(f, LF_HOOK_TIME_OF_DAY);
	g_assert_cmpint(lf_hook_event_get_int(event, "hour", -1), ==, 14);
	g_assert_cmpint(lf_hook_event_get_int(event, "day", -1), ==, 3);
	g_assert_cmpint(lf_hook_event_get_int(event, "month", -1), ==, 0);
	g_assert_cmpint(lf_hook_event_get_int(event, "year", -1), ==, 405);

	/* the same hour: no event */
	lf_session_step(s, 0.5);
	g_assert_cmpuint(count_events(f, LF_HOOK_TIME_OF_DAY), ==, 1);
}

/* the --no-window loop: frames, quits, the quit's exit code */
static void
test_headless(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfSession *s;
	gint code;

	(void)data;

	s = session(f);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_POST_UPDATE, quit_on_post_update, f, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	/* without a fixed dt each frame is one 1/60 s tick */
	g_assert_true(lf_session_run_headless(s, 10, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 10);
	g_assert_cmpfloat_with_epsilon(lf_session_get_time(s), 10.0 / 60.0, 1e-9);
	g_assert_false(lf_session_get_quit_requested(s, NULL));

	/* with one, each frame is exactly one fixed tick */
	lf_session_set_fixed_dt(s, 0.0166);
	g_assert_true(lf_session_run_headless(s, 5, &error));
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 15);
	g_assert_cmpfloat_with_epsilon(lf_session_get_time(s), 10.0 / 60.0 + 5 * 0.0166, 1e-9);

	/* frames = 0 runs until a quit; the quit stops after its tick */
	f->quit_at = f->post + 4;
	g_assert_true(lf_session_run_headless(s, 0, &error));
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 19);
	g_assert_true(lf_session_get_quit_requested(s, &code));
	g_assert_cmpint(code, ==, 7);

	/* the first request wins; a quit session runs no more frames */
	lf_session_request_quit(s, 3);
	g_assert_true(lf_session_get_quit_requested(s, &code));
	g_assert_cmpint(code, ==, 7);
	g_assert_true(lf_session_run_headless(s, 100, &error));
	g_assert_cmpuint(lf_session_get_tick_count(s), ==, 19);
}

/* a quit within a step's catch-up stops the remaining ticks */
static void
test_quit_in_step(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;

	(void)data;

	g_object_set(f->world.config, "debug-fixed-dt", 0.01, NULL);
	s = session(f);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_POST_UPDATE, quit_on_post_update, f, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	f->quit_at = 2;
	g_assert_cmpuint(lf_session_step(s, 0.05), ==, 2);
	g_assert_cmpuint(lf_session_step(s, 0.05), ==, 0);
}

/* two sessions with one seed and fixed dt run the same frames the same */
static void
test_deterministic(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfSession) a = NULL;
	g_autoptr(LfSession) b = NULL;
	LfMotorInput input;
	gfloat pa[3];
	gfloat pb[3];
	guint i;

	(void)data;

	g_object_set(f->world.config, "debug-seed", 99, "debug-fixed-dt", 0.0166, NULL);
	a = lf_ts_world_new_session(&f->world);
	b = lf_ts_world_new_session(&f->world);

	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.run = TRUE;
	for (i = 0; i < 30; i++) {
		LfSession *each[2];
		guint k;

		each[0] = a;
		each[1] = b;
		for (k = 0; k < 2; k++) {
			lf_session_set_player_look(each[k], (gfloat)(i * 7), 0.0f);
			lf_session_set_player_input(each[k], &input);
			lf_session_run_headless(each[k], 1, NULL);
		}
		g_assert_cmpint(lf_session_random_int_range(a, 0, 1000), ==,
		                lf_session_random_int_range(b, 0, 1000));
	}
	g_assert_cmpuint(lf_session_get_tick_count(a), ==, lf_session_get_tick_count(b));
	g_assert_cmpfloat(lf_session_get_time(a), ==, lf_session_get_time(b));
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(a)), ==,
	                 lf_world_time_to_seconds(lf_session_get_world_time(b)));
	lf_session_get_player_position(a, pa);
	lf_session_get_player_position(b, pb);
	g_assert_cmpmem(pa, sizeof(pa), pb, sizeof(pb));
}

/* ------------------------------------------------------------------ */
/* The player                                                           */

static void
test_look(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;
	gfloat yaw;
	gfloat pitch;

	(void)data;

	s = session(f);
	lf_session_set_player_look(s, 450.0f, 120.0f);
	lf_session_get_player_look(s, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 90.0f, 1e-4f);
	g_assert_cmpfloat(pitch, ==, 89.0f);

	lf_session_set_player_look(s, -90.0f, -200.0f);
	lf_session_get_player_look(s, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 270.0f, 1e-4f);
	g_assert_cmpfloat(pitch, ==, -89.0f);

	lf_session_set_player_look(s, NAN, INFINITY);
	lf_session_get_player_look(s, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 0.0f);
	g_assert_cmpfloat(pitch, ==, 0.0f);

	/* optional outs */
	lf_session_get_player_look(s, NULL, NULL);
}

static void
test_teleport_and_character(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;
	gfloat feet[3] = { 1.5f, -2.0f, 30.25f };
	gfloat got[3];

	(void)data;

	s = session(f);
	lf_session_teleport_player(s, feet);
	lf_session_get_player_position(s, got);
	g_assert_cmpmem(got, sizeof(got), feet, sizeof(feet));

	lf_session_set_player_character(s, "Ada", "Mage");
	g_assert_cmpstr(lf_session_get_player_name(s), ==, "Ada");
	g_assert_cmpstr(lf_session_get_player_class(s), ==, "Mage");
	lf_session_set_player_character(s, "Bo", "Monk");
	g_assert_cmpstr(lf_session_get_player_name(s), ==, "Bo");
	g_assert_cmpstr(lf_session_get_player_class(s), ==, "Monk");

	/* the record may be set from itself, and NULL clears it */
	lf_session_set_player_character(s, lf_session_get_player_name(s),
	                                lf_session_get_player_class(s));
	g_assert_cmpstr(lf_session_get_player_name(s), ==, "Bo");
	lf_session_set_player_character(s, NULL, "Monk");
	g_assert_null(lf_session_get_player_name(s));
	g_assert_null(lf_session_get_player_class(s));

	/* input latching and clearing never fails, even before a game */
	lf_session_set_player_input(s, NULL);
	g_assert_cmpuint(lf_session_step(s, 0.01), ==, 1);
}

/* activation goes through LfActivation; with an empty world nothing is hit */
static void
test_activate(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;
	LfSession *s;

	(void)data;

	s = session(f);
	memset(&result, 0xff, sizeof(result));
	if (!lf_session_activate(s, &result, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED);
		g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
		g_test_skip("LfActivation is the contract stub (U2.5)");
		return;
	}
	g_assert_no_error(error);
	g_assert_false(result.hit);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
}

/* messages of the activation and actions reach LfSession::message */
static void
test_messages(
	Fixture       *f,
	gconstpointer  data
){
	LfSession *s;

	(void)data;

	s = session(f);
	g_signal_connect(s, "message", G_CALLBACK(on_message), f);

	lf_session_post_message(s, "posted");
	g_signal_emit_by_name(lf_session_get_activation(s), "message", "This door is locked.");
	g_signal_emit_by_name(lf_session_get_action_system(s), "message", "moved");

	g_assert_cmpuint(f->messages->len, ==, 3);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->messages, 0), ==, "posted");
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->messages, 1), ==, "This door is locked.");
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->messages, 2), ==, "moved");
}

/* forwarding stops with the session: no use after free */
static void
test_messages_after_dispose(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfActivation) activation = NULL;
	g_autoptr(LfActionSystem) actions = NULL;

	(void)data;

	activation = (LfActivation *)g_object_ref(lf_session_get_activation(session(f)));
	actions = (LfActionSystem *)g_object_ref(lf_session_get_action_system(f->session));
	g_clear_object(&f->session);
	g_signal_emit_by_name(activation, "message", "nobody listens");
	g_signal_emit_by_name(actions, "message", "nobody listens");
}

static void
test_pending_quests(
	Fixture       *f,
	gconstpointer  data
){
	const gchar * const *quests;
	LfSession *s;

	(void)data;

	s = session(f);
	lf_session_add_pending_quest(s, "_TUTOR__");
	lf_session_add_pending_quest(s, "_BRISIEN");
	lf_session_add_pending_quest(s, "_brisien");     /* already queued */
	quests = lf_session_get_pending_quests(s);
	g_assert_cmpuint(g_strv_length((gchar **)quests), ==, 2);
	g_assert_cmpstr(quests[0], ==, "_TUTOR__");
	g_assert_cmpstr(quests[1], ==, "_BRISIEN");

	lf_session_clear_pending_quests(s);
	g_assert_null(lf_session_get_pending_quests(s)[0]);
	lf_session_add_pending_quest(s, "S0000999");
	g_assert_cmpstr(lf_session_get_pending_quests(s)[0], ==, "S0000999");
}

/* ------------------------------------------------------------------ */
/* New game: resolving the start                                        */

static void
test_resolve_start(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	gint x;
	gint y;

	(void)data;

	maps = lf_world_get_maps(lf_session_get_world(session(f)));
	options = lf_new_game_options_new();

	/* --- the cell of a location with a dungeon --- */
	options->cell_x = LF_TS_DUNGEON_X;
	options->cell_y = LF_TS_DUNGEON_Y;
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, &location, &error));
	g_assert_no_error(error);
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
	g_assert_nonnull(location);
	g_assert_cmpstr(lf_location_get_name(location), ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpint(lf_new_game_get_start_space(location, TRUE), ==, LF_SPACE_DUNGEON);
	g_assert_cmpint(lf_new_game_get_start_space(location, FALSE), ==, LF_SPACE_EXTERIOR);
	g_clear_pointer(&location, lf_location_unref);

	/* --- a town without a dungeon starts outside either way --- */
	options->cell_x = LF_TS_TOWN_X;
	options->cell_y = LF_TS_TOWN_Y;
	g_assert_true(lf_new_game_resolve_start(maps, options, NULL, NULL, &location, &error));
	g_assert_cmpstr(lf_location_get_name(location), ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(lf_new_game_get_start_space(location, TRUE), ==, LF_SPACE_EXTERIOR);
	g_clear_pointer(&location, lf_location_unref);

	/* --- an empty cell is no error, just no location --- */
	options->cell_x = LF_TS_EMPTY_X;
	options->cell_y = LF_TS_EMPTY_Y;
	location = (LfLocation *)0x1;
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, &location, &error));
	g_assert_no_error(error);
	g_assert_null(location);
	g_assert_cmpint(x, ==, LF_TS_EMPTY_X);

	/* --- cells clamp to the map --- */
	options->cell_x = 5000;
	options->cell_y = -3;
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, NULL, &error));
	g_assert_cmpint(x, ==, LF_MAP_PIXEL_WIDTH - 1);
	g_assert_cmpint(y, ==, 0);

	/* --- a name wins over the cell, any case, optionally by region --- */
	options->location = g_strdup("sentinel DOCKS");
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, &location, &error));
	g_assert_no_error(error);
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	g_assert_cmpstr(lf_location_get_name(location), ==, LF_TS_TOWN_NAME);
	g_clear_pointer(&location, lf_location_unref);

	/* "castle TEST" exists twice; the region picks region 2's at (5, 5) */
	g_free(options->location);
	options->location = g_strdup("Castle Test");
	options->region = g_strdup(lf_maps_file_get_region_name(2));
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, &location, &error));
	g_assert_no_error(error);
	g_assert_cmpint(x, ==, 5);
	g_assert_cmpint(y, ==, 5);
	g_assert_false(lf_location_has_dungeon(location));
	g_clear_pointer(&location, lf_location_unref);

	/* an empty name means "use the cell" */
	g_free(options->location);
	options->location = g_strdup("");
	options->cell_x = LF_TS_DUNGEON_X;
	options->cell_y = LF_TS_DUNGEON_Y;
	g_assert_true(lf_new_game_resolve_start(maps, options, &x, &y, NULL, &error));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);

	/* --- an unknown name is NOT_FOUND --- */
	g_free(options->location);
	options->location = g_strdup("Nowhere At All");
	g_clear_pointer(&options->region, g_free);
	g_assert_false(lf_new_game_resolve_start(maps, options, &x, &y, &location, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* ------------------------------------------------------------------ */
/* New game: starting                                                   */

/*
 * start_game:
 * lf_new_game_start() with @options.  With LfWorld's transitions still
 * the U2.0 stub the failure must name @expected_function (the start
 * rule's choice) and leave the session untouched; returns FALSE then.
 */
static gboolean
start_game(
	Fixture                *f,
	const LfNewGameOptions *options,
	const gchar            *expected_function
){
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	guint64 before;

	clock = lf_session_get_world_time(session(f));
	lf_world_time_set(clock, 410, 5, 10, 2, 0, 0.0);
	before = lf_world_time_to_seconds(clock);

	if (lf_new_game_start(f->session, options, &error)) {
		g_assert_no_error(error);
		return TRUE;
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED);
	g_assert_nonnull(strstr(error->message, expected_function));

	/* the failed start restored clock and character, emitted nothing */
	g_assert_cmpuint(lf_world_time_to_seconds(clock), ==, before);
	g_assert_null(lf_session_get_player_name(f->session));
	g_assert_cmpuint(count_events(f, LF_HOOK_NEW_GAME), ==, 0);
	g_test_skip("LfWorld transitions are the contract stub (U2.4)");
	return FALSE;
}

/* the started game: classic time, quick character, quests, the hook */
static void
assert_started(
	Fixture     *f,
	LfSpace      space,
	gint         map_x,
	gint         map_y,
	const gchar *location_name,
	gboolean     tutorial
){
	LfSession *s;
	LfWorld *world;
	LfWorldTime *clock;
	LfHookEvent *event;
	LfArrivalPoint arrival;
	const gchar * const *quests;
	gfloat feet[3];
	gfloat yaw;

	s = f->session;
	world = lf_session_get_world(s);
	clock = lf_session_get_world_time(s);

	/* 13:30, 4th of Morning Star (zero-based day 3, month 0), 3E 405 */
	g_assert_cmpint(lf_world_time_get_year(clock), ==, 405);
	g_assert_cmpint(lf_world_time_get_month(clock), ==, 0);
	g_assert_cmpint(lf_world_time_get_day(clock), ==, 3);
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, 13);
	g_assert_cmpint(lf_world_time_get_minute(clock), ==, 30);

	g_assert_cmpstr(lf_session_get_player_name(s), ==, LF_NEW_GAME_QUICK_NAME);
	g_assert_cmpstr(lf_session_get_player_class(s), ==, "Spellsword");

	/* the space and the player at the arrival point, facing its heading */
	g_assert_cmpint(lf_world_get_space(world), ==, space);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_get_player_position(s, feet);
	g_assert_cmpmem(feet, sizeof(feet), arrival.position, sizeof(arrival.position));
	lf_session_get_player_look(s, &yaw, NULL);
	g_assert_cmpfloat_with_epsilon(yaw, fmodf(fmodf(arrival.yaw, 360.0f) + 360.0f, 360.0f), 1e-3f);

	/* StartNewCharacter's quests, queued for M7 */
	quests = lf_session_get_pending_quests(s);
	if (tutorial) {
		g_assert_cmpstr(quests[0], ==, "_TUTOR__");
		g_assert_cmpstr(quests[1], ==, "_BRISIEN");
		g_assert_null(quests[2]);
	} else {
		g_assert_cmpstr(quests[0], ==, "_BRISIEN");
		g_assert_null(quests[1]);
	}

	/* new-game, once, with every documented field */
	g_assert_cmpuint(count_events(f, LF_HOOK_NEW_GAME), ==, 1);
	event = last_event(f, LF_HOOK_NEW_GAME);
	g_assert_cmpint(lf_hook_event_get_int(event, "map-x", -1), ==, map_x);
	g_assert_cmpint(lf_hook_event_get_int(event, "map-y", -1), ==, map_y);
	g_assert_cmpstr(lf_hook_event_get_string(event, "space"), ==,
	                lf_enum_to_nick(LF_TYPE_SPACE, (gint)space));
	g_assert_cmpstr(lf_hook_event_get_string(event, "location-name"), ==, location_name);
	if (location_name != NULL)
		g_assert_nonnull(lf_hook_event_get_string(event, "region-name"));
	else
		g_assert_false(lf_hook_event_has_field(event, "region-name"));
	g_assert_cmpstr(lf_hook_event_get_string(event, "character-name"), ==, LF_NEW_GAME_QUICK_NAME);
	g_assert_cmpstr(lf_hook_event_get_string(event, "character-class"), ==, "Spellsword");
	g_assert_true(lf_hook_event_get_boolean(event, "quick-character", FALSE));
	g_assert_true(lf_hook_event_get_boolean(event, "tutorial", !tutorial) == tutorial);
}

/* start.in-dungeon = true at a location with a dungeon: its start marker */
static void
test_start_in_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;

	(void)data;

	session(f);
	record(f, LF_HOOK_NEW_GAME);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(options->in_dungeon);
	if (!start_game(f, options, "lf_world_enter_dungeon"))
		return;
	assert_started(f, LF_SPACE_DUNGEON, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
	               LF_TS_DUNGEON_NAME, TRUE);
}

/* start.in-dungeon = false: the same cell, outside */
static void
test_start_exterior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;

	(void)data;

	g_object_set(f->world.config, "start-in-dungeon", FALSE, "start-tutorial", FALSE, NULL);
	session(f);
	record(f, LF_HOOK_NEW_GAME);
	options = lf_new_game_options_new_from_config(f->world.config);
	if (!start_game(f, options, "lf_world_teleport_map_pixel"))
		return;
	assert_started(f, LF_SPACE_EXTERIOR, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
	               LF_TS_DUNGEON_NAME, FALSE);
}

/* start.in-dungeon = true where there is no dungeon: outside */
static void
test_start_no_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;

	(void)data;

	session(f);
	record(f, LF_HOOK_NEW_GAME);
	options = lf_new_game_options_new();
	options->location = g_strdup(LF_TS_TOWN_NAME);
	if (!start_game(f, options, "lf_world_teleport_map_pixel"))
		return;
	assert_started(f, LF_SPACE_EXTERIOR, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_TS_TOWN_NAME, TRUE);
}

/* a cell without a location: outside, no location fields */
static void
test_start_empty_cell(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;

	(void)data;

	session(f);
	record(f, LF_HOOK_NEW_GAME);
	options = lf_new_game_options_new();
	options->cell_x = LF_TS_EMPTY_X;
	options->cell_y = LF_TS_EMPTY_Y;
	if (!start_game(f, options, "lf_world_teleport_map_pixel"))
		return;
	assert_started(f, LF_SPACE_EXTERIOR, LF_TS_EMPTY_X, LF_TS_EMPTY_Y, NULL, TRUE);
}

/* an unknown start.location fails before anything changes */
static void
test_start_unknown_location(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *s;
	guint64 before;

	(void)data;

	s = session(f);
	record(f, LF_HOOK_NEW_GAME);
	lf_session_set_player_character(s, "Old", "Bard");
	lf_session_add_pending_quest(s, "KEEP");
	before = lf_world_time_to_seconds(lf_session_get_world_time(s));

	options = lf_new_game_options_new();
	options->location = g_strdup("Nowhere At All");
	g_assert_false(lf_new_game_start(s, options, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	g_assert_cmpstr(lf_session_get_player_name(s), ==, "Old");
	g_assert_cmpstr(lf_session_get_pending_quests(s)[0], ==, "KEEP");
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(s)), ==, before);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(s)), ==, LF_SPACE_NONE);
	g_assert_cmpuint(count_events(f, LF_HOOK_NEW_GAME), ==, 0);
}

/* a named character and class replace the quick-start defaults */
static void
test_start_character(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *s;

	(void)data;

	s = session(f);
	options = lf_new_game_options_new();
	options->character_name = g_strdup("Cyrus");
	g_free(options->quick_class);
	options->quick_class = g_strdup("Nightblade");
	if (!lf_new_game_start(s, options, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED);
		g_test_skip("LfWorld transitions are the contract stub (U2.4)");
		return;
	}
	g_assert_cmpstr(lf_session_get_player_name(s), ==, "Cyrus");
	g_assert_cmpstr(lf_session_get_player_class(s), ==, "Nightblade");
}

/* ------------------------------------------------------------------ */
/* The binary: librefall --no-window --new-game                         */

static void
test_binary_headless(
	Fixture       *f,
	gconstpointer  data
){
	const gchar *dungeon[] = {
		"--no-window", "--new-game", "--start-cell", "101,200", "--seed", "3",
		"--fixed-dt", "0.02", "--frames", "5", NULL
	};
	const gchar *outside[] = {
		"--no-window", "--new-game", "--start-cell", "101,200", "--no-start-in-dungeon",
		"--seed", "3", "--fixed-dt", "0.02", "--frames", "5", NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *out2 = NULL;
	g_autofree gchar *err2 = NULL;
	gint status;

	(void)data;

	/* --- in the dungeon --- */
	status = lf_ts_run_librefall(f->world.arena2, dungeon, &out, &err);
	if (status == EXIT_GAME && strstr(err, "lf_world_enter_dungeon is not implemented") != NULL) {
		/* the binary reached the new game and picked the dungeon */
		g_clear_pointer(&err, g_free);
		g_clear_pointer(&out, g_free);
		status = lf_ts_run_librefall(f->world.arena2, outside, &out, &err);
		g_assert_cmpint(status, ==, EXIT_GAME);
		g_assert_nonnull(strstr(err, "lf_world_teleport_map_pixel is not implemented"));
		g_test_skip("LfWorld transitions are the contract stub (U2.4)");
		return;
	}
	if (status != EXIT_OK)
		g_test_message("librefall stderr:\n%s", err);
	g_assert_cmpint(status, ==, EXIT_OK);
	g_assert_nonnull(strstr(out, "space      dungeon"));
	g_assert_nonnull(strstr(out, "map pixel  101, 200"));
	g_assert_nonnull(strstr(out, "location   Castle Test"));
	g_assert_nonnull(strstr(out, "character  Nameless (Spellsword)"));
	g_assert_nonnull(strstr(out, "ticks      5 (0.100 s)"));
	g_assert_nonnull(strstr(out, "seed       3"));
	g_assert_nonnull(strstr(out, "quests     _TUTOR__, _BRISIEN (pending)"));

	/* the same flags give the same run */
	status = lf_ts_run_librefall(f->world.arena2, dungeon, &out2, &err2);
	g_assert_cmpint(status, ==, EXIT_OK);
	g_assert_cmpstr(out, ==, out2);

	/* --- outside --- */
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);
	status = lf_ts_run_librefall(f->world.arena2, outside, &out, &err);
	if (status != EXIT_OK)
		g_test_message("librefall stderr:\n%s", err);
	g_assert_cmpint(status, ==, EXIT_OK);
	g_assert_nonnull(strstr(out, "space      exterior"));
}

/* data problems are reported, not crashed on */
static void
test_binary_missing_data(
	Fixture       *f,
	gconstpointer  data
){
	const gchar *args[] = { "--no-window", "--new-game", "--frames", "1", NULL };
	g_autofree gchar *blocks = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;

	(void)data;

	/* a corrupt BLOCKS.BSA passes install validation but not the reader */
	blocks = g_build_filename(f->world.arena2, "BLOCKS.BSA", NULL);
	g_assert_true(g_file_set_contents(blocks, "nope", -1, NULL));
	status = lf_ts_run_librefall(f->world.arena2, args, &out, &err);
	g_assert_cmpint(status, ==, EXIT_DATA);
	g_assert_nonnull(strstr(err, "librefall: "));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, fn) \
	g_test_add(path, Fixture, NULL, fixture_setup, fn, fixture_teardown)

	ADD("/session/new", test_new);
	ADD("/session/new/missing-data", test_new_missing_data);
	ADD("/session/new/woods", test_new_woods);
	ADD("/session/seed", test_seed);
	ADD("/session/step/fixed", test_step_fixed);
	ADD("/session/step/variable", test_step_variable);
	ADD("/session/step/clock", test_step_clock);
	ADD("/session/step/quit", test_quit_in_step);
	ADD("/session/headless", test_headless);
	ADD("/session/deterministic", test_deterministic);
	ADD("/session/player/look", test_look);
	ADD("/session/player/teleport-character", test_teleport_and_character);
	ADD("/session/player/activate", test_activate);
	ADD("/session/messages", test_messages);
	ADD("/session/messages/after-dispose", test_messages_after_dispose);
	ADD("/session/pending-quests", test_pending_quests);
	ADD("/new-game/resolve-start", test_resolve_start);
	ADD("/new-game/start/in-dungeon", test_start_in_dungeon);
	ADD("/new-game/start/exterior", test_start_exterior);
	ADD("/new-game/start/no-dungeon", test_start_no_dungeon);
	ADD("/new-game/start/empty-cell", test_start_empty_cell);
	ADD("/new-game/start/unknown-location", test_start_unknown_location);
	ADD("/new-game/start/character", test_start_character);
	ADD("/new-game/binary/headless", test_binary_headless);
	ADD("/new-game/binary/missing-data", test_binary_missing_data);

#undef ADD

	return g_test_run();
}
