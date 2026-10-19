/*
 * test-vr.c - M14 (U14.7): playing in a VR headset, on a simulated one
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every case runs on libregnum's simulated headset (lrg_vr_stub_new_simulated())
 * or on pure math: the head pose onto the camera, the eyes' offsets and
 * projections, a controller ray activating along itself, swings and
 * thrusts, the UI panel's ray to canvas mapping and clicks, the comfort
 * turning and vignette, and --vr without a runtime (an error and exit
 * status 9, never a crash).  No real runtime is ever loaded: the OpenXR
 * loader is pointed at a manifest that does not exist.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#include <math.h>
#include <string.h>

#define EPS (1e-4)

/* a pose: rotation about +Y by @yaw degrees, then Rx by @pitch, at p */
static void
make_pose(
	gfloat  yaw,
	gfloat  pitch,
	gfloat  x,
	gfloat  y,
	gfloat  z,
	gfloat *m
){
	gfloat a;
	gfloat b;
	gfloat ry[16];
	gfloat rx[16];
	gint c;
	gint r;
	gint k;

	a = yaw * (gfloat)G_PI / 180.0f;
	b = pitch * (gfloat)G_PI / 180.0f;
	memset(ry, 0, sizeof(ry));
	memset(rx, 0, sizeof(rx));
	ry[0] = cosf(a);  ry[2] = -sinf(a);
	ry[5] = 1.0f;
	ry[8] = sinf(a);  ry[10] = cosf(a);
	ry[15] = 1.0f;
	rx[0] = 1.0f;
	rx[5] = cosf(b);  rx[6] = sinf(b);
	rx[9] = -sinf(b); rx[10] = cosf(b);
	rx[15] = 1.0f;
	for (c = 0; c < 4; c++) {
		for (r = 0; r < 4; r++) {
			gfloat sum;

			sum = 0.0f;
			for (k = 0; k < 4; k++)
				sum += ry[k * 4 + r] * rx[c * 4 + k];
			m[c * 4 + r] = sum;
		}
	}
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

static gfloat
yaw_difference(
	gfloat a,
	gfloat b
){
	return (gfloat)fmod((gdouble)(a - b) + 540.0, 360.0) - 180.0f;
}

/* --- the rig: tracking space onto the camera --- */

static void
test_rig_head_to_camera(void)
{
	g_autoptr(LfVrRig) rig = NULL;
	gfloat anchor[3] = { 10.0f, 2.0f, -5.0f };
	gfloat pose[16];
	gfloat head[3];
	gfloat right[3];
	gfloat yaw;
	gfloat pitch;

	rig = lf_vr_rig_new(NULL);
	lf_vr_rig_set_anchor(rig, anchor);
	lf_vr_rig_set_body_yaw(rig, 30.0f);

	/* an identity pose is "not tracked yet" */
	make_pose(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, pose);
	g_assert_false(lf_vr_rig_set_head_pose(rig, pose));
	g_assert_false(lf_vr_rig_is_centred(rig));

	/* the first pose recentres: the head is on the anchor, facing the body */
	make_pose(0.0f, 0.0f, 0.1f, 1.5f, 0.2f, pose);
	g_assert_true(lf_vr_rig_set_head_pose(rig, pose));
	g_assert_true(lf_vr_rig_is_centred(rig));
	lf_vr_rig_get_head(rig, head, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(head[0], 10.0f, EPS);
	g_assert_cmpfloat_with_epsilon(head[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(head[2], -5.0f, EPS);
	g_assert_cmpfloat_with_epsilon(yaw, 30.0f, EPS);
	g_assert_cmpfloat_with_epsilon(pitch, 0.0f, EPS);

	/* looking 90 degrees left and 20 up turns the camera, not the body */
	make_pose(90.0f, 20.0f, 0.1f, 1.5f, 0.2f, pose);
	lf_vr_rig_set_head_pose(rig, pose);
	lf_vr_rig_get_head(rig, NULL, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw_difference(yaw, 120.0f), 0.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(pitch, 20.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(lf_vr_rig_get_body_yaw(rig), 30.0f, EPS);

	/* a step to tracking's right moves along the body's right */
	make_pose(0.0f, 0.0f, 0.4f, 1.5f, 0.2f, pose);
	lf_vr_rig_set_head_pose(rig, pose);
	lf_vr_rig_get_head(rig, head, NULL, NULL);
	lf_vr_rig_get_head_axes(rig, right, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(head[0] - 10.0f, right[0] * 0.3f, EPS);
	g_assert_cmpfloat_with_epsilon(head[2] + 5.0f, right[2] * 0.3f, EPS);
	/* the body's right for yaw 30: (-cos 30, 0, sin 30) */
	g_assert_cmpfloat_with_epsilon(right[0], -cosf(30.0f * (gfloat)G_PI / 180.0f), EPS);
	g_assert_cmpfloat_with_epsilon(right[2], sinf(30.0f * (gfloat)G_PI / 180.0f), EPS);

	/* standing, a real crouch of 0.3 m lowers the view by as much */
	make_pose(0.0f, 0.0f, 0.1f, 1.2f, 0.2f, pose);
	lf_vr_rig_set_head_pose(rig, pose);
	lf_vr_rig_get_head(rig, head, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(head[1], 1.7f, EPS);
	/* vr.height adds to every height */
	lf_vr_rig_set_height_offset(rig, 0.25f);
	lf_vr_rig_get_head(rig, head, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(head[1], 1.95f, EPS);
	lf_vr_rig_set_height_offset(rig, 0.0f);

	/* seated: the head's height is the anchor's whatever it does */
	lrg_vr_comfort_settings_set_seated(lrg_vr_comfort_get_settings(lf_vr_rig_get_comfort(rig)), TRUE);
	make_pose(0.0f, 0.0f, 0.1f, 0.9f, 0.2f, pose);
	lf_vr_rig_set_head_pose(rig, pose);
	lf_vr_rig_get_head(rig, head, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(head[1], 2.0f, EPS);

	/* a recentre takes the new heading as the body's forward */
	lf_vr_rig_recenter(rig);
	g_assert_false(lf_vr_rig_is_centred(rig));
	make_pose(-60.0f, 0.0f, 1.0f, 1.6f, 1.0f, pose);
	lf_vr_rig_set_head_pose(rig, pose);
	lf_vr_rig_get_head(rig, head, &yaw, NULL);
	g_assert_cmpfloat_with_epsilon(yaw_difference(yaw, 30.0f), 0.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(head[0], 10.0f, EPS);
	g_assert_cmpfloat_with_epsilon(head[2], -5.0f, EPS);
}

/* --- the eyes: offsets and projections through the simulated frame --- */

static void
test_rig_eyes(void)
{
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVrRig) rig = NULL;
	g_autoptr(GError) error = NULL;
	LrgVRService *service;
	gfloat anchor[3] = { 0.0f, 1.0f, 0.0f };
	gfloat head[16];
	gfloat eye_pose[16];
	gfloat projection[16];
	gfloat view[16];
	gfloat eyes[2][3];
	gfloat right[3];
	gfloat d[3];
	gfloat origin[4];
	guint fbo;
	guint w;
	guint h;
	guint v;
	gint i;

	stub = lrg_vr_stub_new_simulated();
	service = LRG_VR_SERVICE(stub);
	g_assert_true(lrg_vr_service_initialize(service, &error));
	g_assert_no_error(error);
	lrg_vr_stub_set_ipd(stub, 0.064f);
	make_pose(25.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);

	rig = lf_vr_rig_new(NULL);
	lf_vr_rig_set_anchor(rig, anchor);
	lf_vr_rig_set_body_yaw(rig, 0.0f);
	g_assert_true(lf_vr_rig_set_head_pose(rig, head));

	g_assert_true(lrg_vr_service_begin_frame(service));
	g_assert_cmpuint(lrg_vr_service_get_view_count(service), ==, 2);
	for (v = 0; v < 2; v++) {
		g_assert_true(lrg_vr_service_begin_view(service, v, LF_VR_NEAR_CLIP, 1000.0f, eye_pose,
		                                        projection, &fbo, &w, &h));
		/* the stub's 45-degree field: a focal length of 1 */
		g_assert_cmpfloat_with_epsilon(projection[0], 1.0f, EPS);
		g_assert_cmpfloat_with_epsilon(projection[5], 1.0f, EPS);
		g_assert_cmpfloat_with_epsilon(projection[11], -1.0f, EPS);
		lf_vr_rig_get_view(rig, eye_pose, view, eyes[v]);
		/* the view takes the eye to the origin */
		for (i = 0; i < 3; i++)
			origin[i] = view[i] * eyes[v][0] + view[4 + i] * eyes[v][1] + view[8 + i] * eyes[v][2] +
			            view[12 + i];
		g_assert_cmpfloat_with_epsilon(origin[0], 0.0f, EPS);
		g_assert_cmpfloat_with_epsilon(origin[1], 0.0f, EPS);
		g_assert_cmpfloat_with_epsilon(origin[2], 0.0f, EPS);
		lrg_vr_service_end_view(service, v);
	}
	lrg_vr_service_end_frame(service);

	/* the eyes are an IPD apart along the head's right, left eye left */
	lf_vr_rig_get_head_axes(rig, right, NULL, NULL);
	for (i = 0; i < 3; i++)
		d[i] = eyes[1][i] - eyes[0][i];
	g_assert_cmpfloat_with_epsilon(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 0.064f, EPS);
	g_assert_cmpfloat_with_epsilon(d[0] * right[0] + d[1] * right[1] + d[2] * right[2], 0.064f, EPS);
	/* centred on the anchor */
	g_assert_cmpfloat_with_epsilon((eyes[0][0] + eyes[1][0]) * 0.5f, 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon((eyes[0][1] + eyes[1][1]) * 0.5f, 1.0f, EPS);
}

/* --- the controller's aim: the session aims and activates along it --- */

typedef struct {
	guint  calls;
	gfloat origin[3];
	gfloat direction[3];
} RayLog;

static gboolean
log_raycast(
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          max_distance,
	LfCollisionHit *out_hit,
	gpointer        user_data
){
	RayLog *log;

	(void)max_distance;
	log = (RayLog *)user_data;
	log->calls++;
	memcpy(log->origin, origin, sizeof(log->origin));
	memcpy(log->direction, direction, sizeof(log->direction));
	/* a wall 2 m along the ray: nothing to activate there */
	memset(out_hit, 0, sizeof(*out_hit));
	out_hit->distance = 2.0f;
	out_hit->position[0] = origin[0] + direction[0] * 2.0f;
	out_hit->position[1] = origin[1] + direction[1] * 2.0f;
	out_hit->position[2] = origin[2] + direction[2] * 2.0f;
	return TRUE;
}

static void
test_aim_activation(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;
	g_autoptr(GError) error = NULL;
	LfVrFrame frame;
	RayLog log;
	gfloat eye[3];
	gfloat head[16];
	gfloat hand[16];
	gfloat ray_origin[3];
	gfloat ray_direction[3];

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	g_object_set(world.config, "start-in-dungeon", FALSE, "start-tutorial", FALSE, NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(world.config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, &error));
	g_assert_no_error(error);
	g_assert_true(lf_vr_is_running(vr));

	/* the head straight ahead, the right hand pointing up at the sky,
	 * 30 cm right of and 40 cm under the eyes */
	make_pose(0.0f, 0.0f, 0.0f, 1.6f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);
	make_pose(0.0f, 90.0f, 0.3f, 1.2f, -0.2f, hand);
	lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, TRUE);

	lf_player_motor_get_eye_position(lf_session_get_player_motor(session), eye);
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(vr), 0.0f);
	lf_vr_update(vr, eye, 1.0f / 60.0f, &frame);
	g_assert_true(frame.head_tracked);
	g_assert_true(frame.aim_valid);
	g_assert_cmpfloat_with_epsilon(frame.aim_direction[1], 1.0f, EPS);
	/* the hand is 40 cm under the eyes */
	g_assert_cmpfloat_with_epsilon(frame.aim_origin[1], eye[1] - 0.4f, EPS);
	g_assert_false(frame.activate);

	/* applied, the session aims along the hand, not the eyes */
	lf_vr_apply(vr, session, NULL, FALSE, &frame);
	g_assert_true(lf_session_get_aim_ray(session, ray_origin, ray_direction));
	g_assert_true(lf_session_get_player_ray(session, ray_origin, ray_direction));
	g_assert_cmpfloat_with_epsilon(ray_origin[1], eye[1] - 0.4f, EPS);
	g_assert_cmpfloat_with_epsilon(ray_direction[1], 1.0f, EPS);

	/* A pressed: activation casts the controller's ray */
	memset(&log, 0, sizeof(log));
	lf_activation_set_raycast_func(lf_session_get_activation(session), log_raycast, &log, NULL);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, LRG_VR_CONTROLLER_BUTTON_A);
	lf_vr_update(vr, eye, 1.0f / 60.0f, &frame);
	g_assert_true(frame.activate);
	lf_vr_apply(vr, session, NULL, FALSE, &frame);
	g_assert_cmpuint(log.calls, ==, 1);
	g_assert_cmpfloat_with_epsilon(log.direction[1], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(log.origin[1], eye[1] - 0.4f, EPS);
	/* held: no second activation */
	lf_vr_update(vr, eye, 1.0f / 60.0f, &frame);
	g_assert_false(frame.activate);
	lf_vr_apply(vr, session, NULL, FALSE, &frame);
	g_assert_cmpuint(log.calls, ==, 1);

	/* the hand loses tracking: the session aims with the eyes again */
	lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, FALSE);
	lf_vr_update(vr, eye, 1.0f / 60.0f, &frame);
	g_assert_false(frame.aim_valid);
	lf_vr_apply(vr, session, NULL, FALSE, &frame);
	g_assert_false(lf_session_get_aim_ray(session, NULL, NULL));

	lf_activation_set_raycast_func(lf_session_get_activation(session), NULL, NULL, NULL);
	g_clear_object(&vr);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- gaps (G10): bindings, the keyboard, teleporting, room-scale --- */

static void
test_binding_parse(void)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_vr_binding_parse("main:a", &error));
	g_assert_true(lf_vr_binding_parse("any:menu,off:b", &error));
	g_assert_true(lf_vr_binding_parse("none", &error));
	g_assert_true(lf_vr_binding_parse("", &error));
	g_assert_true(lf_vr_binding_parse("off:trigger, main:grip", &error));
	g_assert_no_error(error);
	/* refusals say what is wrong */
	g_assert_false(lf_vr_binding_parse("a", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_vr_binding_parse("left:a", &error));
	g_assert_nonnull(strstr(error->message, "hand"));
	g_clear_error(&error);
	g_assert_false(lf_vr_binding_parse("main:z", &error));
	g_assert_nonnull(strstr(error->message, "not a button"));
	g_clear_error(&error);
	g_assert_false(lf_vr_binding_parse("main:a,main:b,off:a,off:b,any:menu", &error));
	g_assert_nonnull(strstr(error->message, "more than"));
	g_clear_error(&error);
}

static void
test_rebinding(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;
	g_autoptr(GError) error = NULL;
	gfloat anchor[3] = { 0.0f, 1.7f, 0.0f };
	gfloat head[16];
	LfVrFrame frame;

	config = lf_config_new();
	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, &error));
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);

	/* the defaults are the old map */
	g_assert_cmpstr(lf_vr_get_binding(vr, LF_VR_ACTION_ACTIVATE), ==, "main:a");
	g_assert_cmpstr(lf_vr_get_binding(vr, LF_VR_ACTION_MENU), ==, "any:menu,off:b");
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, LRG_VR_CONTROLLER_BUTTON_A);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.activate);
	g_assert_false(frame.jump);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, 0);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);

	/* A jumps, B activates, the old jump button does nothing, the cast moves to the off grip */
	g_object_set(config, "vr-bind-activate", "main:b", "vr-bind-jump", "main:a", "vr-bind-cast", "off:grip", NULL);
	g_assert_cmpstr(lf_vr_get_binding(vr, LF_VR_ACTION_JUMP), ==, "main:a");
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, LRG_VR_CONTROLLER_BUTTON_A);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.jump);
	g_assert_false(frame.activate);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, 0);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, LRG_VR_CONTROLLER_BUTTON_B);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.activate);
	g_assert_false(frame.jump);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, 0);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	/* the off trigger no longer casts; the off grip does */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_TRIGGER, 1.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_false(frame.cast);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_TRIGGER, 0.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_LEFT, LRG_VR_CONTROLLER_BUTTON_GRIP);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.cast);

	/* swapping the main hand swaps what "main" means */
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_LEFT, 0);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_object_set(config, "vr-main-hand", LRG_VR_HAND_LEFT, NULL);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_LEFT, LRG_VR_CONTROLLER_BUTTON_B);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.activate);

	/* a binding that does not parse keeps the default, loudly */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*vr-bind-jump*");
	g_object_set(config, "vr-bind-jump", "main:nonsense", NULL);
	g_test_assert_expected_messages();
	g_assert_cmpstr(lf_vr_get_binding(vr, LF_VR_ACTION_JUMP), ==, "main:b");
	/* none binds nothing */
	g_object_set(config, "vr-bind-jump", "none", NULL);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_LEFT, 0);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_LEFT, LRG_VR_CONTROLLER_BUTTON_A | LRG_VR_CONTROLLER_BUTTON_B);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_false(frame.jump);
}

