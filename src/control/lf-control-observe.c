/*
 * lf-control-observe.c - the control layer's "observe" commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  Read-only commands that tell an agent where it is and
 * what it can do: status (everything at a glance), vitals, position,
 * nearby (units and loot with ids, kinds and distances), inventory,
 * equipment, spells, quests (with the guidance's next step), map,
 * messages since a cursor, target, party, online roster, time and
 * weather.  Every result is a JSON object; ids are the load ids the act
 * commands take.
 */

#include "librefall.h"
#include "control/lf-control-private.h"

#include <math.h>
#include <string.h>

#define CTL(user_data) LF_CONTROL(user_data)

/* ------------------------------------------------------------------ */
/* building blocks                                                       */

static JsonObject *
vitals_json(LfEntity *player)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_int_member(object, "health", lf_entity_get_health(player));
	json_object_set_int_member(object, "max_health", lf_entity_get_max_health(player));
	json_object_set_int_member(object, "fatigue", lf_entity_get_fatigue(player));
	json_object_set_int_member(object, "max_fatigue", lf_entity_get_max_fatigue(player));
	json_object_set_int_member(object, "magicka", lf_entity_get_magicka(player));
	json_object_set_int_member(object, "max_magicka", lf_entity_get_max_magicka(player));
	json_object_set_boolean_member(object, "dead", lf_entity_is_dead(player));
	return object;
}

static JsonObject *
character_json(
	LfSession *session,
	LfEntity  *player
){
	JsonObject *object;

	object = json_object_new();
	json_object_set_string_member(object, "name", lf_session_get_player_name(session) != NULL ?
	                              lf_session_get_player_name(session) : lf_entity_get_name(player));
	json_object_set_string_member(object, "class", lf_session_get_player_class(session) != NULL ?
	                              lf_session_get_player_class(session) : "");
	json_object_set_int_member(object, "level", lf_entity_get_level(player));
	json_object_set_int_member(object, "gold", lf_entity_get_gold(player));
	return object;
}

static JsonObject *
place_json(LfSession *session)
{
	JsonObject *object;
	LfWorld *world;
	LfLocation *location;
	gint map_x;
	gint map_y;

	object = json_object_new();
	world = lf_session_get_world(session);
	json_object_set_string_member(object, "space",
	                              lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)));
	location = lf_world_get_location(world);
	if (location != NULL) {
		json_object_set_string_member(object, "location", lf_location_get_name(location));
		json_object_set_string_member(object, "region", lf_location_get_region_name(location));
	}
	if (lf_world_get_map_pixel(world, &map_x, &map_y)) {
		json_object_set_int_member(object, "map_x", map_x);
		json_object_set_int_member(object, "map_y", map_y);
	}
	{
		g_autofree gchar *key = lf_world_get_space_key(world);

		json_object_set_string_member(object, "space_key", key);
	}
	return object;
}

static JsonObject *
look_json(LfSession *session)
{
	JsonObject *object;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;

	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, &pitch);
	object = lf_control_point_json(feet);
	json_object_set_double_member(object, "yaw", (gdouble)yaw);
	json_object_set_double_member(object, "pitch", (gdouble)pitch);
	return object;
}

static JsonObject *
time_json(LfSession *session)
{
	JsonObject *object;
	LfWorldTime *clock;

	object = json_object_new();
	clock = lf_session_get_world_time(session);
	if (clock != NULL) {
		g_autofree gchar *text = NULL;

		/* day and month are zero-based in LfWorldTime */
		text = g_strdup_printf("3E %d-%02d-%02d %02d:%02d", lf_world_time_get_year(clock),
		                       lf_world_time_get_month(clock) + 1, lf_world_time_get_day(clock) + 1,
		                       lf_world_time_get_hour(clock), lf_world_time_get_minute(clock));
		json_object_set_string_member(object, "date", text);
		json_object_set_int_member(object, "hour", lf_world_time_get_hour(clock));
		json_object_set_int_member(object, "minute", lf_world_time_get_minute(clock));
		json_object_set_int_member(object, "game_seconds", (gint64)lf_world_time_to_seconds(clock));
	}
	json_object_set_double_member(object, "session_seconds", lf_session_get_time(session));
	json_object_set_int_member(object, "ticks", (gint64)lf_session_get_tick_count(session));
	return object;
}

