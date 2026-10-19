/*
 * librefallctl.c - drive a running librefall game from the shell
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  A client of the control socket every headless game
 * (and every windowed game with control.enabled) opens under
 * $XDG_RUNTIME_DIR/librefall/<instance>.sock: list the instances, pick
 * one (-i, or the only one running), send a command (the text dialect:
 * "walk-to 12 0 4.5", "attack nearest"; two words of a group join:
 * "autoplay start grind" is autoplay.start), print the result as text
 * or JSON, follow the event stream (subscribe), run a script, or send
 * the same command to every instance (--all, for multiboxing).  See
 * docs/control/librefallctl.org.
 */

#include <librefall.h>

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* exit statuses */
#define EXIT_OK        (0)
#define EXIT_FAILED    (1)  /* the command failed (the game said why) */
#define EXIT_USAGE     (2)
#define EXIT_NO_GAME   (3)  /* no instance answered */

static gchar   *opt_instance = NULL;
static gchar   *opt_socket = NULL;
static gchar   *opt_token = NULL;
static gboolean opt_json = FALSE;
static gboolean opt_pretty = FALSE;
static gboolean opt_all = FALSE;
static gdouble  opt_timeout = 600.0;
static gchar   *opt_completion = NULL;
static gboolean opt_version = FALSE;
static gboolean opt_license = FALSE;
static gboolean opt_quiet = FALSE;

static GOptionEntry entries[] = {
	{ "instance", 'i', 0, G_OPTION_ARG_STRING, &opt_instance,
	  "The game to talk to (its --profile or control.instance; default: $LIBREFALL_INSTANCE, else the only "
	  "one running)", "NAME" },
	{ "socket", 0, 0, G_OPTION_ARG_FILENAME, &opt_socket,
	  "A control socket's path instead of an instance", "PATH" },
	{ "token", 't', 0, G_OPTION_ARG_STRING, &opt_token,
	  "The game's control.token (default: $LIBREFALL_CONTROL_TOKEN)", "TOKEN" },
	{ "json", 'j', 0, G_OPTION_ARG_NONE, &opt_json,
	  "Print results as JSON (one line; -p to indent)", NULL },
	{ "pretty", 'p', 0, G_OPTION_ARG_NONE, &opt_pretty,
	  "Indent JSON output", NULL },
	{ "all", 'a', 0, G_OPTION_ARG_NONE, &opt_all,
	  "Send the command to every running instance (multibox)", NULL },
	{ "timeout", 'T', 0, G_OPTION_ARG_DOUBLE, &opt_timeout,
	  "Seconds to wait for a reply (commands such as walk-to reply when they end; 0: forever)", "S" },
	{ "quiet", 'q', 0, G_OPTION_ARG_NONE, &opt_quiet,
	  "Print nothing on success", NULL },
	{ "completion", 0, 0, G_OPTION_ARG_STRING, &opt_completion,
	  "Print a shell completion script (bash) and exit", "SHELL" },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print the version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print the license and exit", NULL },
	{ NULL }
};

static const gchar license_text[] =
	"librefallctl - drive a running librefall game\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n"
	"\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n"
	"\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

static const gchar help_description[] =
	"Options may come before or after the command; \"--\" ends them (the\n"
	"words after it are the command's).  A negative number is a word.\n"
	"\n"
	"Commands are the game's (librefallctl help lists them; help COMMAND\n"
	"tells one), plus:\n"
	"  list                 the running instances\n"
	"  help [COMMAND]       the game's commands\n"
	"  subscribe [TOPIC..]  print events until interrupted (messages, combat,\n"
	"                       death, level-up, quest, location, chat, autoplay)\n"
	"  run FILE             run a script (.lua, .py, .js, .c) in the game\n"
	"  call METHOD [JSON]   a JSON-RPC call with a params object\n"
	"Two words of a group join: \"autoplay start grind\" is autoplay.start,\n"
	"\"window focus\" is window.focus, \"online status\" is online.status.\n"
	"\n"
	"Exit status: 0 ok, 1 the command failed, 2 usage, 3 no game answered.\n"
	"\n"
	"Examples:\n"
	"  librefall --headless --profile agent-1 --new-game &\n"
	"  librefallctl list\n"
	"  librefallctl status\n"
	"  librefallctl -i agent-1 nearby 20 hostile\n"
	"  librefallctl walk-to 12.0 0 4.5\n"
	"  librefallctl attack nearest\n"
	"  librefallctl -j inventory | yq -p json '.items[].name'\n"
	"  librefallctl subscribe messages combat\n"
	"  librefallctl run ~/autoplay/hunt-rats.lua\n"
	"  librefallctl autoplay start grind radius=30\n"
	"  librefallctl lua 'return lf.player.health()'\n"
	"  librefallctl save agent-1 && librefallctl quit\n"
	"  librefallctl -a pause\n"
	"  librefallctl -i box-3 focus\n"
	"  librefallctl call walk-to '{\"x\":12,\"y\":0,\"z\":4.5}'\n"
	"  source <(librefallctl --completion bash)\n";

