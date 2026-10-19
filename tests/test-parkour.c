/*
 * test-parkour.c - parkour and climbing (M10 U10.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every scene is built here from triangles (a floor, box
 * walls, ledges, thin railings, corners, gaps between roofs); the
 * session test uses the synthetic ARENA2 of tests/fixtures/
 * lf-test-session.c.  No game data is read.  Covers the laws, the ledge
 * sensor's heights and refusals, mantle success and failure by height
 * and room, vault and clamber, the hang, the shimmy along a lip and
 * round outside and inside corners, the grip on Fatigue, the free climb
 * up a sheer wall, the climb down off a roof edge, leaps and the running
 * leap scaled by Jumping, saving mid-hang (and the old layout), the
 * hands' poses, the session wiring and lf.parkour.*.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "physics/lf-physics-private.h"

#define DT    (1.0f / 60.0f)
#define FACE  (90.0f)   /* yaw 90 looks along +X */

/* ========================================================================== */
/*                                   Helpers                                  */
/* ========================================================================== */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

static void
floor_quad(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0, gfloat x1, gfloat z1, gfloat h
){
	tri(g, x0, h, z0, x1, h, z0, x1, h, z1);
	tri(g, x0, h, z0, x1, h, z1, x0, h, z1);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

static LfCollisionWorld *
finish(LfCollisionGeometry *g)
{
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, g, &error));
	g_assert_no_error(error);
	return world;
}

/* a floor at y 0 and one block x in [2, 4], z in [-3, 3], @h high */
static LfCollisionWorld *
block_world(gfloat h)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 4, h, 3);
	return finish(g);
}

static LfConfig *config_singleton;

static LfPlayerMotor *
make_motor(
	LfCollisionWorld *world,
	gint              climbing,
	gint              jumping
){
	LfPlayerMotor *motor;
	LfMotorAbilities abilities;

	if (config_singleton == NULL)
		config_singleton = lf_config_new();
	motor = lf_player_motor_new(config_singleton, NULL);
	lf_player_motor_set_collision_world(motor, world);
	lf_motor_abilities_init(&abilities);
	abilities.climbing = climbing;
	abilities.jumping = jumping;
	abilities.luck = 100;
	lf_player_motor_set_abilities(motor, &abilities);
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL);
	return motor;
}

static void
input_zero(LfMotorInput *in)
{
	memset(in, 0, sizeof(*in));
	in->yaw = FACE;
}

static void
run(
	LfPlayerMotor      *motor,
	const LfMotorInput *in,
	gfloat              seconds
){
	guint n;
	guint i;

	n = (guint)(seconds / DT + 0.5f);
	for (i = 0; i < n; i++)
		lf_player_motor_step(motor, in, DT);
}

static void
place(
	LfPlayerMotor *motor,
	gfloat         x,
	gfloat         y,
	gfloat         z
){
	gfloat feet[3];
	LfMotorInput in;

	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_player_motor_set_position(motor, feet);
	input_zero(&in);
	run(motor, &in, 0.5f);
}

/* one step with a fresh jump press (and the key held) */
static void
press_jump(
	LfPlayerMotor *motor,
	gfloat         forward,
	gboolean       held
){
	LfMotorInput in;

	input_zero(&in);
	in.forward = forward;
	in.jump = TRUE;
	in.jump_held = held;
	lf_player_motor_step(motor, &in, DT);
}

/* runs until the parkour state is @state (or the time is up) */
static gboolean
run_until_state(
	LfPlayerMotor      *motor,
	const LfMotorInput *in,
	LfParkourState      state,
	gfloat              seconds
){
	guint n;
	guint i;

	n = (guint)(seconds / DT + 0.5f);
	for (i = 0; i < n; i++) {
		if (lf_player_motor_get_parkour_state(motor) == state)
			return TRUE;
		lf_player_motor_step(motor, in, DT);
	}
	return lf_player_motor_get_parkour_state(motor) == state;
}

/* records parkour states and skill tallies */
typedef struct {
	gboolean seen[LF_PARKOUR_STATE_WALL_RUN + 1];
	guint    climbing;
	guint    jumping;
	gint     fatigue;
} Watch;

static void
on_parkour(
	LfPlayerMotor *motor,
	gint           old_state,
	gint           new_state,
	gpointer       user_data
){
	(void)motor;
	(void)old_state;
	g_assert_cmpint(new_state, >=, 0);
	g_assert_cmpint(new_state, <=, LF_PARKOUR_STATE_WALL_RUN);
	((Watch *)user_data)->seen[new_state] = TRUE;
}

static void
on_skill(
	LfPlayerMotor *motor,
	gint           skill,
	gpointer       user_data
){
	(void)motor;
	if (skill == LF_SKILL_CLIMBING)
		((Watch *)user_data)->climbing++;
	else if (skill == LF_SKILL_JUMPING)
		((Watch *)user_data)->jumping++;
}

static void
on_fatigue(
	LfPlayerMotor *motor,
	gint           amount,
	gpointer       user_data
){
	(void)motor;
	g_assert_cmpint(amount, >, 0);
	((Watch *)user_data)->fatigue += amount;
}

static void
watch(
	LfPlayerMotor *motor,
	Watch         *w
){
	memset(w, 0, sizeof(*w));
	g_signal_connect(motor, "parkour-changed", G_CALLBACK(on_parkour), w);
	g_signal_connect(motor, "skill-used", G_CALLBACK(on_skill), w);
	g_signal_connect(motor, "parkour-fatigue", G_CALLBACK(on_fatigue), w);
}

static void
feet_of(
	LfPlayerMotor *motor,
	gfloat        *p
){
	lf_player_motor_get_position(motor, p);
}

/* jumps from the ground with the key held and catches the block's lip */
static void
catch_hang(
	LfPlayerMotor *motor,
	gfloat         x,
	gfloat         z
){
	LfMotorInput in;

	place(motor, x, 0, z);
	press_jump(motor, 0.0f, TRUE);
	input_zero(&in);
	in.jump_held = TRUE;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 1.5f));
	input_zero(&in);
	run(motor, &in, 0.3f);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
}

/* ========================================================================== */
/*                                  The laws                                  */
/* ========================================================================== */

