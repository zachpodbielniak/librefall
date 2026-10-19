/*
 * lf-mcp-resources.c - the character's state as MCP resources (librefall://...)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  Seven read-only resources, each one JSON object
 * built fresh from the session when it is read:
 *
 *   librefall://instance    this game: instance name, pid, version,
 *                           transports, tick, game seconds, last event
 *   librefall://character   the character sheet: name, class, race,
 *                           level, vitals, gold, attributes, skills
 *   librefall://inventory   carried items (equipped slot, value,
 *                           weight, condition), gold, encumbrance
 *   librefall://quests      quest runs and the journal's lines
 *   librefall://location    space, map pixel, place and region names,
 *                           position and facing, date and time of day
 *   librefall://messages    the game's recent on-screen messages and
 *                           chat lines (from the event record)
 *   librefall://nearby      foes, people and loot within NEARBY_RADIUS
 *                           metres: distance and bearing relative to
 *                           where the character faces
 *
 * Bearings: degrees clockwise from the character's facing (0 ahead, 90
 * to the right, -90 to the left), so "turn 30 then walk" works without
 * knowing the engine's axes.
 */

#include "librefall.h"
#include "mcp/lf-mcp-private.h"

#include <math.h>
#include <string.h>
#include <unistd.h>

/* metres librefall://nearby reaches */
#define NEARBY_RADIUS (40.0f)

/* entries per category in librefall://nearby, nearest first */
#define NEARBY_MAX (24)

#define URI_PREFIX "librefall://"

const gchar * const lf_mcp_resource_names[] = {
	"instance", "character", "inventory", "quests", "location", "messages", "nearby", NULL
};

/* the name, the title and what a client is told it holds */
static const gchar * const resource_text[][2] = {
	{ "This game", "The running game: instance name, process, version, transports, tick, game time, "
	               "the last event's sequence number." },
	{ "Character sheet", "Name, class, race, level, health, fatigue, magicka, gold, the eight "
	                     "attributes and every skill." },
	{ "Inventory", "Carried items with their index, equipped slot, value, weight and condition; gold "
	               "and encumbrance against the carrying limit." },
	{ "Quest log", "Quest runs (status, name) and the journal's current lines." },
	{ "Location", "Where the character is: space (exterior, dungeon, interior), map pixel, place and "
	              "region, position, facing, date and time of day." },
	{ "Recent messages", "The game's last on-screen messages and chat lines, oldest first." },
	{ "Nearby", "Foes, townspeople and lootable containers within 40 metres, nearest first, with "
	            "distance and bearing (degrees clockwise from where the character faces)." }
};

/* ------------------------------------------------------------------ */
/* JSON helpers                                                         */

static void
put_string(
	JsonBuilder *b,
	const gchar *name,
	const gchar *value
){
	json_builder_set_member_name(b, name);
	if (value != NULL)
		json_builder_add_string_value(b, value);
	else
		json_builder_add_null_value(b);
}

static void
put_int(
	JsonBuilder *b,
	const gchar *name,
	gint64       value
){
	json_builder_set_member_name(b, name);
	json_builder_add_int_value(b, value);
}

/*
 * short_double:
 * @value rounded to sixteenths: binary fractions print exactly, so the
 * JSON says 28.375, not 28.379999999999999 (json-glib writes doubles
 * with 17 significant digits); 6 cm is finer than anything an agent
 * steers by.
 */
static gdouble
short_double(gdouble value)
{
	return isfinite(value) ? round(value * 16.0) / 16.0 : 0.0;
}

static void
put_double(
	JsonBuilder *b,
	const gchar *name,
	gdouble      value
){
	json_builder_set_member_name(b, name);
	json_builder_add_double_value(b, short_double(value));
}

static void
put_bool(
	JsonBuilder *b,
	const gchar *name,
	gboolean     value
){
	json_builder_set_member_name(b, name);
	json_builder_add_boolean_value(b, value);
}

static void
put_vec3(
	JsonBuilder  *b,
	const gchar  *name,
	const gfloat *v
){
	json_builder_set_member_name(b, name);
	json_builder_begin_array(b);
	json_builder_add_double_value(b, short_double((gdouble)v[0]));
	json_builder_add_double_value(b, short_double((gdouble)v[1]));
	json_builder_add_double_value(b, short_double((gdouble)v[2]));
	json_builder_end_array(b);
}

