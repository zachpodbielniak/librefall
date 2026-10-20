/*
 * lf-control-boxes.c - the control layer's "multibox" commands: a
 *                      --multibox launch's box controller from
 *                      librefallctl, MCP and scripts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3 on U22.1's command registry.  Every command here is a
 * `/box` command (lf_box_controller_run_command()) sent to the launch of
 * this game's multibox.group (lf_box_send_command()): `box.main 4` is
 * `/box main 4`, `box.status` returns the controller's status as JSON.
 * They work from any client of the launch and from any game of the same
 * group on the machine, windowed or headless.
 *
 * In a box of a launch the `window.focus` and `window.raise` commands go
 * to the controller too (LfControl::window-request), so the compositor
 * focuses the window; `window.geometry` is refused there: a box's place
 * belongs to its slot (`box.lineup`, `box.layout`).
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "game/lf-game-private.h"

#include <string.h>

#include <yaml-glib.h>

/* the launch this game belongs to */
static gchar *
launch_group(LfControl *self)
{
	gchar *group;

	group = NULL;
	g_object_get(self->config, "multibox-group", &group, NULL);
	return group;
}

/* the controller's YAML status as JSON (the text when it does not parse) */
static JsonNode *
status_node(const gchar *text)
{
	g_autoptr(YamlParser) parser = NULL;
	YamlNode *root;
	JsonNode *node;

	parser = yaml_parser_new();
	if (yaml_parser_load_from_data(parser, text, -1, NULL) && (root = yaml_parser_get_root(parser)) != NULL &&
	    (node = yaml_node_to_json_node(root)) != NULL)
		return node;
	node = json_node_new(JSON_NODE_VALUE);
	json_node_set_string(node, text);
	return node;
}

/* sends @line to the launch's controller and completes @call */
static void
run_line(
	LfControl      *self,
	LrgCommandCall *call,
	const gchar    *line,
	gboolean        status
){
	g_autofree gchar *group = NULL;
	g_autofree gchar *reply = NULL;
	g_autoptr(GError) error = NULL;
	JsonObject *object;

	group = launch_group(self);
	if (!lf_box_send_command(group, NULL, line, &reply, &error)) {
		lrg_command_call_return_new_error(call,
			g_error_matches(error, LF_ERROR, LF_ERROR_INVALID_DATA) ? LRG_COMMAND_ERROR_INVALID_PARAMS :
			g_error_matches(error, LF_ERROR, LF_ERROR_IO) ? LRG_COMMAND_ERROR_REFUSED : LRG_COMMAND_ERROR_FAILED,
			"%s", error->message);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "group", group);
	json_object_set_string_member(object, "command", line);
	if (status)
		json_object_set_member(object, "status", status_node(reply != NULL ? reply : ""));
	else
		json_object_set_string_member(object, "reply", reply != NULL ? reply : "");
	lrg_command_call_return_object(call, object);
}

/* the box command a registry command stands for, from its parameters */
static void
cmd_box(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self;
	const gchar *name;
	const gchar *verb;
	g_autoptr(GString) line = NULL;

	self = LF_CONTROL(user_data);
	name = lrg_command_get_name(command);
	if (strcmp(name, "box") == 0) {
		run_line(self, call, lrg_command_call_get_string(call, "line"),
		         g_str_has_prefix(lrg_command_call_get_string(call, "line"), "status"));
		return;
	}
	verb = name + strlen("box.");
	line = g_string_new(verb);
	if (strcmp(verb, "main") == 0 || strcmp(verb, "focus") == 0) {
		g_string_append_printf(line, " %" G_GINT64_FORMAT, lrg_command_call_get_int(call, "box", 0));
	} else if (strcmp(verb, "swap") == 0) {
		g_string_append_printf(line, " %" G_GINT64_FORMAT " %" G_GINT64_FORMAT,
		                       lrg_command_call_get_int(call, "a", 0), lrg_command_call_get_int(call, "b", 0));
	} else if (strcmp(verb, "layout") == 0) {
		if (lrg_command_call_has_param(call, "name"))
			g_string_append_printf(line, " %s", lrg_command_call_get_string(call, "name"));
	} else if (strcmp(verb, "broadcast") == 0 || strcmp(verb, "round-robin") == 0) {
		g_string_append_printf(line, " %s", lrg_command_call_get_string(call, "state"));
		if (lrg_command_call_has_param(call, "group"))
			g_string_append_printf(line, " %s", lrg_command_call_get_string(call, "group"));
	} else if (strcmp(verb, "label") == 0) {
		g_string_append_printf(line, " %" G_GINT64_FORMAT, lrg_command_call_get_int(call, "box", 0));
		if (lrg_command_call_has_param(call, "text"))
			g_string_append_printf(line, " %s", lrg_command_call_get_string(call, "text"));
	}
	run_line(self, call, line->str, strcmp(verb, "status") == 0);
}

