/*
 * lf-control.c - the game's command layer and control socket
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  The core: the registry and its socket, the event
 * stream (hook events and message lines turned into JSON), the message
 * log, the tick driver that completes commands that end later (walks,
 * fights, waits), the control layer's own Lua context (the `lua`
 * command), and the windowed polling.  The commands themselves are in
 * lf-control-observe.c, lf-control-act.c and lf-control-session.c.
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "scripting/lf-script-api-private.h"
#include "game/lf-game-private.h"

#include <math.h>
#include <string.h>
#include <unistd.h>

G_DEFINE_FINAL_TYPE(LfControl, lf_control, G_TYPE_OBJECT)

#define SESSION_KEY "lf-control"

enum {
	SIGNAL_WINDOW_REQUEST,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the process's control layer (lf_control_set_default()) */
static LfControl *default_control = NULL;

/* the hook points that become events: point, topic */
static const struct {
	LfHookPoint  point;
	const gchar *topic;
} event_hooks[] = {
	{ LF_HOOK_DAMAGE_APPLIED, "combat" },
	{ LF_HOOK_ENTITY_DIED, "combat" },
	{ LF_HOOK_PLAYER_DIED, "death" },
	{ LF_HOOK_LEVEL_UP, "level-up" },
	{ LF_HOOK_SKILL_RAISED, "level-up" },
	{ LF_HOOK_QUEST_STARTED, "quest" },
	{ LF_HOOK_QUEST_ENDED, "quest" },
	{ LF_HOOK_QUEST_TASK_SET, "quest" },
	{ LF_HOOK_QUEST_MESSAGE, "quest" },
	{ LF_HOOK_SPACE_CHANGED, "location" },
	{ LF_HOOK_LOCATION_ENTER, "location" },
	{ LF_HOOK_LOCATION_EXIT, "location" },
	{ LF_HOOK_CHAT_RECEIVED, "chat" }
};

/* ------------------------------------------------------------------ */
/* helpers shared by the command files                                   */

/* event_hooks' topic of @point, the one table (the MCP server asks too) */
const gchar *
lf_control_hook_point_topic(LfHookPoint point)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(event_hooks); i++)
		if (event_hooks[i].point == point)
			return event_hooks[i].topic;
	return NULL;
}

JsonNode *
lf_control_object_node(JsonObject *object)
{
	JsonNode *node;

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(node, object);
	return node;
}

JsonObject *
lf_control_point_json(const gfloat *point)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_double_member(object, "x", (gdouble)point[0]);
	json_object_set_double_member(object, "y", (gdouble)point[1]);
	json_object_set_double_member(object, "z", (gdouble)point[2]);
	return object;
}

LfSession *
lf_control_require_session(
	LfControl      *self,
	LrgCommandCall *call
){
	LfWorld *world;

	if (self->session == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
		                                  "%s: no game is running", lrg_command_call_get_name(call));
		return NULL;
	}
	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED,
		                                  "%s: the game has not started yet", lrg_command_call_get_name(call));
		return NULL;
	}
	return self->session;
}

/* LF_ERROR -> the command error a caller can act on */
void
lf_control_fail(
	LrgCommandCall *call,
	GError         *error
){
	LrgCommandError code;

	if (error->domain == LRG_COMMAND_ERROR) {
		lrg_command_call_return_error(call, error);
		return;
	}
	code = LRG_COMMAND_ERROR_FAILED;
	if (error->domain == LF_ERROR) {
		switch ((LfError)error->code) {
		case LF_ERROR_NOT_FOUND:
			code = LRG_COMMAND_ERROR_NOT_FOUND;
			break;
		case LF_ERROR_INVALID_DATA:
		case LF_ERROR_CONFIG:
			code = LRG_COMMAND_ERROR_INVALID_PARAMS;
			break;
		case LF_ERROR_NOT_ALLOWED:
			code = LRG_COMMAND_ERROR_REFUSED;
			break;
		case LF_ERROR_UNSUPPORTED:
		case LF_ERROR_NOT_IMPLEMENTED:
			code = LRG_COMMAND_ERROR_UNSUPPORTED;
			break;
		case LF_ERROR_CANCELLED:
			code = LRG_COMMAND_ERROR_CANCELLED;
			break;
		default:
			break;
		}
	}
	lrg_command_call_return_new_error(call, code, "%s", error->message);
	g_error_free(error);
}

JsonObject *
lf_control_entity_json(
	LfEntity     *entity,
	const gfloat *from
){
	JsonObject *object;
	gfloat position[3];
	g_autofree gchar *name = NULL;

	object = json_object_new();
	lf_entity_get_position(entity, position);
	json_object_set_int_member(object, "id", (gint64)lf_entity_get_load_id(entity));
	json_object_set_string_member(object, "kind",
	                              lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(entity)));
	name = g_strdup(lf_entity_get_name(entity));
	json_object_set_string_member(object, "name", name != NULL ? name : "");
	json_object_set_int_member(object, "level", lf_entity_get_level(entity));
	json_object_set_int_member(object, "health", lf_entity_get_health(entity));
	json_object_set_int_member(object, "max_health", lf_entity_get_max_health(entity));
	json_object_set_boolean_member(object, "dead", lf_entity_is_dead(entity));
	if (LF_IS_ENEMY(entity))
		json_object_set_boolean_member(object, "hostile", lf_enemy_is_hostile(LF_ENEMY(entity)));
	json_object_set_object_member(object, "position", lf_control_point_json(position));
	if (from != NULL) {
		gfloat dx = position[0] - from[0];
		gfloat dy = position[1] - from[1];
		gfloat dz = position[2] - from[2];

		json_object_set_double_member(object, "distance", (gdouble)sqrtf(dx * dx + dy * dy + dz * dz));
	}
	return object;
}

JsonObject *
lf_control_unit_json(
	const LfTargetUnit *unit,
	const gfloat       *from
){
	JsonObject *object;

	object = json_object_new();
	json_object_set_int_member(object, "id", (gint64)unit->id);
	json_object_set_string_member(object, "kind", lf_enum_to_nick(LF_TYPE_TARGET_KIND, (gint)unit->kind));
	json_object_set_string_member(object, "name", unit->name != NULL ? unit->name : "");
	json_object_set_string_member(object, "reaction",
	                              lf_enum_to_nick(LF_TYPE_TARGET_REACTION, (gint)unit->reaction));
	json_object_set_boolean_member(object, "dead", unit->dead);
	if (unit->health >= 0.0f)
		json_object_set_double_member(object, "health", (gdouble)unit->health);
	if (unit->level > 0)
		json_object_set_int_member(object, "level", unit->level);
	if (unit->rank != NULL)
		json_object_set_string_member(object, "rank", unit->rank);
	if (unit->realm_id != 0)
		json_object_set_int_member(object, "realm_id", (gint64)unit->realm_id);
	if (unit->party_slot > 0)
		json_object_set_int_member(object, "party_slot", unit->party_slot);
	json_object_set_object_member(object, "position", lf_control_point_json(unit->position));
	if (from != NULL) {
		gfloat dx = unit->position[0] - from[0];
		gfloat dy = unit->position[1] - from[1];
		gfloat dz = unit->position[2] - from[2];

		json_object_set_double_member(object, "distance", (gdouble)sqrtf(dx * dx + dy * dy + dz * dz));
	}
	return object;
}