static const gchar bash_completion[] =
	"# bash completion for librefallctl (source <(librefallctl --completion bash))\n"
	"_librefallctl() {\n"
	"\tlocal cur prev words cword\n"
	"\t_init_completion 2>/dev/null || { cur=\"${COMP_WORDS[COMP_CWORD]}\"; prev=\"${COMP_WORDS[COMP_CWORD-1]}\"; }\n"
	"\tcase \"${prev}\" in\n"
	"\t\t-i|--instance)\n"
	"\t\t\tCOMPREPLY=( $(compgen -W \"$(librefallctl list -q --names 2>/dev/null)\" -- \"${cur}\") ); return ;;\n"
	"\tesac\n"
	"\tif [[ \"${cur}\" == -* ]]; then\n"
	"\t\tCOMPREPLY=( $(compgen -W \"-i --instance --socket -t --token -j --json -p --pretty -a --all "
	"-T --timeout -q --quiet --completion -V --version --license -h --help\" -- \"${cur}\") ); return\n"
	"\tfi\n"
	"\tCOMPREPLY=( $(compgen -W \"list help subscribe run call $(librefallctl help --names 2>/dev/null)\" -- \"${cur}\") )\n"
	"}\n"
	"complete -F _librefallctl librefallctl\n";

/* ------------------------------------------------------------------ */
/* output                                                                */