static void
test_keyboard_model(void)
{
	g_autoptr(LfVrKeyboard) keyboard = NULL;
	gfloat x;
	gfloat y;
	gfloat w;
	gfloat h;
	const gchar *label;
	const gchar *name;
	guint i;
	gint space;
	gint key_a;
	gint shift;
	gint back;
	gint enter;
	gint esc;

	keyboard = lf_vr_keyboard_new();
	g_assert_cmpuint(lf_vr_keyboard_get_key_count(keyboard), ==, 12 + 10 + 10 + 10 + 3);
	space = key_a = shift = back = enter = esc = -1;
	for (i = 0; i < lf_vr_keyboard_get_key_count(keyboard); i++) {
		label = lf_vr_keyboard_get_key(keyboard, i, &x, &y, &w, &h);
		g_assert_nonnull(label);
		/* every key lies on the canvas */
		g_assert_cmpfloat(x, >=, 0.0f);
		g_assert_cmpfloat(x + w, <=, (gfloat)LF_VR_KEYBOARD_WIDTH + 0.5f);
		g_assert_cmpfloat(y + h, <=, (gfloat)LF_VR_KEYBOARD_HEIGHT + 0.5f);
		/* and is found at its own middle */
		g_assert_cmpint(lf_vr_keyboard_key_at(keyboard, x + w / 2.0f, y + h / 2.0f), ==, (gint)i);
		if (g_strcmp0(label, "Space") == 0)
			space = (gint)i;
		else if (g_strcmp0(label, "a") == 0)
			key_a = (gint)i;
		else if (g_strcmp0(label, "Shift") == 0)
			shift = (gint)i;
		else if (g_strcmp0(label, "Back") == 0)
			back = (gint)i;
		else if (g_strcmp0(label, "Enter") == 0)
			enter = (gint)i;
		else if (g_strcmp0(label, "Esc") == 0)
			esc = (gint)i;
	}
	g_assert_cmpint(space, >=, 0);
	g_assert_cmpint(key_a, >=, 0);
	g_assert_cmpint(shift, >=, 0);
	g_assert_cmpint(lf_vr_keyboard_key_at(keyboard, -5.0f, 10.0f), ==, -1);
	g_assert_cmpint(lf_vr_keyboard_key_at(keyboard, 500.0f, (gfloat)LF_VR_KEYBOARD_HEIGHT + 20.0f), ==, -1);
	g_assert_null(lf_vr_keyboard_get_key(keyboard, 9999, NULL, NULL, NULL, NULL));
	g_assert_null(lf_vr_keyboard_press(keyboard, 9999));

	/* characters are their text; shift is one shot */
	name = lf_vr_keyboard_press(keyboard, (guint)key_a);
	g_assert_cmpstr(name, ==, "a");
	g_assert_null(lf_vr_keyboard_press(keyboard, (guint)shift));
	g_assert_true(lf_vr_keyboard_get_shift(keyboard));
	g_assert_cmpstr(lf_vr_keyboard_get_key(keyboard, (guint)key_a, NULL, NULL, NULL, NULL), ==, "A");
	name = lf_vr_keyboard_press(keyboard, (guint)key_a);
	g_assert_cmpstr(name, ==, "A");
	g_assert_false(lf_vr_keyboard_get_shift(keyboard));
	/* a second shift cancels the first */
	lf_vr_keyboard_press(keyboard, (guint)shift);
	lf_vr_keyboard_press(keyboard, (guint)shift);
	g_assert_false(lf_vr_keyboard_get_shift(keyboard));
	/* the specials are UI key names */
	g_assert_cmpstr(lf_vr_keyboard_press(keyboard, (guint)space), ==, " ");
	g_assert_cmpstr(lf_vr_keyboard_press(keyboard, (guint)back), ==, "Backspace");
	g_assert_cmpstr(lf_vr_keyboard_press(keyboard, (guint)enter), ==, "Enter");
	g_assert_cmpstr(lf_vr_keyboard_press(keyboard, (guint)esc), ==, "Escape");
}

