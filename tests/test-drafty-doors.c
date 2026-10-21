/*
 * test-drafty-doors.c - wind through a dungeon door the player opened
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the option off is silent; a lever that opens a door
 * is silent inside a dungeon; a hand toggle plays the game's wind clip
 * and the gain falls with distance; past the range, or outside a
 * dungeon, it stops; the pitch is the configured value.
 */

#include <librefall.h>

#include <math.h>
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

static void
enter_dungeon(LfSession *session)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint r;
	guint l;

	world = lf_session_get_world(session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(session, arrival.position);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
}

/* @lever gives the door an open action, so trigger is a switch, not a hand */
static LfSceneObject *
make_door(
	LfSession *session,
	gboolean   lever,
	guint32    offset
){
	g_autoptr(LfSceneObject) door = NULL;
	LfSceneObjectDoor record;
	LfSceneObjectAction action;
	LfTransform at;
	gfloat feet[3];

	lf_session_get_player_position(session, feet);
	lf_transform_identity(&at);
	at.m[12] = feet[0];
	at.m[13] = feet[1];
	at.m[14] = feet[2];
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_DOOR, 1,
	                           lf_scene_object_make_load_id("DRAFTY.RDB", 1, offset), &at);
	memset(&record, 0, sizeof(record));
	record.open_angle = 90.0f;
	record.open_duration = 0.2f;
	lf_scene_object_set_door(door, &record);
	if (lever) {
		memset(&action, 0, sizeof(action));
		action.kind = LF_ACTION_KIND_OPEN_DOOR;
		action.sound_index = -1;
		lf_scene_object_set_action(door, &action);
	}
	return (LfSceneObject *)g_steal_pointer(&door);
}

static void
swing(LfSession *session)
{
	lf_action_system_update(lf_session_get_action_system(session), 0.25f);
}

static void
test_lever_silent_hand_sounds(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSceneObject) lever = NULL;
	g_autoptr(LfSceneObject) hand = NULL;
	LfDraftyDoors *drafty;
	LfActionSystem *actions;
	gfloat feet[3];
	gfloat away[3];

	lf_ts_world_setup(&world);
	g_object_set(world.config,
	             "audio-drafty-doors", FALSE,
	             "audio-drafty-volume", 0.2,
	             "audio-drafty-distance", 8.0,
	             "audio-drafty-pitch", 0.85,
	             "debug-fixed-dt", 0.0,
	             NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	enter_dungeon(session);
	drafty = lf_drafty_doors_get_for_session(session);
	actions = lf_session_get_action_system(session);
	g_assert_nonnull(drafty);
	g_assert_nonnull(actions);

	hand = make_door(session, FALSE, 1);
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_false(lf_drafty_doors_is_sounding(drafty));

	g_object_set(world.config, "audio-drafty-doors", TRUE, NULL);
	lever = make_door(session, TRUE, 2);
	g_assert_true(lf_action_system_trigger(actions, lever, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_false(lf_drafty_doors_is_sounding(drafty));

	/* the hand door is already open; close it, then open it by hand */
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_true(lf_drafty_doors_is_sounding(drafty));
	g_assert_cmpstr(lf_drafty_doors_get_clip_name(drafty), ==, "ambient-wind-moan");
	g_assert_cmpfloat_with_epsilon(lf_drafty_doors_get_gain(drafty), 0.2, 0.02);
	g_assert_cmpfloat_with_epsilon(lf_drafty_doors_get_pitch(drafty), 0.85, 0.001);

	lf_session_get_player_position(session, feet);
	away[0] = feet[0] + 30.0f;
	away[1] = feet[1];
	away[2] = feet[2];
	lf_session_teleport_player(session, away);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_false(lf_drafty_doors_is_sounding(drafty));

	g_object_set(world.config, "audio-drafty-distance", 64.0, "audio-drafty-pitch", 1.2, NULL);
	lf_session_teleport_player(session, feet);
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_true(lf_drafty_doors_is_sounding(drafty));
	lf_session_teleport_player(session, away);
	g_assert_cmpuint(lf_session_step(session, 0.25), ==, 1);
	g_assert_true(lf_drafty_doors_is_sounding(drafty));
	g_assert_cmpfloat_with_epsilon(lf_drafty_doors_get_gain(drafty), 0.2 * (1.0 - 30.0 / 64.0), 0.05);
	g_assert_cmpfloat_with_epsilon(lf_drafty_doors_get_pitch(drafty), 1.2, 0.001);

	/* closing the same door stops the wind */
	lf_session_teleport_player(session, feet);
	g_assert_true(lf_action_system_toggle_door(actions, hand, &error));
	g_assert_no_error(error);
	swing(session);
	g_assert_false(lf_drafty_doors_is_sounding(drafty));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_exterior_silent(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSceneObject) door = NULL;
	LfDraftyDoors *drafty;
	LfWorld *world_sim;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "audio-drafty-doors", TRUE, "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	start_game(session, world.config);
	world_sim = lf_session_get_world(session);
	g_assert_true(lf_world_teleport_map_pixel(world_sim, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world_sim), !=, LF_SPACE_DUNGEON);
	door = make_door(session, FALSE, 3);
	g_assert_true(lf_action_system_toggle_door(lf_session_get_action_system(session), door, &error));
	g_assert_no_error(error);
	swing(session);
	drafty = lf_drafty_doors_get_for_session(session);
	g_assert_false(lf_drafty_doors_is_sounding(drafty));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/drafty-doors/lever-silent-hand-sounds", test_lever_silent_hand_sounds);
	g_test_add_func("/drafty-doors/exterior-silent", test_exterior_silent);

	return g_test_run();
}