static gchar *
json_text(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = json_generator_new();

	json_generator_set_pretty(generator, opt_pretty);
	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/* a value on one line for the human form */
static gchar *
scalar_text(JsonNode *node)
{
	GType type;

	if (JSON_NODE_HOLDS_NULL(node))
		return g_strdup("-");
	type = json_node_get_value_type(node);
	if (type == G_TYPE_STRING)
		return g_strdup(json_node_get_string(node));
	if (type == G_TYPE_BOOLEAN)
		return g_strdup(json_node_get_boolean(node) ? "yes" : "no");
	if (type == G_TYPE_INT64)
		return g_strdup_printf("%" G_GINT64_FORMAT, json_node_get_int(node));
	if (type == G_TYPE_DOUBLE) {
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

		return g_strdup(g_ascii_formatd(buffer, sizeof(buffer), "%.2f", json_node_get_double(node)));
	}
	return json_text(node);
}

/* an object of scalars on one line: "name: Rat  health: 3  distance: 4.20" */
static gboolean
is_flat(JsonObject *object)
{
	g_autoptr(GList) members = json_object_get_members(object);
	GList *l;

	for (l = members; l != NULL; l = l->next) {
		JsonNode *node = json_object_get_member(object, l->data);

		if (JSON_NODE_HOLDS_OBJECT(node)) {
			/* a position {x, y, z} still counts as flat */
			JsonObject *inner = json_node_get_object(node);

			if (json_object_get_size(inner) > 3 || !json_object_has_member(inner, "x"))
				return FALSE;
		} else if (JSON_NODE_HOLDS_ARRAY(node)) {
			return FALSE;
		}
	}
	return TRUE;
}

static void print_human(JsonNode *node, guint indent, const gchar *key);

static gchar *
flat_line(JsonObject *object)
{
	g_autoptr(GList) members = json_object_get_members(object);
	GString *line = g_string_new(NULL);
	GList *l;

	for (l = members; l != NULL; l = l->next) {
		JsonNode *node = json_object_get_member(object, l->data);
		g_autofree gchar *value = NULL;

		if (JSON_NODE_HOLDS_OBJECT(node)) {
			JsonObject *point = json_node_get_object(node);

			value = g_strdup_printf("%.1f,%.1f,%.1f", json_object_get_double_member(point, "x"),
			                        json_object_get_double_member(point, "y"),
			                        json_object_get_double_member(point, "z"));
		} else {
			value = scalar_text(node);
		}
		g_string_append_printf(line, "%s%s: %s", line->len > 0 ? "  " : "", (const gchar *)l->data, value);
	}
	return g_string_free(line, FALSE);
}

static void
print_human(
	JsonNode    *node,
	guint        indent,
	const gchar *key
){
	g_autofree gchar *pad = g_strnfill(indent * 2, ' ');

	if (JSON_NODE_HOLDS_OBJECT(node)) {
		JsonObject *object = json_node_get_object(node);
		g_autoptr(GList) members = NULL;
		GList *l;

		if (key != NULL && is_flat(object) && json_object_get_size(object) <= 8) {
			g_autofree gchar *line = flat_line(object);

			g_print("%s%s: %s\n", pad, key, line);
			return;
		}
		if (key != NULL)
			g_print("%s%s:\n", pad, key);
		members = json_object_get_members(object);
		for (l = members; l != NULL; l = l->next)
			print_human(json_object_get_member(object, l->data), key != NULL ? indent + 1 : indent, l->data);
		return;
	}
	if (JSON_NODE_HOLDS_ARRAY(node)) {
		JsonArray *array = json_node_get_array(node);
		guint i;

		if (key != NULL)
			g_print("%s%s: %s\n", pad, key, json_array_get_length(array) == 0 ? "(none)" : "");
		for (i = 0; i < json_array_get_length(array); i++) {
			JsonNode *item = json_array_get_element(array, i);
			g_autofree gchar *inner = g_strnfill((indent + 1) * 2, ' ');

			if (JSON_NODE_HOLDS_OBJECT(item) && is_flat(json_node_get_object(item))) {
				g_autofree gchar *line = flat_line(json_node_get_object(item));

				g_print("%s- %s\n", inner, line);
			} else if (JSON_NODE_HOLDS_VALUE(item) || JSON_NODE_HOLDS_NULL(item)) {
				g_autofree gchar *value = scalar_text(item);

				g_print("%s- %s\n", inner, value);
			} else {
				g_print("%s-\n", inner);
				print_human(item, indent + 2, NULL);
			}
		}
		return;
	}
	{
		g_autofree gchar *value = scalar_text(node);

		if (key != NULL)
			g_print("%s%s: %s\n", pad, key, value);
		else
			g_print("%s%s\n", pad, value);
	}
}

static void
print_result(
	const gchar *instance,
	JsonNode    *result
){
	if (opt_quiet)
		return;
	if (opt_json) {
		g_autofree gchar *text = json_text(result);

		if (opt_all)
			g_print("{\"instance\":\"%s\",\"result\":%s}\n", instance, text);
		else
			g_print("%s\n", text);
		return;
	}
	if (opt_all)
		g_print("[%s]\n", instance);
	if (JSON_NODE_HOLDS_NULL(result))
		g_print("ok\n");
	else
		print_human(result, opt_all ? 1 : 0, NULL);
}

/* ------------------------------------------------------------------ */
/* instances                                                             */

static gchar *
socket_for(const gchar *instance)
{
	g_autofree gchar *dir = lrg_control_runtime_dir(LF_CONTROL_APP);
	g_autofree gchar *file = g_strdup_printf("%s.sock", instance);

	return g_build_filename(dir, file, NULL);
}

static gchar **
live_instances(void)
{
	g_autofree gchar *dir = lrg_control_runtime_dir(LF_CONTROL_APP);

	return lrg_control_list_instances(dir, TRUE);
}

/* connects and authenticates; NULL with a message printed */
static LrgControlClient *
connect_to(
	const gchar *path,
	const gchar *label
){
	g_autoptr(LrgControlClient) client = lrg_control_client_new();
	g_autoptr(GError) error = NULL;
	const gchar *token;

	if (!lrg_control_client_connect(client, path, &error)) {
		g_printerr("librefallctl: %s: %s\n", label, error->message);
		return NULL;
	}
	lrg_control_client_set_timeout(client, opt_timeout > 0.0 ? (guint)(opt_timeout * 1000.0) : 0);
	token = opt_token != NULL ? opt_token : g_getenv("LIBREFALL_CONTROL_TOKEN");
	if (token != NULL && token[0] != '\0') {
		g_autoptr(JsonObject) params = json_object_new();
		g_autoptr(JsonNode) result = NULL;

		json_object_set_string_member(params, "token", token);
		result = lrg_control_client_call(client, "auth", params, &error);
		if (result == NULL) {
			g_printerr("librefallctl: %s: %s\n", label, error->message);
			return NULL;
		}
	}
	return g_steal_pointer(&client);
}

static gint
cmd_list(gboolean names_only)
{
	g_auto(GStrv) names = live_instances();
	guint i;

	if (opt_json) {
		g_autoptr(JsonBuilder) builder = json_builder_new();
		g_autoptr(JsonNode) root = NULL;
		g_autofree gchar *text = NULL;

		json_builder_begin_array(builder);
		for (i = 0; names[i] != NULL; i++) {
			g_autofree gchar *path = socket_for(names[i]);
			g_autoptr(LrgControlClient) client = connect_to(path, names[i]);
			g_autoptr(JsonNode) info = NULL;

			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "instance");
			json_builder_add_string_value(builder, names[i]);
			json_builder_set_member_name(builder, "socket");
			json_builder_add_string_value(builder, path);
			if (client != NULL)
				info = lrg_control_client_call(client, "info", NULL, NULL);
			if (info != NULL) {
				json_builder_set_member_name(builder, "info");
				json_builder_add_value(builder, json_node_copy(info));
			}
			json_builder_end_object(builder);
		}
		json_builder_end_array(builder);
		root = json_builder_get_root(builder);
		text = json_text(root);
		g_print("%s\n", text);
		return EXIT_OK;
	}
	for (i = 0; names[i] != NULL; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LrgControlClient) client = NULL;
		g_autoptr(JsonNode) info = NULL;
		JsonObject *object;

		if (names_only) {
			g_print("%s\n", names[i]);
			continue;
		}
		path = socket_for(names[i]);
		client = connect_to(path, names[i]);
		info = client != NULL ? lrg_control_client_call(client, "info", NULL, NULL) : NULL;
		object = info != NULL && JSON_NODE_HOLDS_OBJECT(info) ? json_node_get_object(info) : NULL;
		g_print("%-16s pid %-8" G_GINT64_FORMAT " %-9s %s\n", names[i],
		        object != NULL ? json_object_get_int_member(object, "pid") : (gint64)0,
		        object != NULL && json_object_get_boolean_member(object, "headless") ? "headless" : "windowed",
		        object != NULL && json_object_has_member(object, "character")
		        ? json_object_get_string_member(object, "character") : "");
	}
	if (names[0] == NULL && !names_only && !opt_quiet)
		g_printerr("librefallctl: no game is running (start one with librefall --headless)\n");
	return EXIT_OK;
}