/* a session in the dungeon fixture, a started simulated headset */
typedef struct {
	LfTsWorld          world;
	LfSession         *session;
	LrgVRStub         *stub;
	LfVr              *vr;
} VrFx;

static void
vr_fx_setup(VrFx *f)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	g_object_set(f->world.config, "start-tutorial", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->stub = lrg_vr_stub_new_simulated();
	f->vr = lf_vr_new(f->world.config, LRG_VR_SERVICE(f->stub));
	g_assert_true(lf_vr_start(f->vr, &error));
	g_assert_no_error(error);
}

static void
vr_fx_teardown(VrFx *f)
{
	g_clear_object(&f->vr);
	g_clear_object(&f->stub);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
test_room_scale(void)
{
	VrFx f;
	LfVrFrame frame;
	gfloat head[16];
	gfloat eye[3];
	gfloat before[3];
	gfloat after[3];
	gfloat moved;
	LfPlayerMotor *motor;

	vr_fx_setup(&f);
	motor = lf_session_get_player_motor(f.session);
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(f.stub, head);
	lf_player_motor_get_eye_position(motor, eye);
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(f.vr), 0.0f);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_true(frame.head_tracked);

	/* off: stepping in the room moves only the view */
	make_pose(0.0f, 0.0f, 0.3f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(f.stub, head);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(fabsf(frame.room_walk[0]) + fabsf(frame.room_walk[2]), ==, 0.0f);

	/* on: the same step is the body's */
	g_object_set(f.world.config, "vr-room-scale", TRUE, NULL);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(sqrtf(frame.room_walk[0] * frame.room_walk[0] + frame.room_walk[2] * frame.room_walk[2]),
	                               0.3f, 1e-3f);
	lf_player_motor_get_position(motor, before);
	lf_vr_apply(f.vr, f.session, NULL, FALSE, &frame);
	lf_player_motor_get_position(motor, after);
	moved = sqrtf((after[0] - before[0]) * (after[0] - before[0]) + (after[2] - before[2]) * (after[2] - before[2]));
	g_test_message("room-scale walked %.3f m", moved);
	/* the capsule walked it, or a wall stopped part of it; either way the head's offset only keeps what was refused */
	g_assert_cmpfloat(moved, <=, 0.3f + 1e-3f);
	lf_player_motor_get_eye_position(motor, eye);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(sqrtf(frame.room_walk[0] * frame.room_walk[0] + frame.room_walk[2] * frame.room_walk[2]),
	                  <=, 0.3f - moved + 0.05f);

	/* a leap of the tracking (a recalibration) is no walking */
	make_pose(0.0f, 0.0f, 5.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(f.stub, head);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(fabsf(frame.room_walk[0]) + fabsf(frame.room_walk[2]), ==, 0.0f);
	vr_fx_teardown(&f);
}

/* a flat floor of a given height: the terrain of a test collision world */
static gboolean
flat_floor(
	gfloat   x,
	gfloat   z,
	gfloat  *out_height,
	gpointer user_data
){
	(void)x;
	(void)z;
	*out_height = *(gfloat *)user_data;
	return TRUE;
}

static void
test_teleport(void)
{
	VrFx f;
	LfVrFrame frame;
	gfloat head[16];
	gfloat hand[16];
	gfloat eye[3];
	gfloat before[3];
	gfloat after[3];
	gfloat points[LF_VR_ARC_POINTS * 3];
	gfloat target[3];
	guint count;
	LfPlayerMotor *motor;

	vr_fx_setup(&f);
	motor = lf_session_get_player_motor(f.session);
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(f.stub, head);
	/* the off (left) hand, straight down 0.8 m to the left of the head */
	make_pose(0.0f, -90.0f, -0.8f, 1.2f, 0.0f, hand);
	lrg_vr_stub_set_controller(f.stub, LRG_VR_HAND_LEFT, hand, TRUE);
	lf_player_motor_get_eye_position(motor, eye);
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(f.vr), 0.0f);
	/* the room has a floor everywhere for the arc to land on, level with the player's feet */
	{
		static gfloat floor_height;

		lf_player_motor_get_position(motor, before);
		floor_height = before[1];
		lf_collision_world_set_terrain_func(lf_player_motor_get_collision_world(motor), flat_floor, &floor_height,
		                                    NULL);
	}

	/* smooth: the stick walks and never aims */
	lrg_vr_stub_set_controller_axis(f.stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_THUMBSTICK_Y, 1.0f);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.move_forward, >, 0.9f);
	g_assert_false(frame.teleport_aiming);

	/* teleport: the stick aims, moves nothing, and letting go goes */
	g_object_set(f.world.config, "vr-locomotion", LRG_VR_LOCOMOTION_TELEPORT, NULL);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_true(frame.teleport_aiming);
	g_assert_false(frame.teleport);
	g_assert_cmpfloat(frame.move_forward, ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(frame.teleport_direction[1], -1.0f, 1e-3f);
	lf_vr_apply(f.vr, f.session, NULL, FALSE, &frame);
	{
		gboolean landed = lf_vr_get_teleport_arc(f.vr, points, &count, target);
		gfloat feet0[3];

		lf_player_motor_get_position(motor, feet0);
		g_test_message("collision %p", (gpointer)lf_player_motor_get_collision_world(motor));
		g_test_message("arc %u points, first %.2f %.2f %.2f last %.2f %.2f %.2f, feet %.2f %.2f %.2f, origin %.2f %.2f %.2f", count, points[0], points[1], points[2], points[(count - 1) * 3], points[(count - 1) * 3 + 1], points[(count - 1) * 3 + 2], feet0[0], feet0[1], feet0[2], frame.teleport_origin[0], frame.teleport_origin[1], frame.teleport_origin[2]);
		g_assert_true(landed);
	}
	g_assert_cmpuint(count, >=, 2);
	/* the arc ends on the floor under the hand */
	g_assert_cmpfloat_with_epsilon(target[0], frame.teleport_origin[0], 0.05f);
	g_assert_cmpfloat_with_epsilon(target[2], frame.teleport_origin[2], 0.05f);
	lf_player_motor_get_position(motor, before);
	g_assert_cmpfloat(target[1], <, before[1] + 0.6f);

	/* let go: the body is there, the view blinked */
	lrg_vr_stub_set_controller_axis(f.stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_THUMBSTICK_Y, 0.0f);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_false(frame.teleport_aiming);
	g_assert_true(frame.teleport);
	lf_vr_apply(f.vr, f.session, NULL, FALSE, &frame);
	lf_player_motor_get_position(motor, after);
	g_assert_cmpfloat_with_epsilon(after[0], target[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(after[2], target[2], 1e-3f);
	lf_vr_update(f.vr, eye, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.vignette, ==, 1.0f);
	vr_fx_teardown(&f);
}

/* --- swings and thrusts --- */

/* feeds @frames of a hand moving at @v (m/s) from @p, 60 fps */
static LfSwingDirection
move_hand(
	LfVrGesture  *gesture,
	gfloat       *p,
	const gfloat *v,
	guint         frames
){
	static const gfloat right[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LfSwingDirection seen;
	guint i;
	gint k;

	seen = LF_SWING_DIRECTION_NONE;
	for (i = 0; i < frames; i++) {
		LfSwingDirection swing;

		for (k = 0; k < 3; k++)
			p[k] += v[k] / 60.0f;
		lf_vr_gesture_feed(gesture, p, 1.0f / 60.0f);
		swing = lf_vr_gesture_take_swing(gesture, right, up);
		if (swing != LF_SWING_DIRECTION_NONE) {
			/* one swing per stroke */
			g_assert_cmpint(seen, ==, LF_SWING_DIRECTION_NONE);
			seen = swing;
		}
	}
	return seen;
}

static void
test_swing_directions(void)
{
	g_autoptr(LfVrGesture) gesture = NULL;
	static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat fast_right[3] = { 3.0f, 0.0f, 0.0f };
	static const gfloat fast_left[3] = { -3.0f, 0.0f, 0.0f };
	static const gfloat fast_down[3] = { 0.0f, -3.0f, 0.0f };
	static const gfloat fast_up_left[3] = { -2.0f, 2.0f, 0.0f };
	static const gfloat down_right[3] = { 2.5f, -2.5f, 0.0f };
	static const gfloat slow_right[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat thrust[3] = { 0.0f, 0.0f, 2.5f };
	static const gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat p[3] = { 0.0f, 1.2f, 0.3f };
	gfloat velocity[3];
	gboolean thrusted;
	guint i;

	gesture = lf_vr_gesture_new();
	g_assert_cmpfloat(lf_vr_gesture_get_swing_speed(gesture), ==, LF_VR_SWING_SPEED);
	lf_vr_gesture_feed(gesture, p, 1.0f / 60.0f);

	/* a slow move never swings */
	g_assert_cmpint(move_hand(gesture, p, slow_right, 20), ==, LF_SWING_DIRECTION_NONE);
	g_assert_cmpfloat_with_epsilon(lf_vr_gesture_get_velocity(gesture, velocity), 1.0f, 1e-3);

	/* the stroke's direction in the head's frame, classic sectors */
	g_assert_cmpint(move_hand(gesture, p, fast_right, 10), ==, LF_SWING_DIRECTION_RIGHT);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);
	g_assert_cmpint(move_hand(gesture, p, fast_left, 10), ==, LF_SWING_DIRECTION_LEFT);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);
	g_assert_cmpint(move_hand(gesture, p, fast_down, 10), ==, LF_SWING_DIRECTION_DOWN);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);
	/* the upper half is all "up" (DFU TrackMouseAttack) */
	g_assert_cmpint(move_hand(gesture, p, fast_up_left, 10), ==, LF_SWING_DIRECTION_UP);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);
	g_assert_cmpint(move_hand(gesture, p, down_right, 10), ==, LF_SWING_DIRECTION_DOWN_RIGHT);

	/* without slowing down in between there is no second swing */
	g_assert_cmpint(move_hand(gesture, p, fast_right, 10), ==, LF_SWING_DIRECTION_NONE);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);

	/* a higher threshold ignores a stroke the default takes */
	lf_vr_gesture_set_swing_speed(gesture, 4.0f);
	g_assert_cmpint(move_hand(gesture, p, fast_right, 10), ==, LF_SWING_DIRECTION_NONE);
	lf_vr_gesture_set_swing_speed(gesture, LF_VR_SWING_SPEED);
	g_assert_cmpint(move_hand(gesture, p, still, 10), ==, LF_SWING_DIRECTION_NONE);

	/* a thrust ahead fires once per push */
	thrusted = FALSE;
	for (i = 0; i < 10; i++) {
		p[2] += thrust[2] / 60.0f;
		lf_vr_gesture_feed(gesture, p, 1.0f / 60.0f);
		if (lf_vr_gesture_take_thrust(gesture, forward)) {
			g_assert_false(thrusted);
			thrusted = TRUE;
		}
	}
	g_assert_true(thrusted);

	/* a reset forgets the motion: the next position only starts again */
	lf_vr_gesture_reset(gesture);
	g_assert_cmpfloat(lf_vr_gesture_get_velocity(gesture, NULL), ==, 0.0f);
	p[0] += 5.0f;
	lf_vr_gesture_feed(gesture, p, 1.0f / 60.0f);
	g_assert_cmpfloat(lf_vr_gesture_get_velocity(gesture, NULL), ==, 0.0f);
}