/* degrees in (-180, 180] */
static gdouble
wrap_degrees(gdouble degrees)
{
	degrees = fmod(degrees, 360.0);
	if (degrees > 180.0)
		degrees -= 360.0;
	if (degrees <= -180.0)
		degrees += 360.0;
	return degrees;
}

/*
 * bearing_to:
 * Degrees clockwise from the player's facing towards @to.  The engine's
 * yaw 0 looks down +z and a positive yaw turns towards +x (the agent
 * walks x += sin(yaw), z += cos(yaw)).
 */
static gdouble
bearing_to(
	const gfloat *from,
	gfloat        yaw,
	const gfloat *to
){
	gdouble heading;

	heading = atan2((gdouble)(to[0] - from[0]), (gdouble)(to[2] - from[2]));
	return wrap_degrees((heading - (gdouble)yaw) * 180.0 / G_PI);
}

static gdouble
distance_between(
	const gfloat *a,
	const gfloat *b
){
	gdouble dx;
	gdouble dy;
	gdouble dz;

	dx = (gdouble)(a[0] - b[0]);
	dy = (gdouble)(a[1] - b[1]);
	dz = (gdouble)(a[2] - b[2]);
	return sqrt(dx * dx + dy * dy + dz * dz);
}

/* ------------------------------------------------------------------ */
/* the resources                                                        */

static void
build_instance(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfSession *session;

	session = lf_mcp_server_get_session(self);
	put_string(b, "instance", lf_mcp_server_get_instance(self));
	put_int(b, "pid", (gint64)getpid());
	put_string(b, "version", LF_VERSION_STRING);
	put_string(b, "socket", lf_mcp_server_get_socket_path(self));
	put_int(b, "http_port", (gint64)lf_mcp_server_get_http_port(self));
	put_int(b, "clients", (gint64)lf_mcp_server_get_client_count(self));
	put_int(b, "tick", (gint64)lf_session_get_tick_count(session));
	put_double(b, "time", lf_session_get_time(session));
	put_int(b, "last_event", (gint64)lf_mcp_server_get_next_seq(self) - 1);
	put_bool(b, "quit_requested", lf_session_get_quit_requested(session, NULL));
}

static void
build_character(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfSession *session;
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;
	gint i;

	session = lf_mcp_server_get_session(self);
	player = lf_session_get_player(session);
	if (player == NULL) {
		put_bool(b, "present", FALSE);
		return;
	}
	entity = LF_ENTITY(player);
	career = lf_entity_get_career(entity);
	put_bool(b, "present", TRUE);
	put_string(b, "name", lf_entity_get_name(entity));
	put_string(b, "class", career != NULL ? career->name : NULL);
	put_string(b, "race", lf_enum_to_nick(LF_TYPE_RACE, (gint)lf_player_get_race(player)));
	put_int(b, "level", lf_entity_get_level(entity));
	put_int(b, "health", lf_entity_get_health(entity));
	put_int(b, "max_health", lf_entity_get_max_health(entity));
	put_int(b, "fatigue", lf_entity_get_fatigue(entity));
	put_int(b, "max_fatigue", lf_entity_get_max_fatigue(entity));
	put_int(b, "magicka", lf_entity_get_magicka(entity));
	put_int(b, "max_magicka", lf_entity_get_max_magicka(entity));
	put_int(b, "gold", lf_entity_get_gold(entity));
	put_bool(b, "dead", lf_session_is_player_dead(session));
	put_bool(b, "weapon_ready", lf_player_is_weapon_ready(player));

	json_builder_set_member_name(b, "attributes");
	json_builder_begin_object(b);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		put_int(b, lf_enum_to_nick(LF_TYPE_ATTRIBUTE, i), lf_entity_get_attribute(entity, (LfAttribute)i));
	json_builder_end_object(b);

	json_builder_set_member_name(b, "skills");
	json_builder_begin_object(b);
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_SKILL, i);
		if (nick != NULL)
			put_int(b, nick, lf_entity_get_skill(entity, (LfSkill)i));
	}
	json_builder_end_object(b);
}