/* ------------------------------------------------------------------ */
/* commands                                                              */

/* the text line for argv: groups join ("autoplay start" -> autoplay.start) */
static gchar *
command_line(
	gint    argc,
	gchar **argv
){
	static const gchar *const groups[] = { "autoplay", "window", "online", "party", "realm", "mail", "finder",
	                                       "market", NULL };
	GString *line;
	gint first;
	gint i;

	line = g_string_new(NULL);
	first = 0;
	if (argc >= 2 && g_strv_contains(groups, argv[0]) && strchr(argv[1], '=') == NULL) {
		g_string_append_printf(line, "%s.%s", argv[0], argv[1]);
		first = 2;
	} else {
		g_string_append(line, argv[0]);
		first = 1;
	}
	for (i = first; i < argc; i++) {
		g_autofree gchar *quoted = g_shell_quote(argv[i]);

		g_string_append_c(line, ' ');
		g_string_append(line, quoted);
	}
	return g_string_free(line, FALSE);
}

/* runs one text command on @client; prints the result */
static gint
run_line(
	LrgControlClient *client,
	const gchar      *instance,
	const gchar      *line
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *reply = NULL;

	reply = lrg_control_client_call_line(client, line, &error);
	if (reply == NULL) {
		g_printerr("librefallctl: %s: %s\n", instance, error->message);
		return EXIT_NO_GAME;
	}
	if (g_str_has_prefix(reply, "OK")) {
		g_autoptr(JsonParser) parser = json_parser_new();
		const gchar *json = reply[2] == ' ' ? reply + 3 : "null";

		if (!json_parser_load_from_data(parser, json, -1, NULL)) {
			if (!opt_quiet)
				g_print("%s\n", json);
			return EXIT_OK;
		}
		print_result(instance, json_parser_get_root(parser));
		return EXIT_OK;
	}
	if (g_str_has_prefix(reply, "ERROR ")) {
		gchar *end;
		gint64 code = g_ascii_strtoll(reply + 6, &end, 10);

		if (opt_json) {
			g_autofree gchar *escaped = g_strescape(*end == ' ' ? end + 1 : end, NULL);

			g_print("{\"error\":{\"code\":%" G_GINT64_FORMAT ",\"message\":\"%s\"}}\n", code, escaped);
		}
		g_printerr("librefallctl: %s%s%s\n", opt_all ? instance : "", opt_all ? ": " : "",
		           *end == ' ' ? end + 1 : end);
		return EXIT_FAILED;
	}
	g_print("%s\n", reply);
	return EXIT_OK;
}