/* window.focus / window.raise of a box: the controller asks the
 * compositor; window.geometry: the slot owns the place */
static gboolean
on_window_request(
	LfControl      *self,
	const gchar    *action,
	GObject        *call_object,
	gpointer        user_data
){
	LrgCommandCall *call;
	LfBoxClient *client;
	LfGame *game;
	JsonObject *object;

	(void)user_data;
	call = (LrgCommandCall *)call_object;
	game = lf_control_get_game(self);
	client = game != NULL ? lf_game_boxes_get_client(game) : NULL;
	if (client == NULL || !lf_box_client_is_connected(client))
		return FALSE;
	if (g_strcmp0(action, "geometry") == 0) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
			"window.geometry: box %u's window belongs to its multibox slot (box.lineup, box.layout)",
			lf_box_client_get_box(client));
		return TRUE;
	}
	if (g_strcmp0(action, "focus") != 0 && g_strcmp0(action, "raise") != 0)
		return FALSE;
	{
		g_autofree gchar *line = g_strdup_printf("focus %u", lf_box_client_get_box(client));

		if (lf_box_client_send_command(client, line) == 0)
			return FALSE;
	}
	object = json_object_new();
	json_object_set_int_member(object, "box", lf_box_client_get_box(client));
	json_object_set_string_member(object, "requested", action);
	json_object_set_string_member(object, "through", "multibox controller");
	lrg_command_call_return_object(call, object);
	return TRUE;
}

static LrgCommand *
add(
	LfControl       *self,
	const gchar     *name,
	const gchar     *summary,
	const gchar     *example,
	LrgCommandFlags  flags
){
	LrgCommand *command;

	command = lrg_command_registry_add(lf_control_get_registry(self), name, "multibox", summary, cmd_box,
	                                   self, NULL);
	lrg_command_set_flags(command, flags);
	lrg_command_set_example(command, example);
	return command;
}

void
lf_control_register_boxes(LfControl *self)
{
	LrgCommand *command;

	command = add(self, "box", "Run any /box command of this game's --multibox launch", "box main 4",
	              LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "line", LRG_COMMAND_PARAM_STRING,
	                           LRG_COMMAND_PARAM_FLAG_REQUIRED | LRG_COMMAND_PARAM_FLAG_REST,
	                           "the command: main N, swap A B, focus N, next, previous, lineup, layout [NAME], "
	                           "layouts, broadcast on/off [GROUP], round-robin on/off, label N TEXT, save, "
	                           "restore, status");
	command = add(self, "box.main", "Make box N the main box: the windows swap slots, the focus and the key "
	              "broadcast follow", "box.main 4", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "box", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "the box, 1 .. 10");
	command = add(self, "box.swap", "Two boxes trade slots", "box.swap 2 7", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "a", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_REQUIRED, "a box");
	lrg_command_add_param_full(command, "b", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_REQUIRED, "another box");
	command = add(self, "box.focus", "Give box N's window the keyboard focus", "box.focus 3", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "box", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "the box, 1 .. 10");
	(void)add(self, "box.next", "Focus the next box", "box.next", LRG_COMMAND_FLAG_NONE);
	(void)add(self, "box.previous", "Focus the previous box", "box.previous", LRG_COMMAND_FLAG_NONE);
	(void)add(self, "box.lineup", "Put every box window back in its slot of the layout", "box.lineup",
	          LRG_COMMAND_FLAG_NONE);
	command = add(self, "box.layout", "Read or choose the multibox layout", "box.layout tall-16x18",
	              LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "name", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "a layout's name, or auto");
	(void)add(self, "box.layouts", "List the multibox layouts", "box.layouts", LRG_COMMAND_FLAG_READ_ONLY);
	command = add(self, "box.broadcast", "Switch the key broadcast, or one key group of it, on or off",
	              "box.broadcast off bars", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "state", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "on or off");
	lrg_command_add_param_full(command, "group", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                           "a key group of multibox.key-groups");
	command = add(self, "box.round-robin", "Each broadcast press to the next box in turn (on) or to all (off)",
	              "box.round-robin on", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "state", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "on or off");
	command = add(self, "box.label", "Set box N's overlay label (none: its character's name)", "box.label 3 tank",
	              LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "box", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_REQUIRED,
	                           "the box, 1 .. 10");
	lrg_command_add_param_full(command, "text", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_REST,
	                           "the label");
	(void)add(self, "box.save", "Save which character sits in which slot", "box.save", LRG_COMMAND_FLAG_NONE);
	(void)add(self, "box.restore", "Seat the boxes as last saved", "box.restore", LRG_COMMAND_FLAG_NONE);
	(void)add(self, "box.status", "The launch: placer, layout, outputs, every slot's box, name and frame, the "
	          "focus, the broadcast's switches", "box.status", LRG_COMMAND_FLAG_READ_ONLY);

	g_signal_connect(self, "window-request", G_CALLBACK(on_window_request), NULL);
}