/* the units the targeting sees, then the bodies and piles, within @radius */
static JsonObject *
nearby_json(
	LfSession   *session,
	gdouble      radius,
	const gchar *filter,
	guint        limit
){
	g_autoptr(GPtrArray) units = NULL;
	JsonObject *object;
	JsonArray *list;
	JsonArray *loot;
	LfTargeting *targeting;
	LfLootSystem *loot_system;
	gfloat feet[3];
	guint added;
	guint i;

	lf_session_get_player_position(session, feet);
	object = json_object_new();
	list = json_array_new();
	added = 0;
	targeting = lf_targeting_attach(session);
	units = lf_targeting_list_units(targeting);
	/* nearest first */
	for (i = 0; units != NULL && i < units->len; i++) {
		guint j;

		for (j = i + 1; j < units->len; j++) {
			LfTargetUnit *a = g_ptr_array_index(units, i);
			LfTargetUnit *b = g_ptr_array_index(units, j);
			gfloat da = (a->position[0] - feet[0]) * (a->position[0] - feet[0]) +
			            (a->position[1] - feet[1]) * (a->position[1] - feet[1]) +
			            (a->position[2] - feet[2]) * (a->position[2] - feet[2]);
			gfloat db = (b->position[0] - feet[0]) * (b->position[0] - feet[0]) +
			            (b->position[1] - feet[1]) * (b->position[1] - feet[1]) +
			            (b->position[2] - feet[2]) * (b->position[2] - feet[2]);

			if (db < da) {
				units->pdata[i] = b;
				units->pdata[j] = a;
			}
		}
	}
	for (i = 0; units != NULL && i < units->len && added < limit; i++) {
		LfTargetUnit *unit = g_ptr_array_index(units, i);
		gfloat dx = unit->position[0] - feet[0];
		gfloat dy = unit->position[1] - feet[1];
		gfloat dz = unit->position[2] - feet[2];

		if (unit->kind == LF_TARGET_KIND_ENTITY && unit->id == LF_ENTITY_PLAYER_LOAD_ID)
			continue;
		if (sqrt((gdouble)(dx * dx + dy * dy + dz * dz)) > radius)
			continue;
		if (g_strcmp0(filter, "hostile") == 0 && (unit->reaction != LF_TARGET_REACTION_HOSTILE || unit->dead))
			continue;
		if (g_strcmp0(filter, "people") == 0 && unit->kind != LF_TARGET_KIND_NPC)
			continue;
		if (g_strcmp0(filter, "players") == 0 && unit->kind != LF_TARGET_KIND_PEER)
			continue;
		if (g_strcmp0(filter, "loot") == 0)
			continue;
		json_array_add_object_element(list, lf_control_unit_json(unit, feet));
		added++;
	}
	json_object_set_array_member(object, "units", list);

	/* --- bodies and treasure with something in them --- */
	loot = json_array_new();
	loot_system = lf_session_get_loot(session);
	for (i = 0; loot_system != NULL && i < lf_loot_system_get_count(loot_system); i++) {
		LfContainer *container = lf_loot_system_get_container(loot_system, i);
		LfContainerKind kind;
		LfItemCollection *items;
		gfloat position[3];
		gfloat distance;
		JsonObject *entry;

		if (container == NULL || g_strcmp0(filter, "hostile") == 0 || g_strcmp0(filter, "people") == 0 ||
		    g_strcmp0(filter, "players") == 0)
			break;
		kind = lf_container_get_kind(container);
		if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
			continue;
		items = lf_container_get_items(container);
		if (items == NULL || lf_item_collection_get_count(items) == 0)
			continue;
		lf_container_get_position(container, position);
		distance = sqrtf((position[0] - feet[0]) * (position[0] - feet[0]) +
		                 (position[1] - feet[1]) * (position[1] - feet[1]) +
		                 (position[2] - feet[2]) * (position[2] - feet[2]));
		if ((gdouble)distance > radius)
			continue;
		entry = json_object_new();
		json_object_set_int_member(entry, "id", (gint64)lf_container_get_load_id(container));
		json_object_set_string_member(entry, "kind", kind == LF_CONTAINER_KIND_CORPSE ? "body" : "treasure");
		json_object_set_int_member(entry, "items", lf_item_collection_get_count(items));
		json_object_set_object_member(entry, "position", lf_control_point_json(position));
		json_object_set_double_member(entry, "distance", (gdouble)distance);
		json_array_add_object_element(loot, entry);
	}
	json_object_set_array_member(object, "loot", loot);
	json_object_set_double_member(object, "radius", radius);
	return object;
}