static void
test_laws(void)
{
	gfloat along0;
	gfloat along100;
	gfloat up0;
	gfloat up100;
	gfloat out;
	gfloat up;

	g_assert_cmpfloat_with_epsilon(lf_parkour_reach(0, FALSE), 1.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_reach(100, FALSE), 2.1f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_reach(250, FALSE), 2.1f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_reach(100, TRUE), 1.8f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_catch_hold(0), 5.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_catch_hold(100), 15.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_grip_seconds(0, 1.0f), 6.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_grip_seconds(100, 1.0f), 30.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_grip_seconds(100, 0.0f), 30.0f * 0.35f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_grip_seconds(100, NAN), 30.0f * 0.35f, 1e-4f);
	/* a 1.5 lip: 0.75 s at Climbing 0, 0.46 s at 100 */
	g_assert_cmpfloat_with_epsilon(lf_parkour_mantle_duration(1.5f, 0), 0.754f, 0.005f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_mantle_duration(1.5f, 100), 0.464f, 0.005f);
	g_assert_cmpfloat(lf_parkour_vault_duration(1.0f, 100), <, lf_parkour_vault_duration(1.0f, 0));
	g_assert_cmpfloat_with_epsilon(lf_parkour_shimmy_speed(0), 0.6f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(lf_parkour_shimmy_speed(100), 1.4f, 1e-4f);
	g_assert_cmpfloat(lf_parkour_leap_side_reach(100), >, lf_parkour_leap_side_reach(0));
	g_assert_cmpfloat(lf_parkour_leap_up_reach(100), >, lf_parkour_leap_up_reach(0));
	g_assert_cmpfloat(lf_parkour_leap_speed(100), >, lf_parkour_leap_speed(0));
	lf_parkour_eject_launch(0, &out, &up);
	g_assert_cmpfloat_with_epsilon(out, 3.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(up, 3.0f, 1e-4f);

	/* the running leap lands its law's distance away on level ground */
	lf_parkour_run_leap_launch(0, 20.0f, &along0, &up0);
	lf_parkour_run_leap_launch(100, 20.0f, &along100, &up100);
	g_assert_cmpfloat_with_epsilon(along0 * 2.0f * up0 / 20.0f, 4.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(along100 * 2.0f * up100 / 20.0f, 7.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(up0 * up0 / 40.0f, 0.45f, 1e-3f);
	g_assert_cmpfloat(lf_parkour_run_leap_distance(100), >, lf_parkour_run_leap_distance(0));
}

/* ========================================================================== */
/*                               The ledge sensor                             */
/* ========================================================================== */

static void
sense_block(
	gfloat   h,
	gfloat   reach,
	LfLedge *out,
	gboolean *found
){
	g_autoptr(LfCollisionWorld) world = block_world(h);
	gfloat feet[3] = { 1.4f, 0.0f, 0.0f };
	gfloat dir[3] = { 1.0f, 0.0f, 0.0f };

	*found = lf_parkour_sense_ledge(world, feet, dir, LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT,
	                                LF_PLAYER_MOTOR_STEP_HEIGHT, reach, out);
}

static void
test_sensor_heights(void)
{
	LfLedge ledge;
	gboolean found;
	gfloat heights[] = { 0.6f, 1.0f, 1.5f, 1.9f };
	guint i;

	/* every lip in the band is found at its height, on the face, square to it */
	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		sense_block(heights[i], 2.1f, &ledge, &found);
		g_assert_true(found);
		g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_LIP);
		g_assert_cmpfloat_with_epsilon(ledge.height, heights[i], 0.02f);
		g_assert_cmpfloat_with_epsilon(ledge.lip_y, heights[i], 0.02f);
		g_assert_cmpfloat_with_epsilon(ledge.face[0], 2.0f, 0.02f);
		g_assert_cmpfloat_with_epsilon(ledge.normal[0], -1.0f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(ledge.normal[1], 0.0f, 1e-6f);
		/* a 2 deep top: 1 measured, a standing landing the radius + 0.12 in */
		g_assert_cmpfloat_with_epsilon(ledge.depth, 1.0f, 0.02f);
		g_assert_true(ledge.can_stand);
		g_assert_false(ledge.crouch);
		g_assert_cmpfloat_with_epsilon(ledge.landing[0], 2.0f + LF_PLAYER_MOTOR_RADIUS + 0.12f, 0.02f);
		g_assert_cmpfloat(ledge.landing[1], >=, heights[i] - 0.01f);
	}
	/* a 1.9 lip is past a 1.5 reach: the face runs on (the free climb's) */
	sense_block(1.9f, 1.5f, &ledge, &found);
	g_assert_false(found);
	g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_NO_LIP);
	sense_block(6.0f, 2.1f, &ledge, &found);
	g_assert_false(found);
	g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_NO_LIP);
	/* a block under the step height is no wall for the sensor (the walk steps it) */
	sense_block(0.3f, 2.1f, &ledge, &found);
	g_assert_false(found);
	g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_NO_WALL);
	/* hang room: under a 2.5 lip the body hangs, under a 1.5 one it cannot */
	sense_block(1.5f, 2.1f, &ledge, &found);
	g_assert_false(ledge.hang_fits);
}

static void
test_sensor_refusals(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	LfLedge ledge;
	gfloat feet[3] = { 1.4f, 0.0f, 0.0f };
	gfloat dir[3] = { 1.0f, 0.0f, 0.0f };
	gfloat away[3] = { -1.0f, 0.0f, 0.0f };
	gfloat oblique[3] = { 0.3f, 0.0f, 1.0f };
	gfloat zero[3] = { 0.0f, 1.0f, 0.0f };

	floor_quad(g, -30, -30, 30, 30, 0);
	/* the block at x 2..4, 1.4 high, with a slab 0.5 over its top (no room) */
	box(g, 2, 0, -3, 4, 1.4f, 3);
	box(g, 1.8f, 1.9f, -3, 4, 2.2f, 3);
	/* a stair: a tread at x -2.4..-2 (0.3 high) before a riser face at x -2.0 */
	box(g, -2.4f, 0, -3, -2.0f, 0.3f, 3);
	box(g, -2.0f, 0, -3, -1.0f, 0.6f, 3);
	world = finish(g);

	/* nothing that way, a look past 50 degrees off square, a vertical look */
	g_assert_false(lf_parkour_sense_ledge(world, feet, away, 0.35f, 1.8f, 0.4f, 2.1f, &ledge));
	g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_NO_WALL);
	g_assert_false(lf_parkour_sense_ledge(world, feet, oblique, 0.35f, 1.8f, 0.4f, 2.1f, &ledge));
	g_assert_false(lf_parkour_sense_ledge(world, feet, zero, 0.35f, 1.8f, 0.4f, 2.1f, &ledge));
	g_assert_false(lf_parkour_sense_ledge(world, feet, dir, 0.35f, 1.8f, 2.0f, 1.0f, &ledge));

	/* under the slab the lip is there but nothing fits on the top */
	g_assert_true(lf_parkour_sense_ledge(world, feet, dir, 0.35f, 1.8f, 0.4f, 2.1f, &ledge));
	g_assert_cmpfloat_with_epsilon(ledge.height, 1.4f, 0.02f);
	g_assert_false(ledge.can_stand);

	/* the stair's riser beyond a tread is refused (the walk climbs it) */
	{
		gfloat stair_feet[3] = { -2.8f, 0.0f, 0.0f };

		g_assert_false(lf_parkour_sense_ledge(world, stair_feet, dir, 0.35f, 1.8f, 0.4f, 2.1f, &ledge));
		g_assert_cmpint(ledge.result, ==, LF_LEDGE_RESULT_STAIR);
	}
}

/* ========================================================================== */
/*                         Mantle, vault and clamber                          */
/* ========================================================================== */

static void
test_mantle(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(1.5f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	Watch w;
	gfloat p[3];

	watch(motor, &w);
	place(motor, 1.4f, 0, 0);
	press_jump(motor, 0.0f, FALSE);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_MANTLE);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_PARKOUR);
	g_assert_cmpfloat(lf_player_motor_get_parkour_progress(motor), >=, 0.0f);
	g_assert_cmpuint(w.climbing, ==, 1);
	g_assert_cmpint(w.fatigue, ==, LF_FORMULAS_FATIGUE_LOSS_JUMPING);

	/* the move never passes through the block and ends standing on its top */
	input_zero(&in);
	while (lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_MANTLE) {
		lf_player_motor_step(motor, &in, DT);
		feet_of(motor, p);
		if (p[1] < 1.45f)
			g_assert_cmpfloat(p[0], <=, 2.0f - LF_PLAYER_MOTOR_RADIUS + 0.01f);
	}
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	run(motor, &in, 0.3f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 1.5f, 0.05f);
	g_assert_cmpfloat(p[0], >, 2.3f);
	g_assert_true(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
	g_assert_true(w.seen[LF_PARKOUR_STATE_MANTLE]);
}

/* a mantle takes longer at Climbing 0 than at 100 */
static gfloat
mantle_time(gint climbing)
{
	g_autoptr(LfCollisionWorld) world = block_world(1.2f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, climbing, 0);
	LfMotorInput in;
	guint steps;

	place(motor, 1.4f, 0, 0);
	press_jump(motor, 0.0f, FALSE);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_MANTLE);
	input_zero(&in);
	for (steps = 1; lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_MANTLE; steps++)
		lf_player_motor_step(motor, &in, DT);
	return (gfloat)steps * DT;
}

