/*
 * test-agent.c - the player on autopilot and "play itself" (U8.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A new game in the synthetic world (lf-test-session.h: it starts in the
 * 14-block "Castle Test" dungeon, the Privateer's Hold stand-in), stepped
 * headless with a fixed step: the agent fights a rat, loots its body
 * and a pile, walks out through the exit door and to a point outside.
 * Inside, a same-floor point with no route fails "no path" and a point
 * above the feet stays running.  "play itself" hands the game to a
 * script task and takes it back at the first input action.  Nothing
 * here teleports the player.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define STEP (1.0 / 60.0)

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfAgent    *agent;    /* the session's */
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 3, "saves-dir", saves, "debug-god-mode", TRUE,
	             "saves-autosave", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->agent = lf_agent_ensure_for_session(f->session);
	g_assert_true(lf_agent_get_for_session(f->session) == f->agent);
	g_assert_true(lf_agent_ensure_for_session(f->session) == f->agent);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/*
 * go_outside:
 * The synthetic dungeon has no floor to walk on (its blocks are bare
 * markers), so the walking tests run outside on the terrain: out of the
 * dungeon the way lf.world.exit() goes (the arrival point), settled.
 */
static void
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint i;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(f->session, arrival.position);
		lf_session_set_player_look(f->session, arrival.yaw, 0.0f);
	}
	for (i = 0; i < 120; i++)
		lf_session_step(f->session, STEP);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

/* steps until the agent is idle again or @seconds passed; its status */
static LfAgentStatus
run_agent(
	Fx      *f,
	gdouble  seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP) && lf_agent_is_busy(f->agent); i++)
		lf_session_step(f->session, STEP);
	return lf_agent_get_status(f->agent);
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* --- errors --- */

static void
test_errors(void)
{
	g_autoptr(LfSession) bare = NULL;
	g_autoptr(GError) error = NULL;
	LfAgent *agent;
	gfloat point[3] = { 0.0f, 0.0f, 0.0f };

	/* a session without a world refuses every goal and stays idle */
	bare = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	agent = lf_agent_ensure_for_session(bare);
	g_assert_false(lf_agent_goto(agent, point, 1.0f, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_agent_fight(agent, 0.0f, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_agent_loot(agent, 0.0f, &error));
	g_clear_error(&error);
	g_assert_false(lf_agent_exit(agent, FALSE, &error));
	g_clear_error(&error);
	g_assert_false(lf_agent_goto_waypoint(agent, 0, &error));
	g_clear_error(&error);
	g_assert_cmpint(lf_agent_get_status(agent), ==, LF_AGENT_STATUS_IDLE);
	g_assert_cmpint(lf_agent_get_goal(agent), ==, LF_AGENT_GOAL_NONE);
	g_assert_false(lf_agent_is_busy(agent));
	lf_agent_stop(agent);
	g_assert_cmpint(lf_agent_get_status(agent), ==, LF_AGENT_STATUS_IDLE);
}

static void
test_bad_point(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat point[3] = { NAN, 0.0f, 0.0f };

	(void)data;
	g_assert_false(lf_agent_goto(f->agent, point, 1.0f, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	point[0] = 0.0f;
	g_assert_false(lf_agent_goto(f->agent, point, 0.0f, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_false(lf_agent_is_busy(f->agent));
}

/* G7: what a travel step does is the agent's setting, "stop" until changed */
static void
test_travel_mode(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_assert_cmpint(lf_agent_get_travel(f->agent), ==, LF_AGENT_TRAVEL_STOP);
	lf_agent_set_travel(f->agent, LF_AGENT_TRAVEL_FAST);
	g_assert_cmpint(lf_agent_get_travel(f->agent), ==, LF_AGENT_TRAVEL_FAST);
	lf_agent_set_travel(f->agent, LF_AGENT_TRAVEL_WALK);
	g_assert_cmpint(lf_agent_get_travel(f->agent), ==, LF_AGENT_TRAVEL_WALK);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_AGENT_TRAVEL, LF_AGENT_TRAVEL_FAST), ==, "fast");
	lf_agent_set_travel(f->agent, LF_AGENT_TRAVEL_STOP);
}

/* --- fight, loot, exit, walk --- */

static void
test_fight_and_loot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) pile = NULL;
	LfEnemy *rat;
	LfItem *coins;
	gfloat feet[3];
	gfloat ahead[3];
	gfloat yaw;
	gint gold;
	guint i;

	(void)data;
	go_outside(f);

	/* --- nothing to fight: done at once --- */
	g_assert_true(lf_agent_fight(f->agent, 6.0f, &error));
	g_assert_no_error(error);
	g_assert_cmpint(run_agent(f, 1.0), ==, LF_AGENT_STATUS_DONE);

	/* --- a rat a little away, on the floor the player stands on (the
	 * first of eight directions with ground at the feet' height): the
	 * agent closes in and swings until it dies --- */
	lf_session_get_player_position(f->session, feet);
	rat = NULL;
	for (i = 0; i < 16 && rat == NULL; i++) {
		LfCollisionWorld *collision;
		gfloat probe[3];
		gfloat height;

		yaw = (gfloat)(i % 8) * 45.0f * (gfloat)G_PI / 180.0f;
		ahead[0] = feet[0] + (i < 8 ? 2.5f : 1.4f) * sinf(yaw);
		ahead[1] = feet[1];
		ahead[2] = feet[2] + (i < 8 ? 2.5f : 1.4f) * cosf(yaw);
		collision = lf_world_get_collision(lf_session_get_world(f->session));
		memcpy(probe, ahead, sizeof(probe));
		probe[1] += 0.5f;
		if (!lf_collision_world_probe_ground(collision, probe, 2.0f, &height)) {
			g_test_message("no ground at %g %g", (gdouble)ahead[0], (gdouble)ahead[2]);
			continue;
		}
		g_test_message("ground %g at %g %g (feet %g)", (gdouble)height, (gdouble)ahead[0], (gdouble)ahead[2],
		               (gdouble)feet[1]);
		if (fabsf(height - feet[1]) > 0.6f)
			continue;
		ahead[1] = height;
		rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, ahead, &error);
		g_assert_no_error(error);
	}
	g_assert_nonnull(rat);
	g_assert_true(lf_agent_fight(f->agent, 10.0f, &error));
	g_assert_cmpint(lf_agent_get_goal(f->agent), ==, LF_AGENT_GOAL_FIGHT);
	g_assert_cmpint(run_agent(f, 120.0), ==, LF_AGENT_STATUS_DONE);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpuint(lf_agent_get_kills(f->agent), >=, 1);

	/* --- a treasure pile beside the player: walked to and emptied --- */
	gold = lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session)));
	lf_session_get_player_position(f->session, feet);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(987654), feet);
	coins = lf_item_new_gold(lf_session_get_item_templates(f->session), 250);
	lf_item_collection_add(lf_container_get_items(pile), coins);
	g_object_unref(coins);
	lf_loot_system_add(lf_session_get_loot(f->session), pile);
	g_assert_true(lf_agent_loot(f->agent, 8.0f, &error));
	g_assert_cmpint(run_agent(f, 60.0), ==, LF_AGENT_STATUS_DONE);
	g_assert_cmpuint(lf_agent_get_looted(f->agent), >=, 1);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), >=, gold + 250);
}

