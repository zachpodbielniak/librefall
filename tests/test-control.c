/*
 * test-control.c - the command layer, the control socket and headless play (M22, U22.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The game's command registry (every command documented, the
 * reference, refusals without a game), then a new game in the synthetic
 * world (lf-test-session.h) driven through the commands: observe
 * (status, vitals, nearby, inventory, messages, quests, map ...), act
 * (walk-to, move, turn, face, attack a rat to death, loot, wait, save
 * and load, options, Lua, stop cancelling a walk), control (pause,
 * time-scale, screenshot and window commands without a window, the
 * window-request handler), the event stream, and the control socket
 * itself with a client in a thread while the test steps the game (a
 * JSON-RPC status, a walk whose reply comes when it arrives, events).
 * Nothing draws: the session runs without a window or GPU.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define STEP (1.0 / 60.0)

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfControl  *control;
	gchar      *runtime;   /* a short XDG_RUNTIME_DIR (socket paths are short) */
	GPtrArray  *events;    /* topics published, in order */
} Fx;

static void
on_event(
	LrgCommandRegistry *registry,
	const gchar        *topic,
	JsonNode           *data,
	guint64             seq,
	gpointer            user_data
){
	Fx *f = user_data;

	(void)registry;
	(void)data;
	(void)seq;
	g_ptr_array_add(f->events, g_strdup(topic));
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	f->runtime = g_dir_make_tmp("lfctl-XXXXXX", &error);
	g_assert_no_error(error);
	g_setenv("XDG_RUNTIME_DIR", f->runtime, TRUE);
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 3, "saves-dir", saves, "debug-god-mode", TRUE,
	             "saves-autosave", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	g_object_set(f->world.config, "saves-dir", saves, NULL);
	f->control = lf_control_new(f->world.config, f->world.hooks);
	lf_control_set_headless(f->control, TRUE);
	lf_control_set_session(f->control, f->session);
	f->events = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(lf_control_get_registry(f->control), "event", G_CALLBACK(on_event), f);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	lf_session_set_fixed_dt(f->session, STEP);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_control_close(f->control);
	lf_control_set_session(f->control, NULL);
	g_clear_object(&f->control);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_ptr_array_unref(f->events);
	g_rmdir(f->runtime);
	g_free(f->runtime);
}

/* runs @line through the registry; the result node (asserts success) */
static JsonNode *
run_ok(
	Fx          *f,
	const gchar *line
){
	g_autoptr(LrgCommandCall) call = NULL;
	g_autoptr(GError) error = NULL;
	JsonNode *result;

	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
	g_assert_true(lrg_command_call_is_done(call));
	result = lrg_command_call_propagate(call, &error);
	if (error != NULL)
		g_test_message("%s: %s", line, error->message);
	g_assert_no_error(error);
	return result;
}

/* runs @line; the error's command code (asserts failure) */
static gint
run_fail(
	Fx          *f,
	const gchar *line
){
	g_autoptr(LrgCommandCall) call = NULL;

	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
	g_assert_true(lrg_command_call_is_done(call));
	g_assert_nonnull(lrg_command_call_get_error(call));
	g_test_message("%s -> %s", line, lrg_command_call_get_error(call)->message);
	return lrg_command_call_get_error(call)->code;
}

/* steps until @call completes or @seconds passed */
static void
step_until_done(
	Fx             *f,
	LrgCommandCall *call,
	gdouble         seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP) && !lrg_command_call_is_done(call); i++)
		lf_session_step(f->session, STEP);
	g_assert_true(lrg_command_call_is_done(call));
}

/* out of the synthetic dungeon (its blocks have no floor) onto the terrain */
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

/* a point on the ground near the player at about @distance metres */
static gboolean
ground_ahead(
	Fx      *f,
	gfloat   distance,
	gfloat  *out
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	guint i;

	collision = lf_world_get_collision(lf_session_get_world(f->session));
	lf_session_get_player_position(f->session, feet);
	for (i = 0; i < 8; i++) {
		gfloat yaw = (gfloat)i * 45.0f * (gfloat)G_PI / 180.0f;
		gfloat probe[3];
		gfloat height;

		probe[0] = feet[0] + distance * sinf(yaw);
		probe[1] = feet[1] + 0.5f;
		probe[2] = feet[2] + distance * cosf(yaw);
		if (!lf_collision_world_probe_ground(collision, probe, 2.0f, &height) || fabsf(height - feet[1]) > 0.6f)
			continue;
		out[0] = probe[0];
		out[1] = height;
		out[2] = probe[2];
		return TRUE;
	}
	return FALSE;
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA);
}