JsonObject *
lf_control_target_json(LfSession *session)
{
	JsonObject *object;
	LfTargeting *targeting;
	g_autoptr(LfTargetUnit) target = NULL;
	g_autoptr(LfTargetUnit) focus = NULL;
	gfloat feet[3];

	lf_session_get_player_position(session, feet);
	object = json_object_new();
	targeting = lf_targeting_attach(session);
	target = lf_targeting_get_target_unit(targeting);
	focus = lf_targeting_get_focus_unit(targeting);
	if (target != NULL)
		json_object_set_object_member(object, "target", lf_control_unit_json(target, feet));
	else
		json_object_set_null_member(object, "target");
	if (focus != NULL)
		json_object_set_object_member(object, "focus", lf_control_unit_json(focus, feet));
	json_object_set_boolean_member(object, "auto_attack", lf_targeting_is_attacking(targeting));
	json_object_set_boolean_member(object, "tab_targeting", lf_targeting_is_enabled(targeting));
	return object;
}

/* the group (members the targeting knows) or every other player online */
static JsonObject *
members_json(
	LfSession *session,
	gboolean   peers
){
	g_autoptr(GPtrArray) units = NULL;
	JsonObject *object;
	JsonArray *list;
	gfloat feet[3];
	guint i;

	lf_session_get_player_position(session, feet);
	object = json_object_new();
	list = json_array_new();
	units = lf_targeting_list_units(lf_targeting_attach(session));
	for (i = 0; units != NULL && i < units->len; i++) {
		LfTargetUnit *unit = g_ptr_array_index(units, i);

		if (peers ? unit->kind != LF_TARGET_KIND_PEER : !(unit->member || unit->party_slot > 0))
			continue;
		if (!peers && unit->kind == LF_TARGET_KIND_ENTITY && unit->id == LF_ENTITY_PLAYER_LOAD_ID)
			continue;
		json_array_add_object_element(list, lf_control_unit_json(unit, feet));
	}
	json_object_set_array_member(object, peers ? "players" : "members", list);
	return object;
}

static JsonObject *
autoplay_json(LfSession *session)
{
	LfAutoplay *autoplay;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(JsonNode) node = NULL;

	autoplay = lf_autoplay_ensure_for_session(session);
	state = lf_autoplay_describe(autoplay);
	node = json_gvariant_serialize(state);
	return json_object_ref(json_node_get_object(node));
}

/* ------------------------------------------------------------------ */
/* the commands                                                          */

static void
cmd_status(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;
	LfPlayer *player;
	JsonObject *object;
	gdouble radius;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	object = json_object_new();
	if (player != NULL) {
		json_object_set_object_member(object, "character", character_json(session, LF_ENTITY(player)));
		json_object_set_object_member(object, "vitals", vitals_json(LF_ENTITY(player)));
	}
	json_object_set_object_member(object, "position", look_json(session));
	json_object_set_object_member(object, "place", place_json(session));
	json_object_set_object_member(object, "time", time_json(session));
	if (lf_session_get_weather(session) != NULL)
		json_object_set_string_member(object, "weather",
		                              lf_enum_to_nick(LF_TYPE_WEATHER_TYPE,
		                                              (gint)lf_weather_get_weather(lf_session_get_weather(session))));
	radius = lrg_command_call_get_double(call, "radius", LF_CONTROL_NEARBY_RADIUS);
	json_object_set_object_member(object, "nearby",
	                              nearby_json(session, radius, "all", (guint)lrg_command_call_get_int(call, "limit", 8)));
	json_object_set_object_member(object, "target", lf_control_target_json(session));
	json_object_set_object_member(object, "autoplay", autoplay_json(session));
	/* a window or message box holds the simulation (as for a player): say so */
	if (lf_control_get_game(self) != NULL && lf_game_get_ui(lf_control_get_game(self)) != NULL) {
		LfUiManager *ui = lf_game_get_ui(lf_control_get_game(self));
		JsonObject *windows = json_object_new();

		json_object_set_boolean_member(windows, "open", lf_ui_windows_any_open(ui));
		json_object_set_int_member(windows, "message_boxes", lf_ui_message_box_get_count(ui));
		if (lf_ui_message_box_get_count(ui) > 0 && lf_ui_message_box_get_lines(ui) != NULL) {
			g_autofree gchar *text = g_strjoinv("\n", (gchar **)lf_ui_message_box_get_lines(ui));

			json_object_set_string_member(windows, "message", text);
		}
		json_object_set_object_member(object, "windows", windows);
	}
	json_object_set_boolean_member(object, "paused", lf_session_get_paused(session));
	json_object_set_double_member(object, "time_scale", lf_session_get_time_scale(session));
	json_object_set_boolean_member(object, "headless", lf_control_is_headless(self));
	json_object_set_int_member(object, "message_cursor", (gint64)lf_control_get_message_seq(self));
	lrg_command_call_return_object(call, object);
}

