/*
 * test-arena2-mcp.c - a headless game on real data, played over MCP (M22, U22.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (make test-arena2): `librefall --headless --no-control
 * --mcp-stdio --new-game` on the player's own ARENA2, every XDG directory
 * and the saves in the test's isolated tree, and mcp-glib's own client
 * on the game's standard input and output, the way an MCP host starts a
 * game itself.  The client plays the opening in Privateer's Hold through
 * the tools generated from the command registry: the status resource,
 * the foes nearby, a walk towards the nearest (approach: the tools/call
 * stays open until the walk ends), an attack answered when the foe is
 * dead (the game fast-forwarded with time-scale), looting the bodies
 * around, the events the fight produced, a save, and quit: the game ends
 * with status 0 and the slot is written.  Skipped without game data.
 */

#include <librefall.h>
#include <mcp.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

/* microseconds any one wait may take */
#define WAIT_US (300 * G_USEC_PER_SEC)

static gchar *arena2 = NULL;

typedef struct {
	McpClient *client;
	GPtrArray *events;     /* JsonNode *: the event objects of the log notifications */
} Play;

typedef struct {
	GAsyncResult *result;
} Wait;

static void
on_done(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	(void)source;
	((Wait *)user_data)->result = g_object_ref(result);
}

static void
wait_for(Wait *wait)
{
	gint64 deadline;

	deadline = g_get_monotonic_time() + WAIT_US;
	while (wait->result == NULL && g_get_monotonic_time() < deadline)
		g_main_context_iteration(NULL, TRUE);
	g_assert_nonnull(wait->result);
}

static void
on_log(
	McpClient   *client,
	const gchar *level,
	const gchar *logger,
	JsonNode    *data,
	gpointer     user_data
){
	(void)client;
	(void)level;
	(void)logger;
	g_ptr_array_add(((Play *)user_data)->events, json_node_copy(data));
}

/* the build's own librefall, beside the test's directory */
static gchar *
program(const gchar *name)
{
	g_autofree gchar *self = g_file_read_link("/proc/self/exe", NULL);
	g_autofree gchar *arena2_dir = g_path_get_dirname(self);
	g_autofree gchar *tests = g_path_get_dirname(arena2_dir);
	g_autofree gchar *out = g_path_get_dirname(tests);

	return g_build_filename(out, name, NULL);
}

/* a tool call's first text block, parsed (NULL when it is not JSON);
 * @is_error tells whether the call failed (NULL: it must not) */
static JsonNode *
tool_full(
	Play        *play,
	const gchar *name,
	JsonObject  *arguments,
	gboolean    *is_error
){
	g_autoptr(GError) error = NULL;
	g_autoptr(McpToolResult) result = NULL;
	g_autoptr(JsonParser) parser = NULL;
	JsonObject *first;
	const gchar *text;
	Wait wait = { NULL };

	mcp_client_call_tool_async(play->client, name, arguments, NULL, on_done, &wait);
	wait_for(&wait);
	result = mcp_client_call_tool_finish(play->client, wait.result, &error);
	g_object_unref(wait.result);
	g_assert_no_error(error);
	first = json_array_get_object_element(mcp_tool_result_get_content(result), 0);
	text = json_object_get_string_member(first, "text");
	g_test_message("%s -> %.200s", name, text);
	if (is_error != NULL)
		*is_error = mcp_tool_result_get_is_error(result);
	else
		g_assert_false(mcp_tool_result_get_is_error(result));
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, text, -1, NULL))
		return NULL;
	return json_node_copy(json_parser_get_root(parser));
}

static JsonNode *
tool(
	Play        *play,
	const gchar *name,
	JsonObject  *arguments
){
	return tool_full(play, name, arguments, NULL);
}