static gboolean
saw_event(
	Fx          *f,
	const gchar *topic
){
	guint i;

	for (i = 0; i < f->events->len; i++)
		if (g_strcmp0(g_ptr_array_index(f->events, i), topic) == 0)
			return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the registry                                                          */

static void
test_registry(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfControl) control = lf_control_new(config, hooks);
	LrgCommandRegistry *registry = lf_control_get_registry(control);
	g_autoptr(GPtrArray) commands = lrg_command_registry_list(registry, FALSE);
	g_autofree gchar *reference = NULL;
	static const gchar *const required[] = {
		"status", "vitals", "position", "nearby", "inventory", "equipment", "spells", "quests", "map",
		"messages", "target", "party", "roster", "time", "walk-to", "approach", "follow-waypoint", "exit",
		"move", "jump", "turn", "look", "face", "stop", "activate", "attack", "fight", "auto-attack", "swing",
		"cast", "equip", "unequip", "use-item", "loot", "loot-all", "talk", "topics", "ask", "quest-accept",
		"shop", "buy", "sell", "repair", "travel", "rest", "wait", "save", "load", "saves", "macro", "lua",
		"run-script", "set", "get", "answer", "respawn", "new-game", "pause", "resume", "time-scale", "screenshot", "quit",
		"info", "window.info", "window.focus", "window.raise", "window.geometry", "window.title",
		"autoplay.start", "autoplay.stop", "autoplay.status", "autoplay.list", "online.connect",
		"online.disconnect", "online.status", "online.say", "online.players", "slash", "party.status",
		"party.invite", "party.accept", "party.leave", "party.loot-rule", "party.roll", "party.assist",
		"realm.status", "realm.import", "realm.loot", "realm.take", "realm.spirit", "mail.list", "mail.send",
		"mail.take", "finder.status", "finder.queue", "finder.accept", "market.status", "market.sell",
		"market.browse", "market.bid", "market.trade", "market.confirm", "release", "resurrect", NULL
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) info = NULL;
	g_autoptr(LrgCommandCall) call = NULL;
	guint i;

	/* --- every command a group and a summary; the required ones there --- */
	for (i = 0; required[i] != NULL; i++)
		g_assert_nonnull(lrg_command_registry_lookup(registry, required[i]));
	for (i = 0; i < commands->len; i++) {
		LrgCommand *command = g_ptr_array_index(commands, i);

		g_assert_nonnull(lrg_command_get_group(command));
		g_assert_cmpuint(strlen(lrg_command_get_summary(command)), >, 8);
		g_assert_nonnull(lrg_command_get_example(command));
	}

	/* --- the reference names every command and topic --- */
	reference = lf_control_generate_reference(control);
	for (i = 0; i < commands->len; i++) {
		g_autofree gchar *heading = g_strdup_printf("** =%s=", lrg_command_get_name(g_ptr_array_index(commands, i)));

		g_assert_nonnull(strstr(reference, heading));
	}
	g_assert_nonnull(strstr(reference, "| =messages= |"));
	g_assert_nonnull(strstr(reference, "| =autoplay= |"));

	/* --- without a game: info answers, the rest refuses --- */
	info = lf_control_call_sync(control, "info", NULL, &error);
	g_assert_no_error(error);
	g_assert_false(json_object_get_boolean_member(json_node_get_object(info), "game"));
	call = lrg_command_registry_invoke_line(registry, "status", "test");
	g_assert_error(lrg_command_call_get_error(call), LRG_COMMAND_ERROR, LRG_COMMAND_ERROR_REFUSED);
	g_clear_object(&call);
	call = lrg_command_registry_invoke_line(registry, "new-game", "test");
	g_assert_error(lrg_command_call_get_error(call), LRG_COMMAND_ERROR, LRG_COMMAND_ERROR_REFUSED);
	g_clear_object(&call);
	call = lrg_command_registry_invoke_line(registry, "walk-to 1 2 3", "test");
	g_assert_error(lrg_command_call_get_error(call), LRG_COMMAND_ERROR, LRG_COMMAND_ERROR_REFUSED);
	g_clear_object(&call);
	call = lrg_command_registry_invoke_line(registry, "walk-to 1 2", "test");
	g_assert_error(lrg_command_call_get_error(call), LRG_COMMAND_ERROR, LRG_COMMAND_ERROR_INVALID_PARAMS);
	g_clear_object(&call);

	/* --- instance names and paths --- */
	{
		g_autofree gchar *name = lf_control_instance_name(config, "box-3");
		g_autofree gchar *pid = lf_control_instance_name(config, NULL);
		g_autofree gchar *path = lf_control_socket_path("box-3");

		g_assert_cmpstr(name, ==, "box-3");
		g_assert_true(g_str_has_prefix(pid, "pid-"));
		g_assert_true(g_str_has_suffix(path, "/librefall/box-3.sock"));
		g_object_set(config, "control-instance", "agent", NULL);
		g_free(name);
		name = lf_control_instance_name(config, "box-3");
		g_assert_cmpstr(name, ==, "agent");
		g_assert_false(lf_control_listen(control, "../evil", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	}
}

/* ------------------------------------------------------------------ */
/* observe                                                               */

static void
test_observe(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) status = NULL;
	g_autoptr(JsonNode) vitals = NULL;
	g_autoptr(JsonNode) inventory = NULL;
	g_autoptr(JsonNode) messages = NULL;
	g_autoptr(JsonNode) more = NULL;
	JsonObject *object;
	guint i;
	static const gchar *const plain[] = { "position", "equipment", "spells", "quests", "map", "target",
	                                      "party", "roster", "time", "nearby 50 hostile", "info", "saves",
	                                      "autoplay status", NULL };

	(void)data;
	status = run_ok(f, "status");
	object = json_node_get_object(status);
	g_assert_true(json_object_has_member(object, "character"));
	g_assert_cmpint(json_object_get_int_member(json_object_get_object_member(object, "character"), "level"),
	                >=, 1);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(object, "place"), "space"),
	                ==, "dungeon");
	g_assert_true(json_object_get_boolean_member(object, "headless"));
	g_assert_false(json_object_get_boolean_member(object, "paused"));
	g_assert_true(json_object_has_member(json_object_get_object_member(object, "nearby"), "units"));

	vitals = run_ok(f, "vitals");
	object = json_node_get_object(vitals);
	g_assert_cmpint(json_object_get_int_member(object, "health"), >, 0);
	g_assert_cmpint(json_object_get_int_member(object, "health"), <=,
	                json_object_get_int_member(object, "max_health"));

	inventory = run_ok(f, "inventory");
	g_assert_true(json_object_has_member(json_node_get_object(inventory), "items"));

	for (i = 0; plain[i] != NULL; i++) {
		g_autoptr(JsonNode) node = NULL;
		gchar *line = g_strdup(plain[i]);

		/* "autoplay status" is the text form of autoplay.status */
		if (g_str_has_prefix(line, "autoplay "))
			line[strlen("autoplay")] = '.';
		node = run_ok(f, line);
		g_assert_true(JSON_NODE_HOLDS_OBJECT(node));
		g_free(line);
	}

	/* --- messages: a cursor, then only what came after --- */
	lf_session_post_message(f->session, "The first line.");
	lf_session_post_message(f->session, "The second line.");
	messages = run_ok(f, "messages");
	object = json_node_get_object(messages);
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(object, "messages")), >=, 2);
	g_assert_true(saw_event(f, "messages"));
	{
		g_autofree gchar *line = g_strdup_printf("messages since=%" G_GINT64_FORMAT,
		                                         json_object_get_int_member(object, "cursor") - 1);

		more = run_ok(f, line);
	}
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(json_node_get_object(more), "messages")),
	                 ==, 1);
	g_assert_cmpstr(json_object_get_string_member(json_array_get_object_element(
		json_object_get_array_member(json_node_get_object(more), "messages"), 0), "text"), ==, "The second line.");

	/* --- what does not exist --- */
	g_assert_cmpint(run_fail(f, "equip 'No Such Thing'"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	g_assert_cmpint(run_fail(f, "attack 123456789"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	g_assert_cmpint(run_fail(f, "talk nobody"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	g_assert_cmpint(run_fail(f, "buy Arrow"), ==, LRG_COMMAND_ERROR_REFUSED);
	g_assert_cmpint(run_fail(f, "nearby 30 everything"), ==, LRG_COMMAND_ERROR_INVALID_PARAMS);
	g_assert_cmpint(run_fail(f, "get no.such-option"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
}

/* ------------------------------------------------------------------ */
/* act                                                                   */

static void
test_walk_and_move(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LrgCommandCall) call = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_autofree gchar *line = NULL;
	gfloat goal[3];
	gfloat feet[3];
	gfloat after[3];
	guint64 ticks;

	(void)data;
	go_outside(f);

	/* --- walk-to completes on arrival --- */
	g_assert_true(ground_ahead(f, 6.0f, goal));
	line = g_strdup_printf("walk-to %f %f %f tolerance=1", (gdouble)goal[0], (gdouble)goal[1], (gdouble)goal[2]);
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
	g_assert_false(lrg_command_call_is_done(call));
	step_until_done(f, call, 30.0);
	result = lrg_command_call_propagate(call, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(result), "status"), ==, "done");
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - goal[0], after[2] - goal[2]), <=, 1.2f);
	g_clear_object(&call);
	g_clear_pointer(&result, json_node_unref);

	/* --- a newer walk replaces the older; stop cancels --- */
	g_free(line);
	line = g_strdup_printf("walk-to %f %f %f", (gdouble)goal[0] + 40.0, (gdouble)goal[1], (gdouble)goal[2]);
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
	lf_session_step(f->session, STEP);
	{
		g_autoptr(LrgCommandCall) newer = lrg_command_registry_invoke_line(lf_control_get_registry(f->control),
		                                                                   line, "test");

		g_assert_true(lrg_command_call_is_done(call));
		g_assert_error(lrg_command_call_get_error(call), LRG_COMMAND_ERROR, LRG_COMMAND_ERROR_CANCELLED);
		g_assert_false(lrg_command_call_is_done(newer));
		result = run_ok(f, "stop");
		lf_session_step(f->session, STEP);
		g_assert_true(lrg_command_call_is_done(newer));
		g_assert_nonnull(lrg_command_call_get_error(newer));
	}
	g_clear_object(&call);

	/* --- move forward for half a second: the player moved --- */
	lf_session_get_player_position(f->session, feet);
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), "move forward 0.5 run=true", "test");
	step_until_done(f, call, 3.0);
	g_assert_null(lrg_command_call_get_error(call));
	lf_session_get_player_position(f->session, after);
	g_assert_cmpfloat(hypotf(after[0] - feet[0], after[2] - feet[2]), >, 0.3f);
	g_clear_object(&call);

	/* --- turn, look, face --- */
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "look 90 0");
	g_assert_cmpfloat(fabs(json_object_get_double_member(json_node_get_object(result), "yaw") - 90.0), <, 0.01);
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "turn -100");
	g_assert_cmpfloat(fabs(json_object_get_double_member(json_node_get_object(result), "yaw") - 350.0), <, 0.01);
	g_clear_pointer(&result, json_node_unref);

	/* --- wait lets simulated time pass --- */
	ticks = lf_session_get_tick_count(f->session);
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), "wait 0.5", "test");
	step_until_done(f, call, 2.0);
	g_assert_cmpuint(lf_session_get_tick_count(f->session) - ticks, >=, 29);
	g_clear_object(&call);

	/* --- jump --- */
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), "jump", "test");
	step_until_done(f, call, 2.0);
	g_assert_null(lrg_command_call_get_error(call));
}

