/*
 * lf-mcp-resources.c - the game's state as MCP resources (librefall://...)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  Every resource but one is the result of the game's
 * read-only command of the same name, run without parameters through the
 * command registry (lrg_command_registry_call_sync()): librefall://status
 * is exactly what the `status` tool and `librefallctl -j status` return,
 * so an agent learns one shape per kind of state:
 *
 *   status     everything at a glance: character, vitals, position, place,
 *              time, weather, the nearest units, the target, autoplay
 *   vitals     health, fatigue, magicka and their maximums, dead, level
 *   position   feet, look (yaw, pitch), place
 *   map        space, location, region, map pixel, the quest's next step
 *   nearby     units (foes, people, players) and loot around the player
 *   inventory  carried items and gold
 *   equipment  what is worn and wielded, by slot
 *   spells     the spellbook
 *   quests     the quest runs, journal lines and waypoints
 *   messages   the HUD's message lines
 *   party      the player's group
 *   time       the game date and hour, ticks, the weather
 *   info       the instance: version, pid, headless, socket, character
 *
 * The one of the MCP layer's own, librefall://mcp, says how this server
 * is reached (instance, socket, HTTP port, clients, the last event's
 * sequence number).  Without a command registry (a library user that
 * built no control layer) only that one reads.
 */

#include "librefall.h"
#include "mcp/lf-mcp-private.h"

#include <string.h>
#include <unistd.h>

#define URI_PREFIX "librefall://"

/* the MCP layer's own resource; every other name is a command's */
#define OWN_RESOURCE "mcp"

const gchar * const lf_mcp_resource_names[] = {
	"status", "vitals", "position", "map", "nearby", "inventory", "equipment", "spells", "quests",
	"messages", "party", "time", "info", OWN_RESOURCE, NULL
};

/* the index of @uri in lf_mcp_resource_names, -1 when unknown */
static gint
resource_index(const gchar *uri)
{
	gint i;

	if (uri == NULL || !g_str_has_prefix(uri, URI_PREFIX))
		return -1;
	for (i = 0; lf_mcp_resource_names[i] != NULL; i++)
		if (g_str_equal(uri + strlen(URI_PREFIX), lf_mcp_resource_names[i]))
			return i;
	return -1;
}

static gchar *
node_text(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = NULL;

	generator = json_generator_new();
	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/* librefall://mcp: this server */
static gchar *
read_own(LfMcpServer *self)
{
	g_autoptr(JsonBuilder) b = NULL;
	g_autoptr(JsonNode) root = NULL;

	b = json_builder_new();
	json_builder_begin_object(b);
	json_builder_set_member_name(b, "instance");
	json_builder_add_string_value(b, lf_mcp_server_get_instance(self));
	json_builder_set_member_name(b, "pid");
	json_builder_add_int_value(b, (gint64)getpid());
	json_builder_set_member_name(b, "version");
	json_builder_add_string_value(b, LF_VERSION_STRING);
	json_builder_set_member_name(b, "socket");
	if (lf_mcp_server_get_socket_path(self) != NULL)
		json_builder_add_string_value(b, lf_mcp_server_get_socket_path(self));
	else
		json_builder_add_null_value(b);
	json_builder_set_member_name(b, "http_port");
	json_builder_add_int_value(b, (gint64)lf_mcp_server_get_http_port(self));
	json_builder_set_member_name(b, "clients");
	json_builder_add_int_value(b, (gint64)lf_mcp_server_get_client_count(self));
	json_builder_set_member_name(b, "commands");
	json_builder_add_boolean_value(b, lf_mcp_server_get_registry(self) != NULL);
	json_builder_set_member_name(b, "last_event");
	json_builder_add_int_value(b, (gint64)lf_mcp_server_get_next_seq(self) - 1);
	json_builder_end_object(b);
	root = json_builder_get_root(b);
	return node_text(root);
}

gchar *
lf_mcp_resources_read(
	LfMcpServer  *self,
	const gchar  *uri,
	GError      **error
){
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(GError) failure = NULL;
	LrgCommandRegistry *registry;
	const gchar *name;
	gint index;

	index = resource_index(uri);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no resource %s (try librefall://status)",
		            uri != NULL ? uri : "(null)");
		return NULL;
	}
	name = lf_mcp_resource_names[index];
	if (g_str_equal(name, OWN_RESOURCE))
		return read_own(self);

	/* --- the command of the same name, as the tool and librefallctl run it --- */
	registry = lf_mcp_server_get_registry(self);
	if (registry == NULL || lrg_command_registry_lookup(registry, name) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s needs the game's command layer, which this server does not serve", uri);
		return NULL;
	}
	result = lrg_command_registry_call_sync(registry, name, NULL, &failure);
	if (result == NULL && failure != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: %s", uri, failure->message);
		return NULL;
	}
	if (result == NULL)
		return g_strdup("null");
	return node_text(result);
}