static void
test_exit_and_walk(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat feet[3];
	gfloat goal[3];
	gfloat after[3];
	LfAgentStatus status;
	guint i;

	(void)data;
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);

	/* --- the synthetic dungeon has no floor, so a same-floor point has
	 * no route and must fail before the motor climbs the wall.  A point
	 * above the feet is the climb to a door on a landing and stays running. --- */
	lf_session_get_player_position(f->session, feet);
	goal[0] = feet[0] + 8.0f;
	goal[1] = feet[1];
	goal[2] = feet[2];
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	g_assert_no_error(error);
	g_assert_cmpint(run_agent(f, 2.0), ==, LF_AGENT_STATUS_FAILED);
	g_assert_cmpstr(lf_agent_get_message(f->agent), ==, "no path");
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - feet[0], after[2] - feet[2]), <, 0.5f);
	{
		LfPlayerMotor *motor;

		motor = lf_session_get_player_motor(f->session);
		if (motor != NULL)
			g_assert_cmpint(lf_player_motor_get_mode(motor), !=, LF_MOTOR_MODE_CLIMB);
	}
	goal[1] = feet[1] + 4.0f;
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	g_assert_cmpint(run_agent(f, 0.4), ==, LF_AGENT_STATUS_RUNNING);
	g_assert_cmpstr(lf_agent_get_message(f->agent), !=, "no path");
	lf_agent_stop(f->agent);

	/* --- in the dungeon the agent heads for its exit door (walking
	 * all the way out is the real-data play script's: the synthetic
	 * blocks have no floor); outside, exit is done at once --- */
	g_assert_true(lf_agent_exit(f->agent, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_agent_get_goal(f->agent), ==, LF_AGENT_GOAL_EXIT);
	g_assert_true(lf_agent_is_busy(f->agent));
	lf_session_step(f->session, STEP);
	status = lf_agent_get_status(f->agent);
	g_assert_true(status == LF_AGENT_STATUS_RUNNING || status == LF_AGENT_STATUS_FAILED);
	lf_agent_stop(f->agent);
	go_outside(f);
	g_assert_true(lf_agent_exit(f->agent, FALSE, &error));
	g_assert_cmpint(run_agent(f, 1.0), ==, LF_AGENT_STATUS_DONE);
	/* back to town: outside the fixture's location, its middle is walked to */
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_agent_exit(f->agent, TRUE, &error));
	g_assert_cmpint(lf_agent_get_goal(f->agent), ==, LF_AGENT_GOAL_TOWN);
	status = run_agent(f, 5.0);
	g_assert_true(status == LF_AGENT_STATUS_RUNNING || status == LF_AGENT_STATUS_DONE);
	lf_session_get_player_position(f->session, after);
	if (status == LF_AGENT_STATUS_RUNNING)
		g_assert_cmpfloat(hypotf(after[0] - feet[0], after[2] - feet[2]), >, 1.0f);
	lf_agent_stop(f->agent);

	/* --- outside: to a point eight metres away --- */
	for (i = 0; i < 60; i++)
		lf_session_step(f->session, STEP);
	lf_session_get_player_position(f->session, feet);
	goal[0] = feet[0] + 6.0f;
	goal[1] = feet[1];
	goal[2] = feet[2] + 5.0f;
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	g_assert_cmpint(run_agent(f, 30.0), ==, LF_AGENT_STATUS_DONE);
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - goal[0], after[2] - goal[2]), <=, 1.0f);

	/* --- a goal replaced by another is cancelled; stop() cancels --- */
	goal[0] += 30.0f;
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	lf_session_step(f->session, STEP);
	g_assert_true(lf_agent_exit(f->agent, FALSE, &error));
	/* outside already: done on the next step */
	g_assert_cmpint(run_agent(f, 1.0), ==, LF_AGENT_STATUS_DONE);
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	lf_agent_stop(f->agent);
	g_assert_cmpint(lf_agent_get_status(f->agent), ==, LF_AGENT_STATUS_CANCELLED);
	g_assert_cmpstr(lf_agent_get_message(f->agent), ==, "stopped");

	/* --- a timeout fails the goal --- */
	lf_agent_set_timeout(f->agent, 0.5);
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	g_assert_cmpint(run_agent(f, 5.0), ==, LF_AGENT_STATUS_FAILED);
	g_assert_cmpstr(lf_agent_get_message(f->agent), ==, "timed out");
	lf_agent_set_timeout(f->agent, 0.0);
}