JsonObject *
lf_control_item_json(
	LfItem       *item,
	LfEquipTable *equipment
){
	JsonObject *object;
	g_autofree gchar *name = NULL;
	LfEquipSlot slot;

	object = json_object_new();
	name = lf_item_get_name(item);
	json_object_set_int_member(object, "uid", (gint64)lf_item_get_uid(item));
	json_object_set_string_member(object, "name", name != NULL ? name : "");
	json_object_set_int_member(object, "value", lf_item_get_value(item));
	json_object_set_double_member(object, "weight", (gdouble)lf_item_get_weight(item));
	json_object_set_int_member(object, "count", lf_item_get_stack_count(item));
	json_object_set_int_member(object, "condition", lf_item_get_condition(item));
	json_object_set_int_member(object, "max_condition", lf_item_get_max_condition(item));
	json_object_set_boolean_member(object, "weapon", lf_item_is_weapon(item));
	json_object_set_boolean_member(object, "quest", lf_item_get_quest_uid(item) != 0);
	slot = equipment != NULL ? lf_equip_table_get_slot(equipment, item) : LF_EQUIP_SLOT_NONE;
	json_object_set_boolean_member(object, "equipped", slot != LF_EQUIP_SLOT_NONE);
	if (slot != LF_EQUIP_SLOT_NONE)
		json_object_set_string_member(object, "slot", lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot));
	return object;
}

guint64
lf_control_parse_id(
	const gchar  *text,
	gchar       **end
){
	const gchar *digits = text[0] == '#' ? text + 1 : text;

	if (digits[0] == '-')
		return (guint64)g_ascii_strtoll(digits, end, 10);
	return g_ascii_strtoull(digits, end, 10);
}

/* the entity a word names: an id, "nearest", "target" or a name part */
LfEntity *
lf_control_find_entity(
	LfSession    *session,
	const gchar  *what,
	gboolean      hostile_only,
	GError      **error
){
	LfEntityManager *entities;
	LfEntity *best;
	gfloat feet[3];
	gfloat best_distance;
	gchar *end;
	guint64 id;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the session has no entities");
		return NULL;
	}
	if (what == NULL || what[0] == '\0')
		what = "nearest";

	/* --- the tab target --- */
	if (g_ascii_strcasecmp(what, "target") == 0) {
		LfTargeting *targeting = lf_targeting_get_for_session(session);
		LfTargetKind kind;

		if (targeting != NULL && lf_targeting_get_target(targeting, &kind, &id) &&
		    kind == LF_TARGET_KIND_ENTITY) {
			best = lf_entity_manager_find(entities, id);
			if (best != NULL)
				return best;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no target");
		return NULL;
	}

	/* --- an id (JSON gives the high load ids as negative int64s) --- */
	id = lf_control_parse_id(what, &end);
	if (end != what && *end == '\0') {
		best = lf_entity_manager_find(entities, id);
		if (best == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no entity %" G_GUINT64_FORMAT, id);
		return best;
	}

	/* --- the nearest living one (of that name) --- */
	lf_session_get_player_position(session, feet);
	best = NULL;
	best_distance = G_MAXFLOAT;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity = lf_entity_manager_get_entity(entities, i);
		gfloat position[3];
		gfloat distance;

		if (entity == NULL || lf_entity_is_dead(entity) ||
		    lf_entity_get_load_id(entity) == LF_ENTITY_PLAYER_LOAD_ID)
			continue;
		if (hostile_only && !lf_control_is_foe(session, entity))
			continue;
		if (g_ascii_strcasecmp(what, "nearest") != 0) {
			g_autofree gchar *name = g_ascii_strdown(lf_entity_get_name(entity) != NULL ?
			                                         lf_entity_get_name(entity) : "", -1);
			g_autofree gchar *needle = g_ascii_strdown(what, -1);

			if (strstr(name, needle) == NULL)
				continue;
		}
		lf_entity_get_position(entity, position);
		distance = (position[0] - feet[0]) * (position[0] - feet[0]) +
		           (position[1] - feet[1]) * (position[1] - feet[1]) +
		           (position[2] - feet[2]) * (position[2] - feet[2]);
		if (distance < best_distance) {
			best_distance = distance;
			best = entity;
		}
	}
	if (best == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no %s%s here", hostile_only ? "foe " : "entity ",
		            g_ascii_strcasecmp(what, "nearest") == 0 ? "" : what);
	return best;
}

gboolean
lf_control_is_foe(
	LfSession *session,
	LfEntity  *entity
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfTargeting *targeting;

	if (entity == NULL || lf_entity_is_dead(entity) || !LF_IS_ENEMY(entity))
		return FALSE;
	if (lf_enemy_is_hostile(LF_ENEMY(entity)))
		return TRUE;
	/* online, a realm foe is a puppet the session does not fight by
	 * itself; the targeting knows it as the realm's hostile unit */
	targeting = lf_targeting_get_for_session(session);
	unit = targeting != NULL ? lf_targeting_find_unit(targeting, LF_TARGET_KIND_ENTITY,
	                                                  lf_entity_get_load_id(entity)) : NULL;
	return unit != NULL && !unit->dead &&
	       (unit->reaction == LF_TARGET_REACTION_HOSTILE ||
	        (unit->realm_id != 0 && unit->reaction != LF_TARGET_REACTION_FRIENDLY));
}

JsonObject *
lf_control_run_slash(
	LfControl    *self,
	const gchar  *line,
	GError      **error
){
	g_autoptr(JsonNode) lines = NULL;
	JsonObject *object;
	guint64 before;

	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no game is running");
		return NULL;
	}
	before = self->message_seq;
	if (!lf_macro_runner_execute(lf_macro_runner_attach(self->session), line, error))
		return NULL;
	/* the lines the command wrote at once; answers from the realm come
	 * later as events (messages, chat) */
	lines = lf_control_messages_json(self, before, LF_CONTROL_MESSAGE_LOG);
	object = json_object_new();
	json_object_set_string_member(object, "command", line);
	json_object_set_array_member(object, "messages",
	                             json_array_ref(json_object_get_array_member(json_node_get_object(lines), "messages")));
	return object;
}

/* ------------------------------------------------------------------ */
/* the message log                                                       */