/* a swing through the whole layer: controller poses in, frame.swing out */
static void
test_swing_through_vr(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;
	gfloat anchor[3] = { 0.0f, 1.7f, 0.0f };
	gfloat head[16];
	gfloat hand[16];
	LfVrFrame frame;
	LfSwingDirection seen;
	guint i;

	config = lf_config_new();
	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, NULL));
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);

	/* the hand sweeps down at 4 m/s in tracking space */
	seen = LF_SWING_DIRECTION_NONE;
	for (i = 0; i < 12; i++) {
		make_pose(0.0f, 0.0f, 0.3f, 1.6f - 4.0f * (gfloat)i / 60.0f, -0.3f, hand);
		lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, TRUE);
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
		if (frame.swing != LF_SWING_DIRECTION_NONE) {
			g_assert_cmpint(seen, ==, LF_SWING_DIRECTION_NONE);
			seen = frame.swing;
		}
	}
	g_assert_cmpint(seen, ==, LF_SWING_DIRECTION_DOWN);
}

/* --- the UI panel: ray to canvas, pointer and clicks --- */

static void
test_panel_ray_to_canvas(void)
{
	g_autoptr(LfVrPanel) panel = NULL;
	gfloat head[3] = { 0.0f, 1.7f, 0.0f };
	gfloat origin[3] = { 0.0f, 1.55f, 0.0f };
	gfloat direction[3] = { 0.0f, 0.0f, 1.0f };
	gfloat backwards[3] = { 0.0f, 0.0f, -1.0f };
	gfloat centre[3];
	gfloat right[3];
	gfloat up[3];
	gfloat x;
	gfloat y;
	gfloat distance;

	panel = lf_vr_panel_new(1280, 800);
	g_assert_false(lf_vr_panel_hit(panel, origin, direction, &x, &y, NULL));

	/* 1.4 m ahead along yaw 0 (+Z), 1.6 m wide, 1 m tall */
	lf_vr_panel_place(panel, head, 0.0f, 1.4f, 1.6f);
	g_assert_true(lf_vr_panel_is_placed(panel));
	lf_vr_panel_get_frame(panel, centre, right, up);
	g_assert_cmpfloat_with_epsilon(centre[2], 1.4f, EPS);
	g_assert_cmpfloat_with_epsilon(centre[1], 1.7f - LF_VR_PANEL_DROP, EPS);
	g_assert_cmpfloat_with_epsilon(right[0], -0.8f, EPS);
	g_assert_cmpfloat_with_epsilon(up[1], 0.5f, EPS);

	/* straight at the centre: the canvas centre */
	g_assert_true(lf_vr_panel_hit(panel, origin, direction, &x, &y, &distance));
	g_assert_cmpfloat_with_epsilon(x, 640.0f, 1e-2);
	g_assert_cmpfloat_with_epsilon(y, 400.0f, 1e-2);
	g_assert_cmpfloat_with_epsilon(distance, 1.4f, EPS);

	/* the viewer's right is -X here; up is up and the canvas' y grows down */
	origin[0] = -0.4f;
	origin[1] = 1.55f + 0.25f;
	g_assert_true(lf_vr_panel_hit(panel, origin, direction, &x, &y, NULL));
	g_assert_cmpfloat_with_epsilon(x, 960.0f, 1e-2);
	g_assert_cmpfloat_with_epsilon(y, 200.0f, 1e-2);

	/* past an edge, from behind, or pointing away: no hit */
	origin[0] = -0.81f;
	g_assert_false(lf_vr_panel_hit(panel, origin, direction, &x, &y, NULL));
	origin[0] = 0.0f;
	g_assert_false(lf_vr_panel_hit(panel, origin, backwards, &x, &y, NULL));
	origin[2] = 3.0f;
	g_assert_false(lf_vr_panel_hit(panel, origin, backwards, &x, &y, NULL));

	/* a panel placed along yaw 90 (+X) faces back along -X */
	origin[0] = 0.0f;
	origin[1] = 1.55f;
	origin[2] = 0.0f;
	direction[0] = 1.0f;
	direction[2] = 0.0f;
	lf_vr_panel_place(panel, head, 90.0f, 2.0f, 1.6f);
	g_assert_true(lf_vr_panel_hit(panel, origin, direction, &x, &y, &distance));
	g_assert_cmpfloat_with_epsilon(x, 640.0f, 1e-2);
	g_assert_cmpfloat_with_epsilon(distance, 2.0f, EPS);
}