static void
test_attack_and_loot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LrgCommandCall) call = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(JsonNode) nearby = NULL;
	g_autoptr(LfContainer) pile = NULL;
	g_autofree gchar *line = NULL;
	LfEnemy *rat;
	LfItem *coins;
	gfloat ahead[3];
	gfloat feet[3];
	gint gold;

	(void)data;
	go_outside(f);
	g_assert_true(ground_ahead(f, 2.5f, ahead));
	rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, ahead, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rat);

	/* --- nearby lists it as hostile, with its id --- */
	nearby = run_ok(f, "nearby 10 hostile");
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(json_node_get_object(nearby), "units")),
	                 >=, 1);

	/* --- attack by id: completes when it is dead --- */
	line = g_strdup_printf("attack %" G_GINT64_FORMAT, (gint64)lf_entity_get_load_id(LF_ENTITY(rat)));
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
	g_assert_false(lrg_command_call_is_done(call));
	step_until_done(f, call, 120.0);
	result = lrg_command_call_propagate(call, &error);
	g_assert_no_error(error);
	g_assert_true(json_object_get_boolean_member(json_node_get_object(result), "killed"));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_true(saw_event(f, "combat"));
	g_clear_object(&call);
	g_clear_pointer(&result, json_node_unref);

	/* --- loot a pile beside the player --- */
	gold = lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session)));
	lf_session_get_player_position(f->session, feet);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(4242), feet);
	coins = lf_item_new_gold(lf_session_get_item_templates(f->session), 120);
	lf_item_collection_add(lf_container_get_items(pile), coins);
	g_object_unref(coins);
	lf_loot_system_add(lf_session_get_loot(f->session), pile);
	result = run_ok(f, "loot");
	g_assert_cmpint(json_object_get_int_member(json_node_get_object(result), "taken"), >=, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), >=, gold + 120);
	g_clear_pointer(&result, json_node_unref);
	g_assert_cmpint(run_fail(f, "loot"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
}

static void
test_game_commands(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(GError) error = NULL;
	guint64 ticks;

	(void)data;
	/* --- options --- */
	result = run_ok(f, "set world.time-scale 24");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(json_node_get_object(result), "value"), "24"));
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "get world.time-scale");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(json_node_get_object(result), "value"), "24"));
	g_clear_pointer(&result, json_node_unref);
	g_assert_cmpint(run_fail(f, "set world.time-scale lots"), ==, LRG_COMMAND_ERROR_INVALID_PARAMS);

	/* --- pause: no ticks; resume; time-scale runs more ticks per step --- */
	result = run_ok(f, "pause");
	g_assert_true(json_object_get_boolean_member(json_node_get_object(result), "paused"));
	g_clear_pointer(&result, json_node_unref);
	g_assert_true(saw_event(f, "control"));
	ticks = lf_session_get_tick_count(f->session);
	lf_session_step(f->session, STEP);
	g_assert_cmpuint(lf_session_get_tick_count(f->session), ==, ticks);
	result = run_ok(f, "resume");
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "time-scale 4");
	g_assert_cmpfloat(json_object_get_double_member(json_node_get_object(result), "time_scale"), ==, 4.0);
	g_clear_pointer(&result, json_node_unref);
	ticks = lf_session_get_tick_count(f->session);
	lf_session_step(f->session, STEP);
	g_assert_cmpuint(lf_session_get_tick_count(f->session) - ticks, ==, 4);
	g_assert_cmpint(run_fail(f, "time-scale 100"), ==, LRG_COMMAND_ERROR_INVALID_PARAMS);
	result = run_ok(f, "time-scale 1");
	g_clear_pointer(&result, json_node_unref);

	/* --- no window here --- */
	g_assert_cmpint(run_fail(f, "screenshot /tmp/x.png"), ==, LRG_COMMAND_ERROR_UNSUPPORTED);
	g_assert_cmpint(run_fail(f, "window.focus"), ==, LRG_COMMAND_ERROR_UNSUPPORTED);
	/* headless the game's windows still exist (no box is showing) */
	g_assert_cmpint(run_fail(f, "answer 0"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	result = run_ok(f, "window.info");
	g_assert_false(json_object_get_boolean_member(json_node_get_object(result), "window"));
	g_clear_pointer(&result, json_node_unref);

	/* --- save, load --- */
	result = run_ok(f, "save ctl-1 'control test'");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(result), "slot"), ==, "ctl-1");
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "saves");
	g_assert_cmpuint(json_array_get_length(json_object_get_array_member(json_node_get_object(result), "saves")),
	                 ==, 1);
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "load ctl-1");
	g_clear_pointer(&result, json_node_unref);
	g_assert_cmpint(run_fail(f, "load no-such-slot"), ==, LRG_COMMAND_ERROR_NOT_FOUND);

	/* --- Lua with the lf.* API --- */
	if (lua_available()) {
		result = run_ok(f, "lua 'lf.player.health() > 0'");
		g_assert_true(json_node_get_boolean(result));
		g_clear_pointer(&result, json_node_unref);
		result = run_ok(f, "lua 'local a = 20\nreturn a + 22'");
		g_assert_cmpint(json_node_get_int(result), ==, 42);
		g_clear_pointer(&result, json_node_unref);
		g_assert_cmpint(run_fail(f, "lua 'this is not lua'"), ==, LRG_COMMAND_ERROR_FAILED);
	}

	/* --- the text a script gets back --- */
	{
		g_autofree gchar *json = lf_control_run_line(f->control, "vitals", &error);

		g_assert_no_error(error);
		g_assert_true(g_str_has_prefix(json, "{\"health\":"));
		g_assert_null(lf_control_run_line(f->control, "wait 1", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}

	/* --- quit ends the game's loop --- */
	result = run_ok(f, "quit code=7");
	g_assert_true(lf_session_get_quit_requested(f->session, NULL));
}

/* a handler that does the window commands itself (a gowl layout) */
static gboolean
on_window_request(
	LfControl   *control,
	const gchar *action,
	GObject     *call,
	gpointer     user_data
){
	guint *seen = user_data;
	JsonObject *object;

	(void)control;
	(*seen)++;
	if (g_strcmp0(action, "info") == 0)
		return FALSE;
	object = json_object_new();
	json_object_set_string_member(object, "done-by", "layout");
	json_object_set_string_member(object, "action", action);
	lrg_command_call_return_object(LRG_COMMAND_CALL(call), object);
	return TRUE;
}

static void
test_window_handler(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) result = NULL;
	guint seen = 0;

	(void)data;
	g_signal_connect(f->control, "window-request", G_CALLBACK(on_window_request), &seen);
	result = run_ok(f, "window.focus");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(result), "done-by"), ==, "layout");
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "focus");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(result), "action"), ==, "focus");
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "window.geometry 0 1440 2560 1440");
	g_assert_cmpstr(json_object_get_string_member(json_node_get_object(result), "action"), ==, "geometry");
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "window.info");
	g_assert_false(json_object_get_boolean_member(json_node_get_object(result), "window"));
	g_assert_cmpuint(seen, ==, 4);
}