static void
message_free(gpointer data)
{
	LfControlMessage *message = data;

	g_free(message->text);
	g_free(message);
}

static void
on_session_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	LfControl *self = LF_CONTROL(user_data);
	LfControlMessage *message;
	JsonObject *object;
	g_autoptr(JsonNode) node = NULL;

	if (text == NULL)
		return;
	message = g_new0(LfControlMessage, 1);
	message->seq = ++self->message_seq;
	message->time = lf_session_get_time(session);
	message->text = g_strdup(text);
	g_queue_push_tail(self->messages, message);
	while (g_queue_get_length(self->messages) > LF_CONTROL_MESSAGE_LOG)
		message_free(g_queue_pop_head(self->messages));

	object = json_object_new();
	json_object_set_int_member(object, "seq", (gint64)message->seq);
	json_object_set_double_member(object, "time", message->time);
	json_object_set_string_member(object, "text", text);
	node = lf_control_object_node(object);
	lrg_command_registry_publish(self->registry, "messages", node);
}

JsonNode *
lf_control_messages_json(
	LfControl *self,
	guint64    cursor,
	guint      limit
){
	JsonObject *object;
	JsonArray *lines;
	GList *l;
	guint skip;
	guint count;

	lines = json_array_new();
	/* the newest @limit after @cursor */
	count = 0;
	for (l = self->messages->head; l != NULL; l = l->next)
		if (((LfControlMessage *)l->data)->seq > cursor)
			count++;
	skip = (limit > 0 && count > limit) ? count - limit : 0;
	for (l = self->messages->head; l != NULL; l = l->next) {
		LfControlMessage *message = l->data;
		JsonObject *line;

		if (message->seq <= cursor)
			continue;
		if (skip > 0) {
			skip--;
			continue;
		}
		line = json_object_new();
		json_object_set_int_member(line, "seq", (gint64)message->seq);
		json_object_set_double_member(line, "time", message->time);
		json_object_set_string_member(line, "text", message->text);
		json_array_add_object_element(lines, line);
	}
	object = json_object_new();
	json_object_set_array_member(object, "messages", lines);
	json_object_set_int_member(object, "cursor", (gint64)self->message_seq);
	return lf_control_object_node(object);
}

guint64
lf_control_get_message_seq(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), 0);

	return self->message_seq;
}

/* ------------------------------------------------------------------ */
/* events                                                                */

/* a hook event as an event of its topic: the event's fields as JSON */
static gboolean
on_event_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	LfControl *self = LF_CONTROL(user_data);
	g_autoptr(GVariant) fields = NULL;
	g_autoptr(JsonNode) data = NULL;
	const gchar *topic;
	LfHookPoint point;

	point = lf_hook_event_get_point(event);
	topic = lf_control_hook_point_topic(point);
	if (topic == NULL)
		return FALSE;

	/* combat: only what concerns the player (hits on it, its hits, its kills) */
	if (point == LF_HOOK_DAMAGE_APPLIED &&
	    (guint64)lf_hook_event_get_int(event, "target-load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID &&
	    (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;

	fields = lf_hook_event_to_variant(event);
	data = fields != NULL ? json_gvariant_serialize(fields) : json_node_new(JSON_NODE_OBJECT);
	if (!JSON_NODE_HOLDS_OBJECT(data)) {
		json_node_unref(data);
		data = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(data, json_object_new());
	}
	json_object_set_string_member(json_node_get_object(data), "hook",
	                              lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)point));
	lrg_command_registry_publish(self->registry, topic, data);
	return FALSE;
}

void
lf_control_publish(
	LfControl   *self,
	const gchar *topic,
	JsonNode    *data
){
	g_return_if_fail(LF_IS_CONTROL(self));

	lrg_command_registry_publish(self->registry, topic, data);
}

/* ------------------------------------------------------------------ */
/* pending commands and the tick driver                                  */

static void
pending_free(gpointer data)
{
	LfControlPending *pending = data;

	if (pending->call != NULL) {
		if (pending->cancelled != 0)
			g_signal_handler_disconnect(pending->call, pending->cancelled);
		g_object_unref(pending->call);
	}
	if (pending->source != NULL) {
		if (pending->handler != 0)
			g_signal_handler_disconnect(pending->source, pending->handler);
		g_object_remove_weak_pointer(pending->source, (gpointer *)&pending->source);
	}
	if (pending->data_free != NULL && pending->data != NULL)
		pending->data_free(pending->data);
	g_clear_pointer(&pending->reply, json_node_unref);
	g_free(pending->path);
	g_free(pending);
}

/* stops what a pending entry started (the agent's goal, a latched move) */
static void
pending_stop(
	LfControl        *self,
	LfControlPending *pending
){
	LfAgent *agent;

	if (self->session == NULL)
		return;
	switch (pending->kind) {
	case LF_CONTROL_PENDING_AGENT:
		agent = lf_agent_get_for_session(self->session);
		if (agent != NULL && lf_agent_get_goal(agent) == pending->goal && lf_agent_is_busy(agent))
			lf_agent_stop(agent);
		break;
	case LF_CONTROL_PENDING_ATTACK:
		if (self->actor != NULL)
			lf_actor_engage(LF_ACTOR(self->actor), NULL, 0.0f);
		break;
	case LF_CONTROL_PENDING_MOVE:
		lf_session_set_player_input(self->session, NULL);
		break;
	case LF_CONTROL_PENDING_REST:
		if (lf_session_get_rest(self->session) != NULL && lf_rest_is_resting(lf_session_get_rest(self->session)))
			lf_rest_cancel(lf_session_get_rest(self->session));
		break;
	default:
		break;
	}
}

/* a caller cancelled (the socket's peer went away, call.cancel) */
static void
on_pending_cancelled(
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = LF_CONTROL(user_data);
	guint i;

	for (i = 0; i < self->pending->len; i++) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i);

		if (pending->call == call && !pending->finished) {
			pending->finished = TRUE;
			pending_stop(self, pending);
		}
	}
}

LfControlPending *
lf_control_pending_new(
	LfControl            *self,
	LfControlPendingKind  kind,
	LrgCommandCall       *call,
	gdouble               timeout
){
	LfControlPending *pending;

	pending = g_new0(LfControlPending, 1);
	pending->kind = kind;
	pending->call = g_object_ref(call);
	pending->cancelled = g_signal_connect(call, "cancelled", G_CALLBACK(on_pending_cancelled), self);
	pending->started = self->session != NULL ? lf_session_get_time(self->session) : 0.0;
	pending->deadline = timeout > 0.0 ? pending->started + timeout : 0.0;
	return pending;
}

void
lf_control_add_pending(
	LfControl        *self,
	LfControlPending *pending
){
	g_ptr_array_add(self->pending, pending);
}