static void
build_inventory(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfSession *session;
	LfPlayer *player;
	LfItemCollection *items;
	LfEquipTable *equipment;
	guint count;
	guint i;

	session = lf_mcp_server_get_session(self);
	player = lf_session_get_player(session);
	if (player == NULL) {
		put_bool(b, "present", FALSE);
		return;
	}
	items = lf_entity_get_items(LF_ENTITY(player));
	equipment = lf_entity_get_equipment(LF_ENTITY(player));
	count = items != NULL ? lf_item_collection_get_count(items) : 0;
	put_bool(b, "present", TRUE);
	put_int(b, "gold", lf_entity_get_gold(LF_ENTITY(player)));
	put_double(b, "encumbrance", lf_player_get_encumbrance(player));
	put_int(b, "max_encumbrance",
	        lf_formulas_max_encumbrance(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH)));
	put_int(b, "count", (gint64)count);

	json_builder_set_member_name(b, "items");
	json_builder_begin_array(b);
	for (i = 0; i < count; i++) {
		LfItem *item;
		LfEquipSlot slot;
		g_autofree gchar *uid = NULL;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL)
			continue;
		slot = equipment != NULL ? lf_equip_table_get_slot(equipment, item) : LF_EQUIP_SLOT_NONE;
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(item));
		json_builder_begin_object(b);
		put_int(b, "index", (gint64)i);
		put_string(b, "uid", uid);
		put_string(b, "name", lf_item_get_name(item));
		put_string(b, "equipped", slot != LF_EQUIP_SLOT_NONE ? lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot) : NULL);
		put_int(b, "value", lf_item_get_value(item));
		put_double(b, "weight", lf_item_get_weight(item));
		put_int(b, "condition", lf_item_get_condition(item));
		put_int(b, "max_condition", lf_item_get_max_condition(item));
		put_int(b, "stack", lf_item_get_stack_count(item));
		put_bool(b, "weapon", lf_item_is_weapon(item));
		put_bool(b, "enchanted", lf_item_is_enchanted(item));
		put_bool(b, "junk", lf_item_is_junk(item));
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
}

static void
build_quests(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfQuestMachine *machine;
	g_autoptr(GPtrArray) log = NULL;
	g_autofree guint64 *uids = NULL;
	guint n_uids;
	guint i;

	machine = lf_session_get_quest_machine(lf_mcp_server_get_session(self));
	put_bool(b, "present", machine != NULL);
	if (machine == NULL)
		return;

	/* --- the runs, without the tombstones --- */
	n_uids = 0;
	uids = lf_quest_machine_get_quest_uids(machine, &n_uids);
	json_builder_set_member_name(b, "quests");
	json_builder_begin_array(b);
	for (i = 0; i < n_uids; i++) {
		LfQuest *quest;
		LfQuestStatus status;
		g_autofree gchar *uid = NULL;

		status = lf_quest_machine_get_status(machine, uids[i]);
		quest = lf_quest_machine_get_quest(machine, uids[i]);
		if (quest == NULL || status == LF_QUEST_STATUS_TOMBSTONED || status == LF_QUEST_STATUS_NONE)
			continue;
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, uids[i]);
		json_builder_begin_object(b);
		put_string(b, "uid", uid);
		put_string(b, "name", lf_quest_get_name(quest));
		put_string(b, "title", lf_quest_get_display_name(quest));
		put_string(b, "status", lf_enum_to_nick(LF_TYPE_QUEST_STATUS, (gint)status));
		json_builder_end_object(b);
	}
	json_builder_end_array(b);

	/* --- the journal, as the quest log window shows it --- */
	log = lf_quest_machine_get_log(machine, 0);
	json_builder_set_member_name(b, "journal");
	json_builder_begin_array(b);
	for (i = 0; log != NULL && i < log->len; i++) {
		LfQuestLogEntry *entry;
		g_autofree gchar *text = NULL;

		entry = (LfQuestLogEntry *)g_ptr_array_index(log, i);
		text = entry->lines != NULL ? g_strjoinv(" ", entry->lines) : g_strdup("");
		json_builder_begin_object(b);
		put_string(b, "quest", entry->quest);
		put_int(b, "step", entry->step);
		put_string(b, "text", text);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
}