static void
test_play_over_mcp(void)
{
	g_autofree gchar *binary = NULL;
	g_autofree gchar *saves = NULL;
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess) game = NULL;
	g_autoptr(McpStdioTransport) transport = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) status = NULL;
	g_autoptr(JsonNode) nearby = NULL;
	g_autoptr(JsonNode) answer = NULL;
	g_autoptr(JsonObject) params = NULL;
	g_autofree gchar *foe = NULL;
	gboolean failed;
	JsonArray *units;
	Play play;
	Wait wait = { NULL };
	gboolean killed_event;
	gint64 deadline;
	guint seen;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	binary = program("librefall");
	saves = g_build_filename(g_get_user_data_dir(), "saves", NULL);

	/* --- the game, its stdio the MCP channel; its stderr the test's --- */
	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE);
	g_subprocess_launcher_setenv(launcher, LF_INSTALL_ENV, arena2, TRUE);
	g_subprocess_launcher_setenv(launcher, "GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	game = g_subprocess_launcher_spawn(launcher, &error, binary, "--no-c-config", "--no-yaml-config", "--no-mods", "--no-sound",
	                                   "--headless", "--no-control", "--mcp-stdio", "--new-game", "--seed", "1",
	                                   "--saves-dir", saves, "-s", "debug.god-mode=true", NULL);
	g_assert_no_error(error);
	transport = mcp_stdio_transport_new_with_streams(g_subprocess_get_stdout_pipe(game),
	                                                 g_subprocess_get_stdin_pipe(game));
	play.client = mcp_client_new("test-arena2-mcp", "1.0");
	play.events = g_ptr_array_new_with_free_func((GDestroyNotify)json_node_unref);
	g_signal_connect(play.client, "log-message", G_CALLBACK(on_log), &play);
	mcp_client_set_transport(play.client, MCP_TRANSPORT(transport));
	mcp_client_connect_async(play.client, NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_true(mcp_client_connect_finish(play.client, wait.result, &error));
	g_assert_no_error(error);
	g_object_unref(wait.result);

	/* --- the state: a character in Privateer's Hold (the status
	 * resource, the same JSON as the status tool) --- */
	params = json_object_new();
	json_object_set_string_member(params, "name", "status");
	status = tool(&play, "resource", params);
	g_clear_pointer(&params, json_object_unref);
	g_assert_cmpint(json_object_get_int_member(json_object_get_object_member(json_node_get_object(status),
	                                                                         "character"), "level"), >=, 1);
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(json_node_get_object(status),
	                                                                            "place"), "space"), ==, "dungeon");

	/* --- faster than real time from here (time-scale's parameter is "scale") --- */
	params = json_object_new();
	json_object_set_double_member(params, "scale", 8.0);
	answer = tool(&play, "time-scale", params);
	g_clear_pointer(&answer, json_node_unref);
	g_clear_pointer(&params, json_object_unref);

	/* --- the nearest foe on the player's floor --- */
	params = json_object_new();
	json_object_set_double_member(params, "radius", 60.0);
	json_object_set_string_member(params, "filter", "hostile");
	nearby = tool(&play, "nearby", params);
	g_clear_pointer(&params, json_object_unref);
	units = json_object_get_array_member(json_node_get_object(nearby), "units");
	g_assert_cmpuint(json_array_get_length(units), >=, 1);
	{
		JsonObject *feet;
		JsonObject *chosen = NULL;

		feet = json_object_get_object_member(json_node_get_object(status), "position");
		for (i = 0; i < json_array_get_length(units) && chosen == NULL; i++) {
			JsonObject *unit = json_array_get_object_element(units, i);
			JsonObject *at = json_object_get_object_member(unit, "position");

			if (fabs(json_object_get_double_member(at, "y") - json_object_get_double_member(feet, "y")) < 3.0)
				chosen = unit;
		}
		g_assert_nonnull(chosen);
		foe = g_strdup_printf("%" G_GINT64_FORMAT, json_object_get_int_member(chosen, "id"));
		g_test_message("the foe: %s at %.1f m", json_object_get_string_member(chosen, "name"),
		               json_object_get_double_member(chosen, "distance"));
	}

	/* --- walk to it: the call answers on arrival (a walk that gives up
	 * at a closed door is fine: the attack walks on) --- */
	params = json_object_new();
	json_object_set_string_member(params, "what", foe);
	json_object_set_double_member(params, "timeout", 120.0);
	answer = tool_full(&play, "approach", params, &failed);
	g_clear_pointer(&params, json_object_unref);
	g_test_message("approach: %s", failed ? "gave up" : "arrived");
	g_clear_pointer(&answer, json_node_unref);

	/* --- attack it to death: the call answers when it is dead --- */
	params = json_object_new();
	json_object_set_string_member(params, "target", foe);
	json_object_set_double_member(params, "timeout", 600.0);
	answer = tool(&play, "attack", params);
	g_clear_pointer(&params, json_object_unref);
	g_assert_true(json_object_get_boolean_member(json_node_get_object(answer), "killed"));
	g_clear_pointer(&answer, json_node_unref);

	/* the kill came as an event: combat, entity-died, killed by the player;
	 * the log notification is a message of its own and may come after the
	 * attack's answer on a loaded machine, so the loop runs until it is in */
	killed_event = FALSE;
	deadline = g_get_monotonic_time() + WAIT_US;
	seen = 0;
	while (!killed_event) {
		for (i = seen; i < play.events->len; i++) {
			JsonObject *event;
			JsonObject *data;

			event = json_node_get_object((JsonNode *)g_ptr_array_index(play.events, i));
			if (g_strcmp0(json_object_get_string_member(event, "event"), "combat") != 0)
				continue;
			data = json_object_get_object_member(event, "data");
			if (g_strcmp0(json_object_get_string_member_with_default(data, "hook", ""), "entity-died") == 0 &&
			    json_object_get_int_member_with_default(data, "killer-load-id", 0) == 1)
				killed_event = TRUE;
		}
		seen = play.events->len;
		if (killed_event || g_get_monotonic_time() >= deadline)
			break;
		g_main_context_iteration(NULL, FALSE);
		g_usleep(1000);
	}
	g_assert_true(killed_event);

	/* --- loot what lies around --- */
	params = json_object_new();
	json_object_set_double_member(params, "radius", 20.0);
	answer = tool(&play, "loot-all", params);
	g_clear_pointer(&params, json_object_unref);
	g_test_message("looted %" G_GINT64_FORMAT " stacks",
	               json_object_get_int_member(json_node_get_object(answer), "looted"));
	g_clear_pointer(&answer, json_node_unref);

	/* --- save, then quit: the game ends well, the slot is there --- */
	params = json_object_new();
	json_object_set_string_member(params, "slot", "arena2-mcp");
	answer = tool(&play, "save", params);
	g_clear_pointer(&answer, json_node_unref);
	g_clear_pointer(&params, json_object_unref);
	answer = tool(&play, "quit", NULL);
	g_clear_pointer(&answer, json_node_unref);
	g_assert_true(g_subprocess_wait(game, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(g_subprocess_get_if_exited(game));
	g_assert_cmpint(g_subprocess_get_exit_status(game), ==, 0);
	{
		g_autoptr(GDir) dir = g_dir_open(saves, 0, NULL);
		const gchar *name;
		gboolean found = FALSE;

		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL)
			found = found || g_str_has_prefix(name, "arena2-mcp");
		g_assert_true(found);
	}
	g_clear_object(&play.client);
	g_ptr_array_unref(play.events);
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* find the install ($LIBREFALL_ARENA2 first) before the isolation hides the home */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/mcp/play-over-mcp", test_play_over_mcp);
	return g_test_run();
}