static void
log_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	(*(guint *)user_data)++;
}

/* a tracking-space pose at @at whose -Z axis points along @aim */
static void
pose_aiming(
	const gfloat *at,
	const gfloat *aim,
	gfloat       *m
){
	gfloat yaw;
	gfloat pitch;

	/* forward = (-cos p sin y, sin p, -cos p cos y) */
	yaw = (gfloat)(atan2((gdouble)-aim[0], (gdouble)-aim[2]) * 180.0 / G_PI);
	pitch = (gfloat)(asin((gdouble)CLAMP(aim[1], -1.0f, 1.0f)) * 180.0 / G_PI);
	make_pose(yaw, pitch, at[0], at[1], at[2], m);
}

static void
test_panel_click(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;
	g_autoptr(GError) error = NULL;
	LfUiFrame *button;
	LfVrFrame frame;
	gfloat anchor[3] = { 0.0f, 1.7f, 0.0f };
	gfloat hand_at[3] = { 0.2f, 1.4f, -0.2f };
	gfloat head[16];
	gfloat hand[16];
	gfloat target[3];
	gfloat aim[3];
	gfloat centre[3];
	gfloat right[3];
	gfloat up[3];
	gfloat length;
	gfloat x;
	gfloat y;
	guint clicks;
	gint i;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	ui = lf_ui_manager_new(config, hooks);
	/* a 20x10 button at (100, 50) of the 320x200 canvas: window pixels
	 * 200 .. 240 by 100 .. 120 at 640x400 */
	button = lf_ui_manager_create_frame(ui, "Button", "VrButton", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(button);
	lf_ui_frame_set_size(button, 20, 10);
	lf_ui_frame_set_point(button, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 100, 50);
	lf_ui_frame_set_mouse_enabled(button, TRUE);
	clicks = 0;
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_CLICK, log_click, &clicks, NULL);
	lf_ui_manager_layout(ui, 640, 400);

	/* body yaw 180 with the head straight ahead: tracking space is the
	 * world, the head looks along -Z */
	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, NULL));
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(vr), 180.0f);
	lf_vr_panel_set_canvas_size(lf_vr_get_panel(vr), 640, 400);
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);
	make_pose(0.0f, 0.0f, hand_at[0], hand_at[1], hand_at[2], hand);
	lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, TRUE);

	/* the window opens: the panel stands 1.4 m ahead of the head */
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(yaw_difference(frame.head_yaw, 180.0f), 0.0f, 1e-3);
	lf_vr_apply(vr, NULL, ui, TRUE, &frame);
	g_assert_true(lf_vr_panel_is_placed(lf_vr_get_panel(vr)));
	lf_vr_panel_get_frame(lf_vr_get_panel(vr), centre, right, up);
	g_assert_cmpfloat_with_epsilon(centre[2], -1.4f, EPS);

	/* aim the hand at the button's centre: window pixels (220, 110) */
	for (i = 0; i < 3; i++)
		target[i] = centre[i] + right[i] * (220.0f / 320.0f - 1.0f) + up[i] * (1.0f - 110.0f / 200.0f);
	for (i = 0; i < 3; i++)
		aim[i] = target[i] - hand_at[i];
	length = sqrtf(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
	for (i = 0; i < 3; i++)
		aim[i] /= length;
	pose_aiming(hand_at, aim, hand);
	lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, TRUE);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.aim_valid);
	g_assert_cmpfloat_with_epsilon(frame.aim_direction[0], aim[0], 1e-3);
	g_assert_cmpfloat_with_epsilon(frame.aim_direction[2], aim[2], 1e-3);
	g_assert_false(lf_vr_apply(vr, NULL, ui, TRUE, &frame));
	g_assert_true(lf_vr_panel_get_pointer(lf_vr_get_panel(vr), &x, &y));
	g_assert_cmpfloat_with_epsilon(x, 220.0f, 0.5);
	g_assert_cmpfloat_with_epsilon(y, 110.0f, 0.5);

	/* the trigger presses and releases: one click */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_TRIGGER, 1.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.trigger_pressed);
	g_assert_true(lf_vr_apply(vr, NULL, ui, TRUE, &frame));
	g_assert_cmpuint(clicks, ==, 0);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_TRIGGER, 0.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(lf_vr_apply(vr, NULL, ui, TRUE, &frame));
	g_assert_cmpuint(clicks, ==, 1);

	/* pointing beside the panel: the trigger clicks nothing */
	aim[0] = 1.0f;
	aim[1] = 0.0f;
	aim[2] = 0.0f;
	pose_aiming(hand_at, aim, hand);
	lrg_vr_stub_set_controller(stub, LRG_VR_HAND_RIGHT, hand, TRUE);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_TRIGGER, 1.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_false(lf_vr_apply(vr, NULL, ui, TRUE, &frame));
	g_assert_false(lf_vr_panel_get_pointer(lf_vr_get_panel(vr), NULL, NULL));
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_TRIGGER, 0.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	lf_vr_apply(vr, NULL, ui, TRUE, &frame);
	g_assert_cmpuint(clicks, ==, 1);

	/* the window stays where it opened while the head turns away */
	make_pose(60.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	lf_vr_apply(vr, NULL, ui, TRUE, &frame);
	g_assert_cmpfloat_with_epsilon(yaw_difference(lf_vr_panel_get_yaw(lf_vr_get_panel(vr)), 180.0f),
	                               0.0f, 1e-3);
	/* closed, the HUD follows the head once it turned far enough */
	lf_vr_apply(vr, NULL, ui, FALSE, &frame);
	g_assert_cmpfloat_with_epsilon(yaw_difference(lf_vr_panel_get_yaw(lf_vr_get_panel(vr)),
	                                              frame.head_yaw), 0.0f, 1e-3);
}