static void
build_location(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfSession *session;
	LfWorld *world;
	LfLocation *location;
	LfWorldTime *clock;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	gint map_x;
	gint map_y;

	session = lf_mcp_server_get_session(self);
	world = lf_session_get_world(session);
	put_bool(b, "present", world != NULL);
	if (world == NULL)
		return;
	location = lf_world_get_location(world);
	put_string(b, "space", lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)));
	put_string(b, "place", location != NULL ? lf_location_get_name(location) : NULL);
	put_string(b, "region", location != NULL ? lf_location_get_region_name(location) : NULL);
	if (lf_world_get_map_pixel(world, &map_x, &map_y)) {
		json_builder_set_member_name(b, "map_pixel");
		json_builder_begin_array(b);
		json_builder_add_int_value(b, map_x);
		json_builder_add_int_value(b, map_y);
		json_builder_end_array(b);
	}
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, &pitch);
	put_vec3(b, "position", feet);
	put_double(b, "facing", wrap_degrees((gdouble)yaw * 180.0 / G_PI));

	clock = lf_session_get_world_time(session);
	if (clock != NULL) {
		g_autofree gchar *when = NULL;

		when = g_strdup_printf("3E%d, month %d, day %d, %02d:%02d", lf_world_time_get_year(clock),
		                       lf_world_time_get_month(clock) + 1, lf_world_time_get_day(clock) + 1,
		                       lf_world_time_get_hour(clock), lf_world_time_get_minute(clock));
		put_string(b, "date", when);
		put_int(b, "hour", lf_world_time_get_hour(clock));
		put_bool(b, "daytime", lf_world_time_is_day(clock));
	}
}

/* a message or chat event, from the hooks ("message", "chat-received")
 * or from the control layer's stream ("messages", "chat") */
static gboolean
is_message_kind(const gchar *kind)
{
	return g_str_equal(kind, "message") || g_str_equal(kind, "chat-received") ||
	       g_str_equal(kind, "messages") || g_str_equal(kind, "chat");
}

static gboolean
is_chat_kind(const gchar *kind)
{
	return g_str_equal(kind, "chat-received") || g_str_equal(kind, "chat");
}