void
lf_control_replace_pending(
	LfControl            *self,
	LfControlPendingKind  kind
){
	guint i;

	for (i = 0; i < self->pending->len; i++) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i);

		if (pending->kind != kind || pending->finished)
			continue;
		pending->finished = TRUE;
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_CANCELLED,
		                                  "%s: replaced by a newer command",
		                                  lrg_command_call_get_name(pending->call));
	}
}

LfPlayerActor *
lf_control_get_actor(LfControl *self)
{
	if (self->actor == NULL && self->session != NULL)
		self->actor = lf_player_actor_new(self->session);
	return self->actor;
}

/* the result of a finished agent goal */
static void
finish_agent(
	LfControl        *self,
	LfControlPending *pending,
	LfAgent          *agent
){
	JsonObject *object;
	LfAgentStatus status;
	gfloat feet[3];

	status = lf_agent_get_status(agent);
	if (status == LF_AGENT_STATUS_FAILED) {
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_FAILED, "%s: %s",
		                                  lrg_command_call_get_name(pending->call),
		                                  lf_agent_get_message(agent) != NULL ? lf_agent_get_message(agent)
		                                                                      : "failed");
		return;
	}
	if (status == LF_AGENT_STATUS_CANCELLED) {
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_CANCELLED, "%s: stopped",
		                                  lrg_command_call_get_name(pending->call));
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "status", lf_enum_to_nick(LF_TYPE_AGENT_STATUS, (gint)status));
	if (lf_agent_get_message(agent) != NULL)
		json_object_set_string_member(object, "message", lf_agent_get_message(agent));
	json_object_set_int_member(object, "kills", (gint64)(lf_agent_get_kills(agent) - pending->kills));
	json_object_set_int_member(object, "looted", (gint64)(lf_agent_get_looted(agent) - pending->looted));
	lf_session_get_player_position(self->session, feet);
	json_object_set_object_member(object, "position", lf_control_point_json(feet));
	json_object_set_double_member(object, "seconds", lf_session_get_time(self->session) - pending->started);
	lrg_command_call_return_object(pending->call, object);
}

/* one pending entry for one tick; TRUE when it completed */
static gboolean
drive_pending(
	LfControl        *self,
	LfControlPending *pending,
	gdouble           now
){
	LfSession *session = self->session;
	LfAgent *agent;

	/* --- the player died: everything the player was doing ends (an
	 * online answer still comes: the realm's release, a reply) --- */
	if (pending->kind != LF_CONTROL_PENDING_CHECK && lf_session_is_player_dead(session)) {
		pending_stop(self, pending);
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_REFUSED, "%s: the player died",
		                                  lrg_command_call_get_name(pending->call));
		return TRUE;
	}
	if (pending->deadline > 0.0 && now >= pending->deadline && pending->kind != LF_CONTROL_PENDING_WAIT &&
	    pending->kind != LF_CONTROL_PENDING_MOVE) {
		pending_stop(self, pending);
		lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_FAILED, "%s: timed out after %.0f s",
		                                  lrg_command_call_get_name(pending->call), now - pending->started);
		return TRUE;
	}

	switch (pending->kind) {
	case LF_CONTROL_PENDING_AGENT:
		agent = lf_agent_get_for_session(session);
		if (agent == NULL) {
			lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_FAILED, "no agent");
			return TRUE;
		}
		if (lf_agent_get_goal(agent) == pending->goal && lf_agent_get_status(agent) == LF_AGENT_STATUS_RUNNING)
			return FALSE;
		finish_agent(self, pending, agent);
		return TRUE;

	case LF_CONTROL_PENDING_ATTACK: {
		LfEntityManager *entities = lf_session_get_entities(session);
		LfEntity *foe = entities != NULL ? lf_entity_manager_find(entities, pending->target) : NULL;
		LfActor *actor = LF_ACTOR(lf_control_get_actor(self));

		if (foe == NULL || lf_entity_is_dead(foe)) {
			JsonObject *object = json_object_new();

			lf_actor_engage(actor, NULL, 0.0f);
			lf_actor_move_to(actor, NULL, 1.0f, FALSE);
			json_object_set_boolean_member(object, "killed", foe != NULL);
			json_object_set_int_member(object, "target", (gint64)pending->target);
			json_object_set_double_member(object, "seconds", now - pending->started);
			json_object_set_int_member(object, "swings",
			                           (gint64)lf_player_actor_get_swings(LF_PLAYER_ACTOR(actor)));
			lrg_command_call_return_object(pending->call, object);
			return TRUE;
		}
		/* close in when the actor does not do it itself */
		if (lf_actor_get_engaged(actor) != foe)
			lf_actor_engage(actor, foe, 0.0f);
		if (!lf_actor_closes_in(actor)) {
			gfloat position[3];

			lf_entity_get_position(foe, position);
			lf_actor_move_to(actor, position, 1.2f, TRUE);
		}
		lf_actor_tick(actor, lf_session_get_fixed_dt(session) > 0.0 ? lf_session_get_fixed_dt(session)
		                                                             : 1.0 / 60.0);
		return FALSE;
	}

	case LF_CONTROL_PENDING_MOVE:
		if (now >= pending->deadline) {
			JsonObject *object = json_object_new();
			gfloat feet[3];

			lf_session_set_player_input(session, NULL);
			lf_session_get_player_position(session, feet);
			json_object_set_object_member(object, "position", lf_control_point_json(feet));
			lrg_command_call_return_object(pending->call, object);
			return TRUE;
		}
		/* latched every tick, after the keyboard and the agent */
		lf_session_set_player_input(session, &pending->input);
		pending->input.jump = FALSE;
		return FALSE;

	case LF_CONTROL_PENDING_WAIT:
		if (now >= pending->deadline) {
			JsonObject *object = json_object_new();

			json_object_set_double_member(object, "seconds", now - pending->started);
			lrg_command_call_return_object(pending->call, object);
			return TRUE;
		}
		return FALSE;

	case LF_CONTROL_PENDING_REST: {
		LfRest *rest = lf_session_get_rest(session);
		LfPlayer *player = lf_session_get_player(session);

		if (rest != NULL && lf_rest_is_resting(rest))
			return FALSE;
		{
			JsonObject *object = json_object_new();

			json_object_set_double_member(object, "seconds", now - pending->started);
			if (player != NULL) {
				json_object_set_int_member(object, "health", lf_entity_get_health(LF_ENTITY(player)));
				json_object_set_int_member(object, "max_health", lf_entity_get_max_health(LF_ENTITY(player)));
			}
			lrg_command_call_return_object(pending->call, object);
		}
		return TRUE;
	}

	case LF_CONTROL_PENDING_SCREENSHOT:
		/* completed from the drawn frame (poll_frame) */
		return FALSE;

	case LF_CONTROL_PENDING_CHECK:
		return pending->check != NULL ? pending->check(self, pending) : TRUE;

	default:
		return TRUE;
	}
}