static void
test_mantle_fail(void)
{
	LfMotorInput in;
	gfloat p[3];

	/* too high for the reach at Climbing 0 (1.5): a plain jump, no mantle */
	{
		g_autoptr(LfCollisionWorld) world = block_world(1.9f);
		g_autoptr(LfPlayerMotor) motor = make_motor(world, 0, 0);
		Watch w;

		watch(motor, &w);
		place(motor, 1.4f, 0, 0);
		press_jump(motor, 0.0f, FALSE);
		g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
		g_assert_false(lf_player_motor_is_grounded(motor));
		input_zero(&in);
		run(motor, &in, 1.0f);
		feet_of(motor, p);
		g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);
		g_assert_false(w.seen[LF_PARKOUR_STATE_MANTLE]);
		g_assert_cmpuint(w.climbing, ==, 0);
	}
	/* the same lip at Climbing 100 (2.1 reach) is climbed */
	{
		g_autoptr(LfCollisionWorld) world = block_world(1.9f);
		g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);

		place(motor, 1.4f, 0, 0);
		press_jump(motor, 0.0f, FALSE);
		g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_MANTLE);
	}
	/* parkour off: the classic jump, never a mantle */
	{
		g_autoptr(LfCollisionWorld) world = block_world(1.2f);
		g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);

		lf_player_motor_set_parkour(motor, LF_PARKOUR_NONE);
		place(motor, 1.4f, 0, 0);
		press_jump(motor, 0.0f, FALSE);
		g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
		g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_GROUND);
		g_assert_false(lf_player_motor_is_grounded(motor));
		g_assert_false(lf_player_motor_parkour_mantle_now(motor));
	}
	/* no room on the top (a slab over it): no mantle */
	{
		g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
		g_autoptr(LfCollisionWorld) world = NULL;
		g_autoptr(LfPlayerMotor) motor = NULL;

		floor_quad(g, -30, -30, 30, 30, 0);
		box(g, 2, 0, -3, 4, 1.4f, 3);
		box(g, 1.8f, 1.9f, -3, 4, 2.2f, 3);
		world = finish(g);
		motor = make_motor(world, 100, 0);
		place(motor, 1.4f, 0, 0);
		press_jump(motor, 0.0f, FALSE);
		g_assert_cmpint(lf_player_motor_get_parkour_state(motor), !=, LF_PARKOUR_STATE_MANTLE);
	}
	/* the skill sets the pace */
	g_assert_cmpfloat(mantle_time(0), >, mantle_time(100) + 0.1f);
}

/* a thin railing 1 high: Forward + Jump vaults, the body carries on past it */
static void
test_vault(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	Watch w;
	gfloat p[3];

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 2.3f, 1.0f, 3);
	world = finish(g);
	motor = make_motor(world, 50, 50);
	watch(motor, &w);
	place(motor, 1.4f, 0, 0);
	press_jump(motor, 1.0f, FALSE);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_VAULT);
	g_assert_cmpuint(w.jumping, ==, 1);
	g_assert_cmpuint(w.climbing, ==, 0);
	input_zero(&in);
	in.forward = 1.0f;
	run(motor, &in, 1.5f);
	feet_of(motor, p);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_cmpfloat(p[0], >, 2.3f + LF_PLAYER_MOTOR_RADIUS);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* a thin wall 1.4 high: Jump clambers over onto the floor behind (at most 1.5 under its top) */
static void
test_clamber(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	Watch w;
	gfloat p[3];

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 2.2f, 1.4f, 3);
	world = finish(g);
	motor = make_motor(world, 100, 0);
	watch(motor, &w);
	place(motor, 1.4f, 0, 0);
	press_jump(motor, 0.0f, FALSE);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_CLAMBER);
	g_assert_cmpuint(w.climbing, ==, 1);
	input_zero(&in);
	run(motor, &in, 2.0f);
	feet_of(motor, p);
	g_assert_cmpfloat(p[0], >, 2.2f + LF_PLAYER_MOTOR_RADIUS - 0.01f);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/*
 * a city wall's top: the face ends in a steep chamfer (70 degrees) down
 * to a wall walk 1.4 under the lip; the lip is held and clambered over
 * onto the walk
 */
static LfCollisionWorld *
coping_world(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();

	floor_quad(g, -30, -30, 30, 30, 0);
	/* the walk's solid, its top at 1.0 */
	box(g, 2.0f, 0, -3, 5, 1.0f, 3);
	/* the outer face from the walk up to the coping's top at 2.4 */
	tri(g, 2.0f, 1.0f, -3, 2.0f, 2.4f, 3, 2.0f, 2.4f, -3);
	tri(g, 2.0f, 1.0f, -3, 2.0f, 1.0f, 3, 2.0f, 2.4f, 3);
	/* the chamfer from (2.0, 2.4) down to (2.5, 1.0) */
	tri(g, 2.0f, 2.4f, -3, 2.5f, 1.0f, 3, 2.5f, 1.0f, -3);
	tri(g, 2.0f, 2.4f, -3, 2.0f, 2.4f, 3, 2.5f, 1.0f, 3);
	return finish(g);
}

static void
test_steep_coping(void)
{
	g_autoptr(LfCollisionWorld) world = coping_world();
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfLedge ledge;
	LfMotorInput in;
	gfloat feet[3] = { 1.4f, 0.0f, 0.0f };
	gfloat dir[3] = { 1.0f, 0.0f, 0.0f };
	gfloat p[3];

	g_assert_true(lf_parkour_sense_ledge(world, feet, dir, 0.35f, 1.8f, 0.4f, 2.6f, &ledge));
	g_assert_cmpfloat_with_epsilon(ledge.lip_y, 2.4f, 0.03f);
	g_assert_cmpfloat(ledge.depth, ==, 0.0f);
	g_assert_false(ledge.can_stand);
	g_assert_true(ledge.hang_fits);

	/* caught from a jump, held, and clambered over onto the walk behind */
	catch_hang(motor, 1.4f, 0);
	input_zero(&in);
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLAMBER, 0.3f));
	input_zero(&in);
	run(motor, &in, 2.0f);
	feet_of(motor, p);
	g_assert_cmpfloat(p[0], >, 2.5f);
	g_assert_cmpfloat_with_epsilon(p[1], 1.0f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* ========================================================================== */
/*                         Hanging, shimmying, corners                        */
/* ========================================================================== */

static void
test_hang_and_climb_up(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	LfLedge hold;
	Watch w;
	gfloat p[3];

	watch(motor, &w);
	/* a plain jump without the key held catches nothing */
	place(motor, 1.4f, 0, 0);
	press_jump(motor, 0.0f, FALSE);
	input_zero(&in);
	run(motor, &in, 1.0f);
	g_assert_false(w.seen[LF_PARKOUR_STATE_HANG]);

	/* held: the lip is caught and held, the eye just under it */
	catch_hang(motor, 1.4f, 0);
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 2.6f, 0.02f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f - LF_PARKOUR_HANG_DROP, 0.02f);
	g_assert_cmpfloat_with_epsilon(p[0], 2.0f - LF_PLAYER_MOTOR_RADIUS - 0.04f, 0.02f);
	g_assert_false(lf_player_motor_is_grounded(motor));
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_PARKOUR);
	/* no gravity while hanging */
	input_zero(&in);
	run(motor, &in, 1.0f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f - LF_PARKOUR_HANG_DROP, 0.02f);
	g_assert_cmpfloat(lf_player_motor_get_grip(motor), <, 1.0f);

	/* Forward climbs up over the lip onto the top */
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_MANTLE, 0.2f));
	input_zero(&in);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_NONE, 2.0f));
	run(motor, &in, 0.2f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));

	/* Crouch lets go of a hang: the body falls */
	catch_hang(motor, 1.4f, 0);
	input_zero(&in);
	in.crouch = TRUE;
	lf_player_motor_step(motor, &in, DT);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	input_zero(&in);
	run(motor, &in, 1.0f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);

	/* a script's release does the same */
	catch_hang(motor, 1.4f, 0);
	g_assert_true(lf_player_motor_parkour_release(motor));
	g_assert_false(lf_player_motor_parkour_release(motor));
}

static void
test_shimmy_outside_corner(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	LfLedge hold;
	gfloat p[3];
	gfloat start_z;
	guint i;

	catch_hang(motor, 1.4f, 1.0f);
	feet_of(motor, p);
	start_z = p[2];

	/* strafe right (+Z facing +X): along the lip, height and distance kept */
	input_zero(&in);
	in.right = 1.0f;
	run(motor, &in, 0.5f);
	feet_of(motor, p);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpfloat(p[2], >, start_z + 0.4f);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f - LF_PARKOUR_HANG_DROP, 0.02f);
	g_assert_cmpfloat_with_epsilon(p[0], 2.0f - LF_PLAYER_MOTOR_RADIUS - 0.04f, 0.03f);

	/* on to the block's end at z 3 and round the outside corner onto its side */
	for (i = 0; i < (guint)(6.0f / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_parkour_hold(motor, &hold) && hold.normal[2] > 0.9f)
			break;
	}
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.normal[2], 1.0f, 0.01f);
	input_zero(&in);
	run(motor, &in, 0.6f);
	feet_of(motor, p);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpfloat(p[2], >, 3.0f + LF_PLAYER_MOTOR_RADIUS - 0.01f);
	g_assert_cmpfloat(p[0], >, 2.0f);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f - LF_PARKOUR_HANG_DROP, 0.03f);

	/* and on along the side face: facing -Z, the hands' right is +X */
	in.right = 1.0f;
	run(motor, &in, 0.4f);
	{
		gfloat q[3];

		feet_of(motor, q);
		g_assert_cmpfloat(q[0], >, p[0] + 0.2f);
		g_assert_cmpfloat_with_epsilon(q[2], 3.0f + LF_PLAYER_MOTOR_RADIUS + 0.04f, 0.03f);
	}
}

