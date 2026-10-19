/*
 * test-wagon-model.c - our own wagon model's geometry (gaps G8, U10.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the model draws through the graphics context (the window
 * screenshots review it: tests/window/m10-steeds.lua); here its numbers: the
 * dimensions grow with the wagon's size, the hitch points lie in front of
 * the bed along the heading (north is -Z, east +X) a singletree's width
 * apart, and a state clears its ropes.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "steeds/lf-wagon-model-private.h"

static void
test_dimensions(void)
{
	gfloat l[3];
	gfloat w[3];
	gfloat r[3];
	gfloat b[3];
	guint i;

	for (i = 0; i < 3; i++)
		lf_wagon_model_dimensions((LfWagonSize)i, &l[i], &w[i], &r[i], &b[i]);
	g_assert_cmpfloat(l[0], <, l[1]);
	g_assert_cmpfloat(l[1], <, l[2]);
	g_assert_cmpfloat(w[0], <, w[1]);
	g_assert_cmpfloat(w[1], <, w[2]);
	/* a wheel always fits under its bed */
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat(r[i] * 2.0f, >, b[i] - 0.2f);
}

static void
test_hitch_points(void)
{
	LfWagonPose pose;
	gfloat left[3];
	gfloat right[3];
	gfloat length;
	gfloat width;
	gfloat radius;
	gfloat bed;

	memset(&pose, 0, sizeof(pose));
	pose.feet[0] = 100.0f;
	pose.feet[1] = 5.0f;
	pose.feet[2] = 200.0f;
	pose.size = LF_WAGON_SIZE_MEDIUM;
	lf_wagon_model_dimensions(pose.size, &length, &width, &radius, &bed);

	/* facing north (-Z): the singletree is ahead on -Z, left of the middle is -X */
	pose.heading = 0.0f;
	lf_wagon_model_hitch_points(&pose, left, right);
	g_assert_cmpfloat(left[2], <, pose.feet[2] - length * 0.5f);
	g_assert_cmpfloat_with_epsilon(left[2], right[2], 1e-4f);
	g_assert_cmpfloat_with_epsilon(right[0] - left[0], 1.0f, 1e-4f);
	g_assert_cmpfloat(left[0], <, pose.feet[0]);
	g_assert_cmpfloat(right[0], >, pose.feet[0]);

	/* facing east: ahead is +X, and the left trace is on the north side (-Z) */
	pose.heading = 90.0f;
	lf_wagon_model_hitch_points(&pose, left, right);
	g_assert_cmpfloat(left[0], >, pose.feet[0] + length * 0.5f);
	g_assert_cmpfloat_with_epsilon(left[0], right[0], 1e-3f);
	g_assert_cmpfloat(left[2], <, right[2]);

	/* the distance from the middle is the same whichever way it faces */
	{
		gfloat d0;
		gfloat d1;

		pose.heading = 0.0f;
		lf_wagon_model_hitch_points(&pose, left, right);
		d0 = hypotf((left[0] + right[0]) * 0.5f - pose.feet[0], (left[2] + right[2]) * 0.5f - pose.feet[2]);
		pose.heading = 213.0f;
		lf_wagon_model_hitch_points(&pose, left, right);
		d1 = hypotf((left[0] + right[0]) * 0.5f - pose.feet[0], (left[2] + right[2]) * 0.5f - pose.feet[2]);
		g_assert_cmpfloat_with_epsilon(d0, d1, 1e-3f);
	}
}

static void
test_state_clear(void)
{
	LfWagonState state;

	memset(&state, 0, sizeof(state));
	state.trace[0] = lrg_rope_new(8, 3.0f);
	state.trace[1] = lrg_rope_new(8, 3.0f);
	lf_wagon_state_clear(&state);
	g_assert_null(state.trace[0]);
	g_assert_null(state.trace[1]);
	/* clearing twice, and NULL, are fine */
	lf_wagon_state_clear(&state);
	lf_wagon_state_clear(NULL);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/wagon-model/dimensions", test_dimensions);
	g_test_add_func("/wagon-model/hitch-points", test_hitch_points);
	g_test_add_func("/wagon-model/state-clear", test_state_clear);
	return g_test_run();
}