/* the late pre-update: drives every pending entry */
static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfControl *self = LF_CONTROL(user_data);
	gdouble now;
	guint i;

	(void)event;
	self->ticked = TRUE;
	if (self->session == NULL || self->driving)
		return FALSE;
	self->driving = TRUE;
	g_object_ref(self);
	now = lf_session_get_time(self->session);
	for (i = 0; i < self->pending->len; i++) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i);

		if (pending->finished || lrg_command_call_is_done(pending->call)) {
			pending->finished = TRUE;
			continue;
		}
		if (drive_pending(self, pending, now))
			pending->finished = TRUE;
	}
	/* drop the finished ones (from the end: indexes stay valid) */
	for (i = self->pending->len; i > 0; i--) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i - 1);

		if (pending->finished)
			g_ptr_array_remove_index(self->pending, i - 1);
	}
	self->driving = FALSE;
	g_object_unref(self);
	return FALSE;
}

/* screenshots: done once the window drew the frame */
static void
check_screenshots(LfControl *self)
{
	guint i;

	for (i = self->pending->len; i > 0; i--) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i - 1);

		if (pending->kind != LF_CONTROL_PENDING_SCREENSHOT || pending->finished)
			continue;
		if (self->game == NULL) {
			lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_UNSUPPORTED,
			                                  "screenshot: the window closed");
			g_ptr_array_remove_index(self->pending, i - 1);
			continue;
		}
		if (lf_game_get_screenshot_pending(self->game))
			continue;
		if (lf_game_get_screenshot_error(self->game) != NULL) {
			lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_FAILED, "screenshot: %s",
			                                  lf_game_get_screenshot_error(self->game));
		} else {
			JsonObject *object = json_object_new();

			json_object_set_string_member(object, "path", pending->path);
			lrg_command_call_return_object(pending->call, object);
		}
		g_ptr_array_remove_index(self->pending, i - 1);
	}
}

/* the windowed frame: the socket is served once per drawn frame */
static gboolean
on_draw_hud(
	LfHookEvent *event,
	gpointer     user_data
){
	LfControl *self = LF_CONTROL(user_data);

	(void)event;
	check_screenshots(self);
	lf_control_poll(self);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the control layer's own Lua context                                   */

/* a GValue as JSON (scripts return numbers, strings, booleans, nil) */
static JsonNode *
value_to_json(const GValue *value)
{
	JsonNode *node;

	node = json_node_new(JSON_NODE_VALUE);
	if (value == NULL || !G_IS_VALUE(value)) {
		json_node_unref(node);
		return json_node_new(JSON_NODE_NULL);
	}
	if (G_VALUE_HOLDS_BOOLEAN(value))
		json_node_set_boolean(node, g_value_get_boolean(value));
	else if (G_VALUE_HOLDS_INT64(value))
		json_node_set_int(node, g_value_get_int64(value));
	else if (G_VALUE_HOLDS_INT(value))
		json_node_set_int(node, g_value_get_int(value));
	else if (G_VALUE_HOLDS_DOUBLE(value)) {
		gdouble d = g_value_get_double(value);

		if (d == floor(d) && fabs(d) < 9.0e15)
			json_node_set_int(node, (gint64)d);
		else
			json_node_set_double(node, d);
	} else if (G_VALUE_HOLDS_STRING(value))
		json_node_set_string(node, g_value_get_string(value) != NULL ? g_value_get_string(value) : "");
	else {
		GValue text = G_VALUE_INIT;

		g_value_init(&text, G_TYPE_STRING);
		if (g_value_transform(value, &text) && g_value_get_string(&text) != NULL)
			json_node_set_string(node, g_value_get_string(&text));
		else {
			json_node_unref(node);
			node = json_node_new(JSON_NODE_NULL);
		}
		g_value_unset(&text);
	}
	return node;
}

JsonNode *
lf_control_eval_lua(
	LfControl    *self,
	const gchar  *code,
	GError      **error
){
	LrgScriptingManager *manager;
	g_autofree gchar *chunk = NULL;
	GValue result = G_VALUE_INIT;
	JsonNode *node;

	manager = lrg_scripting_manager_get_default();
	if (!lrg_scripting_manager_is_available(manager, LRG_SCRIPT_LANGUAGE_LUA)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "Lua scripting is not available in this build");
		return NULL;
	}
	if (self->lua == NULL) {
		LrgScripting *scripting;
		LfScriptApi *api;

		scripting = lrg_scripting_manager_create_context(manager, LRG_SCRIPT_LANGUAGE_LUA);
		if (scripting == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "cannot create a Lua context");
			return NULL;
		}
		api = lf_script_api_new(self->hooks, self->config, LF_CONTROL_LUA_OWNER);
		if (self->session != NULL)
			lf_script_api_set_session(api, self->session);
		if (self->game != NULL)
			lf_script_api_set_game(api, self->game);
		if (!lf_script_api_install(api, scripting, error)) {
			g_object_unref(api);
			g_object_unref(scripting);
			return NULL;
		}
		self->lua = scripting;
		self->lua_api = api;
	}

	/* the snippet is a function body: `return lf.player.health()` */
	chunk = g_strdup_printf("function __lf_control_eval()\n%s\nend\n", code);
	if (!lrg_scripting_load_string(LRG_SCRIPTING(self->lua), "control", chunk, error))
		return NULL;
	if (!lrg_scripting_call_function(LRG_SCRIPTING(self->lua), "__lf_control_eval", &result, 0, NULL, error))
		return NULL;
	node = value_to_json(&result);
	if (G_IS_VALUE(&result))
		g_value_unset(&result);
	return node;
}

LfModHost *
lf_control_ensure_mod_host(LfControl *self)
{
	if (self->mods == NULL) {
		self->mods = lf_mod_host_new(self->config, self->hooks, NULL);
		if (self->session != NULL)
			lf_mod_host_set_session(self->mods, self->session);
		if (self->game != NULL)
			lf_mod_host_set_game(self->mods, self->game);
	}
	return self->mods;
}

/* ------------------------------------------------------------------ */
/* the object                                                            */