/* an L: a wall across the lip's way is an inside corner the hang turns into */
static void
test_shimmy_inside_corner(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	LfLedge hold;
	guint i;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 4, 2.6f, 3);
	/* the second wall at z 2..4 standing out in front of the first (x -1..2) */
	box(g, -1, 0, 2, 2, 2.6f, 4);
	world = finish(g);
	motor = make_motor(world, 100, 0);
	catch_hang(motor, 1.4f, 0.0f);
	input_zero(&in);
	in.right = 1.0f;
	for (i = 0; i < (guint)(4.0f / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_parkour_hold(motor, &hold) && hold.normal[2] < -0.9f)
			break;
	}
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.normal[2], -1.0f, 0.01f);
	input_zero(&in);
	run(motor, &in, 0.6f);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
}

/* ========================================================================== */
/*                               Grip on Fatigue                              */
/* ========================================================================== */

static void
test_grip(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	Watch w;
	gfloat held;
	guint steps;

	watch(motor, &w);
	/* a body with a little Fatigue left: the hold drains it and lets go */
	lf_player_motor_set_fatigue(motor, 10, 1000);
	catch_hang(motor, 1.4f, 0);
	input_zero(&in);
	for (steps = 0; steps < (guint)(3.0f / DT); steps++) {
		if (lf_player_motor_get_parkour_state(motor) != LF_PARKOUR_STATE_HANG)
			break;
		lf_player_motor_step(motor, &in, DT);
	}
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_cmpint(lf_player_motor_get_fatigue(motor), ==, 0);
	g_assert_cmpint(w.fatigue, >=, 10);
	g_assert_cmpfloat((gfloat)steps * DT, <, 1.5f);

	/* rested: a spent grip lets go too, and gives no new hold until it comes back */
	lf_player_motor_set_fatigue(motor, 1000, 1000);
	catch_hang(motor, 1.4f, 0);
	lf_player_motor_set_grip(motor, 0.02f);
	input_zero(&in);
	run(motor, &in, 1.0f);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_cmpfloat(lf_player_motor_get_grip(motor), <, 0.1f);
	run(motor, &in, 1.0f);
	/* on the ground the grip comes back (2.5 s from nothing) */
	g_assert_cmpfloat(lf_player_motor_get_grip(motor), >, 0.1f);

	/* a tired body holds shorter: grip spent per second at Fatigue 10 % vs 100 % */
	lf_player_motor_set_fatigue(motor, 1000, 1000);
	lf_player_motor_set_grip(motor, 1.0f);
	catch_hang(motor, 1.4f, 0);
	held = lf_player_motor_get_grip(motor);
	input_zero(&in);
	run(motor, &in, 1.0f);
	held -= lf_player_motor_get_grip(motor);
	g_assert_cmpfloat_with_epsilon(held, 1.0f / 30.0f, 0.01f);
	lf_player_motor_set_fatigue(motor, 100, 1000);
	held = lf_player_motor_get_grip(motor);
	run(motor, &in, 1.0f);
	held = held - lf_player_motor_get_grip(motor);
	g_assert_cmpfloat(held, >, 1.0f / 30.0f * 1.5f);
}

/* ========================================================================== */
/*                         Free climb and climbing down                       */
/* ========================================================================== */

static void
test_free_climb(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(6.0f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	Watch w;
	gfloat p[3];
	gfloat highest;
	guint i;

	watch(motor, &w);
	place(motor, 1.6f, 0, 0);
	input_zero(&in);
	in.forward = 1.0f;
	/* Forward held against the wall starts the climb (the classic's roll) */
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 2.0f));
	g_assert_cmpuint(w.climbing, >=, 1);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_PARKOUR);

	/* up the sheer wall, never into it, to the top: held, then over */
	highest = 0.0f;
	for (i = 0; i < (guint)(10.0f / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		feet_of(motor, p);
		highest = MAX(highest, p[1]);
		if (p[1] < 5.5f)
			g_assert_cmpfloat(p[0], <=, 2.0f - LF_PLAYER_MOTOR_RADIUS + 0.02f);
		if (lf_player_motor_is_grounded(motor) && p[1] > 5.9f)
			break;
	}
	g_assert_cmpfloat_with_epsilon(p[1], 6.0f, 0.05f);
	g_assert_cmpfloat(p[0], >, 2.0f);
	g_assert_true(w.seen[LF_PARKOUR_STATE_CLIMB]);
	g_assert_true(w.seen[LF_PARKOUR_STATE_MANTLE] || w.seen[LF_PARKOUR_STATE_HANG]);
	g_assert_cmpint(w.fatigue, >, 0);

	/* climbing down a wall to the ground stands again; crouch lets go */
	place(motor, 1.6f, 0, 0);
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 2.0f));
	run(motor, &in, 0.5f);
	in.forward = -1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_NONE, 3.0f));
	g_assert_true(lf_player_motor_is_grounded(motor));
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 2.0f));
	run(motor, &in, 1.0f);
	input_zero(&in);
	in.crouch = TRUE;
	lf_player_motor_step(motor, &in, DT);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);

	/* without the free climb flag the classic climb runs instead */
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL & ~LF_PARKOUR_FREE_CLIMB);
	place(motor, 1.6f, 0, 0);
	input_zero(&in);
	in.forward = 1.0f;
	run(motor, &in, 2.0f);
	g_assert_cmpint(lf_player_motor_get_mode(motor), ==, LF_MOTOR_MODE_CLIMB);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
}

/* a free climb stopped under an eave: swung out into a hang under its edge, then up onto the roof */
static void
test_eave(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	LfLedge hold;
	gfloat p[3];
	guint i;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 4, 3.0f, 3);
	/* the roof slab stands 0.4 out over the wall */
	box(g, 1.6f, 3.0f, -3, 4.4f, 3.2f, 3);
	world = finish(g);
	motor = make_motor(world, 100, 0);
	place(motor, 1.6f, 0, 0);
	input_zero(&in);
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 2.0f));
	for (i = 0; i < (guint)(4.0f / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_parkour_hold(motor, &hold) && hold.eave &&
		    lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_HANG &&
		    lf_player_motor_get_parkour_progress(motor) < 0.0f)
			break;
	}
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_true(hold.eave);
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 3.2f, 0.03f);
	g_assert_cmpfloat_with_epsilon(hold.face[0], 1.6f, 0.03f);
	feet_of(motor, p);
	g_assert_cmpfloat(p[0], <, 1.6f - LF_PLAYER_MOTOR_RADIUS + 0.01f);
	/* Forward: up past the edge and onto the roof */
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_MANTLE, 0.5f));
	input_zero(&in);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_NONE, 2.0f));
	run(motor, &in, 0.3f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 3.2f, 0.05f);
	g_assert_cmpfloat(p[0], >, 1.6f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

static void
test_climb_down(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	LfLedge hold;
	Watch w;
	gfloat p[3];

	watch(motor, &w);
	/* on the roof facing away from its west edge: back off it crouched */
	place(motor, 2.6f, 2.6f, 0);
	input_zero(&in);
	in.crouch = TRUE;
	in.forward = -1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_LOWER, 2.0f));
	g_assert_cmpuint(w.climbing, ==, 1);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 2.0f));
	/* the crouch that started it does not let go until released */
	in.forward = 0.0f;
	run(motor, &in, 0.3f);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.normal[0], -1.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 2.6f, 0.03f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 2.6f - LF_PARKOUR_HANG_DROP, 0.03f);
	g_assert_cmpfloat(p[0], <, 2.0f - LF_PLAYER_MOTOR_RADIUS + 0.01f);
	input_zero(&in);
	run(motor, &in, 0.2f);
	in.crouch = TRUE;
	lf_player_motor_step(motor, &in, DT);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);

	/* the script call: backwards off the edge behind */
	input_zero(&in);
	run(motor, &in, 1.0f);
	place(motor, 2.4f, 2.6f, 0);
	g_assert_true(lf_player_motor_parkour_climb_down(motor));
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_LOWER);
	/* in the middle of the roof there is no edge behind */
	input_zero(&in);
	run(motor, &in, 2.0f);
	lf_player_motor_parkour_release(motor);
	run(motor, &in, 1.0f);
	place(motor, 3.0f, 2.6f, 0);
	g_assert_false(lf_player_motor_parkour_climb_down(motor));
}