static gint
run_call(
	LrgControlClient *client,
	const gchar      *instance,
	const gchar      *method,
	const gchar      *params_json
){
	g_autoptr(JsonParser) parser = json_parser_new();
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) result = NULL;
	JsonObject *params = NULL;

	if (params_json != NULL) {
		if (!json_parser_load_from_data(parser, params_json, -1, &error) ||
		    !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
			g_printerr("librefallctl: call: the parameters must be a JSON object\n");
			return EXIT_USAGE;
		}
		params = json_node_get_object(json_parser_get_root(parser));
	}
	result = lrg_control_client_call(client, method, params, &error);
	if (result == NULL) {
		g_printerr("librefallctl: %s: %s\n", instance, error->message);
		return g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CLOSED) ? EXIT_NO_GAME : EXIT_FAILED;
	}
	print_result(instance, result);
	return EXIT_OK;
}

static volatile sig_atomic_t interrupted = 0;

static void
on_interrupt(int signum)
{
	(void)signum;
	interrupted = 1;
}

static gint
run_subscribe(
	LrgControlClient *client,
	const gchar      *instance,
	gint              argc,
	gchar           **argv
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) topics = g_ptr_array_new();
	gint i;

	for (i = 1; i < argc; i++)
		g_ptr_array_add(topics, argv[i]);
	g_ptr_array_add(topics, NULL);
	if (!lrg_control_client_subscribe(client, (const gchar *const *)topics->pdata, &error)) {
		g_printerr("librefallctl: %s: %s\n", instance, error->message);
		return EXIT_FAILED;
	}
	signal(SIGINT, on_interrupt);
	signal(SIGTERM, on_interrupt);
	while (!interrupted) {
		g_autoptr(JsonNode) event = NULL;
		JsonObject *object;

		event = lrg_control_client_read_event(client, 500, &error);
		if (event == NULL) {
			if (error != NULL) {
				/* the game ended: a normal end of the stream */
				if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CLOSED))
					g_printerr("librefallctl: %s: %s\n", instance, error->message);
				return g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CLOSED) ? EXIT_OK : EXIT_NO_GAME;
			}
			continue;
		}
		if (opt_json) {
			g_autofree gchar *text = json_text(event);

			g_print("%s\n", text);
		} else if (JSON_NODE_HOLDS_OBJECT(event)) {
			object = json_node_get_object(event);
			if (json_object_has_member(object, "data") &&
			    JSON_NODE_HOLDS_OBJECT(json_object_get_member(object, "data")) &&
			    g_strcmp0(json_object_get_string_member(object, "event"), "messages") == 0) {
				g_print("%s\n", json_object_get_string_member(json_object_get_object_member(object, "data"),
				                                              "text"));
			} else {
				g_autofree gchar *line = json_object_has_member(object, "data") &&
				                         JSON_NODE_HOLDS_OBJECT(json_object_get_member(object, "data"))
				                         ? flat_line(json_object_get_object_member(object, "data"))
				                         : g_strdup("");

				g_print("[%s] %s\n", json_object_get_string_member(object, "event"), line);
			}
		}
		fflush(stdout);
	}
	return EXIT_OK;
}