static void
disconnect_session(LfControl *self)
{
	guint i;

	if (self->session == NULL)
		return;
	/* pending calls cannot finish without their game */
	for (i = 0; i < self->pending->len; i++) {
		LfControlPending *pending = g_ptr_array_index(self->pending, i);

		if (!pending->finished && !lrg_command_call_is_done(pending->call))
			lrg_command_call_return_new_error(pending->call, LRG_COMMAND_ERROR_CANCELLED,
			                                  "%s: the game ended", lrg_command_call_get_name(pending->call));
	}
	g_ptr_array_set_size(self->pending, 0);
	if (self->message_handler != 0)
		g_signal_handler_disconnect(self->session, self->message_handler);
	self->message_handler = 0;
	if (g_object_get_data(G_OBJECT(self->session), SESSION_KEY) == self)
		g_object_set_data(G_OBJECT(self->session), SESSION_KEY, NULL);
	g_clear_object(&self->actor);
	if (self->headless_game != NULL) {
		lf_game_stop_headless(self->headless_game);
		if (self->game == self->headless_game) {
			g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
			self->game = NULL;
		}
		g_clear_object(&self->headless_game);
	}
	g_clear_object(&self->session);
}

static void
lf_control_dispose(GObject *object)
{
	LfControl *self = LF_CONTROL(object);

	lf_control_close(self);
	disconnect_session(self);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, LF_CONTROL_OWNER);
		/* the Lua context's handlers (its script API's bookkeeping and
		 * the lf.on() a snippet made) hold the API: let go of them first,
		 * or the API, the context and their hooks outlive the control */
		lf_hook_bus_disconnect_owner(self->hooks, LF_CONTROL_LUA_OWNER);
	}
	if (self->game != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = NULL;
	}
	if (default_control == self)
		default_control = NULL;
	g_clear_object(&self->lua_api);
	g_clear_object(&self->lua);
	g_clear_object(&self->mods);

	G_OBJECT_CLASS(lf_control_parent_class)->dispose(object);
}

static void
lf_control_finalize(GObject *object)
{
	LfControl *self = LF_CONTROL(object);

	g_clear_object(&self->server);
	g_clear_object(&self->registry);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);
	g_free(self->instance);
	g_queue_free_full(self->messages, message_free);
	g_ptr_array_unref(self->pending);

	G_OBJECT_CLASS(lf_control_parent_class)->finalize(object);
}

static void
lf_control_class_init(LfControlClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = lf_control_dispose;
	object_class->finalize = lf_control_finalize;

	/**
	 * LfControl::window-request:
	 * @self: the control layer
	 * @action: "focus", "raise", "geometry" or "info"
	 * @call: (type GObject.Object): the command's #LrgCommandCall (its
	 *   parameters: x, y, width, height for geometry)
	 *
	 * A `window.*` command, before the game does it itself: a layout
	 * manager (the multibox layouts on gowl, U22.3) completes @call and
	 * returns %TRUE to take it over.
	 *
	 * Returns: %TRUE when the handler completed the call
	 */
	signals[SIGNAL_WINDOW_REQUEST] = g_signal_new("window-request", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, g_signal_accumulator_true_handled, NULL, NULL,
		G_TYPE_BOOLEAN, 2, G_TYPE_STRING, G_TYPE_OBJECT);
}

static void
lf_control_init(LfControl *self)
{
	self->messages = g_queue_new();
	self->pending = g_ptr_array_new_with_free_func(pending_free);
	self->registry = lrg_command_registry_new();
}

gboolean
lf_control_emit_window_request(
	LfControl      *self,
	const gchar    *action,
	LrgCommandCall *call
){
	gboolean handled = FALSE;

	g_signal_emit(self, signals[SIGNAL_WINDOW_REQUEST], 0, action, call, &handled);
	return handled;
}

/* the event topics (for listings and the reference) */
static void
add_topics(LfControl *self)
{
	lrg_command_registry_add_topic(self->registry, "messages",
		"a message line (the HUD's): seq, time, text");
	lrg_command_registry_add_topic(self->registry, "combat",
		"hits the player gave or took (damage-applied: amount, source, target-load-id, attacker-load-id, "
		"health, max-health, fatal; a god-mode cancel adds god-mode and would-kill, health unchanged) "
		"and deaths (entity-died: load-id, kind, name, killer-load-id)");
	lrg_command_registry_add_topic(self->registry, "death",
		"the player died (player-died: killer-load-id, killer-name, x, y, z)");
	lrg_command_registry_add_topic(self->registry, "level-up",
		"the player gained a level (level-up: level, previous-level) or a skill point (skill-raised)");
	lrg_command_registry_add_topic(self->registry, "quest",
		"quest changes: quest-started, quest-ended, quest-task-set, quest-message (uid, quest, ...)");
	lrg_command_registry_add_topic(self->registry, "location",
		"the player changed place: space-changed (space, previous, location-name, region-name), "
		"location-enter, location-exit");
	lrg_command_registry_add_topic(self->registry, "chat",
		"a chat line reached the log online (chat-received)");
	lrg_command_registry_add_topic(self->registry, "autoplay",
		"autoplay started, changed what it does, or stopped (state, behaviour, activity, reason)");
	lrg_command_registry_add_topic(self->registry, "control",
		"the control layer: paused, resumed, time-scale, quitting");
}

LfControl *
lf_control_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfControl *self;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = g_object_new(LF_TYPE_CONTROL, NULL);
	self->config = g_object_ref(config);
	self->hooks = g_object_ref(hooks);
	add_topics(self);
	lf_control_register_observe(self);
	lf_control_register_act(self);
	lf_control_register_session(self);
	lf_control_register_online(self);
	/* M22 (U22.3): box.* for a --multibox launch */
	lf_control_register_boxes(self);

	/* events and the tick driver live on the bus, like the game's own */
	for (i = 0; i < G_N_ELEMENTS(event_hooks); i++)
		lf_hook_bus_connect_full(hooks, event_hooks[i].point, LF_CONTROL_OWNER, on_event_hook, self, NULL,
		                         LF_HOOK_PRIORITY_LATE + 50);
	lf_hook_bus_connect_full(hooks, LF_HOOK_PRE_UPDATE, LF_CONTROL_OWNER, on_pre_update, self, NULL,
	                         LF_HOOK_PRIORITY_LATE + 20);
	return self;
}

LfControl *
lf_control_get_default(void)
{
	return default_control;
}

void
lf_control_set_default(LfControl *control)
{
	g_return_if_fail(control == NULL || LF_IS_CONTROL(control));

	default_control = control;
}

LfControl *
lf_control_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return g_object_get_data(G_OBJECT(session), SESSION_KEY);
}

LrgCommandRegistry *
lf_control_get_registry(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return self->registry;
}

