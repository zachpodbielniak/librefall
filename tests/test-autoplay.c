/*
 * test-autoplay.c - the game plays itself (M22, U22.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every built-in behaviour on the synthetic world (lf-test-session.h),
 * stepped headless: hunt kills a rat and stops when nothing is left,
 * grind fights, then wanders, until stopped; rest rests a hurt player
 * and watches a healthy one; follow walks to its leader and waits
 * without one; quest stops without a waypoint; town leaves for town and
 * stops where no shop is; a death stops a run (classic), the time limit
 * ends one, a key press gives the game back, a script behaviour plays
 * through lf.player.play_itself() and ends with its task.  Refusals:
 * unknown names, no game, a dead player.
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
	LfAutoplay *autoplay;
	guint       changes;
} Fx;

static void
on_changed(
	LfAutoplay *autoplay,
	gpointer    user_data
){
	Fx *f = user_data;

	(void)autoplay;
	f->changes++;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	/* @data non-NULL: a mortal player (the death tests) */
	g_object_set(f->world.config, "debug-seed", 5, "saves-dir", saves, "debug-god-mode", data == NULL,
	             "saves-autosave", FALSE, "autoplay-radius", 15.0, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	lf_session_set_fixed_dt(f->session, STEP);
	f->autoplay = lf_autoplay_ensure_for_session(f->session);
	g_assert_true(lf_autoplay_get_for_session(f->session) == f->autoplay);
	g_signal_connect(f->autoplay, "changed", G_CALLBACK(on_changed), f);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (lf_autoplay_is_running(f->autoplay))
		lf_autoplay_stop(f->autoplay, NULL);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint i;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_exit_interior(world, &error));
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(f->session, arrival.position);
		lf_session_set_player_look(f->session, arrival.yaw, 0.0f);
	}
	for (i = 0; i < 120; i++)
		lf_session_step(f->session, STEP);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

/* a rat on the ground near the player */
static LfEnemy *
spawn_rat(
	Fx     *f,
	gfloat  distance
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	guint i;

	collision = lf_world_get_collision(lf_session_get_world(f->session));
	lf_session_get_player_position(f->session, feet);
	for (i = 0; i < 8; i++) {
		g_autoptr(GError) error = NULL;
		gfloat yaw = (gfloat)i * 45.0f * (gfloat)G_PI / 180.0f;
		gfloat probe[3];
		gfloat height;
		LfEnemy *rat;

		probe[0] = feet[0] + distance * sinf(yaw);
		probe[1] = feet[1] + 0.5f;
		probe[2] = feet[2] + distance * cosf(yaw);
		if (!lf_collision_world_probe_ground(collision, probe, 2.0f, &height) || fabsf(height - feet[1]) > 0.6f)
			continue;
		probe[1] = height;
		rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, probe, &error);
		g_assert_no_error(error);
		return rat;
	}
	g_assert_not_reached();
	return NULL;
}

/* steps until autoplay stopped or @seconds passed */
static void
run(
	Fx      *f,
	gdouble  seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP) && lf_autoplay_is_running(f->autoplay); i++)
		lf_session_step(f->session, STEP);
}

/* steps until the activity is @activity (TRUE) or @seconds passed */
static gboolean
run_until_activity(
	Fx          *f,
	const gchar *activity,
	gdouble      seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP); i++) {
		if (g_strcmp0(lf_autoplay_get_activity(f->autoplay), activity) == 0)
			return TRUE;
		lf_session_step(f->session, STEP);
	}
	return g_strcmp0(lf_autoplay_get_activity(f->autoplay), activity) == 0;
}