static void
cmd_vitals(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfPlayer *player;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	if (player == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "vitals: there is no player");
		return;
	}
	object = vitals_json(LF_ENTITY(player));
	json_object_set_int_member(object, "level", lf_entity_get_level(LF_ENTITY(player)));
	lrg_command_call_return_object(call, object);
}

static void
cmd_position(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	object = look_json(session);
	json_object_set_object_member(object, "place", place_json(session));
	lrg_command_call_return_object(call, object);
}

static void
cmd_nearby(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lrg_command_call_return_object(call, nearby_json(session,
	                                                 lrg_command_call_get_double(call, "radius",
	                                                                             LF_CONTROL_NEARBY_RADIUS),
	                                                 lrg_command_call_get_string(call, "filter"),
	                                                 (guint)lrg_command_call_get_int(call, "limit", 50)));
}

static void
cmd_inventory(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfPlayer *player;
	LfItemCollection *items;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	if (player == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "inventory: there is no player");
		return;
	}
	items = lf_entity_get_items(LF_ENTITY(player));
	list = json_array_new();
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++)
		json_array_add_object_element(list, lf_control_item_json(lf_item_collection_get_item(items, i),
		                                                         lf_entity_get_equipment(LF_ENTITY(player))));
	object = json_object_new();
	json_object_set_int_member(object, "gold", lf_entity_get_gold(LF_ENTITY(player)));
	json_object_set_array_member(object, "items", list);
	lrg_command_call_return_object(call, object);
}

static void
cmd_equipment(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GEnumClass) slots = NULL;
	LfSession *session;
	LfPlayer *player;
	LfEquipTable *table;
	JsonObject *object;
	guint i;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (table == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "equipment: there is no player");
		return;
	}
	object = json_object_new();
	slots = (GEnumClass *)g_type_class_ref(LF_TYPE_EQUIP_SLOT);
	for (i = 0; i < slots->n_values; i++) {
		LfItem *item;

		if (slots->values[i].value == (gint)LF_EQUIP_SLOT_NONE || slots->values[i].value < 0)
			continue;
		item = lf_equip_table_get_item(table, (LfEquipSlot)slots->values[i].value);
		if (item != NULL)
			json_object_set_object_member(object, slots->values[i].value_nick, lf_control_item_json(item, table));
	}
	lrg_command_call_return_object(call, object);
}

static void
cmd_spells(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfPlayer *player;
	LfSpellbook *book;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	book = player != NULL ? lf_entity_get_spellbook(LF_ENTITY(player)) : NULL;
	list = json_array_new();
	for (i = 0; book != NULL && i < lf_spellbook_get_count(book); i++) {
		LfEffectBundleSettings *spell = lf_spellbook_get_spell(book, i);
		JsonObject *entry;

		if (spell == NULL)
			continue;
		entry = json_object_new();
		json_object_set_int_member(entry, "index", i);
		json_object_set_string_member(entry, "name", spell->name != NULL ? spell->name : "");
		json_object_set_int_member(entry, "cost", lf_player_actions_get_spell_cost(session, spell));
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "spells", list);
	if (player != NULL)
		json_object_set_int_member(object, "magicka", lf_entity_get_magicka(LF_ENTITY(player)));
	lrg_command_call_return_object(call, object);
}