void
lf_control_set_session(
	LfControl *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_CONTROL(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (self->session == session)
		return;
	disconnect_session(self);
	if (session == NULL)
		return;
	self->session = g_object_ref(session);
	g_object_set_data(G_OBJECT(session), SESSION_KEY, self);
	self->message_handler = g_signal_connect(session, "message", G_CALLBACK(on_session_message), self);
	if (self->lua_api != NULL)
		lf_script_api_set_session(LF_SCRIPT_API(self->lua_api), session);
	if (self->mods != NULL)
		lf_mod_host_set_session(self->mods, session);
	/* the targeting lists the units `nearby` reports */
	lf_targeting_attach(session);
	/* --headless: a game without a window, so the features run (the
	 * online feature: realm, parties, market, finder) as in a window */
	if (self->headless) {
		self->headless_game = lf_game_new_for_session(self->config, self->hooks, session, "librefall");
		lf_game_start_headless(self->headless_game);
		lf_control_set_game(self, self->headless_game);
	}
	lf_autoplay_set_mod_host(lf_autoplay_ensure_for_session(session), self->mods);
}

LfSession *
lf_control_get_session(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return self->session;
}

void
lf_control_set_game(
	LfControl *self,
	LfGame    *game
){
	g_return_if_fail(LF_IS_CONTROL(self));
	g_return_if_fail(game == NULL || LF_IS_GAME(game));

	if (self->game != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
	self->game = game;
	if (game != NULL)
		g_object_add_weak_pointer(G_OBJECT(game), (gpointer *)&self->game);
	if (self->draw_handler == 0 && game != NULL)
		self->draw_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DRAW_HUD, LF_CONTROL_OWNER,
		                                              on_draw_hud, self, NULL, LF_HOOK_PRIORITY_LATE + 50);
	if (self->lua_api != NULL)
		lf_script_api_set_game(LF_SCRIPT_API(self->lua_api), game);
	if (self->mods != NULL && game != NULL)
		lf_mod_host_set_game(self->mods, game);
}

LfGame *
lf_control_get_game(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return self->game;
}

void
lf_control_set_mod_host(
	LfControl *self,
	LfModHost *mods
){
	g_return_if_fail(LF_IS_CONTROL(self));
	g_return_if_fail(mods == NULL || LF_IS_MOD_HOST(mods));

	g_set_object(&self->mods, mods);
	if (self->session != NULL)
		lf_autoplay_set_mod_host(lf_autoplay_ensure_for_session(self->session), mods);
}

void
lf_control_set_headless(
	LfControl *self,
	gboolean   headless
){
	g_return_if_fail(LF_IS_CONTROL(self));

	self->headless = headless;
}

gboolean
lf_control_is_headless(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), FALSE);

	return self->headless;
}

gchar *
lf_control_instance_name(
	LfConfig    *config,
	const gchar *profile
){
	g_autofree gchar *configured = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	g_object_get(config, "control-instance", &configured, NULL);
	if (configured != NULL && configured[0] != '\0')
		return g_steal_pointer(&configured);
	if (profile != NULL && profile[0] != '\0')
		return g_strdup(profile);
	return g_strdup_printf("pid-%d", (gint)getpid());
}

gchar *
lf_control_socket_path(const gchar *instance)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;

	g_return_val_if_fail(instance != NULL && instance[0] != '\0', NULL);

	dir = lrg_control_runtime_dir(LF_CONTROL_APP);
	file = g_strdup_printf("%s.sock", instance);
	return g_build_filename(dir, file, NULL);
}

/* instance names become file names: no separators, no dot files */
static gboolean
instance_is_valid(const gchar *instance)
{
	const gchar *p;

	if (instance == NULL || instance[0] == '\0' || instance[0] == '.' || strlen(instance) > 64)
		return FALSE;
	for (p = instance; *p != '\0'; p++)
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_' && *p != '.')
			return FALSE;
	return TRUE;
}

gboolean
lf_control_listen(
	LfControl    *self,
	const gchar  *instance,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *token = NULL;
	g_autofree gchar *server = NULL;
	LrgControlServer *listening;

	g_return_val_if_fail(LF_IS_CONTROL(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!instance_is_valid(instance)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "control: '%s' is not an instance name (letters, digits, '-', '_', '.')",
		            instance != NULL ? instance : "");
		return FALSE;
	}
	if (self->server != NULL && lrg_control_server_is_listening(self->server)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "control: already listening on %s",
		            lrg_control_server_get_path(self->server));
		return FALSE;
	}
	path = lf_control_socket_path(instance);
	listening = lrg_control_server_new(self->registry);
	g_object_get(self->config, "control-token", &token, NULL);
	lrg_control_server_set_token(listening, token);
	server = g_strdup_printf("librefall %s", lf_get_version());
	lrg_control_server_set_identity(listening, server, instance);
	{
		g_autoptr(JsonObject) info = json_object_new();

		json_object_set_int_member(info, "pid", (gint64)getpid());
		json_object_set_boolean_member(info, "headless", self->headless);
		lrg_control_server_set_info(listening, info);
	}
	if (!lrg_control_server_listen(listening, path, error)) {
		g_object_unref(listening);
		return FALSE;
	}
	g_clear_object(&self->server);
	self->server = listening;
	g_free(self->instance);
	self->instance = g_strdup(instance);
	g_debug("control: listening on %s", path);
	return TRUE;
}

const gchar *
lf_control_get_socket_path(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return self->server != NULL ? lrg_control_server_get_path(self->server) : NULL;
}

const gchar *
lf_control_get_instance(LfControl *self)
{
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return self->server != NULL && lrg_control_server_is_listening(self->server) ? self->instance : NULL;
}

guint
lf_control_poll(LfControl *self)
{
	guint handled;

	g_return_val_if_fail(LF_IS_CONTROL(self), 0);

	if (self->polling)
		return 0;
	/* M22 (U22.2 seam): the thread's default main context too, at most
	 * 64 dispatches a frame: the MCP server (its transports are GIO async
	 * there) answers while the session is paused and every drawn frame
	 * of a windowed game, not only from the ticks' pre-update.  The one
	 * dispatcher (lf-game.c) refuses re-entry, so a request that steps
	 * the game cannot dispatch from inside itself */
	self->polling = TRUE;
	lf_game_dispatch_main_context();
	self->polling = FALSE;
	if (self->server == NULL)
		return 0;
	self->polling = TRUE;
	handled = lrg_control_server_poll(self->server);
	self->polling = FALSE;
	return handled;
}

gboolean
lf_control_run_headless(
	LfControl  *self,
	guint       frames,
	GError    **error
){
	gint64 next;
	gint64 step_us;
	gdouble dt;
	guint i;

	g_return_val_if_fail(LF_IS_CONTROL(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "headless: no game to run");
		return FALSE;
	}
	/* fixed ticks: the same simulation whatever the machine's load */
	dt = lf_session_get_fixed_dt(self->session);
	if (dt <= 0.0) {
		dt = 1.0 / 60.0;
		lf_session_set_fixed_dt(self->session, dt);
	}
	step_us = (gint64)(dt * G_USEC_PER_SEC);
	next = g_get_monotonic_time();
	for (i = 0; frames == 0 || i < frames; i++) {
		gint64 now;

		if (lf_session_get_quit_requested(self->session, NULL))
			break;
		/* the socket, and what is ready on the main context (worker
		 * threads' results such as the realm connection's GTask, the
		 * MCP transports): lf_control_poll() dispatches it once */
		lf_control_poll(self);
		lf_session_step(self->session, dt);

		/* --- real time: wait for the frame's end --- */
		next += step_us;
		now = g_get_monotonic_time();
		if (next > now)
			g_usleep((gulong)(next - now));
		else if (now - next > G_USEC_PER_SEC)
			next = now;
	}
	/* the last replies (quit's own) go out before the socket closes */
	lf_control_poll(self);
	g_debug("headless: the loop ended after %u frame(s)", i);
	return TRUE;
}