static void
test_refusals(void)
{
	g_autoptr(LfSession) bare = NULL;
	g_autoptr(GError) error = NULL;
	LfAutoplay *autoplay;
	const gchar * const *names;

	names = lf_autoplay_list_builtin();
	g_assert_cmpstr(names[0], ==, "grind");
	for (; *names != NULL; names++)
		g_assert_nonnull(lf_autoplay_describe_builtin(*names));
	g_assert_null(lf_autoplay_describe_builtin("dance"));

	bare = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	autoplay = lf_autoplay_ensure_for_session(bare);
	g_assert_false(lf_autoplay_start(autoplay, "grind", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpint(lf_autoplay_get_state(autoplay), ==, LF_AUTOPLAY_STATE_IDLE);
}

static void
test_unknown(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_autoplay_start(f->autoplay, "dance", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* a script without a mod host to run it */
	g_assert_false(lf_autoplay_start(f->autoplay, "/nowhere/x.lua", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_clear_error(&error);
	/* ~/ in a script path is the home directory, including this refusal */
	{
		g_autofree gchar *home_script = NULL;

		home_script = g_build_filename(g_get_home_dir(), "lf-tilde-autoplay.lua", NULL);
		g_assert_false(lf_autoplay_start(f->autoplay, "~/lf-tilde-autoplay.lua", NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_assert_nonnull(strstr(error->message, home_script));
		g_assert_null(strstr(error->message, "~/"));
	}
}

static void
test_hunt(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *rat;

	(void)data;
	go_outside(f);
	rat = spawn_rat(f, 3.0f);
	g_assert_true(lf_autoplay_start(f->autoplay, "hunt", NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_behaviour(f->autoplay), ==, "hunt");
	g_assert_true(lf_agent_is_autoplay(lf_agent_get_for_session(f->session)));
	/* how long the hunt takes depends on the dice (misses, a rat backing
	 * off at low health): wait for it to end, within a generous bound */
	{
		guint k;

		for (k = 0; k < 36 && lf_autoplay_is_running(f->autoplay); k++)
			run(f, 10.0);
	}
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpuint(lf_autoplay_get_kills(f->autoplay), >=, 1);
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "done");
	g_assert_cmpint(lf_autoplay_get_state(f->autoplay), ==, LF_AUTOPLAY_STATE_STOPPED);
	g_assert_false(lf_agent_is_autoplay(lf_agent_get_for_session(f->session)));
	g_assert_cmpuint(f->changes, >=, 3);
}

static void
test_grind(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	gfloat start[3];
	gfloat now[3];
	LfEnemy *rat;

	(void)data;
	go_outside(f);
	rat = spawn_rat(f, 3.0f);
	lf_session_get_player_position(f->session, start);
	g_assert_true(lf_autoplay_start(f->autoplay, "grind", NULL, &error));
	g_assert_true(run_until_activity(f, "fighting", 5.0));
	/* the rat dies, then grind wanders on instead of stopping (how long
	 * the kill takes depends on the dice: a generous bound) */
	g_assert_true(run_until_activity(f, "wandering", 360.0));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_true(lf_autoplay_is_running(f->autoplay));
	run(f, 4.0);
	lf_session_get_player_position(f->session, now);
	g_assert_true(lf_autoplay_is_running(f->autoplay));
	lf_autoplay_stop(f->autoplay, NULL);
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "stopped");
	state = lf_autoplay_describe(f->autoplay);
	{
		const gchar *text = NULL;
		guint32 kills = 0;

		g_assert_true(g_variant_lookup(state, "state", "&s", &text));
		g_assert_cmpstr(text, ==, "stopped");
		g_assert_true(g_variant_lookup(state, "kills", "u", &kills));
		g_assert_cmpuint(kills, >=, 1);
	}
	/* stopping twice is harmless */
	lf_autoplay_stop(f->autoplay, "again");
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "stopped");
	(void)now;
	(void)start;
}

static void
test_rest(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEntity *player;

	(void)data;
	go_outside(f);
	player = LF_ENTITY(lf_session_get_player(f->session));

	/* healthy: it watches */
	g_assert_true(lf_autoplay_start(f->autoplay, "rest", NULL, &error));
	g_assert_true(run_until_activity(f, "watching", 3.0));

	/* hurt and safe: it rests */
	lf_entity_set_health(player, MAX(1, lf_entity_get_max_health(player) / 5));
	g_assert_true(run_until_activity(f, "resting", 3.0));
	g_assert_true(lf_rest_is_resting(lf_session_get_rest(f->session)));
	lf_autoplay_stop(f->autoplay, NULL);
	g_assert_false(lf_rest_is_resting(lf_session_get_rest(f->session)));
}

static void
test_follow(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariantDict) options = g_variant_dict_new(NULL);
	g_autoptr(GVariant) built = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *leader;

	(void)data;
	go_outside(f);

	/* no leader: it waits */
	g_assert_true(lf_autoplay_start(f->autoplay, "follow", NULL, &error));
	g_assert_true(run_until_activity(f, "waiting for the leader", 3.0));
	lf_autoplay_stop(f->autoplay, NULL);

	/* a leader by name (a rat will do): it goes to it, and fights its foes */
	leader = spawn_rat(f, 9.0f);
	g_test_message("the leader: %s", lf_entity_get_name(LF_ENTITY(leader)));
	g_variant_dict_insert(options, "leader", "s", lf_entity_get_name(LF_ENTITY(leader)));
	built = g_variant_ref_sink(g_variant_dict_end(options));
	g_assert_true(lf_autoplay_start(f->autoplay, "follow", built, &error));
	g_assert_no_error(error);
	run(f, 2.0);
	g_test_message("follow: %s (%s)", lf_autoplay_get_activity(f->autoplay),
	               lf_autoplay_get_reason(f->autoplay) != NULL ? lf_autoplay_get_reason(f->autoplay) : "");
	g_assert_true(g_strcmp0(lf_autoplay_get_activity(f->autoplay), "following") == 0 ||
	              g_strcmp0(lf_autoplay_get_activity(f->autoplay), "fighting") == 0 ||
	              g_strcmp0(lf_autoplay_get_activity(f->autoplay), "by the leader") == 0);
}

static void
test_quest_and_town(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	/* no quest to follow: done at once */
	g_assert_true(lf_autoplay_start(f->autoplay, "quest", NULL, &error));
	run(f, 3.0);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_true(g_str_has_prefix(lf_autoplay_get_reason(f->autoplay), "done"));

	/* town: outside without a shop, it stops saying so */
	go_outside(f);
	g_assert_true(lf_autoplay_start(f->autoplay, "town", NULL, &error));
	run(f, 30.0);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "done: no shop in this place");
}

static void
test_death(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEntity *player;

	(void)data;
	go_outside(f);
	player = LF_ENTITY(lf_session_get_player(f->session));
	g_assert_true(lf_autoplay_start(f->autoplay, "grind", NULL, &error));
	run(f, 1.0);
	/* classic death: the run stops */
	lf_entity_damage(player, lf_entity_get_health(player) + 100, LF_DAMAGE_SOURCE_ACTION, NULL);
	g_assert_true(lf_session_is_player_dead(f->session));
	run(f, 2.0);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "died");
	g_assert_cmpuint(lf_autoplay_get_deaths(f->autoplay), ==, 1);

	/* a dead player cannot start one */
	g_assert_false(lf_autoplay_start(f->autoplay, "grind", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_limits_and_input(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariantDict) options = g_variant_dict_new(NULL);
	g_autoptr(GVariant) built = NULL;
	g_autoptr(LfHookEvent) key = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	go_outside(f);

	/* a minute's limit */
	g_variant_dict_insert(options, "max-minutes", "i", 1);
	built = g_variant_ref_sink(g_variant_dict_end(options));
	g_assert_true(lf_autoplay_start(f->autoplay, "rest", built, &error));
	run(f, 59.0);
	g_assert_true(lf_autoplay_is_running(f->autoplay));
	run(f, 3.0);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "time limit");

	/* a pressed key gives the game back */
	g_assert_true(lf_autoplay_start(f->autoplay, "grind", NULL, &error));
	run(f, 0.5);
	key = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
	lf_hook_event_set_string(key, "action", "jump");
	lf_hook_event_set_boolean(key, "pressed", TRUE);
	lf_hook_bus_emit(f->world.hooks, key);
	run(f, 0.5);
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "input");

	/* a newer behaviour replaces the older */
	g_assert_true(lf_autoplay_start(f->autoplay, "rest", NULL, &error));
	g_assert_true(lf_autoplay_start(f->autoplay, "grind", NULL, &error));
	g_assert_cmpstr(lf_autoplay_get_behaviour(f->autoplay), ==, "grind");
}

static const gchar script_behaviour[] =
	"local steps = 0\n"
	"lf.player.play_itself(function()\n"
	"  while steps < 30 do\n"
	"    steps = steps + 1\n"
	"    lf.player.turn(3)\n"
	"    lf.wait_frames(1)\n"
	"  end\n"
	"end, 'turn-around')\n";

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) mods = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("this libregnum has no Lua");
		return;
	}
	path = g_build_filename(f->world.root, "turn-around.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_behaviour, -1, &error));
	mods = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(mods, f->session);
	lf_autoplay_set_mod_host(f->autoplay, mods);
	g_assert_true(lf_autoplay_start(f->autoplay, path, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_autoplay_is_running(f->autoplay));
	g_assert_true(lf_agent_is_autoplay(lf_agent_get_for_session(f->session)));
	run(f, 5.0);
	/* the task ended: so did the behaviour; the script is unloaded */
	g_assert_false(lf_autoplay_is_running(f->autoplay));
	g_assert_cmpstr(lf_autoplay_get_reason(f->autoplay), ==, "finished");
	/* it can run again (the old one was unloaded) */
	g_assert_true(lf_autoplay_start(f->autoplay, path, NULL, &error));
	g_assert_no_error(error);
	lf_autoplay_stop(f->autoplay, NULL);
	g_assert_false(lf_agent_is_autoplay(lf_agent_get_for_session(f->session)));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/autoplay/refusals", test_refusals);
	g_test_add("/autoplay/unknown", Fx, NULL, fx_setup, test_unknown, fx_teardown);
	g_test_add("/autoplay/hunt", Fx, NULL, fx_setup, test_hunt, fx_teardown);
	g_test_add("/autoplay/grind", Fx, NULL, fx_setup, test_grind, fx_teardown);
	g_test_add("/autoplay/rest", Fx, NULL, fx_setup, test_rest, fx_teardown);
	g_test_add("/autoplay/follow", Fx, NULL, fx_setup, test_follow, fx_teardown);
	g_test_add("/autoplay/quest-and-town", Fx, NULL, fx_setup, test_quest_and_town, fx_teardown);
	g_test_add("/autoplay/death", Fx, "mortal", fx_setup, test_death, fx_teardown);
	g_test_add("/autoplay/limits-and-input", Fx, NULL, fx_setup, test_limits_and_input, fx_teardown);
	g_test_add("/autoplay/script", Fx, NULL, fx_setup, test_script, fx_teardown);
	return g_test_run();
}