/* ------------------------------------------------------------------ */
/* the socket                                                            */

typedef struct {
	gchar         *path;
	const gchar   *lines[4];
	gchar         *replies[4];
	gchar         *event;
	volatile gint  done;
} Job;

/* the client side: lines one by one, then (optionally) one event */
static gpointer
client_thread(gpointer data)
{
	Job *job = data;
	g_autoptr(LrgControlClient) client = lrg_control_client_new();
	g_autoptr(GError) error = NULL;
	guint i;

	if (!lrg_control_client_connect(client, job->path, &error)) {
		g_atomic_int_set(&job->done, 1);
		return NULL;
	}
	lrg_control_client_set_timeout(client, 20000);
	for (i = 0; i < G_N_ELEMENTS(job->lines) && job->lines[i] != NULL; i++)
		job->replies[i] = lrg_control_client_call_line(client, job->lines[i], NULL);
	{
		g_autoptr(JsonNode) event = lrg_control_client_read_event(client, 2000, NULL);

		if (event != NULL)
			job->event = g_strdup(json_object_get_string_member(json_node_get_object(event), "event"));
	}
	g_atomic_int_set(&job->done, 1);
	return NULL;
}

/* steps the game and serves the socket until the client is done */
static void
serve(
	Fx  *f,
	Job *job
){
	GThread *thread;
	guint i;

	thread = g_thread_new("client", client_thread, job);
	for (i = 0; i < 60 * 60 && !g_atomic_int_get(&job->done); i++) {
		lf_control_poll(f->control);
		lf_session_step(f->session, STEP);
		g_usleep(500);
	}
	g_thread_join(thread);
}