/* a roof with a low rim at its edge (a wall walk's): lowered over the rim into a hang under it */
static void
test_climb_down_rim(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	LfLedge hold;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 6, 4.0f, 3);
	box(g, 2, 4.0f, -3, 2.4f, 4.35f, 3);
	world = finish(g);
	motor = make_motor(world, 100, 0);
	place(motor, 3.0f, 4.0f, 0);
	input_zero(&in);
	in.crouch = TRUE;
	in.forward = -1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_LOWER, 2.0f));
	in.forward = 0.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 2.0f));
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 4.35f, 0.03f);
	g_assert_cmpfloat_with_epsilon(hold.normal[0], -1.0f, 0.01f);
}

/* over a parapet whose far side drops 5 into a hang on its far face (a city wall's inner rim) */
static void
test_over_parapet_into_hang(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	g_autoptr(GVariant) saved = NULL;
	LfMotorInput in;
	LfLedge hold;
	Watch w;
	gfloat p[3];
	gdouble x;
	gdouble y;
	gdouble z;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, -5, 0, -3, 2.3f, 4.0f, 3);
	box(g, 2.1f, 4.0f, -3, 2.3f, 5.0f, 3);
	world = finish(g);
	motor = make_motor(world, 100, 0);
	watch(motor, &w);
	place(motor, 1.5f, 4.0f, 0);
	g_assert_true(lf_player_motor_parkour_mantle_now(motor));
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_CLAMBER);
	/* saved in flight: the hang it ends in */
	saved = lf_player_motor_save_state(motor);
	g_assert_true(g_variant_lookup(saved, "feet", "(ddd)", &x, &y, &z));
	g_assert_cmpfloat_with_epsilon(x, 2.3 + LF_PLAYER_MOTOR_RADIUS + 0.04, 0.03);
	g_assert_cmpfloat_with_epsilon(y, 5.0 - LF_PARKOUR_HANG_DROP, 0.03);
	input_zero(&in);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_LOWER, 2.0f));
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 2.0f));
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.normal[0], 1.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 5.0f, 0.03f);
	feet_of(motor, p);
	g_assert_cmpfloat(p[0], >, 2.3f + LF_PLAYER_MOTOR_RADIUS - 0.01f);
	g_assert_cmpfloat_with_epsilon(p[1], 5.0f - LF_PARKOUR_HANG_DROP, 0.03f);
	g_assert_true(w.seen[LF_PARKOUR_STATE_CLAMBER]);
	/* and down the far face to the ground */
	in.forward = -1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 0.5f));
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_NONE, 4.0f));
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.05f);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* ========================================================================== */
/*                                    Leaps                                   */
/* ========================================================================== */

static void
test_leaps_from_hang(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	LfLedge hold;
	Watch w;
	gfloat p[3];
	gfloat v[3];

	floor_quad(g, -30, -30, 30, 30, 0);
	/* two blocks with a 0.8 gap between them along the wall, and a ledge above */
	box(g, 2, 0, -3, 4, 2.6f, 0.0f);
	box(g, 2, 0, 0.8f, 4, 2.6f, 4.0f);
	world = finish(g);
	motor = make_motor(world, 100, 100);
	watch(motor, &w);
	catch_hang(motor, 1.4f, -1.0f);

	/* a side leap across the gap to the next block's lip */
	g_assert_true(lf_player_motor_parkour_leap(motor, LF_PARKOUR_LEAP_RIGHT));
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_LEAP);
	g_assert_cmpuint(w.jumping, ==, 1);
	input_zero(&in);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 2.0f));
	feet_of(motor, p);
	g_assert_cmpfloat(p[2], >, 0.8f);
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 2.6f, 0.03f);
	/* no lip above: an up leap finds nothing */
	g_assert_false(lf_player_motor_parkour_leap(motor, LF_PARKOUR_LEAP_UP));
	/* back off the wall: a flight out along the normal */
	g_assert_true(lf_player_motor_parkour_leap(motor, LF_PARKOUR_LEAP_BACK));
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_FLIGHT);
	lf_player_motor_step(motor, &in, DT);
	lf_player_motor_get_velocity(motor, v);
	g_assert_cmpfloat(v[0], <, -3.0f);
	run(motor, &in, 2.0f);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_true(lf_player_motor_is_grounded(motor));
	/* the leaps need the flag */
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL & ~LF_PARKOUR_LEAPS);
	catch_hang(motor, 1.4f, -1.0f);
	g_assert_false(lf_player_motor_parkour_leap(motor, LF_PARKOUR_LEAP_RIGHT));
}

/* an up leap to a second lip 1.2 over the one held */
static void
test_leap_up(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfLedge hold;
	LfMotorInput in;

	floor_quad(g, -30, -30, 30, 30, 0);
	/* a wall with a slot 0.4 high at 2.6 (a lip with no room to stand), its top at 3.8 */
	box(g, 2, 0, -3, 4, 2.6f, 3);
	box(g, 2.6f, 2.6f, -3, 4, 3.0f, 3);
	box(g, 2, 3.0f, -3, 4, 3.8f, 3);
	world = finish(g);
	motor = make_motor(world, 100, 100);
	catch_hang(motor, 1.4f, 0);
	/* the slot's lip holds, but nothing stands in it: Forward does not climb */
	g_assert_false(lf_player_motor_parkour_mantle_now(motor));
	g_assert_true(lf_player_motor_parkour_leap(motor, LF_PARKOUR_LEAP_UP));
	input_zero(&in);
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_HANG, 2.0f));
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold));
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 3.8f, 0.03f);
}

/* the running leap off a roof's edge: farther at Jumping 100 than at 0 */
static gfloat
run_leap_distance(
	gint     jumping,
	gboolean parkour
){
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	gfloat p[3];
	gfloat take_off;
	gboolean jumped;
	guint i;

	floor_quad(g, -30, -30, 40, 30, 0);
	/* a roof 2 high, its edge at x 0 */
	box(g, -20, 0, -5, 0, 2.0f, 5);
	world = finish(g);
	motor = make_motor(world, 50, jumping);
	if (!parkour)
		lf_player_motor_set_parkour(motor, LF_PARKOUR_NONE);
	place(motor, -10.0f, 2.0f, 0);
	input_zero(&in);
	in.forward = 1.0f;
	in.run = TRUE;
	jumped = FALSE;
	take_off = 0.0f;
	for (i = 0; i < (guint)(8.0f / DT); i++) {
		feet_of(motor, p);
		in.jump = FALSE;
		if (!jumped && p[0] > -0.6f) {
			in.jump = TRUE;
			jumped = TRUE;
			take_off = p[0];
		}
		lf_player_motor_step(motor, &in, DT);
		feet_of(motor, p);
		if (jumped && lf_player_motor_is_grounded(motor) && p[1] < 0.1f)
			break;
	}
	g_assert_true(jumped);
	g_assert_true(lf_player_motor_is_grounded(motor));
	return p[0] - take_off;
}

static void
test_run_leap(void)
{
	gfloat plain;
	gfloat low;
	gfloat high;

	plain = run_leap_distance(0, FALSE);
	low = run_leap_distance(0, TRUE);
	high = run_leap_distance(100, TRUE);
	g_test_message("plain %.2f, leap at Jumping 0 %.2f, at 100 %.2f", plain, low, high);
	g_assert_cmpfloat(low, >, plain + 0.3f);
	g_assert_cmpfloat(high, >, low + 2.0f);
}


/* ========================================================================== */
/*                     Gaps (G10): cracks, eaves, wall runs                   */
/* ========================================================================== */

/* the grip a free climber has left after @seconds up a wall from z @z */
static gfloat
climb_grip_after(
	LfCollisionWorld *world,
	guint             flags,
	gfloat            z,
	gfloat            seconds,
	gboolean         *out_crack
){
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 40, 0);
	LfMotorInput in;
	gboolean crack;
	guint i;

	lf_player_motor_set_parkour(motor, (LfParkourFlags)flags);
	place(motor, 1.6f, 0, z);
	input_zero(&in);
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 3.0f));
	crack = FALSE;
	for (i = 0; i < (guint)(seconds / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		crack |= lf_player_motor_get_parkour_crack(motor);
	}
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_CLIMB);
	if (out_crack != NULL)
		*out_crack = crack;
	return lf_player_motor_get_grip(motor);
}