/* --- comfort turning and the vignette through the layer --- */

static void
test_comfort_turn_vignette(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;
	gfloat anchor[3] = { 0.0f, 1.7f, 0.0f };
	gfloat head[16];
	LfVrFrame frame;
	gfloat turned;
	guint i;

	config = lf_config_new();
	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, NULL));
	make_pose(0.0f, 0.0f, 0.0f, 1.7f, 0.0f, head);
	lrg_vr_stub_set_hmd_pose(stub, head);
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(vr), 0.0f);

	/* snap by default: one 45-degree turn per push, the vignette blinks */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_THUMBSTICK_X, 1.0f);
	turned = 0.0f;
	for (i = 0; i < 5; i++) {
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
		turned += frame.turned;
		if (i == 0) {
			g_assert_cmpfloat(frame.turned, ==, 45.0f);
			g_assert_cmpfloat_with_epsilon(frame.vignette, 0.6f, EPS);
			/* the head looks where the body turned, this frame */
			g_assert_cmpfloat_with_epsilon(yaw_difference(frame.head_yaw, -45.0f), 0.0f, 1e-3);
		}
	}
	g_assert_cmpfloat(turned, ==, 45.0f);
	g_assert_cmpfloat_with_epsilon(yaw_difference(lf_vr_rig_get_body_yaw(lf_vr_get_rig(vr)), -45.0f),
	                               0.0f, 1e-3);
	/* let go: re-armed, the vignette opens again */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_THUMBSTICK_X, 0.0f);
	for (i = 0; i < 60; i++)
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.vignette, ==, 0.0f);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_THUMBSTICK_X, -1.0f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.turned, ==, -45.0f);

	/* moving closes the vignette with the anchor's speed (3 m/s: full) */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_THUMBSTICK_X, 0.0f);
	for (i = 0; i < 60; i++)
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	for (i = 0; i < 30; i++) {
		anchor[2] += 3.0f / 60.0f;
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	}
	g_assert_cmpfloat_with_epsilon(frame.vignette, 0.6f, EPS);
	/* a teleport (a door) is not motion */
	anchor[2] += 500.0f;
	for (i = 0; i < 60; i++)
		lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.vignette, ==, 0.0f);

	/* smooth turning, set live through the configuration */
	g_object_set(config, "vr-turn", LRG_VR_TURN_MODE_SMOOTH, "vr-turn-speed", 90.0,
	             "vr-vignette", FALSE, NULL);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_RIGHT, LRG_VR_AXIS_THUMBSTICK_X, 1.0f);
	lf_vr_update(vr, anchor, 0.5f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.turned, 45.0f, 1e-3);
	g_assert_cmpfloat(frame.vignette, ==, 0.0f);

	/* the movement stick, past its dead zone */
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_THUMBSTICK_Y, 0.8f);
	lrg_vr_stub_set_controller_axis(stub, LRG_VR_HAND_LEFT, LRG_VR_AXIS_THUMBSTICK_X, 0.1f);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.move_forward, 0.8f, EPS);
	g_assert_cmpfloat(frame.move_right, ==, 0.0f);

	/* the main hand's stick click recentres */
	lrg_vr_stub_set_controller_buttons(stub, LRG_VR_HAND_RIGHT, LRG_VR_CONTROLLER_BUTTON_THUMBSTICK);
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_true(frame.recenter);
	g_assert_true(lf_vr_rig_is_centred(lf_vr_get_rig(vr)));

	/* vr.main-hand left swaps the roles */
	g_object_set(config, "vr-main-hand", LRG_VR_HAND_LEFT, NULL);
	g_assert_cmpint(lf_vr_get_main_hand(vr), ==, LRG_VR_HAND_LEFT);
}