/* the command on one instance */
static gint
run_on(
	const gchar  *path,
	const gchar  *instance,
	gint          argc,
	gchar       **argv
){
	g_autoptr(LrgControlClient) client = connect_to(path, instance);

	if (client == NULL)
		return EXIT_NO_GAME;

	if (strcmp(argv[0], "subscribe") == 0)
		return run_subscribe(client, instance, argc, argv);
	if (strcmp(argv[0], "call") == 0) {
		if (argc < 2) {
			g_printerr("librefallctl: call METHOD [JSON]\n");
			return EXIT_USAGE;
		}
		return run_call(client, instance, argv[1], argc > 2 ? argv[2] : NULL);
	}
	if (strcmp(argv[0], "run") == 0) {
		g_autofree gchar *absolute = NULL;
		g_autofree gchar *quoted = NULL;
		g_autofree gchar *line = NULL;

		if (argc < 2) {
			g_printerr("librefallctl: run FILE\n");
			return EXIT_USAGE;
		}
		absolute = g_canonicalize_filename(argv[1], NULL);
		quoted = g_shell_quote(absolute);
		line = g_strdup_printf("run-script %s", quoted);
		return run_line(client, instance, line);
	}
	if (strcmp(argv[0], "help") == 0 && argc >= 2 && strcmp(argv[1], "--names") == 0) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *reply = lrg_control_client_call_line(client, "help", &error);
		g_autoptr(JsonParser) parser = json_parser_new();
		JsonArray *array;
		guint i;

		if (reply == NULL || !g_str_has_prefix(reply, "OK ") ||
		    !json_parser_load_from_data(parser, reply + 3, -1, NULL) ||
		    !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(parser)))
			return EXIT_FAILED;
		array = json_node_get_array(json_parser_get_root(parser));
		for (i = 0; i < json_array_get_length(array); i++)
			g_print("%s\n", json_object_get_string_member(json_array_get_object_element(array, i), "name"));
		return EXIT_OK;
	}
	{
		g_autofree gchar *line = command_line(argc, argv);

		return run_line(client, instance, line);
	}
}

/* options that take a value (as a separate word) */
static gboolean
takes_value(const gchar *word)
{
	static const gchar *const valued[] = { "-i", "--instance", "--socket", "-t", "--token", "-T", "--timeout",
	                                       "--completion", NULL };

	return g_strv_contains(valued, word);
}

/* "-x" or "--long" (a negative number is a word) */
static gboolean
is_option(const gchar *word)
{
	if (word[0] != '-' || word[1] == '\0' || strcmp(word, "--names") == 0)
		return FALSE;
	if (g_ascii_isdigit(word[1]) || (word[1] == '.' && g_ascii_isdigit(word[2])))
		return FALSE;
	return TRUE;
}

/*
 * splits the command line into the options (argv[0] first, for
 * GOption) and the command's words (argv[0] first, as argv was):
 * options anywhere until "--", then everything is a word
 */