/* a seam in the face rests the climber's grip; a flat face or the flag off does not */
static void
test_crack(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	gboolean crack;
	gfloat flat;
	gfloat seam;
	gfloat off;

	floor_quad(g, -30, -30, 30, 30, 0);
	/* a 10 m wall at x 2 with a slot 0.3 wide and 0.3 deep at z 0 */
	box(g, 2, 0, -6, 4, 10, -0.15f);
	box(g, 2, 0, 0.15f, 4, 10, 6);
	box(g, 2.3f, 0, -0.15f, 4, 10, 0.15f);
	world = finish(g);

	flat = climb_grip_after(world, LF_PARKOUR_ALL | LF_PARKOUR_X_CRACKS, 3.0f, 1.5f, &crack);
	g_assert_false(crack);
	seam = climb_grip_after(world, LF_PARKOUR_ALL | LF_PARKOUR_X_CRACKS, 0.35f, 1.5f, &crack);
	g_assert_true(crack);
	off = climb_grip_after(world, LF_PARKOUR_ALL, 0.35f, 1.5f, &crack);
	g_assert_false(crack);
	g_test_message("grip after 1.5 s: flat %.3f, seam %.3f, seam without the flag %.3f", flat, seam, off);
	g_assert_cmpfloat(seam, >, flat + 0.01f);
	g_assert_cmpfloat_with_epsilon(off, flat, 0.01f);
}

/* hanging from an eave: Left and Right shimmy along its edge, which ends at the roof's end */
static void
test_eave_shimmy(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	LfLedge hold;
	gfloat p[3];
	gfloat start_z;
	guint flags;
	guint i;

	floor_quad(g, -30, -30, 30, 30, 0);
	box(g, 2, 0, -3, 4, 3.0f, 3);
	box(g, 1.6f, 3.0f, -3, 4.4f, 3.2f, 3);
	world = finish(g);
	flags = LF_PARKOUR_ALL | LF_PARKOUR_X_EAVE_SHIMMY;
	motor = make_motor(world, 100, 0);
	lf_player_motor_set_parkour(motor, (LfParkourFlags)flags);
	place(motor, 1.6f, 0, 0);
	input_zero(&in);
	in.forward = 1.0f;
	g_assert_true(run_until_state(motor, &in, LF_PARKOUR_STATE_CLIMB, 2.0f));
	for (i = 0; i < (guint)(4.0f / DT); i++) {
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_parkour_hold(motor, &hold) && hold.eave &&
		    lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_HANG &&
		    lf_player_motor_get_parkour_progress(motor) < 0.0f)
			break;
	}
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold) && hold.eave);
	feet_of(motor, p);
	start_z = p[2];
	/* facing +X the hands' right is +Z: along the edge, the edge kept */
	input_zero(&in);
	in.right = 1.0f;
	run(motor, &in, 0.8f);
	feet_of(motor, p);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpfloat(p[2], >, start_z + 0.5f);
	g_assert_true(lf_player_motor_get_parkour_hold(motor, &hold) && hold.eave);
	g_assert_cmpfloat_with_epsilon(hold.face[0], 1.6f, 0.03f);
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 3.2f, 0.03f);
	/* to the roof's end at z 3: the shimmy stops short of it, still hanging */
	run(motor, &in, 6.0f);
	feet_of(motor, p);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpfloat(p[2], <, 3.0f);
	g_assert_cmpfloat(p[2], >, 2.0f);
	/* without the flag an eave's hang does not move */
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL);
	in.right = -1.0f;
	{
		gfloat q[3];

		run(motor, &in, 0.5f);
		feet_of(motor, q);
		g_assert_cmpfloat_with_epsilon(q[2], p[2], 0.01f);
	}
}

/* runs along +Z beside a wall at x 1 and jumps; @out_z: how far the body went from the take-off to
 * its first landing; returns whether the wall run started */
static gboolean
wall_run(
	guint      flags,
	gint       jumping,
	gboolean   kick,
	gfloat    *out_z,
	gfloat    *out_x_after_kick,
	Watch     *w
){
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfPlayerMotor) motor = NULL;
	LfMotorInput in;
	gfloat p[3];
	gboolean started;
	gboolean jumped;
	gboolean airborne;
	gfloat take_off;
	guint i;

	floor_quad(g, -30, -40, 30, 40, 0);
	/* a 6 m wall along z, its face at x 1 */
	box(g, 1, 0, -40, 2, 6, 40);
	world = finish(g);
	motor = make_motor(world, 50, jumping);
	lf_player_motor_set_parkour(motor, (LfParkourFlags)flags);
	watch(motor, w);
	place(motor, 1.0f - LF_PLAYER_MOTOR_RADIUS - 0.2f, 0, -20.0f);
	input_zero(&in);
	in.yaw = 0.0f;   /* along +Z */
	in.forward = 1.0f;
	in.run = TRUE;
	started = FALSE;
	jumped = FALSE;
	airborne = FALSE;
	take_off = 0.0f;
	*out_z = 0.0f;
	*out_x_after_kick = 0.0f;
	for (i = 0; i < (guint)(6.0f / DT); i++) {
		feet_of(motor, p);
		in.jump = FALSE;
		in.jump_held = jumped;
		if (!jumped && p[2] > -14.0f) {
			in.jump = TRUE;
			in.jump_held = TRUE;
			jumped = TRUE;
			take_off = p[2];
		}
		if (kick && started && lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_WALL_RUN &&
		    w->seen[LF_PARKOUR_STATE_WALL_RUN] && p[1] > 0.5f) {
			in.jump = TRUE;
			lf_player_motor_step(motor, &in, DT);
			in.jump = FALSE;
			in.jump_held = FALSE;
			run(motor, &in, 0.3f);
			feet_of(motor, p);
			*out_x_after_kick = p[0];
			kick = FALSE;
			continue;
		}
		lf_player_motor_step(motor, &in, DT);
		if (lf_player_motor_get_parkour_state(motor) == LF_PARKOUR_STATE_WALL_RUN) {
			started = TRUE;
			feet_of(motor, p);
			/* on the wall: off the ground, never in it */
			g_assert_cmpfloat(p[0], <=, 1.0f - LF_PLAYER_MOTOR_RADIUS + 0.02f);
		}
		/* the first landing after the take-off ends the measure */
		if (jumped && !lf_player_motor_is_grounded(motor))
			airborne = TRUE;
		if (airborne && lf_player_motor_is_grounded(motor))
			break;
	}
	feet_of(motor, p);
	*out_z = p[2] - take_off;
	return started;
}

static void
test_wall_run(void)
{
	Watch w;
	gfloat z_off;
	gfloat z_low;
	gfloat z_high;
	gfloat x;

	/* off: a running jump lands as a jump */
	g_assert_false(wall_run(LF_PARKOUR_ALL, 50, FALSE, &z_off, &x, &w));
	g_assert_false(w.seen[LF_PARKOUR_STATE_WALL_RUN]);
	/* on: the run takes the wall and carries farther, farther with Jumping */
	g_assert_true(wall_run(LF_PARKOUR_ALL | LF_PARKOUR_X_WALL_RUN, 0, FALSE, &z_low, &x, &w));
	g_assert_cmpuint(w.jumping, >=, 1);
	g_assert_cmpint(w.fatigue, >=, 0);
	g_assert_true(wall_run(LF_PARKOUR_ALL | LF_PARKOUR_X_WALL_RUN, 100, FALSE, &z_high, &x, &w));
	g_test_message("take-off to landing: jump %.2f, wall run at Jumping 0 %.2f, at 100 %.2f", z_off, z_low, z_high);
	g_assert_cmpfloat(z_low, >, z_off + 0.5f);
	g_assert_cmpfloat(z_high, >, z_low + 0.5f);
	/* Jump on the wall kicks off it, out into the open */
	g_assert_true(wall_run(LF_PARKOUR_ALL | LF_PARKOUR_X_WALL_RUN, 100, TRUE, &z_high, &x, &w));
	g_assert_cmpfloat(x, <, 1.0f - LF_PLAYER_MOTOR_RADIUS - 0.6f);
}

/* ========================================================================== */
/*                                   Saving                                   */
/* ========================================================================== */