static void
test_socket(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *walk = NULL;
	Job job;
	gfloat goal[3];
	guint i;

	(void)data;
	g_assert_true(lf_control_listen(f->control, "unit-test", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_control_get_instance(f->control), ==, "unit-test");
	g_assert_true(g_file_test(lf_control_get_socket_path(f->control), G_FILE_TEST_EXISTS));
	go_outside(f);
	g_assert_true(ground_ahead(f, 5.0f, goal));

	/* status, a walk that replies when it arrives, a subscription, an event */
	memset(&job, 0, sizeof(job));
	job.path = g_strdup(lf_control_get_socket_path(f->control));
	walk = g_strdup_printf("walk-to %f %f %f", (gdouble)goal[0], (gdouble)goal[1], (gdouble)goal[2]);
	job.lines[0] = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"status\"}";
	job.lines[1] = walk;
	job.lines[2] = "subscribe messages";
	job.lines[3] = "lua 'lf.log(\"x\")'";
	if (!lua_available())
		job.lines[3] = NULL;
	serve(f, &job);
	g_assert_nonnull(job.replies[0]);
	g_assert_nonnull(strstr(job.replies[0], "\"id\":1,\"result\":{\"character\""));
	g_assert_nonnull(job.replies[1]);
	g_assert_true(g_str_has_prefix(job.replies[1], "OK {\"status\":\"done\""));
	g_assert_true(g_str_has_prefix(job.replies[2], "OK {\"subscribed\":true"));
	for (i = 0; i < G_N_ELEMENTS(job.replies); i++)
		g_free(job.replies[i]);
	g_free(job.event);
	g_free(job.path);

	/* an event reaches a subscriber */
	memset(&job, 0, sizeof(job));
	job.path = g_strdup(lf_control_get_socket_path(f->control));
	job.lines[0] = "subscribe messages";
	job.lines[1] = "lua 'lf.player.health()'";
	{
		GThread *thread = g_thread_new("client", client_thread, &job);
		guint n;

		for (n = 0; n < 60 * 30 && !g_atomic_int_get(&job.done); n++) {
			lf_control_poll(f->control);
			if (n == 120)
				lf_session_post_message(f->session, "An event for the socket.");
			lf_session_step(f->session, STEP);
			g_usleep(500);
		}
		g_thread_join(thread);
	}
	g_assert_cmpstr(job.event, ==, "messages");
	for (i = 0; i < G_N_ELEMENTS(job.replies); i++)
		g_free(job.replies[i]);
	g_free(job.event);
	g_free(job.path);

	/* the socket goes with the control layer */
	{
		g_autofree gchar *path = g_strdup(lf_control_get_socket_path(f->control));

		lf_control_close(f->control);
		g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));
	}
}

