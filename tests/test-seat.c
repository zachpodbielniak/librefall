/*
 * test-seat.c - sit on a stool, refuse a castle throne, rest while seated
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: rest.sit off does not sit; a throne tagged as part of
 * the castle model is not a seat; a stool sits, crouches and does not
 * walk; Activate again stands; rest.sit-only refuses a rest until then
 * and the sit starts a loiter; the rest window flag is once; fatigue
 * recovers at our rate; sitting is not saved.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

static void
start_game(
	LfSession *session,
	LfConfig  *config
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
}

/* upward winding: the seat rule requires a normal that points up */
static void
add_triangle(
	LfSession   *session,
	gfloat       y,
	gfloat       z_edge,
	gfloat       z_tip,
	gfloat       half_x,
	guint32      tag
){
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *collision;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	guint chunk;

	/*
	 * (b - a) x (c - a) must point up. A tip past the edge wants a on
	 * the positive X side; a tip behind the edge wants the other way.
	 * The stored normal is what the ray returns.
	 */
	if (z_tip >= z_edge) {
		a[0] = half_x;
		b[0] = -half_x;
	} else {
		a[0] = -half_x;
		b[0] = half_x;
	}
	a[1] = y;
	a[2] = z_edge;
	b[1] = y;
	b[2] = z_edge;
	c[0] = 0.0f;
	c[1] = y;
	c[2] = z_tip;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, tag);
	collision = lf_world_get_collision(lf_session_get_world(session));
	chunk = lf_collision_world_add_static(collision, geometry, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(chunk, !=, 0);
}

static void
look(
	LfSession *session,
	gfloat     yaw,
	gfloat     pitch
){
	lf_session_set_player_look(session, yaw, pitch);
}

/* a tick falls; the stool stays at y 50.45, so the next sit starts back up there */
static void
raise_player(LfSession *session)
{
	gfloat feet[3];

	feet[0] = 0.0f;
	feet[1] = 50.0f;
	feet[2] = 0.0f;
	lf_session_teleport_player(session, feet);
	look(session, 0.0f, -80.0f);
}

static gboolean
activate(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	LfActivationResult result;
	gboolean ok;

	memset(&result, 0, sizeof(result));
	ok = lf_session_activate(session, &result, &error);
	if (!ok)
		g_assert_null(error);
	return ok;
}

/* the seat rule alone: a dungeon object further along the look must not count */
static gboolean
seat_rule(LfSession *session)
{
	gfloat eye[3];
	gfloat direction[3];

	g_assert_true(lf_session_get_player_ray(session, eye, direction));
	return lf_seat_activate(session, eye, direction);
}