static JsonObject *
waypoint_json(LfQuestWaypoint *waypoint)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_int_member(object, "quest", (gint64)waypoint->uid);
	json_object_set_string_member(object, "step",
	                              lf_enum_to_nick(LF_TYPE_QUEST_WAYPOINT_STEP, (gint)waypoint->step));
	if (waypoint->label != NULL)
		json_object_set_string_member(object, "label", waypoint->label);
	if (waypoint->objective != NULL)
		json_object_set_string_member(object, "objective", waypoint->objective);
	if (waypoint->has_position) {
		json_object_set_object_member(object, "position", lf_control_point_json(waypoint->position));
		json_object_set_double_member(object, "distance", (gdouble)waypoint->distance);
	}
	json_object_set_int_member(object, "map_x", waypoint->map_x);
	json_object_set_int_member(object, "map_y", waypoint->map_y);
	return object;
}

static void
cmd_quests(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autofree guint64 *uids = NULL;
	LfSession *session;
	LfQuestMachine *machine;
	LfQuestGuidance *guidance;
	JsonObject *object;
	JsonArray *list;
	guint n_uids = 0;
	guint i;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	machine = lf_session_get_quest_machine(session);
	guidance = lf_quest_guidance_get_for_session(session);
	list = json_array_new();
	if (machine != NULL)
		uids = lf_quest_machine_get_quest_uids(machine, &n_uids);
	for (i = 0; i < n_uids; i++) {
		LfQuest *quest = lf_quest_machine_get_quest(machine, uids[i]);
		g_autoptr(GPtrArray) log = NULL;
		JsonObject *entry;

		entry = json_object_new();
		json_object_set_int_member(entry, "uid", (gint64)uids[i]);
		json_object_set_string_member(entry, "name", quest != NULL && lf_quest_get_name(quest) != NULL
		                                             ? lf_quest_get_name(quest) : "");
		if (quest != NULL && lf_quest_get_display_name(quest) != NULL)
			json_object_set_string_member(entry, "title", lf_quest_get_display_name(quest));
		json_object_set_string_member(entry, "status",
		                              lf_enum_to_nick(LF_TYPE_QUEST_STATUS,
		                                              (gint)lf_quest_machine_get_status(machine, uids[i])));
		/* the newest journal lines tell what to do */
		log = lf_quest_machine_get_log(machine, uids[i]);
		if (log != NULL && log->len > 0) {
			LfQuestLogEntry *last = g_ptr_array_index(log, log->len - 1);

			if (last->lines != NULL) {
				g_autofree gchar *text = g_strjoinv(" ", last->lines);

				json_object_set_string_member(entry, "journal", text);
			}
		}
		if (guidance != NULL) {
			g_autoptr(LfQuestWaypoint) waypoint = lf_quest_guidance_get_waypoint(guidance, uids[i]);

			if (waypoint != NULL)
				json_object_set_object_member(entry, "waypoint", waypoint_json(waypoint));
		}
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "quests", list);
	if (guidance != NULL && lf_quest_guidance_get_focus(guidance) != 0)
		json_object_set_int_member(object, "focus", (gint64)lf_quest_guidance_get_focus(guidance));
	lrg_command_call_return_object(call, object);
}

static void
cmd_map(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfQuestGuidance *guidance;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	object = place_json(session);
	json_object_set_object_member(object, "position", look_json(session));
	guidance = lf_quest_guidance_get_for_session(session);
	if (guidance != NULL) {
		g_autoptr(LfQuestWaypoint) waypoint = lf_quest_guidance_get_waypoint(guidance, 0);

		if (waypoint != NULL)
			json_object_set_object_member(object, "waypoint", waypoint_json(waypoint));
	}
	lrg_command_call_return_object(call, object);
}

static void
cmd_messages(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	gint64 since;

	(void)command;
	since = lrg_command_call_get_int(call, "since", 0);
	lrg_command_call_return_value(call, lf_control_messages_json(self, (guint64)MAX(since, 0),
	                                                             (guint)lrg_command_call_get_int(call, "limit", 50)));
}

static void
cmd_party(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lrg_command_call_return_object(call, members_json(session, FALSE));
}

static void
cmd_roster(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lrg_command_call_return_object(call, members_json(session, TRUE));
}