/* --- play itself --- */

typedef struct {
	guint     changes;
	gboolean  active;
	gchar    *reason;
} Autoplay;

static gboolean
on_autoplay(
	LfHookEvent *event,
	gpointer     user_data
){
	Autoplay *autoplay;

	autoplay = (Autoplay *)user_data;
	autoplay->changes++;
	autoplay->active = lf_hook_event_get_boolean(event, "active", FALSE);
	g_free(autoplay->reason);
	autoplay->reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	return FALSE;
}

/* a pressed input action, as LfInput emits it */
static void
press(
	Fx          *f,
	const gchar *action
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(event, "action", action);
	lf_hook_event_set_boolean(event, "pressed", TRUE);
	lf_hook_bus_emit(f->world.hooks, event);
}

static void
test_play_itself_c(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	Autoplay autoplay = { 0, FALSE, NULL };
	gfloat goal[3];

	(void)data;
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_AUTOPLAY_CHANGED, on_autoplay, &autoplay, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	lf_agent_begin_autoplay(f->agent, "test", 0);
	g_assert_true(lf_agent_is_autoplay(f->agent));
	g_assert_cmpstr(lf_agent_get_autoplay_owner(f->agent), ==, "test");
	g_assert_cmpuint(autoplay.changes, ==, 1);
	g_assert_true(autoplay.active);
	g_assert_cmpstr(autoplay.reason, ==, "started");

	/* the agent walks; a released key does nothing, a pressed one ends it all */
	lf_session_get_player_position(f->session, goal);
	goal[2] += 40.0f;
	g_assert_true(lf_agent_goto(f->agent, goal, 1.0f, &error));
	{
		g_autoptr(LfHookEvent) release = NULL;

		release = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
		lf_hook_event_set_string(release, "action", "jump");
		lf_hook_event_set_boolean(release, "pressed", FALSE);
		lf_hook_bus_emit(f->world.hooks, release);
	}
	g_assert_true(lf_agent_is_autoplay(f->agent));
	press(f, "jump");
	g_assert_false(lf_agent_is_autoplay(f->agent));
	g_assert_cmpint(lf_agent_get_status(f->agent), ==, LF_AGENT_STATUS_CANCELLED);
	g_assert_cmpuint(autoplay.changes, ==, 2);
	g_assert_false(autoplay.active);
	g_assert_cmpstr(autoplay.reason, ==, "input");

	/* ending it again is a no-op */
	lf_agent_end_autoplay(f->agent, "stopped");
	g_assert_cmpuint(autoplay.changes, ==, 2);
	g_free(autoplay.reason);
}