static void
split_arguments(
	gint        argc,
	gchar     **argv,
	GPtrArray **out_options,
	GPtrArray **out_words
){
	GPtrArray *options = g_ptr_array_new();
	GPtrArray *words = g_ptr_array_new();
	gboolean ended = FALSE;
	gint i;

	g_ptr_array_add(options, argv[0]);
	g_ptr_array_add(words, argv[0]);
	for (i = 1; i < argc; i++) {
		if (!ended && strcmp(argv[i], "--") == 0) {
			ended = TRUE;
			continue;
		}
		if (!ended && is_option(argv[i])) {
			g_ptr_array_add(options, argv[i]);
			if (takes_value(argv[i]) && i + 1 < argc)
				g_ptr_array_add(options, argv[++i]);
			continue;
		}
		g_ptr_array_add(words, argv[i]);
	}
	g_ptr_array_add(options, NULL);
	g_ptr_array_add(words, NULL);
	*out_options = options;
	*out_words = words;
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *only = NULL;
	g_autoptr(GPtrArray) options = NULL;
	g_autoptr(GPtrArray) words = NULL;
	const gchar *instance;

	context = g_option_context_new("COMMAND [ARGUMENTS...] - drive a running librefall game");
	g_option_context_set_summary(context,
		"Talks to a librefall game's control socket ($XDG_RUNTIME_DIR/librefall/<instance>.sock):\n"
		"a game started with --headless, or a windowed one with control.enabled.");
	g_option_context_set_description(context, help_description);
	g_option_context_add_main_entries(context, entries, NULL);
	/*
	 * options may come before or after the command; "--" ends them (the
	 * words after it are the command's), and a negative number is a
	 * word, not an option (turn -90)
	 */
	split_arguments(argc, argv, &options, &words);
	{
		gint n = (gint)options->len - 1;
		gchar **vector = (gchar **)options->pdata;

		if (!g_option_context_parse(context, &n, &vector, &error)) {
			g_printerr("librefallctl: %s\n", error->message);
			return EXIT_USAGE;
		}
		if (n > 1) {
			g_printerr("librefallctl: unexpected '%s'\n", vector[1]);
			return EXIT_USAGE;
		}
	}
	argc = (gint)words->len - 1;
	argv = (gchar **)words->pdata;
	if (opt_version) {
		g_print("librefallctl %s\n", lf_get_version());
		return EXIT_OK;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return EXIT_OK;
	}
	if (opt_completion != NULL) {
		if (strcmp(opt_completion, "bash") != 0) {
			g_printerr("librefallctl: --completion: only bash\n");
			return EXIT_USAGE;
		}
		g_print("%s", bash_completion);
		return EXIT_OK;
	}
	if (argc < 2) {
		g_autofree gchar *help = g_option_context_get_help(context, TRUE, NULL);

		g_printerr("%s", help);
		return EXIT_USAGE;
	}

	/* --- list needs no instance --- */
	if (strcmp(argv[1], "list") == 0 || strcmp(argv[1], "instances") == 0)
		return cmd_list(argc > 2 && strcmp(argv[2], "--names") == 0);

	/* --- every instance --- */
	if (opt_all) {
		g_auto(GStrv) names = live_instances();
		gint status = EXIT_OK;
		guint i;

		if (names[0] == NULL) {
			g_printerr("librefallctl: no game is running\n");
			return EXIT_NO_GAME;
		}
		for (i = 0; names[i] != NULL; i++) {
			g_autofree gchar *socket = socket_for(names[i]);
			gint one = run_on(socket, names[i], argc - 1, argv + 1);

			if (one != EXIT_OK)
				status = one;
		}
		return status;
	}

	/* --- one instance: named, the environment's, or the only one --- */
	instance = opt_instance != NULL ? opt_instance : g_getenv("LIBREFALL_INSTANCE");
	if (opt_socket != NULL) {
		path = g_strdup(opt_socket);
		instance = opt_socket;
	} else if (instance != NULL && instance[0] != '\0') {
		path = socket_for(instance);
	} else {
		g_auto(GStrv) names = live_instances();

		if (names[0] == NULL) {
			g_printerr("librefallctl: no game is running (start one with librefall --headless)\n");
			return EXIT_NO_GAME;
		}
		if (names[1] != NULL) {
			g_autofree gchar *list = g_strjoinv(", ", names);

			g_printerr("librefallctl: several games are running (%s): pick one with -i NAME\n", list);
			return EXIT_USAGE;
		}
		path = socket_for(names[0]);
		only = g_strdup(names[0]);
		instance = only;
	}
	return run_on(path, instance, argc - 1, argv + 1);
}