static void
cmd_time(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	object = time_json(session);
	if (lf_session_get_weather(session) != NULL)
		json_object_set_string_member(object, "weather",
		                              lf_enum_to_nick(LF_TYPE_WEATHER_TYPE,
		                                              (gint)lf_weather_get_weather(lf_session_get_weather(session))));
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* registration                                                          */

static LrgCommand *
add(
	LfControl         *self,
	const gchar       *name,
	const gchar       *summary,
	LrgCommandHandler  handler,
	const gchar       *example
){
	LrgCommand *command;

	command = lrg_command_registry_add(lf_control_get_registry(self), name, "observe", summary, handler,
	                                   self, NULL);
	lrg_command_set_flags(command, LRG_COMMAND_FLAG_READ_ONLY);
	if (example != NULL)
		lrg_command_set_example(command, example);
	return command;
}

void
lf_control_register_observe(LfControl *self)
{
	LrgCommand *command;
	LrgCommandParam *param;
	static const gchar *const filters[] = { "all", "hostile", "people", "players", "loot", NULL };

	command = add(self, "status", "Everything at a glance: character, vitals, position, place, time, weather, "
	              "the nearest units, the target, autoplay, pause and speed", cmd_status, "status");
	lrg_command_set_description(command, "The first call an agent makes.  `nearby` lists the closest units "
	                            "(radius, limit); `message_cursor` is the `since` for `messages`; `windows` "
	                            "says whether a window or message box holds the game (answer -1 closes a box).");
	param = lrg_command_add_param_full(command, "radius", LRG_COMMAND_PARAM_NUMBER, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "metres around the player for the nearby units");
	lrg_command_param_set_range(param, 1.0, 500.0);
	param = lrg_command_add_param_full(command, "limit", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "how many nearby units at most");
	lrg_command_param_set_range(param, 0.0, 200.0);

	add(self, "vitals", "Health, fatigue, magicka and their maximums, dead or alive, the level", cmd_vitals,
	    "vitals");
	add(self, "position", "The player's feet (x, y, z engine metres), look (yaw, pitch) and place", cmd_position,
	    "position");

	command = add(self, "nearby", "Units (foes, people, players) and loot (bodies, treasure) around the player "
	              "with their ids, kinds, reactions, health and distances, nearest first", cmd_nearby,
	              "nearby 20 hostile");
	param = lrg_command_add_param_full(command, "radius", LRG_COMMAND_PARAM_NUMBER, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "metres around the player");
	lrg_command_param_set_range(param, 1.0, 500.0);
	param = lrg_command_add_param_full(command, "filter", LRG_COMMAND_PARAM_STRING, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "which: all, hostile (living foes), people, players, loot");
	lrg_command_param_set_choices(param, filters);
	{
		g_autoptr(JsonNode) all = json_node_new(JSON_NODE_VALUE);

		json_node_set_string(all, "all");
		lrg_command_param_set_default(param, all);
	}
	param = lrg_command_add_param_full(command, "limit", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "how many units at most");
	lrg_command_param_set_range(param, 1.0, 500.0);

	add(self, "inventory", "The items the player carries (uid, name, value, weight, condition, equipped) "
	    "and the gold", cmd_inventory, "inventory");
	add(self, "equipment", "What the player wears and wields, by slot", cmd_equipment, "equipment");
	add(self, "spells", "The spellbook: index, name, cost", cmd_spells, "spells");
	add(self, "quests", "The quest runs: uid, name, status, the newest journal lines and the guidance's next "
	    "step (waypoint)", cmd_quests, "quests");
	add(self, "map", "Where the player is (space, location, region, map pixel) and the focused quest's next "
	    "step", cmd_map, "map");

	command = add(self, "messages", "The message lines (the HUD's) after a cursor; the result's cursor is the "
	              "next `since`", cmd_messages, "messages 0 20");
	param = lrg_command_add_param_full(command, "since", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "the cursor of the last read (0: everything kept)");
	lrg_command_param_set_range(param, 0.0, 9.0e15);
	param = lrg_command_add_param_full(command, "limit", LRG_COMMAND_PARAM_INT, LRG_COMMAND_PARAM_FLAG_NONE,
	                                   "the newest this many");
	lrg_command_param_set_range(param, 1.0, (gdouble)LF_CONTROL_MESSAGE_LOG);

	add(self, "party", "The members of the player's group (online, or bots offline)", cmd_party, "party");
	add(self, "roster", "The other players in sight online", cmd_roster, "roster");
	add(self, "time", "The game date and hour, the session's seconds and ticks, the weather", cmd_time, "time");
}