static void
build_messages(
	LfMcpServer *self,
	JsonBuilder *b
){
	GQueue *events;
	GList *link;
	guint skip;
	guint matching;

	/* the last LF_MCP_MESSAGE_HISTORY messages and chat lines */
	events = lf_mcp_server_peek_events(self);
	matching = 0;
	for (link = events->head; link != NULL; link = link->next) {
		LfMcpEvent *event;

		event = (LfMcpEvent *)link->data;
		if (is_message_kind(event->kind))
			matching++;
	}
	skip = matching > LF_MCP_MESSAGE_HISTORY ? matching - LF_MCP_MESSAGE_HISTORY : 0;

	json_builder_set_member_name(b, "messages");
	json_builder_begin_array(b);
	for (link = events->head; link != NULL; link = link->next) {
		LfMcpEvent *event;
		JsonObject *data;

		event = (LfMcpEvent *)link->data;
		if (!is_message_kind(event->kind))
			continue;
		if (skip > 0) {
			skip--;
			continue;
		}
		data = json_node_get_object(event->data);
		json_builder_begin_object(b);
		put_int(b, "seq", (gint64)event->seq);
		put_double(b, "time", event->time);
		put_string(b, "kind", is_chat_kind(event->kind) ? "chat" : "message");
		if (json_object_has_member(data, "text"))
			put_string(b, "text", json_object_get_string_member(data, "text"));
		/* a chat line: who said it, on which channel */
		if (json_object_has_member(data, "sender"))
			put_string(b, "from", json_object_get_string_member(data, "sender"));
		if (json_object_has_member(data, "channel"))
			put_string(b, "channel", json_object_get_string_member(data, "channel"));
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
}

/* one nearby thing, collected before sorting */
typedef struct {
	gdouble   distance;
	gdouble   bearing;
	gfloat    position[3];
	gpointer  object;     /* LfEntity *, LfNpc * or LfContainer * (unowned) */
} Near;

static gint
near_compare(
	gconstpointer a,
	gconstpointer b
){
	const Near *na;
	const Near *nb;

	na = (const Near *)a;
	nb = (const Near *)b;
	return na->distance < nb->distance ? -1 : na->distance > nb->distance ? 1 : 0;
}

static void
put_near_common(
	JsonBuilder *b,
	const Near  *near
){
	put_double(b, "distance", near->distance);
	put_double(b, "bearing", near->bearing);
	put_vec3(b, "position", near->position);
}

static void
build_nearby(
	LfMcpServer *self,
	JsonBuilder *b
){
	LfSession *session;
	LfEntityManager *entities;
	LfLootSystem *loot;
	LfNpcManager *npcs;
	g_autoptr(GArray) foes = NULL;
	g_autoptr(GArray) people = NULL;
	g_autoptr(GArray) containers = NULL;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	guint i;

	session = lf_mcp_server_get_session(self);
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, &pitch);
	foes = g_array_new(FALSE, FALSE, sizeof(Near));
	people = g_array_new(FALSE, FALSE, sizeof(Near));
	containers = g_array_new(FALSE, FALSE, sizeof(Near));

	/* --- creatures and enemies (the player is skipped) --- */
	entities = lf_session_get_entities(session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		Near near;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || LF_IS_PLAYER(entity))
			continue;
		lf_entity_get_position(entity, near.position);
		near.distance = distance_between(feet, near.position);
		if (near.distance > NEARBY_RADIUS)
			continue;
		near.bearing = bearing_to(feet, yaw, near.position);
		near.object = entity;
		g_array_append_val(foes, near);
	}

	/* --- townspeople --- */
	npcs = lf_session_get_npcs(session);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		Near near;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (npc == NULL)
			continue;
		lf_npc_get_position(npc, near.position);
		near.distance = distance_between(feet, near.position);
		if (near.distance > NEARBY_RADIUS)
			continue;
		near.bearing = bearing_to(feet, yaw, near.position);
		near.object = npc;
		g_array_append_val(people, near);
	}

	/* --- bodies, piles and chests with something in them --- */
	loot = lf_session_get_loot(session);
	for (i = 0; loot != NULL && i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		Near near;

		container = lf_loot_system_get_container(loot, i);
		if (container == NULL || lf_item_collection_get_count(lf_container_get_items(container)) == 0)
			continue;
		lf_container_get_position(container, near.position);
		near.distance = distance_between(feet, near.position);
		if (near.distance > NEARBY_RADIUS)
			continue;
		near.bearing = bearing_to(feet, yaw, near.position);
		near.object = container;
		g_array_append_val(containers, near);
	}

	g_array_sort(foes, near_compare);
	g_array_sort(people, near_compare);
	g_array_sort(containers, near_compare);
	put_double(b, "radius", NEARBY_RADIUS);

	json_builder_set_member_name(b, "creatures");
	json_builder_begin_array(b);
	for (i = 0; i < foes->len && i < NEARBY_MAX; i++) {
		const Near *near;
		LfEntity *entity;

		near = &g_array_index(foes, Near, i);
		entity = LF_ENTITY(near->object);
		json_builder_begin_object(b);
		put_int(b, "index", (gint64)i);
		put_string(b, "name", lf_entity_get_name(entity));
		put_string(b, "kind", lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(entity)));
		put_int(b, "level", lf_entity_get_level(entity));
		put_int(b, "health", lf_entity_get_health(entity));
		put_int(b, "max_health", lf_entity_get_max_health(entity));
		put_bool(b, "dead", lf_entity_is_dead(entity));
		put_bool(b, "hostile", LF_IS_ENEMY(entity) && lf_enemy_is_hostile(LF_ENEMY(entity)));
		put_near_common(b, near);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);

	json_builder_set_member_name(b, "people");
	json_builder_begin_array(b);
	for (i = 0; i < people->len && i < NEARBY_MAX; i++) {
		const Near *near;

		near = &g_array_index(people, Near, i);
		json_builder_begin_object(b);
		put_string(b, "name", lf_npc_get_name(LF_NPC(near->object)));
		put_near_common(b, near);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);

	json_builder_set_member_name(b, "loot");
	json_builder_begin_array(b);
	for (i = 0; i < containers->len && i < NEARBY_MAX; i++) {
		const Near *near;
		LfContainer *container;

		near = &g_array_index(containers, Near, i);
		container = LF_CONTAINER(near->object);
		json_builder_begin_object(b);
		put_string(b, "name", lf_container_get_name(container));
		put_int(b, "items", (gint64)lf_item_collection_get_count(lf_container_get_items(container)));
		put_near_common(b, near);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
}