/* ------------------------------------------------------------------ */
/* the headless loop                                                     */

static void
test_run_headless(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint64 ticks;
	gint64 started;

	(void)data;
	/* real time: 30 frames take about half a second; time-scale 8 runs 8 ticks a frame */
	ticks = lf_session_get_tick_count(f->session);
	started = g_get_monotonic_time();
	g_assert_true(lf_control_run_headless(f->control, 30, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_session_get_tick_count(f->session) - ticks, ==, 30);
	g_assert_cmpint(g_get_monotonic_time() - started, >=, 400000);
	lf_session_set_time_scale(f->session, 8.0);
	ticks = lf_session_get_tick_count(f->session);
	g_assert_true(lf_control_run_headless(f->control, 5, &error));
	g_assert_cmpuint(lf_session_get_tick_count(f->session) - ticks, ==, 40);

	/* paused: frames run, ticks do not */
	lf_session_set_paused(f->session, TRUE);
	ticks = lf_session_get_tick_count(f->session);
	g_assert_true(lf_control_run_headless(f->control, 5, &error));
	g_assert_cmpuint(lf_session_get_tick_count(f->session), ==, ticks);
	lf_session_set_paused(f->session, FALSE);

	/* a quit ends it before the frames are done */
	lf_session_request_quit(f->session, 0);
	g_assert_true(lf_control_run_headless(f->control, 0, &error));
}

/*
 * Forgejo #8: topics and ask with no conversation.  The talk manager
 * exists as soon as the game starts, and get_topics() still returns the
 * standing topics.  Those captions used to be freed with the per-question
 * arrays before the command read them.
 */
static void
test_topics_without_conversation(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(GHashTable) expected = NULL;
	g_autoptr(GEnumClass) questions = NULL;
	JsonArray *list;
	LfTalkManager *talk;
	guint i;
	guint n_expected;

	(void)data;
	talk = lf_session_get_talk(f->session);
	g_assert_nonnull(talk);
	g_assert_null(lf_talk_manager_get_npc(talk));
	expected = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	questions = (GEnumClass *)g_type_class_ref(LF_TYPE_TALK_QUESTION);
	n_expected = 0;
	for (i = 0; i < questions->n_values; i++) {
		g_autoptr(GPtrArray) topics = NULL;
		gint question;
		guint j;

		question = questions->values[i].value;
		if (question == LF_TALK_QUESTION_NONE)
			continue;
		topics = lf_talk_manager_get_topics(talk, (LfTalkQuestion)question);
		for (j = 0; topics != NULL && j < topics->len; j++) {
			const LfTalkTopic *topic = (const LfTalkTopic *)g_ptr_array_index(topics, j);

			if (topic->caption == NULL)
				continue;
			g_hash_table_add(expected, g_strdup(topic->caption));
			n_expected++;
		}
	}
	g_assert_cmpuint(n_expected, >, 0);

	result = run_ok(f, "topics");
	list = json_object_get_array_member(json_node_get_object(result), "topics");
	g_assert_cmpuint(json_array_get_length(list), ==, n_expected);
	for (i = 0; i < json_array_get_length(list); i++) {
		const gchar *caption = json_array_get_string_element(list, i);

		g_assert_true(g_hash_table_contains(expected, caption));
	}
	g_clear_pointer(&result, json_node_unref);

	g_assert_cmpint(run_fail(f, "ask nonsense"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	{
		GList *keys = NULL;
		g_autofree gchar *quoted = NULL;
		g_autofree gchar *line = NULL;
		g_autoptr(LrgCommandCall) call = NULL;

		keys = g_hash_table_get_keys(expected);
		quoted = g_shell_quote((const gchar *)keys->data);
		line = g_strdup_printf("ask %s", quoted);
		g_list_free(keys);
		call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), line, "test");
		g_assert_true(lrg_command_call_is_done(call));
		g_assert_nonnull(lrg_command_call_get_error(call));
		g_assert_cmpint(lrg_command_call_get_error(call)->code, ==, LRG_COMMAND_ERROR_REFUSED);
		g_assert_nonnull(strstr(lrg_command_call_get_error(call)->message, "not talking"));
	}

	/* lf.player.topics() walked the same freed pointers */
	if (lua_available()) {
		result = run_ok(f, "lua 'return lf.player.topics()'");
		g_assert_nonnull(json_node_get_string(result));
		g_assert_cmpuint(strlen(json_node_get_string(result)), >, 0);
		g_clear_pointer(&result, json_node_unref);
	}
}

/*
 * Forgejo #9: help describes set as key=value, and that form used to be
 * refused before the handler ran.  get must not treat key=value as a
 * write.  A classic death refuses respawn; new-game is the headless way
 * on (the death screen's start, in this session).
 */
static void
test_set_equals_and_new_game(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(LrgCommandCall) call = NULL;
	JsonObject *object;

	(void)data;

	result = run_ok(f, "set world.time-scale=24");
	object = json_node_get_object(result);
	g_assert_cmpstr(json_object_get_string_member(object, "key"), ==, "world.time-scale");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(object, "value"), "24"));
	g_clear_pointer(&result, json_node_unref);
	result = run_ok(f, "get world.time-scale");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(json_node_get_object(result), "value"), "24"));
	g_clear_pointer(&result, json_node_unref);

	/* the two-argument form still writes */
	result = run_ok(f, "set world.time-scale 12");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(json_node_get_object(result), "value"), "12"));
	g_clear_pointer(&result, json_node_unref);

	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control),
	                                        "set world.time-scale", "test");
	g_assert_true(lrg_command_call_is_done(call));
	g_assert_nonnull(lrg_command_call_get_error(call));
	g_assert_cmpint(lrg_command_call_get_error(call)->code, ==, LRG_COMMAND_ERROR_INVALID_PARAMS);
	g_assert_nonnull(strstr(lrg_command_call_get_error(call)->message, "missing required parameter value"));
	g_clear_object(&call);

	/* get does not split, and the earlier write is still there */
	g_assert_cmpint(run_fail(f, "get world.time-scale=24"), ==, LRG_COMMAND_ERROR_NOT_FOUND);
	result = run_ok(f, "get world.time-scale");
	g_assert_true(g_str_has_prefix(json_object_get_string_member(json_node_get_object(result), "value"), "12"));
	g_clear_pointer(&result, json_node_unref);

	lf_entity_die(LF_ENTITY(lf_session_get_player(f->session)), NULL);
	g_assert_true(lf_session_is_player_dead(f->session));
	call = lrg_command_registry_invoke_line(lf_control_get_registry(f->control), "respawn", "test");
	g_assert_true(lrg_command_call_is_done(call));
	g_assert_nonnull(lrg_command_call_get_error(call));
	g_assert_cmpint(lrg_command_call_get_error(call)->code, ==, LRG_COMMAND_ERROR_REFUSED);
	g_assert_nonnull(strstr(lrg_command_call_get_error(call)->message, "death.mode is classic"));
	g_clear_object(&call);

	result = run_ok(f, "new-game");
	object = json_node_get_object(result);
	g_assert_true(json_object_get_boolean_member(object, "alive"));
	g_assert_cmpuint(strlen(json_object_get_string_member(object, "character")), >, 0);
	g_assert_cmpstr(json_object_get_string_member(object, "space"), ==, "dungeon");
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(lf_session_get_player(f->session))), >, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/control/registry", test_registry);
	g_test_add("/control/observe", Fx, NULL, fx_setup, test_observe, fx_teardown);
	g_test_add("/control/walk-and-move", Fx, NULL, fx_setup, test_walk_and_move, fx_teardown);
	g_test_add("/control/attack-and-loot", Fx, NULL, fx_setup, test_attack_and_loot, fx_teardown);
	g_test_add("/control/game", Fx, NULL, fx_setup, test_game_commands, fx_teardown);
	g_test_add("/control/window-handler", Fx, NULL, fx_setup, test_window_handler, fx_teardown);
	g_test_add("/control/socket", Fx, NULL, fx_setup, test_socket, fx_teardown);
	g_test_add("/control/run-headless", Fx, NULL, fx_setup, test_run_headless, fx_teardown);
	g_test_add("/control/topics-without-conversation", Fx, NULL, fx_setup,
	           test_topics_without_conversation, fx_teardown);
	g_test_add("/control/set-equals-and-new-game", Fx, NULL, fx_setup,
	           test_set_equals_and_new_game, fx_teardown);
	return g_test_run();
}
