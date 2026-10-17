/*
 * test-camera-zoom.c - the camera rig's zoom into first person (M8, U8.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The zoom state machine of LfCameraRig over libregnum's LrgCameraZoom:
 * zooming out of first person enters third person at the near end, the
 * arm eases to the target, zooming in past the near end crosses into
 * first person once the arm got there, the toggle key and the zoom
 * agree, the free camera does not zoom, and the options set the limits.
 * No game data, no window.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

typedef struct {
	LfConfig  *config;
	LfHookBus *hooks;
	GString   *modes;   /* "mode<previous;" per camera-mode-changed */
} Fx;

static gboolean
on_mode(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_string_append_printf(f->modes, "%s<%s;", lf_hook_event_get_string(event, "mode"),
	                       lf_hook_event_get_string(event, "previous"));
	return FALSE;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->modes = g_string_new(NULL);
	lf_hook_bus_connect(f->hooks, LF_HOOK_CAMERA_MODE_CHANGED, on_mode, f, NULL, 0);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_string_free(f->modes, TRUE);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
}

/* updates the rig for @frames frames of 1/60 s */
static void
run(
	LfCameraRig *rig,
	guint        frames
){
	LfRigInput still;
	guint i;

	memset(&still, 0, sizeof(still));
	for (i = 0; i < frames; i++)
		lf_camera_rig_update(rig, &still, 1.0f / 60.0f);
}

/* the eye's distance from the third-person pivot (head + shoulder) */
static gfloat
eye_distance(LfCameraRig *rig)
{
	gfloat eye[3];
	gfloat target[3];
	gfloat d[3];

	lf_camera_rig_get_eye(rig, eye);
	lf_camera_rig_get_target(rig, target);
	d[0] = eye[0] - target[0];
	d[1] = eye[1] - target[1];
	d[2] = eye[2] - target[2];
	return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

static void
test_out_of_first_person(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfCameraRig) rig = NULL;

	(void)data;
	rig = lf_camera_rig_new(f->config, f->hooks);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_cmpfloat(lf_camera_rig_get_distance(rig), ==, 0.0f);
	/* zooming in in first person does nothing */
	g_assert_false(lf_camera_rig_zoom(rig, 1.0f));
	g_assert_cmpstr(f->modes->str, ==, "");

	/* one notch out: third person at the near end, the hook says so */
	g_assert_true(lf_camera_rig_zoom(rig, -1.0f));
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpstr(f->modes->str, ==, "third-person<first-person;");
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 1.5f, 1e-5);
	g_assert_cmpfloat_with_epsilon(eye_distance(rig), 1.5f, 1e-4);

	/* more notches: the target moves, the arm eases there */
	g_assert_true(lf_camera_rig_zoom(rig, -4.0f));
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_zoom_target(rig), 4.5f, 1e-5);
	run(rig, 1);
	g_assert_cmpfloat(lf_camera_rig_get_distance(rig), >, 1.5f);
	g_assert_cmpfloat(lf_camera_rig_get_distance(rig), <, 4.5f);
	run(rig, 120);
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 4.5f, 1e-4);
	g_assert_cmpfloat_with_epsilon(eye_distance(rig), 4.5f, 1e-3);

	/* never past the far end */
	lf_camera_rig_zoom(rig, -40.0f);
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_zoom_target(rig), 8.0f, 1e-5);
}

static void
test_into_first_person(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfCameraRig) rig = NULL;
	guint frames;

	(void)data;
	g_object_set(f->config, "camera-mode", LF_CAMERA_MODE_THIRD_PERSON, NULL);
	rig = lf_camera_rig_new(f->config, f->hooks);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	/* camera.distance is where it starts */
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 4.0f, 1e-5);

	/* a notch that only reaches the near end stops there */
	lf_camera_rig_set_distance(rig, 2.0f);
	lf_camera_rig_zoom(rig, 1.0f);
	g_assert_false(lf_camera_rig_is_zoom_crossing(rig));
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_zoom_target(rig), 1.5f, 1e-5);
	run(rig, 120);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpstr(f->modes->str, ==, "");

	/* one more: the eye at once (the arm is at the near end) */
	g_assert_true(lf_camera_rig_zoom(rig, 1.0f));
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_cmpstr(f->modes->str, ==, "first-person<third-person;");

	/* from far away a fast spin eases all the way in, then crosses */
	g_string_truncate(f->modes, 0);
	lf_camera_rig_set_distance(rig, 7.0f);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpstr(f->modes->str, ==, "third-person<first-person;");
	g_string_truncate(f->modes, 0);
	lf_camera_rig_zoom(rig, 10.0f);
	g_assert_true(lf_camera_rig_is_zoom_crossing(rig));
	frames = 0;
	while (lf_camera_rig_get_mode(rig) == LF_CAMERA_MODE_THIRD_PERSON && frames < 300) {
		gfloat before = lf_camera_rig_get_distance(rig);

		run(rig, 1);
		frames++;
		/* smooth: never a jump of more than a third of the way */
		if (lf_camera_rig_get_mode(rig) == LF_CAMERA_MODE_THIRD_PERSON)
			g_assert_cmpfloat(before - lf_camera_rig_get_distance(rig), <, 2.0f);
	}
	g_assert_cmpuint(frames, >, 5);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_cmpstr(f->modes->str, ==, "first-person<third-person;");
	g_assert_false(lf_camera_rig_is_zoom_crossing(rig));

	/* zooming out while crossing cancels it */
	lf_camera_rig_set_distance(rig, 6.0f);
	lf_camera_rig_zoom(rig, 10.0f);
	g_assert_true(lf_camera_rig_is_zoom_crossing(rig));
	lf_camera_rig_zoom(rig, -1.0f);
	g_assert_false(lf_camera_rig_is_zoom_crossing(rig));
	run(rig, 240);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
}