static GVariant *
replace_parkour(
	GVariant    *state,
	const gchar *nick
){
	GVariantBuilder builder;
	GVariantBuilder parkour;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	g_variant_builder_init(&parkour, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&parkour, "{sv}", "state", g_variant_new_string(nick));
	g_variant_builder_add(&parkour, "{sv}", "grip", g_variant_new_double(0.5));
	g_variant_builder_add(&parkour, "{sv}", "face", g_variant_new("(ddd)", 2.0, 2.6, 0.0));
	g_variant_builder_add(&parkour, "{sv}", "normal", g_variant_new("(ddd)", -1.0, 0.0, 0.0));
	g_variant_builder_add(&parkour, "{sv}", "lip-y", g_variant_new_double(2.6));
	g_variant_builder_add(&parkour, "{sv}", "depth", g_variant_new_double(1.0));
	g_variant_builder_add(&parkour, "{sv}", "eave", g_variant_new_boolean(FALSE));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (g_strcmp0(key, "parkour") != 0)
			g_variant_builder_add(&builder, "{sv}", key, value);
		g_variant_unref(value);
	}
	g_variant_builder_add(&builder, "{sv}", "parkour", g_variant_builder_end(&parkour));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static void
test_save_mid_hang(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	g_autoptr(LfPlayerMotor) other = make_motor(world, 100, 0);
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) parkour = NULL;
	g_autoptr(GError) error = NULL;
	LfMotorInput in;
	LfLedge hold;
	gfloat p[3];
	gfloat q[3];
	gint32 version;

	catch_hang(motor, 1.4f, 0);
	lf_player_motor_set_grip(motor, 0.6f);
	state = lf_player_motor_save_state(motor);
	g_assert_true(g_variant_lookup(state, "version", "i", &version));
	g_assert_cmpint(version, ==, 2);
	parkour = g_variant_lookup_value(state, "parkour", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(parkour);

	/* the hang comes back held, frozen a second, then still hanging */
	place(other, -5, 0, -5);
	g_assert_true(lf_player_motor_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_player_motor_get_parkour_state(other), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpint(lf_player_motor_get_mode(other), ==, LF_MOTOR_MODE_PARKOUR);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_grip(other), 0.6f, 1e-4f);
	g_assert_true(lf_player_motor_get_parkour_hold(other, &hold));
	g_assert_cmpfloat_with_epsilon(hold.lip_y, 2.6f, 0.02f);
	feet_of(motor, p);
	input_zero(&in);
	run(other, &in, 1.5f);
	feet_of(other, q);
	g_assert_cmpint(lf_player_motor_get_parkour_state(other), ==, LF_PARKOUR_STATE_HANG);
	g_assert_cmpfloat_with_epsilon(q[0], p[0], 0.01f);
	g_assert_cmpfloat_with_epsilon(q[1], p[1], 0.01f);
	/* and climbs up from there */
	in.forward = 1.0f;
	g_assert_true(run_until_state(other, &in, LF_PARKOUR_STATE_MANTLE, 0.3f));

	/* a move in flight saves where it ends: a mantle stands on the top */
	g_clear_pointer(&state, g_variant_unref);
	place(motor, 1.4f, 0, 0);
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL);
	{
		g_autoptr(LfCollisionWorld) low = block_world(1.5f);

		lf_player_motor_set_collision_world(motor, low);
		place(motor, 1.4f, 0, 0);
		press_jump(motor, 0.0f, FALSE);
		g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_MANTLE);
		state = lf_player_motor_save_state(motor);
		lf_player_motor_set_collision_world(motor, world);
	}
	g_assert_true(lf_player_motor_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_player_motor_get_parkour_state(other), ==, LF_PARKOUR_STATE_NONE);
	feet_of(other, q);
	g_assert_cmpfloat_with_epsilon(q[1], 1.5f, 0.05f);
	g_assert_cmpfloat(q[0], >, 2.0f);

	/* a bad parkour entry is refused and changes nothing */
	bad = replace_parkour(state, "mantle");
	place(other, -5, 0, -5);
	g_assert_false(lf_player_motor_restore_state(other, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	feet_of(other, q);
	g_assert_cmpfloat_with_epsilon(q[0], -5.0f, 1e-4f);
	g_clear_pointer(&bad, g_variant_unref);
	bad = replace_parkour(state, "bogus");
	g_assert_false(lf_player_motor_restore_state(other, bad, &error));
	g_clear_error(&error);

	/* version 1 (before M10) has no parkour entry: restored with nothing held */
	{
		GVariantBuilder builder;
		GVariantIter iter;
		const gchar *key;
		GVariant *value;
		g_autoptr(GVariant) v1 = NULL;

		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&iter, state);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			if (g_strcmp0(key, "parkour") != 0 && g_strcmp0(key, "version") != 0)
				g_variant_builder_add(&builder, "{sv}", key, value);
			g_variant_unref(value);
		}
		g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_int32(1));
		v1 = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_true(lf_player_motor_restore_state(other, v1, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_player_motor_get_parkour_state(other), ==, LF_PARKOUR_STATE_NONE);
	}
	/* a version 2 state without its parkour entry is not */
	{
		GVariantBuilder builder;
		GVariantIter iter;
		const gchar *key;
		GVariant *value;
		g_autoptr(GVariant) broken = NULL;

		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&iter, state);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			if (g_strcmp0(key, "parkour") != 0)
				g_variant_builder_add(&builder, "{sv}", key, value);
			g_variant_unref(value);
		}
		broken = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_false(lf_player_motor_restore_state(other, broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* turning parkour off lets go; a teleport lets go */
static void
test_switch_off(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	LfMotorInput in;
	gfloat p[3];

	catch_hang(motor, 1.4f, 0);
	lf_player_motor_set_parkour(motor, LF_PARKOUR_NONE);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_cmpint(lf_player_motor_get_parkour(motor), ==, LF_PARKOUR_NONE);
	input_zero(&in);
	run(motor, &in, 1.0f);
	feet_of(motor, p);
	g_assert_cmpfloat_with_epsilon(p[1], 0.0f, 0.02f);

	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL);
	catch_hang(motor, 1.4f, 0);
	place(motor, -5, 0, -5);
	g_assert_cmpint(lf_player_motor_get_parkour_state(motor), ==, LF_PARKOUR_STATE_NONE);
	g_assert_true(lf_player_motor_is_grounded(motor));
}

/* ========================================================================== */
/*                                  The hands                                 */
/* ========================================================================== */

static void
test_hands(void)
{
	g_autoptr(LfCollisionWorld) world = block_world(2.6f);
	g_autoptr(LfPlayerMotor) motor = make_motor(world, 100, 0);
	g_autoptr(LfParkourHandPose) copy = NULL;
	LfParkourHandPose pose;
	LfParkourHandPose tired;

	lf_parkour_hands_pose(LF_PARKOUR_STATE_NONE, -1.0f, 1.0f, 0.0f, &pose);
	g_assert_false(pose.visible);
	lf_parkour_hands_pose(LF_PARKOUR_STATE_FLIGHT, -1.0f, 1.0f, 0.0f, &pose);
	g_assert_false(pose.visible);

	/* hanging: both hands on the lip in the upper half, left of right */
	lf_parkour_hands_pose(LF_PARKOUR_STATE_HANG, -1.0f, 1.0f, 0.0f, &pose);
	g_assert_true(pose.visible);
	g_assert_cmpfloat(pose.left[1], <, 0.5f);
	g_assert_cmpfloat(pose.left[0] + pose.left[2], <, pose.right[0]);
	g_assert_cmpfloat(pose.curl, ==, 1.0f);
	g_assert_cmpfloat(pose.strain, ==, 0.0f);
	lf_parkour_hands_pose(LF_PARKOUR_STATE_HANG, -1.0f, 0.05f, 0.3f, &tired);
	g_assert_cmpfloat(tired.strain, >, 0.5f);

	/* a mantle pushes the hands down the view and lets them go over the top */
	{
		LfParkourHandPose early;
		LfParkourHandPose late;

		lf_parkour_hands_pose(LF_PARKOUR_STATE_MANTLE, 0.1f, 1.0f, 0.0f, &early);
		lf_parkour_hands_pose(LF_PARKOUR_STATE_MANTLE, 0.7f, 1.0f, 0.0f, &late);
		g_assert_true(early.visible && late.visible);
		g_assert_cmpfloat(late.left[1], >, early.left[1]);
		lf_parkour_hands_pose(LF_PARKOUR_STATE_MANTLE, 0.95f, 1.0f, 0.0f, &late);
		g_assert_false(late.visible);
	}
	/* the free climb's hands take turns */
	{
		LfParkourHandPose a;
		LfParkourHandPose b;

		lf_parkour_hands_pose(LF_PARKOUR_STATE_CLIMB, -1.0f, 1.0f, 0.0f, &a);
		lf_parkour_hands_pose(LF_PARKOUR_STATE_CLIMB, -1.0f, 1.0f, 0.4f, &b);
		g_assert_true(a.visible);
		g_assert_cmpfloat(fabsf(a.left[1] - b.left[1]), >, 0.01f);
	}
	/* the motor's pose follows its hang, and only with the hands flag */
	catch_hang(motor, 1.4f, 0);
	g_assert_true(lf_parkour_hands_pose_for_motor(motor, 0.0f, &pose));
	copy = lf_parkour_hand_pose_copy(&pose);
	g_assert_true(copy->visible);
	lf_player_motor_set_parkour(motor, LF_PARKOUR_ALL & ~LF_PARKOUR_HANDS);
	g_assert_false(lf_parkour_hands_pose_for_motor(motor, 0.0f, &pose));
	g_assert_false(pose.visible);
}

/* ========================================================================== */
/*                         Session, movement, scripts                         */
/* ========================================================================== */

/* writes a script under $XDG_DATA_HOME/scripts and loads it */
static gchar *
load_lua(
	LfModHost   *host,
	const gchar *source
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	gchar *owner;

	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "parkour.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	if (owner == NULL)
		g_error("parkour.lua failed to load: %s", error->message);
	return owner;
}

static void
lua_global(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name,
	GValue      *out
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner)), name, out,
	                                       &error));
	g_assert_no_error(error);
}