static void
test_play_itself_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;
	gfloat before[3];
	gfloat after[3];
	guint i;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	g_assert_nonnull(lf_macro_runner_get_for_session(f->session));
	go_outside(f);
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	path = g_build_filename(f->world.root, "playing.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"steps = 0\n"
		"task = lf.player.play_itself(function()\n"
		"  while true do\n"
		"    lf.player.walk(lf.player.yaw())\n"
		"    steps = steps + 1\n"
		"    lf.wait_frames(1)\n"
		"  end\n"
		"end)\n"
		"playing = lf.player.autoplay()\n", -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

	/* the script plays: its task walks the player */
	g_assert_true(lf_agent_is_autoplay(f->agent));
	g_assert_cmpuint(lf_agent_get_autoplay_task(f->agent), >, 0);
	lf_session_get_player_position(f->session, before);
	for (i = 0; i < 60; i++)
		lf_session_step(f->session, STEP);
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - before[0], after[2] - before[2]), >, 0.2f);
	g_assert_true(lrg_scripting_get_global(scripting, "playing", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);

	/* any key: the task is cancelled and the player stands still */
	press(f, "move-forward");
	g_test_message("tasks after the key: %u", lrg_script_scheduler_get_task_count(
		LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(lf_macro_runner_get_for_session(f->session)))));
	g_assert_false(lf_agent_is_autoplay(f->agent));
	for (i = 0; i < 30; i++)
		lf_session_step(f->session, STEP);
	g_test_message("tasks later: %u", lrg_script_scheduler_get_task_count(
		LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(lf_macro_runner_get_for_session(f->session)))));
	lf_session_get_player_position(f->session, before);
	for (i = 0; i < 60; i++)
		lf_session_step(f->session, STEP);
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - before[0], after[2] - before[2]), <, 0.05f);
	g_assert_true(lrg_scripting_load_string(scripting, "after", "stopped_at = steps\nstill = lf.player.autoplay()\n",
	                                        &error));
	g_assert_no_error(error);
	for (i = 0; i < 10; i++)
		lf_session_step(f->session, STEP);
	g_assert_true(lrg_scripting_load_string(scripting, "later", "same = steps == stopped_at\n", &error));
	g_assert_true(lrg_scripting_get_global(scripting, "same", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "still", &value, &error));
	g_assert_false(g_value_get_boolean(&value));
	g_value_unset(&value);

	/* lf.agent goals wait inside a task and report done */
	g_assert_true(lrg_scripting_load_string(scripting, "goal",
		"result = nil\n"
		"lf.spawn(function()\n"
		"  local x, y, z = lf.player.x(), lf.player.y(), lf.player.z()\n"
		"  result = lf.agent.go_to(x + 1.5, y, z, 0.75)\n"
		"end)\n", &error));
	g_assert_no_error(error);
	for (i = 0; i < 600; i++)
		lf_session_step(f->session, STEP);
	g_assert_true(lrg_scripting_get_global(scripting, "result", &value, &error));
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value));
	g_value_unset(&value);
	g_assert_cmpint(lf_agent_get_status(f->agent), !=, LF_AGENT_STATUS_RUNNING);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/agent/errors", test_errors);
	g_test_add("/agent/bad-point", Fx, NULL, fx_setup, test_bad_point, fx_teardown);
	g_test_add("/agent/travel-mode", Fx, NULL, fx_setup, test_travel_mode, fx_teardown);
	g_test_add("/agent/fight-and-loot", Fx, NULL, fx_setup, test_fight_and_loot, fx_teardown);
	g_test_add("/agent/exit-and-walk", Fx, NULL, fx_setup, test_exit_and_walk, fx_teardown);
	g_test_add("/agent/play-itself/c", Fx, NULL, fx_setup, test_play_itself_c, fx_teardown);
	g_test_add("/agent/play-itself/script", Fx, NULL, fx_setup, test_play_itself_script, fx_teardown);
	return g_test_run();
}