static void
test_toggle_and_free(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfCameraRig) rig = NULL;

	(void)data;
	rig = lf_camera_rig_new(f->config, f->hooks);
	lf_camera_rig_set_distance(rig, 5.0f);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);

	/* the toggle key goes to first person and back to the same distance */
	lf_camera_rig_toggle_person(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_cmpfloat(lf_camera_rig_get_distance(rig), ==, 0.0f);
	lf_camera_rig_toggle_person(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 5.0f, 1e-5);
	/* the zoom follows a mode set by a script: zooming in works from there */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_false(lf_camera_rig_zoom(rig, 1.0f));
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_THIRD_PERSON);
	g_assert_true(lf_camera_rig_zoom(rig, 1.0f));
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_zoom_target(rig), 4.25f, 1e-5);

	/* the free camera does not zoom and keeps its mode */
	lf_camera_rig_toggle_free(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FREE);
	g_assert_false(lf_camera_rig_zoom(rig, 5.0f));
	lf_camera_rig_set_distance(rig, 0.0f);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FREE);
	g_assert_cmpfloat(lf_camera_rig_get_distance(rig), ==, 0.0f);
	lf_camera_rig_toggle_free(rig);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_THIRD_PERSON);

	/* set_distance(0) enters first person; bad values do nothing */
	lf_camera_rig_set_distance(rig, 0.0f);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	lf_camera_rig_set_distance(rig, NAN);
	g_assert_cmpint(lf_camera_rig_get_mode(rig), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_false(lf_camera_rig_zoom(rig, NAN));
}

static void
test_options(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfCameraRig) rig = NULL;
	gint modifier;
	gfloat near_end;
	gfloat far_end;

	(void)data;
	/* the defaults */
	g_object_get(f->config, "controls-camera-zoom-modifier", &modifier, NULL);
	g_assert_cmpint(modifier, ==, LF_ZOOM_MODIFIER_CTRL);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ZOOM_MODIFIER, LF_ZOOM_MODIFIER_NONE), ==, "none");

	g_object_set(f->config, "camera-zoom-min-distance", 2.0, "camera-zoom-max-distance", 3.0,
	             "camera-zoom-step", 0.5, "camera-zoom-speed", 0.0, "camera-distance", 6.0,
	             "camera-mode", LF_CAMERA_MODE_THIRD_PERSON, NULL);
	rig = lf_camera_rig_new(f->config, f->hooks);
	/* camera.distance beyond the far end raises it */
	lf_camera_rig_get_zoom_limits(rig, &near_end, &far_end);
	g_assert_cmpfloat(near_end, ==, 2.0f);
	g_assert_cmpfloat(far_end, ==, 6.0f);
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 6.0f, 1e-5);
	/* speed 0 jumps; the step is the option's */
	lf_camera_rig_zoom(rig, 2.0f);
	run(rig, 1);
	g_assert_cmpfloat_with_epsilon(lf_camera_rig_get_distance(rig), 5.0f, 1e-5);
	lf_camera_rig_set_zoom_limits(rig, -1.0f, 9.0f, -1.0f, -1.0f);
	lf_camera_rig_get_zoom_limits(rig, &near_end, &far_end);
	g_assert_cmpfloat(near_end, ==, 2.0f);
	g_assert_cmpfloat(far_end, ==, 9.0f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/camera-zoom/out-of-first-person", Fx, NULL, fx_setup, test_out_of_first_person, fx_teardown);
	g_test_add("/camera-zoom/into-first-person", Fx, NULL, fx_setup, test_into_first_person, fx_teardown);
	g_test_add("/camera-zoom/toggle-and-free", Fx, NULL, fx_setup, test_toggle_and_free, fx_teardown);
	g_test_add("/camera-zoom/options", Fx, NULL, fx_setup, test_options, fx_teardown);
	return g_test_run();
}