static void
test_throne_and_stool(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfSeat *seat;
	LfPlayerMotor *motor;
	LfMotorInput input;
	gfloat feet[3];
	gfloat before[3];
	gfloat after[3];
	gfloat seat_y;

	lf_ts_world_setup(&world);
	g_object_set(world.config,
	             "rest-sit", FALSE,
	             "rest-sit-only", FALSE,
	             "rest-sit-menu", FALSE,
	             "rest-sit-fatigue", FALSE,
	             "debug-fixed-dt", 0.0,
	             NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	/* above the dungeon, so these two triangles are what the ray meets */
	feet[0] = 0.0f;
	feet[1] = 50.0f;
	feet[2] = 0.0f;
	lf_session_teleport_player(session, feet);
	seat_y = 50.45f;
	add_triangle(session, seat_y, 0.0f, -0.4f, 0.15f, LF_SEAT_TAG_THRONE);
	add_triangle(session, seat_y, 0.0f, 0.5f, 0.4f, LF_COLLISION_TAG_STATIC);
	seat = lf_seat_get_for_session(session);
	motor = lf_session_get_player_motor(session);
	g_assert_nonnull(seat);

	look(session, 0.0f, -80.0f);
	g_assert_false(seat_rule(session));
	g_assert_false(lf_seat_is_seated(seat));

	g_object_set(world.config, "rest-sit", TRUE, NULL);
	look(session, 180.0f, -80.0f);
	g_assert_false(seat_rule(session));
	g_assert_false(lf_seat_is_seated(seat));

	look(session, 0.0f, -80.0f);
	g_assert_true(activate(session));
	g_assert_true(lf_seat_is_seated(seat));
	g_assert_false(lf_seat_take_rest_menu(session));

	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_player_motor_get_position(motor, before);
	lf_session_set_player_input(session, &input);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	lf_player_motor_get_position(motor, after);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_height(motor),
	                               LF_PLAYER_MOTOR_CROUCH_HEIGHT, 0.05f);
	g_assert_cmpfloat_with_epsilon(after[0], before[0], 0.05f);
	g_assert_cmpfloat_with_epsilon(after[2], before[2], 0.05f);
	g_assert_true(lf_seat_is_seated(seat));

	g_assert_true(activate(session));
	g_assert_false(lf_seat_is_seated(seat));

	g_object_set(world.config, "rest-sit-only", TRUE, NULL);
	g_assert_false(lf_rest_start(lf_session_get_rest(session), session, LF_REST_MODE_LOITER, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpstr(error->message, ==, "rest: sit down first");
	g_clear_error(&error);
	raise_player(session);
	g_assert_true(activate(session));
	g_assert_true(lf_seat_is_seated(seat));
	g_assert_true(lf_rest_is_resting(lf_session_get_rest(session)));
	g_assert_true(activate(session));
	g_assert_false(lf_seat_is_seated(seat));
	g_assert_false(lf_rest_is_resting(lf_session_get_rest(session)));

	g_object_set(world.config, "rest-sit-only", FALSE, "rest-sit-menu", TRUE, NULL);
	raise_player(session);
	g_assert_true(activate(session));
	g_assert_true(lf_seat_take_rest_menu(session));
	g_assert_false(lf_seat_take_rest_menu(session));
	g_assert_true(activate(session));

	g_object_set(world.config, "rest-sit-menu", FALSE, "rest-sit-fatigue", TRUE, NULL);
	lf_entity_set_fatigue(LF_ENTITY(lf_session_get_player(session)), 0);
	raise_player(session);
	g_assert_true(activate(session));
	g_assert_cmpuint(lf_session_step(session, 1.0), ==, 1);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(lf_session_get_player(session))), ==,
	                (gint)(LF_SEAT_FATIGUE_PER_SECOND * 0.25));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_not_saved(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *saves = NULL;
	LfSeat *seat;
	LfSaveGame *save;
	gfloat feet[3];

	saves = g_build_filename(g_get_user_data_dir(), "seat", NULL);
	g_assert_cmpint(g_mkdir_with_parents(saves, 0700), ==, 0);
	lf_ts_world_setup(&world);
	g_object_set(world.config, "saves-dir", saves, "rest-sit", TRUE, "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	feet[0] = 0.0f;
	feet[1] = 50.0f;
	feet[2] = 0.0f;
	lf_session_teleport_player(session, feet);
	add_triangle(session, 50.45f, 0.0f, 0.5f, 0.4f, LF_COLLISION_TAG_STATIC);
	look(session, 0.0f, -80.0f);
	seat = lf_seat_get_for_session(session);
	g_assert_true(activate(session));
	g_assert_true(lf_seat_is_seated(seat));

	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "seated", LF_SAVE_KIND_MANUAL, "Seated", &error));
	g_assert_no_error(error);
	event = lf_hook_event_new(LF_HOOK_NEW_GAME);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
	g_assert_false(lf_seat_is_seated(seat));
	g_assert_true(lf_save_game_load(save, "seated", &error));
	g_assert_no_error(error);
	g_assert_false(lf_seat_is_seated(seat));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/seat/throne-and-stool", test_throne_and_stool);
	g_test_add_func("/seat/not-saved", test_not_saved);

	return g_test_run();
}