static GList *
on_read(
	McpServer   *server,
	const gchar *uri,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;

	(void)server;
	text = lf_mcp_resources_read(LF_MCP_SERVER(user_data), uri, &error);
	if (text == NULL)
		return NULL;
	return g_list_append(NULL, mcp_resource_contents_new_text(uri, text, "application/json"));
}

void
lf_mcp_resources_register(
	LfMcpServer *self,
	McpServer   *server
){
	LrgCommandRegistry *registry;
	guint i;

	registry = lf_mcp_server_get_registry(self);
	for (i = 0; lf_mcp_resource_names[i] != NULL; i++) {
		g_autoptr(McpResource) resource = NULL;
		g_autofree gchar *uri = NULL;
		g_autofree gchar *description = NULL;
		const gchar *name;
		LrgCommand *command;

		name = lf_mcp_resource_names[i];
		uri = g_strconcat(URI_PREFIX, name, NULL);
		resource = mcp_resource_new(uri, name);
		command = registry != NULL ? lrg_command_registry_lookup(registry, name) : NULL;
		if (g_str_equal(name, OWN_RESOURCE))
			description = g_strdup("This MCP server: instance, process, version, socket, HTTP port, "
			                       "clients, the last event's sequence number.");
		else if (command != NULL)
			description = g_strdup_printf("%s (the `%s` command's result, the same JSON as the tool)",
			                              lrg_command_get_summary(command), name);
		else
			description = g_strdup_printf("The `%s` command's result (needs the game's command layer)",
			                              name);
		mcp_resource_set_title(resource, name);
		mcp_resource_set_description(resource, description);
		mcp_resource_set_mime_type(resource, "application/json");
		mcp_server_add_resource(server, resource, on_read, self, NULL);
	}
}

/* ------------------------------------------------------------------ */
/* which resources an event changes                                     */

static const gchar * const changes_messages[] = {
	"librefall://messages", NULL
};
static const gchar * const changes_vitals[] = {
	"librefall://vitals", "librefall://status", NULL
};
static const gchar * const changes_combat[] = {
	"librefall://vitals", "librefall://status", "librefall://nearby", NULL
};
static const gchar * const changes_items[] = {
	"librefall://inventory", "librefall://equipment", "librefall://status", NULL
};
static const gchar * const changes_quests[] = {
	"librefall://quests", "librefall://map", NULL
};
static const gchar * const changes_place[] = {
	"librefall://position", "librefall://map", "librefall://nearby", "librefall://status", NULL
};
static const gchar * const changes_nearby[] = {
	"librefall://nearby", NULL
};
static const gchar * const changes_party[] = {
	"librefall://party", NULL
};

const gchar * const *
lf_mcp_resources_for_event(const gchar *kind)
{
	static const struct {
		const gchar         *kind;
		const gchar * const *uris;
	} table[] = {
		/* the hook points the server records itself */
		{ "message", changes_messages },
		{ "chat-received", changes_messages },
		{ "player-died", changes_vitals },
		{ "player-respawn", changes_vitals },
		{ "level-up", changes_vitals },
		{ "skill-raised", changes_vitals },
		{ "rest-end", changes_vitals },
		{ "entity-died", changes_nearby },
		{ "item-picked-up", changes_items },
		{ "item-bought", changes_items },
		{ "item-sold", changes_items },
		{ "inventory-changed", changes_items },
		{ "quest-started", changes_quests },
		{ "quest-ended", changes_quests },
		{ "quest-task-set", changes_quests },
		{ "location-enter", changes_place },
		{ "location-exit", changes_place },
		{ "dungeon-enter", changes_place },
		{ "dungeon-exit", changes_place },
		{ "interior-enter", changes_place },
		{ "interior-exit", changes_place },
		{ "travel-stopped", changes_place },
		/* the control layer's topics (U22.1) */
		{ "messages", changes_messages },
		{ "chat", changes_messages },
		{ "combat", changes_combat },
		{ "death", changes_vitals },
		{ "level-up", changes_vitals },
		{ "quest", changes_quests },
		{ "location", changes_place },
		{ "party", changes_party }
	};
	guint i;

	for (i = 0; kind != NULL && i < G_N_ELEMENTS(table); i++)
		if (g_str_equal(kind, table[i].kind))
			return table[i].uris;
	return NULL;
}