/* --- --vr without a runtime --- */

static void
test_start_without_runtime(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVr) vr = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *runtime = NULL;
	g_autofree gchar *system = NULL;
	gfloat anchor[3] = { 0.0f, 1.7f, 0.0f };
	LfVrFrame frame;

	/* the plain stub is "no runtime": start fails, nothing runs */
	config = lf_config_new();
	stub = lrg_vr_stub_new();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_false(lf_vr_start(vr, &error));
	g_assert_error(error, LRG_VR_ERROR, LRG_VR_ERROR_NOT_AVAILABLE);
	g_assert_false(lf_vr_is_running(vr));
	g_assert_false(lf_vr_should_quit(vr));
	lf_vr_update(vr, anchor, 1.0f / 60.0f, &frame);
	g_assert_false(frame.head_tracked);
	g_assert_false(lf_vr_apply(vr, NULL, NULL, FALSE, &frame));
	g_clear_error(&error);

	/* the OpenXR layer (the game's default) without a runtime */
	g_clear_object(&vr);
	vr = lf_vr_new(config, NULL);
	g_assert_true(LRG_IS_OPENXR_SERVICE(lf_vr_get_service(vr)));
	g_assert_false(lf_vr_start(vr, &error));
	g_assert_nonnull(error);
	g_assert_true(error->domain == LRG_VR_ERROR);
	g_clear_error(&error);

	/* the probe main runs before any window */
	g_assert_false(lf_vr_probe(&runtime, &system, &error));
	g_assert_error(error, LRG_VR_ERROR, LRG_VR_ERROR_NOT_AVAILABLE);
	g_assert_null(runtime);
	g_assert_null(system);
}