static gboolean
lua_bool(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gboolean result;

	lua_global(host, owner, name, &value);
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static gchar *
lua_string(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gchar *result;

	lua_global(host, owner, name, &value);
	g_assert_true(G_VALUE_HOLDS_STRING(&value));
	result = g_value_dup_string(&value);
	g_value_unset(&value);
	return result;
}

static void
test_session(void)
{
	LfTsWorld w;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *state = NULL;
	g_autofree gchar *sensed = NULL;
	GPtrArray *classes;
	LfMovement *movement;
	LfPlayerMotor *motor;
	LfEntity *entity;
	gint before;

	lf_ts_world_setup(&w);
	lf_tm_add_m3_data(w.arena2);
	session = lf_ts_world_new_session(&w);
	classes = lf_session_get_classes(session);
	g_assert_nonnull(classes);
	player = lf_player_new_quick("Climber", (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX), NULL,
	                             lf_session_get_random(session));
	lf_session_set_player(session, player);
	movement = lf_movement_get_for_session(session);
	motor = lf_session_get_player_motor(session);
	entity = LF_ENTITY(lf_session_get_player(session));

	/* off by default: the classic movement */
	lf_movement_sync(movement);
	g_assert_cmpint(lf_movement_parkour_flags(w.config), ==, LF_PARKOUR_NONE);
	g_assert_cmpint(lf_player_motor_get_parkour(motor), ==, LF_PARKOUR_NONE);

	/* the switch turns every part on; each part has its own option */
	g_object_set(w.config, "enhancements-parkour", TRUE, NULL);
	lf_movement_sync(movement);
	g_assert_cmpint(lf_player_motor_get_parkour(motor), ==, LF_PARKOUR_ALL);
	g_object_set(w.config, "enhancements-parkour-vault", FALSE, "enhancements-parkour-leaps", FALSE, NULL);
	lf_movement_sync(movement);
	g_assert_cmpint(lf_player_motor_get_parkour(motor), ==, LF_PARKOUR_ALL & ~(LF_PARKOUR_VAULT | LF_PARKOUR_LEAPS));

	/* the grip reads the player's Fatigue; parkour's bills come off it */
	g_assert_cmpint(lf_player_motor_get_fatigue(motor), ==, lf_entity_get_fatigue(entity));
	before = lf_entity_get_fatigue(entity);
	g_signal_emit_by_name(motor, "parkour-fatigue", 40);
	g_assert_cmpint(lf_entity_get_fatigue(entity), ==, before - 40);

	/* lf.parkour.* */
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		lf_ts_world_teardown(&w);
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	host = lf_mod_host_new(w.config, w.hooks, NULL);
	lf_mod_host_set_session(host, session);
	owner = load_lua(host,
		"off = lf.parkour.set_enabled(false) and not lf.parkour.enabled()\n"
		"on = lf.parkour.set_enabled(true) and lf.parkour.enabled()\n"
		"state = lf.parkour.state()\n"
		"gripped = lf.parkour.set_grip(0.5) and math.abs(lf.parkour.grip() - 0.5) < 1e-6\n"
		"idle = lf.parkour.progress() == -1 and not lf.parkour.holding() and lf.parkour.lip_y() == 0\n"
		"sensed = lf.parkour.sense()\n"
		"no_ledge = lf.parkour.ledge_height() == -1 and lf.parkour.ledge_depth() == -1 and not lf.parkour.ledge_stand()\n"
		"nothing = not lf.parkour.release() and not lf.parkour.leap('up') and not lf.parkour.mantle_now()\n"
		"bad_way = not pcall(lf.parkour.leap, 'sideways')\n"
		"bad_arity = not pcall(lf.parkour.state, 1) and not pcall(lf.parkour.set_grip)\n"
		"grabbed = lf.parkour.grab(true) and lf.parkour.grab(false)\n");
	g_assert_true(lua_bool(host, owner, "off"));
	g_assert_true(lua_bool(host, owner, "on"));
	state = lua_string(host, owner, "state");
	g_assert_cmpstr(state, ==, "none");
	g_assert_true(lua_bool(host, owner, "gripped"));
	g_assert_true(lua_bool(host, owner, "idle"));
	sensed = lua_string(host, owner, "sensed");
	{
		gint result;

		g_assert_true(lf_enum_from_nick(LF_TYPE_LEDGE_RESULT, sensed, &result));
	}
	g_assert_true(lua_bool(host, owner, "nothing") || g_strcmp0(sensed, "lip") == 0);
	g_assert_true(lua_bool(host, owner, "bad_way"));
	g_assert_true(lua_bool(host, owner, "bad_arity"));
	g_assert_true(lua_bool(host, owner, "grabbed"));
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_grip(motor), 0.5f, 1e-6f);
	g_clear_object(&host);
	g_clear_object(&session);
	lf_ts_world_teardown(&w);
}

int
main(
	int    argc,
	char **argv
){
	gint status;

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/parkour/laws", test_laws);
	g_test_add_func("/parkour/sensor/heights", test_sensor_heights);
	g_test_add_func("/parkour/sensor/refusals", test_sensor_refusals);
	g_test_add_func("/parkour/mantle", test_mantle);
	g_test_add_func("/parkour/mantle-fail", test_mantle_fail);
	g_test_add_func("/parkour/vault", test_vault);
	g_test_add_func("/parkour/clamber", test_clamber);
	g_test_add_func("/parkour/steep-coping", test_steep_coping);
	g_test_add_func("/parkour/hang", test_hang_and_climb_up);
	g_test_add_func("/parkour/shimmy/outside-corner", test_shimmy_outside_corner);
	g_test_add_func("/parkour/shimmy/inside-corner", test_shimmy_inside_corner);
	g_test_add_func("/parkour/grip", test_grip);
	g_test_add_func("/parkour/free-climb", test_free_climb);
	g_test_add_func("/parkour/eave", test_eave);
	g_test_add_func("/parkour/gaps/crack", test_crack);
	g_test_add_func("/parkour/gaps/eave-shimmy", test_eave_shimmy);
	g_test_add_func("/parkour/gaps/wall-run", test_wall_run);
	g_test_add_func("/parkour/climb-down", test_climb_down);
	g_test_add_func("/parkour/climb-down-rim", test_climb_down_rim);
	g_test_add_func("/parkour/over-parapet", test_over_parapet_into_hang);
	g_test_add_func("/parkour/leap/hang", test_leaps_from_hang);
	g_test_add_func("/parkour/leap/up", test_leap_up);
	g_test_add_func("/parkour/leap/run", test_run_leap);
	g_test_add_func("/parkour/save", test_save_mid_hang);
	g_test_add_func("/parkour/switch-off", test_switch_off);
	g_test_add_func("/parkour/hands", test_hands);
	g_test_add_func("/parkour/session", test_session);

	status = g_test_run();
	g_clear_object(&config_singleton);
	return status;
}