/* ------------------------------------------------------------------ */
/* reading and registering                                              */

typedef void (*BuildFunc)(LfMcpServer *self, JsonBuilder *b);

static const BuildFunc builders[] = {
	build_instance, build_character, build_inventory, build_quests, build_location, build_messages,
	build_nearby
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

gchar *
lf_mcp_resources_read(
	LfMcpServer  *self,
	const gchar  *uri,
	GError      **error
){
	g_autoptr(JsonBuilder) b = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autoptr(JsonNode) root = NULL;
	gint index;

	index = resource_index(uri);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no resource %s (try librefall://character)",
		            uri != NULL ? uri : "(null)");
		return NULL;
	}
	b = json_builder_new();
	json_builder_begin_object(b);
	put_string(b, "resource", lf_mcp_resource_names[index]);
	builders[index](self, b);
	json_builder_end_object(b);
	root = json_builder_get_root(b);
	generator = json_generator_new();
	json_generator_set_root(generator, root);
	return json_generator_to_data(generator, NULL);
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
	guint i;

	for (i = 0; lf_mcp_resource_names[i] != NULL; i++) {
		g_autoptr(McpResource) resource = NULL;
		g_autofree gchar *uri = NULL;

		uri = g_strconcat(URI_PREFIX, lf_mcp_resource_names[i], NULL);
		resource = mcp_resource_new(uri, lf_mcp_resource_names[i]);
		mcp_resource_set_title(resource, resource_text[i][0]);
		mcp_resource_set_description(resource, resource_text[i][1]);
		mcp_resource_set_mime_type(resource, "application/json");
		mcp_server_add_resource(server, resource, on_read, self, NULL);
	}
}

/* ------------------------------------------------------------------ */
/* which resources an event changes                                     */

static const gchar * const changes_character[] = {
	"librefall://character", NULL
};
static const gchar * const changes_character_inventory[] = {
	"librefall://character", "librefall://inventory", NULL
};
static const gchar * const changes_inventory[] = {
	"librefall://inventory", NULL
};
static const gchar * const changes_quests[] = {
	"librefall://quests", NULL
};
static const gchar * const changes_location[] = {
	"librefall://location", "librefall://nearby", NULL
};
static const gchar * const changes_messages[] = {
	"librefall://messages", NULL
};
static const gchar * const changes_character_nearby[] = {
	"librefall://character", "librefall://nearby", NULL
};
static const gchar * const changes_nearby[] = {
	"librefall://nearby", NULL
};

const gchar * const *
lf_mcp_resources_for_event(const gchar *kind)
{
	static const struct {
		const gchar         *kind;
		const gchar * const *uris;
	} table[] = {
		{ "message", changes_messages },
		{ "chat-received", changes_messages },
		{ "player-died", changes_character },
		{ "player-respawn", changes_character },
		{ "level-up", changes_character },
		{ "skill-raised", changes_character },
		{ "rest-end", changes_character },
		{ "entity-died", changes_nearby },
		{ "item-picked-up", changes_character_inventory },
		{ "item-bought", changes_character_inventory },
		{ "item-sold", changes_character_inventory },
		{ "inventory-changed", changes_inventory },
		{ "quest-started", changes_quests },
		{ "quest-ended", changes_quests },
		{ "quest-task-set", changes_quests },
		{ "location-enter", changes_location },
		{ "location-exit", changes_location },
		{ "dungeon-enter", changes_location },
		{ "dungeon-exit", changes_location },
		{ "interior-enter", changes_location },
		{ "interior-exit", changes_location },
		{ "travel-stopped", changes_location },
		/* the control layer's topics (U22.1) */
		{ "messages", changes_messages },
		{ "chat", changes_messages },
		{ "combat", changes_character_nearby },
		{ "death", changes_character },
		{ "level-up", changes_character },
		{ "quest", changes_quests },
		{ "location", changes_location }
	};
	guint i;

	for (i = 0; kind != NULL && i < G_N_ELEMENTS(table); i++)
		if (g_str_equal(kind, table[i].kind))
			return table[i].uris;
	return NULL;
}