static void
test_cli_without_runtime(void)
{
	LfTsWorld world;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;
	const gchar *args[] = { "--vr", "--no-window", "--new-game", "--frames", "1", NULL };
	const gchar *set_args[] = { "-s", "video.vr=true", "--no-window", "--frames", "1", NULL };

	lf_ts_world_setup(&world);
	/* --vr: a clear message and exit status 9 */
	status = lf_ts_run_librefall(world.arena2, args, &out, &err);
	g_assert_cmpint(status, ==, 9);
	g_assert_nonnull(err);
	g_assert_nonnull(strstr(err, "--vr:"));
	g_assert_nonnull(strstr(err, "OpenXR"));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* video.vr in the configuration is the same */
	status = lf_ts_run_librefall(world.arena2, set_args, &out, &err);
	g_assert_cmpint(status, ==, 9);
	lf_ts_world_teardown(&world);
}

/* the dashboard's quit reaches the layer */
static void
test_dashboard_quit(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgVRStub) stub = NULL;
	g_autoptr(LfVr) vr = NULL;

	config = lf_config_new();
	stub = lrg_vr_stub_new_simulated();
	vr = lf_vr_new(config, LRG_VR_SERVICE(stub));
	g_assert_true(lf_vr_start(vr, NULL));
	g_assert_false(lf_vr_should_quit(vr));
	lrg_vr_stub_request_quit(stub);
	g_assert_true(lf_vr_should_quit(vr));
	lf_vr_stop(vr);
	g_assert_false(lf_vr_is_running(vr));
	g_assert_false(lf_vr_should_quit(vr));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	/* never load a real runtime: the loader finds this manifest missing */
	g_setenv("XR_RUNTIME_JSON", "/nonexistent/librefall-test-openxr-runtime.json", TRUE);

	g_test_add_func("/vr/rig/head-to-camera", test_rig_head_to_camera);
	g_test_add_func("/vr/rig/eyes", test_rig_eyes);
	g_test_add_func("/vr/aim/activation", test_aim_activation);
	g_test_add_func("/vr/gaps/binding-parse", test_binding_parse);
	g_test_add_func("/vr/gaps/rebinding", test_rebinding);
	g_test_add_func("/vr/gaps/keyboard-model", test_keyboard_model);
	g_test_add_func("/vr/gaps/room-scale", test_room_scale);
	g_test_add_func("/vr/gaps/teleport", test_teleport);
	g_test_add_func("/vr/swing/directions", test_swing_directions);
	g_test_add_func("/vr/swing/through-vr", test_swing_through_vr);
	g_test_add_func("/vr/panel/ray-to-canvas", test_panel_ray_to_canvas);
	g_test_add_func("/vr/panel/click", test_panel_click);
	g_test_add_func("/vr/comfort/turn-vignette", test_comfort_turn_vignette);
	g_test_add_func("/vr/start/without-runtime", test_start_without_runtime);
	g_test_add_func("/vr/start/cli-without-runtime", test_cli_without_runtime);
	g_test_add_func("/vr/start/dashboard-quit", test_dashboard_quit);
	return g_test_run();
}