void
lf_control_close(LfControl *self)
{
	g_return_if_fail(LF_IS_CONTROL(self));

	if (self->session != NULL && lf_autoplay_get_for_session(self->session) != NULL &&
	    lf_autoplay_is_running(lf_autoplay_get_for_session(self->session)))
		lf_autoplay_stop(lf_autoplay_get_for_session(self->session), "the game ended");
	if (self->server != NULL)
		lrg_control_server_close(self->server);
}

JsonNode *
lf_control_call_sync(
	LfControl    *self,
	const gchar  *name,
	JsonObject   *params,
	GError      **error
){
	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	return lrg_command_registry_call_sync(self->registry, name, params, error);
}

gchar *
lf_control_run_line(
	LfControl    *self,
	const gchar  *line,
	GError      **error
){
	g_autoptr(LrgCommandCall) call = NULL;
	g_autoptr(JsonNode) result = NULL;
	g_autoptr(JsonGenerator) generator = NULL;

	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);
	g_return_val_if_fail(line != NULL, NULL);

	call = lrg_command_registry_invoke_line(self->registry, line, "script");
	if (!lrg_command_call_is_done(call)) {
		lrg_command_call_cancel(call);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s ends later; call it over the socket", lrg_command_call_get_name(call));
		return NULL;
	}
	result = lrg_command_call_propagate(call, error);
	if (result == NULL)
		return NULL;
	generator = json_generator_new();
	json_generator_set_root(generator, result);
	return json_generator_to_data(generator, NULL);
}

/* ------------------------------------------------------------------ */
/* the generated reference                                               */

gchar *
lf_control_generate_reference(LfControl *self)
{
	g_autoptr(GPtrArray) commands = NULL;
	g_auto(GStrv) topics = NULL;
	GString *org;
	const gchar *group = NULL;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_CONTROL(self), NULL);

	commands = lrg_command_registry_list(self->registry, FALSE);
	org = g_string_new(NULL);
	g_string_append(org,
		"#+title: Control commands\n"
		"#+description: Every command of the control layer (the socket, librefallctl, MCP): group, help, "
		"parameters and examples; generated by make regen from the command registry\n"
		"#+authors: Zach Podbielniak\n"
		"#+categories: librefall control reference\n"
		"#+created: 2026-10-19T17:00:00-04:00\n"
		"#+updated: 2026-10-19T17:00:00-04:00\n"
		"#+version: 0.1.0\n\n"
		"Generated by =make regen= (=librefall --generate-control-reference=) from the command registry; "
		"do not edit.  See [[file:protocol.org][protocol.org]] for how to call them and "
		"[[file:architecture.org][architecture.org]] for how they run.\n\n");
	for (i = 0; i < commands->len; i++) {
		LrgCommand *command = g_ptr_array_index(commands, i);
		GPtrArray *params = lrg_command_get_params(command);
		LrgCommandFlags flags = lrg_command_get_flags(command);

		if (g_strcmp0(group, lrg_command_get_group(command)) != 0) {
			group = lrg_command_get_group(command);
			g_string_append_printf(org, "* %s\n\n", group != NULL ? group : "other");
		}
		g_string_append_printf(org, "** =%s=\n\n%s%s\n", lrg_command_get_name(command),
		                       lrg_command_get_summary(command) != NULL ? lrg_command_get_summary(command) : "",
		                       (flags & LRG_COMMAND_FLAG_ASYNC) ? "  Completes when it ends (async)." : "");
		if (flags & LRG_COMMAND_FLAG_READ_ONLY)
			g_string_append(org, "Read only.\n");
		if (flags & LRG_COMMAND_FLAG_DESTRUCTIVE)
			g_string_append(org, "Destructive.\n");
		if (lrg_command_get_description(command) != NULL)
			g_string_append_printf(org, "\n%s\n", lrg_command_get_description(command));
		if (params->len > 0) {
			g_string_append(org, "\n| Parameter | Type | Required | Default | Description |\n"
			                     "|-----------+------+----------+---------+-------------|\n");
			for (j = 0; j < params->len; j++) {
				LrgCommandParam *param = g_ptr_array_index(params, j);
				g_autofree gchar *def = NULL;
				g_autofree gchar *type = NULL;
				const gchar *const *choices = lrg_command_param_get_choices(param);
				GEnumClass *types;

				if (lrg_command_param_get_default(param) != NULL) {
					g_autoptr(JsonGenerator) generator = json_generator_new();

					json_generator_set_root(generator, lrg_command_param_get_default(param));
					def = json_generator_to_data(generator, NULL);
				}
				types = g_type_class_ref(LRG_TYPE_COMMAND_PARAM_TYPE);
				type = g_strdup(g_enum_get_value(types, (gint)lrg_command_param_get_param_type(param))->value_nick);
				g_type_class_unref(types);
				if (choices != NULL) {
					g_autofree gchar *list = g_strjoinv(", ", (gchar **)choices);

					g_free(type);
					type = g_strdup_printf("%s", list);
				}
				g_string_append_printf(org, "| =%s= | %s | %s | %s | %s |\n", lrg_command_param_get_name(param),
				                       type, lrg_command_param_is_required(param) ? "yes" : "no",
				                       def != NULL ? def : "",
				                       lrg_command_param_get_description(param) != NULL
				                       ? lrg_command_param_get_description(param) : "");
			}
		}
		if (lrg_command_get_example(command) != NULL)
			g_string_append_printf(org, "\n#+begin_src sh\nlibrefallctl %s\n#+end_src\n",
			                       lrg_command_get_example(command));
		g_string_append(org, "\n");
	}

	/* --- the events --- */
	topics = lrg_command_registry_list_topics(self->registry);
	g_string_append(org, "* Events\n\nSubscribe with =librefallctl subscribe TOPIC...= "
	                     "(=events.subscribe= on the socket).\n\n"
	                     "| Topic | Carries |\n|-------+---------|\n");
	for (i = 0; topics[i] != NULL; i++)
		g_string_append_printf(org, "| =%s= | %s |\n", topics[i],
		                       lrg_command_registry_get_topic_description(self->registry, topics[i]));
	return g_string_free(org, FALSE);
}
