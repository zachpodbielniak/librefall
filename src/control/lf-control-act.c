/*
 * lf-control-act.c - the control layer's "act" commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  What a player does, as commands: walk somewhere
 * (the agent's walker: paths, doors, getting unstuck), move and turn,
 * jump, activate, attack one foe until it dies, fight and loot what is
 * around, target, cast, equip, use items, loot, talk and ask, buy, sell
 * and repair, travel, rest and wait, save and load, accept a quest,
 * run a macro, a Lua snippet or a script, set an option, answer a
 * message box, come back after a death, start a new game.  Commands that take time
 * (walk-to, approach, follow-waypoint, attack, fight, loot-all, exit,
 * move, rest, wait) are async: they complete when they end, fail with
 * a message, or are cancelled by a newer command of the same kind.
 * Nothing teleports.
 */

#include "librefall.h"
#include "control/lf-control-private.h"
#include "scripting/lf-script-api-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

#define CTL(user_data) LF_CONTROL(user_data)

/* the loot reach without an id, metres (lf.player.loot's) */
#define LOOT_REACH (2.5f)

/* the jump's latch, seconds */
#define JUMP_SECONDS (0.2)

/* ------------------------------------------------------------------ */
/* helpers                                                               */

static gboolean
fail_if_dead(
	LfSession      *session,
	LrgCommandCall *call
){
	if (!lf_session_is_player_dead(session))
		return FALSE;
	lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: the player is dead",
	                                  lrg_command_call_get_name(call));
	return TRUE;
}

/* the session of a command that changes the game: alive, a game running */
static LfSession *
acting_session(
	LfControl      *self,
	LrgCommandCall *call
){
	LfSession *session;

	session = lf_control_require_session(self, call);
	if (session == NULL || fail_if_dead(session, call))
		return NULL;
	return session;
}

/* looks from the eye at @target */
static void
face_point(
	LfSession    *session,
	const gfloat *target
){
	LfPlayerMotor *motor;
	gfloat eye[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	motor = lf_session_get_player_motor(session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
	} else {
		lf_session_get_player_position(session, eye);
		eye[1] += LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
	}
	dx = (gdouble)(target[0] - eye[0]);
	dy = (gdouble)(target[1] - eye[1]);
	dz = (gdouble)(target[2] - eye[2]);
	if (fabs(dx) + fabs(dz) < 1e-4)
		return;
	lf_session_set_player_look(session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
}

/* a person by load id or name (the nearest of that name) */
static LfNpc *
find_npc(
	LfSession    *session,
	const gchar  *what,
	GError      **error
){
	LfNpcManager *npcs;
	LfNpc *best = NULL;
	gfloat feet[3];
	gfloat best_distance = G_MAXFLOAT;
	gchar *end;
	guint64 id;
	guint i;

	npcs = lf_session_get_npcs(session);
	if (npcs == NULL || what == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is nobody here");
		return NULL;
	}
	id = lf_control_parse_id(what, &end);
	if (end != what && *end == '\0') {
		best = lf_npc_manager_find(npcs, id);
		if (best == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no person %" G_GUINT64_FORMAT, id);
		return best;
	}
	lf_session_get_player_position(session, feet);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		g_autofree gchar *name = NULL;
		g_autofree gchar *needle = NULL;
		gfloat position[3];
		gfloat distance;

		if (npc == NULL)
			continue;
		name = g_ascii_strdown(lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : "", -1);
		needle = g_ascii_strdown(what, -1);
		if (g_ascii_strcasecmp(what, "nearest") != 0 && strstr(name, needle) == NULL)
			continue;
		lf_npc_get_position(npc, position);
		distance = (position[0] - feet[0]) * (position[0] - feet[0]) +
		           (position[2] - feet[2]) * (position[2] - feet[2]);
		if (distance < best_distance) {
			best_distance = distance;
			best = npc;
		}
	}
	if (best == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "nobody called '%s' is here", what);
	return best;
}

/* a static door is approached this far in front of its face (metres) */
#define APPROACH_DOOR_OUT (0.8f)

/*
 * where @what is: an entity (foe, ally), a person, a scene object (a
 * door, a lever) by load id, or "waypoint" (the focused quest's next
 * position)
 */
static gboolean
resolve_point(
	LfSession    *session,
	const gchar  *what,
	gfloat       *out,
	GError      **error
){
	LfEntity *entity;
	LfNpc *npc;
	LfWorld *world;
	LfScriptObjectRef ref;
	gchar *end;
	guint64 id;

	if (g_ascii_strcasecmp(what, "waypoint") == 0) {
		LfQuestGuidance *guidance = lf_quest_guidance_get_for_session(session);
		g_autoptr(LfQuestWaypoint) waypoint = guidance != NULL ? lf_quest_guidance_get_waypoint(guidance, 0) : NULL;

		if (waypoint == NULL || !waypoint->has_position) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no quest waypoint here");
			return FALSE;
		}
		memcpy(out, waypoint->position, sizeof(gfloat) * 3);
		return TRUE;
	}
	entity = lf_control_find_entity(session, what, FALSE, NULL);
	if (entity != NULL) {
		lf_entity_get_position(entity, out);
		return TRUE;
	}
	npc = find_npc(session, what, NULL);
	if (npc != NULL) {
		lf_npc_get_position(npc, out);
		return TRUE;
	}
	id = lf_control_parse_id(what, &end);
	world = lf_session_get_world(session);
	if (end != what && *end == '\0' && world != NULL && lf_script_world_find_object(world, id, &ref)) {
		gfloat centre[3];
		gfloat normal[3];
		guint k;

		/* M24: a static door (a house's, the dungeon's exit) is walked
		 * to in front of it, on the side its normal faces, as arrivals
		 * are placed: the centre of its trigger box lies in the wall or
		 * inside, metres off the street, and a walk there climbed the
		 * house (Daggerfall's streets, "approach: stuck") */
		if (lf_scene_object_get_kind(ref.object) == LF_SCENE_OBJECT_KIND_STATIC_DOOR &&
		    lf_scene_object_get_static_door_world(ref.object, centre, normal)) {
			for (k = 0; k < 3; k++)
				out[k] = centre[k] + ref.origin[k] + normal[k] * APPROACH_DOOR_OUT;
			return TRUE;
		}
		lf_script_object_center(&ref, out);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "nothing called '%s' is here", what);
	return FALSE;
}

/* starts an agent goal's pending entry (after the goal started) */
static void
agent_pending(
	LfControl      *self,
	LrgCommandCall *call,
	LfAgent        *agent,
	gdouble         timeout
){
	LfControlPending *pending;

	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_AGENT, call, timeout);
	pending->goal = lf_agent_get_goal(agent);
	pending->kills = lf_agent_get_kills(agent);
	pending->looted = lf_agent_get_looted(agent);
	lf_control_add_pending(self, pending);
}

/* an agent ready for a new goal: older agent commands end as replaced */
static LfAgent *
fresh_agent(
	LfControl      *self,
	LfSession      *session,
	LrgCommandCall *call
){
	LfAgent *agent;

	lf_control_replace_pending(self, LF_CONTROL_PENDING_AGENT);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	agent = lf_agent_ensure_for_session(session);
	lf_agent_set_timeout(agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT));
	if (lrg_command_call_has_param(call, "run"))
		lf_agent_set_running(agent, lrg_command_call_get_boolean(call, "run", TRUE));
	return agent;
}

/* ------------------------------------------------------------------ */
/* movement                                                              */

static void
cmd_walk_to(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;
	gfloat point[3];

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	point[0] = (gfloat)lrg_command_call_get_double(call, "x", 0.0);
	point[1] = (gfloat)lrg_command_call_get_double(call, "y", 0.0);
	point[2] = (gfloat)lrg_command_call_get_double(call, "z", 0.0);
	agent = fresh_agent(self, session, call);
	if (!lf_agent_goto(agent, point, (gfloat)lrg_command_call_get_double(call, "tolerance", 1.0), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_approach(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;
	gfloat point[3];

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	if (!resolve_point(session, lrg_command_call_get_string(call, "what"), point, &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent = fresh_agent(self, session, call);
	if (!lf_agent_goto(agent, point, (gfloat)lrg_command_call_get_double(call, "tolerance", 1.6), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_follow_waypoint(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	agent = fresh_agent(self, session, call);
	if (!lf_agent_goto_waypoint(agent, (guint64)lrg_command_call_get_int(call, "quest", 0), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_exit(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	agent = fresh_agent(self, session, call);
	if (!lf_agent_exit(agent, lrg_command_call_get_boolean(call, "town", FALSE), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_move(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfControlPending *pending;
	LfSession *session;
	const gchar *direction;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_AGENT);
	agent = lf_agent_get_for_session(session);
	if (agent != NULL && lf_agent_is_busy(agent))
		lf_agent_stop(agent);

	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_MOVE, call,
	                                 lrg_command_call_get_double(call, "seconds", 1.0));
	direction = lrg_command_call_get_string(call, "direction");
	if (g_strcmp0(direction, "forward") == 0)
		pending->input.forward = 1.0f;
	else if (g_strcmp0(direction, "back") == 0)
		pending->input.forward = -1.0f;
	else if (g_strcmp0(direction, "left") == 0)
		pending->input.right = -1.0f;
	else if (g_strcmp0(direction, "right") == 0)
		pending->input.right = 1.0f;
	else if (g_strcmp0(direction, "up") == 0)
		pending->input.up = 1.0f;
	else if (g_strcmp0(direction, "down") == 0)
		pending->input.up = -1.0f;
	pending->input.run = lrg_command_call_get_boolean(call, "run", FALSE);
	pending->input.sneak = lrg_command_call_get_boolean(call, "sneak", FALSE);
	lf_control_add_pending(self, pending);
}

static void
cmd_jump(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfControlPending *pending;
	LfSession *session;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_MOVE, call, JUMP_SECONDS);
	pending->input.jump = TRUE;
	pending->input.jump_held = TRUE;
	pending->input.forward = lrg_command_call_get_boolean(call, "forward", FALSE) ? 1.0f : 0.0f;
	lf_control_add_pending(self, pending);
}

static void
cmd_turn(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	JsonObject *object;
	gfloat yaw;
	gfloat pitch;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lf_session_get_player_look(session, &yaw, &pitch);
	yaw = (gfloat)fmod((gdouble)yaw + lrg_command_call_get_double(call, "degrees", 0.0), 360.0);
	if (yaw < 0.0f)
		yaw += 360.0f;
	lf_session_set_player_look(session, yaw, pitch);
	object = json_object_new();
	json_object_set_double_member(object, "yaw", (gdouble)yaw);
	json_object_set_double_member(object, "pitch", (gdouble)pitch);
	lrg_command_call_return_object(call, object);
}

static void
cmd_look(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	JsonObject *object;
	gfloat yaw;
	gfloat pitch;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lf_session_get_player_look(session, &yaw, &pitch);
	yaw = (gfloat)fmod(lrg_command_call_get_double(call, "yaw", (gdouble)yaw), 360.0);
	if (yaw < 0.0f)
		yaw += 360.0f;
	pitch = (gfloat)lrg_command_call_get_double(call, "pitch", (gdouble)pitch);
	lf_session_set_player_look(session, yaw, pitch);
	object = json_object_new();
	json_object_set_double_member(object, "yaw", (gdouble)yaw);
	json_object_set_double_member(object, "pitch", (gdouble)pitch);
	lrg_command_call_return_object(call, object);
}

static void
cmd_face(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	gfloat point[3];
	gfloat yaw;
	gfloat pitch;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	if (!resolve_point(session, lrg_command_call_get_string(call, "what"), point, &error)) {
		lf_control_fail(call, error);
		return;
	}
	point[1] += 0.9f;   /* the chest, not the feet */
	face_point(session, point);
	lf_session_get_player_look(session, &yaw, &pitch);
	object = json_object_new();
	json_object_set_double_member(object, "yaw", (gdouble)yaw);
	json_object_set_double_member(object, "pitch", (gdouble)pitch);
	lrg_command_call_return_object(call, object);
}

static void
cmd_stop(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfSession *session;
	LfAgent *agent;
	LfTargeting *targeting;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	lf_control_replace_pending(self, LF_CONTROL_PENDING_AGENT);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_ATTACK);
	agent = lf_agent_get_for_session(session);
	if (agent != NULL && lf_agent_is_busy(agent))
		lf_agent_stop(agent);
	if (lf_control_get_actor(self) != NULL) {
		lf_actor_engage(LF_ACTOR(lf_control_get_actor(self)), NULL, 0.0f);
		lf_actor_move_to(LF_ACTOR(lf_control_get_actor(self)), NULL, 1.0f, FALSE);
	}
	targeting = lf_targeting_get_for_session(session);
	if (targeting != NULL)
		lf_targeting_stop_attack(targeting, "stopped");
	lf_session_set_player_input(session, NULL);
	lrg_command_call_return_value(call, NULL);
}

/* ------------------------------------------------------------------ */
/* the world                                                             */

static JsonObject *
outcome_json(const LfActivationResult *result)
{
	JsonObject *object;

	object = json_object_new();
	json_object_set_string_member(object, "outcome",
	                              lf_enum_to_nick(LF_TYPE_ACTIVATION_OUTCOME, (gint)result->outcome));
	json_object_set_boolean_member(object, "hit", result->hit);
	if (result->hit) {
		json_object_set_double_member(object, "distance", (gdouble)result->distance);
		json_object_set_int_member(object, "object", (gint64)result->object_load_id);
		json_object_set_string_member(object, "object_kind",
		                              lf_enum_to_nick(LF_TYPE_SCENE_OBJECT_KIND, (gint)result->object_kind));
	}
	return object;
}

/* sets the flag a click's npc-activated (the click went unconsumed) */
static void
on_npc_activated_flag(
	gpointer data,
	LfNpc   *npc,
	gint     service
){
	(void)npc;
	(void)service;
	*(gboolean *)data = TRUE;
}

static void
cmd_activate(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfActivationResult result;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	memset(&result, 0, sizeof(result));
	if (lrg_command_call_has_param(call, "id")) {
		LfScriptObjectRef ref;
		LfActivation *activation;
		const gchar *what = lrg_command_call_get_string(call, "id");
		gchar *end;
		guint64 id;

		id = lf_control_parse_id(what, &end);
		if (end == what || *end != '\0' ||
		    !lf_script_world_find_object(lf_session_get_world(session), id, &ref)) {
			/* a person: clicked as the player clicks them (M24): the
			 * NPC manager's click in talk mode, which a quest waiting for
			 * "clicked npc" or a mod consumes; unconsumed, the talk opens
			 * (the windows' npc-activated handler, else here) */
			LfNpc *npc = find_npc(session, what, NULL);

			if (npc != NULL && lf_session_get_npcs(session) != NULL) {
				JsonObject *object;
				gboolean activated = FALSE;
				gulong handler;

				handler = g_signal_connect_swapped(lf_session_get_npcs(session), "npc-activated",
				                                   G_CALLBACK(on_npc_activated_flag), &activated);
				if (!lf_npc_manager_click(lf_session_get_npcs(session), session, npc, LF_ACTIVATION_MODE_TALK,
				                          &error)) {
					g_signal_handler_disconnect(lf_session_get_npcs(session), handler);
					if (error == NULL)
						error = g_error_new(LF_ERROR, LF_ERROR_FAILED, "activate: %s does not answer",
						                    lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : what);
					lf_control_fail(call, error);
					return;
				}
				g_signal_handler_disconnect(lf_session_get_npcs(session), handler);
				if (activated && lf_session_get_talk(session) != NULL &&
				    lf_talk_manager_get_npc(lf_session_get_talk(session)) != npc &&
				    !lf_talk_manager_begin(lf_session_get_talk(session), npc, &error)) {
					lf_control_fail(call, error);
					return;
				}
				object = json_object_new();
				json_object_set_string_member(object, "outcome", activated ? "talk" : "clicked");
				json_object_set_string_member(object, "person", lf_npc_get_name(npc));
				lrg_command_call_return_object(call, object);
				return;
			}
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND,
			                                  "activate: nothing with id %s here", what);
			return;
		}
		activation = lf_session_get_activation(session);
		if (activation == NULL) {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "activate: no activation");
			return;
		}
		/* look at it first, as a player clicking it does */
		{
			gfloat center[3];

			lf_script_object_center(&ref, center);
			face_point(session, center);
		}
		if (!lf_activation_activate_object(activation, ref.object, &result, &error)) {
			lf_control_fail(call, error);
			return;
		}
	} else if (!lf_session_activate(session, &result, &error)) {
		lf_control_fail(call, error);
		return;
	}
	lrg_command_call_return_object(call, outcome_json(&result));
}

/* ------------------------------------------------------------------ */
/* combat                                                                */

static void
cmd_attack(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfControlPending *pending;
	LfSession *session;
	LfEntity *foe;
	LfTargeting *targeting;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	foe = lf_control_find_entity(session, lrg_command_call_get_string(call, "target"), TRUE, &error);
	if (foe == NULL) {
		lf_control_fail(call, error);
		return;
	}
	/* one fight at a time; the agent stops walking */
	lf_control_replace_pending(self, LF_CONTROL_PENDING_ATTACK);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_AGENT);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	agent = lf_agent_get_for_session(session);
	if (agent != NULL && lf_agent_is_busy(agent))
		lf_agent_stop(agent);

	/* the tab target follows, as a player's click on the foe does */
	targeting = lf_targeting_attach(session);
	lf_targeting_set_target(targeting, LF_TARGET_KIND_ENTITY, lf_entity_get_load_id(foe));

	pending = lf_control_pending_new(self, LF_CONTROL_PENDING_ATTACK, call,
	                                 lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT));
	pending->target = lf_entity_get_load_id(foe);
	lf_actor_engage(LF_ACTOR(lf_control_get_actor(self)), foe, 0.0f);
	lf_control_add_pending(self, pending);
}

static void
cmd_fight(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	agent = fresh_agent(self, session, call);
	if (!lf_agent_fight(agent, (gfloat)lrg_command_call_get_double(call, "radius", LF_AGENT_FIGHT_RADIUS), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_loot_all(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	LfAgent *agent;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	agent = fresh_agent(self, session, call);
	if (!lf_agent_loot(agent, (gfloat)lrg_command_call_get_double(call, "radius", LF_AGENT_LOOT_RADIUS), &error)) {
		lf_control_fail(call, error);
		return;
	}
	agent_pending(self, call, agent, lrg_command_call_get_double(call, "timeout", LF_CONTROL_DEFAULT_TIMEOUT) + 1.0);
}

static void
cmd_target(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfSession *session;
	LfTargeting *targeting;
	const gchar *what;
	gfloat feet[3];
	gboolean ok;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	targeting = lf_targeting_attach(session);
	what = lrg_command_call_get_string(call, "what");
	if (what == NULL) {
		/* no argument: what is targeted now */
		lrg_command_call_return_object(call, lf_control_target_json(session));
		return;
	}
	if (g_strcmp0(what, "clear") == 0) {
		lf_targeting_clear_target(targeting);
		lrg_command_call_return_value(call, NULL);
		return;
	}
	if (g_strcmp0(what, "next") == 0 || g_strcmp0(what, "previous") == 0) {
		ok = lf_targeting_cycle(targeting, LF_TARGET_FILTER_HOSTILE, g_strcmp0(what, "previous") == 0);
	} else if (g_strcmp0(what, "friend") == 0) {
		ok = lf_targeting_cycle(targeting, LF_TARGET_FILTER_FRIENDLY, FALSE);
	} else {
		LfEntity *entity = lf_control_find_entity(session, what, FALSE, NULL);

		if (entity != NULL) {
			ok = lf_targeting_set_target(targeting, LF_TARGET_KIND_ENTITY, lf_entity_get_load_id(entity));
		} else {
			LfNpc *npc = find_npc(session, what, NULL);

			if (npc != NULL) {
				ok = lf_targeting_set_target(targeting, LF_TARGET_KIND_NPC, lf_npc_get_load_id(npc));
			} else {
				/* a macro token: focus, party1, a player's name */
				g_autoptr(LfTargetUnit) resolved = lf_targeting_resolve(targeting, what);

				ok = resolved != NULL && lf_targeting_set_target(targeting, resolved->kind, resolved->id);
			}
		}
	}
	if (!ok) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "target: no '%s' to target", what);
		return;
	}
	lf_session_get_player_position(session, feet);
	unit = lf_targeting_get_target_unit(targeting);
	if (unit == NULL) {
		lrg_command_call_return_value(call, NULL);
		return;
	}
	lrg_command_call_return_object(call, lf_control_unit_json(unit, feet));
}

static void
cmd_auto_attack(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfTargeting *targeting;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	targeting = lf_targeting_attach(session);
	if (lrg_command_call_get_boolean(call, "on", TRUE)) {
		if (!lf_targeting_start_attack(targeting, &error)) {
			lf_control_fail(call, error);
			return;
		}
	} else {
		lf_targeting_stop_attack(targeting, "stopped");
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "auto_attack", lf_targeting_is_attacking(targeting));
	lrg_command_call_return_object(call, object);
}

static void
cmd_swing(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfMelee *melee;
	gint direction = LF_SWING_DIRECTION_DOWN;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	melee = lf_session_get_melee(session);
	if (melee == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "swing: no melee");
		return;
	}
	if (lrg_command_call_has_param(call, "direction") &&
	    !lf_enum_from_nick(LF_TYPE_SWING_DIRECTION, lrg_command_call_get_string(call, "direction"), &direction)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
		                                  "swing: unknown direction '%s'", lrg_command_call_get_string(call, "direction"));
		return;
	}
	if (!lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	object = json_object_new();
	json_object_set_boolean_member(object, "swung", lf_melee_attack(melee, (LfSwingDirection)direction));
	lrg_command_call_return_object(call, object);
}

static void
cmd_cast(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfEffectBundleSettings *spell;
	const gchar *what;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	what = lrg_command_call_get_string(call, "spell");
	spell = lf_player_actions_find_spell(session, what);
	if (spell == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "cast: the player has no spell '%s'", what);
		return;
	}
	if (lrg_command_call_has_param(call, "target")) {
		gfloat point[3];

		if (!resolve_point(session, lrg_command_call_get_string(call, "target"), point, &error)) {
			lf_control_fail(call, error);
			return;
		}
		point[1] += 0.9f;
		face_point(session, point);
	}
	if (!lf_player_actions_cast_spell(session, spell, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "spell", spell->name != NULL ? spell->name : what);
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* items                                                                 */

static LfItem *
carried(
	LfSession      *session,
	LrgCommandCall *call
){
	const gchar *what = lrg_command_call_get_string(call, "item");
	LfItem *item;

	item = lf_player_actions_find_item(session, what);
	if (item == NULL)
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "%s: the player carries no '%s'",
		                                  lrg_command_call_get_name(call), what);
	return item;
}

static void
cmd_equip(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) unequipped = NULL;
	LfSession *session;
	LfPlayer *player;
	LfEquipTable *table;
	LfItem *item;
	JsonObject *object;
	gboolean on;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (item = carried(session, call)) == NULL)
		return;
	player = lf_session_get_player(session);
	table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (table == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "equip: there is no player");
		return;
	}
	on = g_strcmp0(lrg_command_get_name(command), "equip") == 0;
	object = json_object_new();
	if (on)
		json_object_set_boolean_member(object, "done", lf_equip_table_equip(table, item, &unequipped));
	else
		json_object_set_boolean_member(object, "done", lf_equip_table_unequip(table, item));
	lf_player_actions_notify_inventory(session, on ? "equip" : "unequip", item);
	json_object_set_object_member(object, "item", lf_control_item_json(item, table));
	lrg_command_call_return_object(call, object);
}

static void
cmd_use_item(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autofree gchar *name = NULL;
	GError *error = NULL;
	LfSession *session;
	LfItem *item;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (item = carried(session, call)) == NULL)
		return;
	name = lf_item_get_name(item);
	if (!lf_player_actions_use_item(session, item, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "used", name != NULL ? name : "");
	lrg_command_call_return_object(call, object);
}

static void
cmd_loot(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfLootSystem *loot;
	LfContainer *container = NULL;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	loot = lf_session_get_loot(session);
	if (loot == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "loot: the session has no loot");
		return;
	}
	if (lrg_command_call_has_param(call, "id")) {
		container = lf_loot_system_find(loot, (guint64)lrg_command_call_get_int(call, "id", 0));
	} else {
		gfloat feet[3];
		gfloat best;
		guint i;

		/* the nearest body or treasure pile within reach (never shop
		 * shelves: a crime; never dropped items: the player's own) */
		lf_session_get_player_position(session, feet);
		best = LOOT_REACH;
		for (i = 0; i < lf_loot_system_get_count(loot); i++) {
			LfContainer *candidate = lf_loot_system_get_container(loot, i);
			LfContainerKind kind;
			gfloat position[3];
			gfloat distance;

			kind = candidate != NULL ? lf_container_get_kind(candidate) : LF_CONTAINER_KIND_SHOP_SHELVES;
			if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
				continue;
			/* an emptied body is nothing to loot */
			if (lf_container_get_items(candidate) == NULL ||
			    lf_item_collection_get_count(lf_container_get_items(candidate)) == 0)
				continue;
			lf_container_get_position(candidate, position);
			distance = sqrtf((position[0] - feet[0]) * (position[0] - feet[0]) +
			                 (position[2] - feet[2]) * (position[2] - feet[2]));
			if (distance <= best) {
				best = distance;
				container = candidate;
			}
		}
	}
	if (container == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND,
		                                  "loot: nothing to loot here (walk within %.1f m, or give an id)",
		                                  (gdouble)LOOT_REACH);
		return;
	}
	object = json_object_new();
	json_object_set_int_member(object, "container", (gint64)lf_container_get_load_id(container));
	json_object_set_int_member(object, "taken", (gint64)lf_loot_system_take_all(loot, container));
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* people and shops                                                      */

static void
cmd_talk(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfNpc *npc;
	gfloat position[3];
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	npc = find_npc(session, lrg_command_call_get_string(call, "person"), &error);
	if (npc == NULL || lf_session_get_talk(session) == NULL) {
		if (error == NULL)
			error = g_error_new(LF_ERROR, LF_ERROR_UNSUPPORTED, "talk: no conversations here");
		lf_control_fail(call, error);
		return;
	}
	lf_npc_get_position(npc, position);
	position[1] += 1.6f;
	face_point(session, position);
	if (!lf_talk_manager_begin(lf_session_get_talk(session), npc, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "person", lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : "");
	json_object_set_int_member(object, "id", (gint64)lf_npc_get_load_id(npc));
	lrg_command_call_return_object(call, object);
}

/*
 * every topic of the open conversation (one question or all).
 * lf_talk_manager_get_topics() owns its topics and frees them with the
 * array.  Copying the pointers out and then dropping that array left
 * topics and ask reading freed captions (Forgejo #8).  The elements are
 * stolen, so the array returned here owns them.
 */
static GPtrArray *
all_topics(
	LfTalkManager *talk,
	gint           only
){
	g_autoptr(GEnumClass) questions = NULL;
	GPtrArray *all;
	guint i;

	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_talk_topic_free);
	questions = (GEnumClass *)g_type_class_ref(LF_TYPE_TALK_QUESTION);
	for (i = 0; i < questions->n_values; i++) {
		g_autoptr(GPtrArray) topics = NULL;
		gint question;

		question = questions->values[i].value;
		if (question == LF_TALK_QUESTION_NONE || (only >= 0 && question != only))
			continue;
		topics = lf_talk_manager_get_topics(talk, (LfTalkQuestion)question);
		/* extend_and_steal frees the source array after moving its elements */
		if (topics != NULL)
			g_ptr_array_extend_and_steal(all, (GPtrArray *)g_steal_pointer(&topics));
	}
	return all;
}

static void
cmd_topics(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) topics = NULL;
	LfSession *session;
	JsonObject *object;
	JsonArray *list;
	gint only = -1;
	guint i;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	if (lf_session_get_talk(session) == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "topics: no conversation");
		return;
	}
	if (lrg_command_call_has_param(call, "question") &&
	    !lf_enum_from_nick(LF_TYPE_TALK_QUESTION, lrg_command_call_get_string(call, "question"), &only)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS, "topics: unknown question '%s'",
		                                  lrg_command_call_get_string(call, "question"));
		return;
	}
	topics = all_topics(lf_session_get_talk(session), only);
	list = json_array_new();
	for (i = 0; i < topics->len; i++) {
		const LfTalkTopic *topic = g_ptr_array_index(topics, i);

		if (topic->caption != NULL)
			json_array_add_string_element(list, topic->caption);
	}
	object = json_object_new();
	json_object_set_array_member(object, "topics", list);
	lrg_command_call_return_object(call, object);
}

static void
cmd_ask(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) topics = NULL;
	g_autofree gchar *answer = NULL;
	GError *error = NULL;
	LfSession *session;
	const LfTalkTopic *found = NULL;
	const gchar *caption;
	gint tone = LF_TALK_TONE_NORMAL;
	JsonObject *object;
	guint i;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	if (lf_session_get_talk(session) == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "ask: no conversation");
		return;
	}
	if (lrg_command_call_has_param(call, "tone") &&
	    !lf_enum_from_nick(LF_TYPE_TALK_TONE, lrg_command_call_get_string(call, "tone"), &tone)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS, "ask: unknown tone '%s'",
		                                  lrg_command_call_get_string(call, "tone"));
		return;
	}
	caption = lrg_command_call_get_string(call, "topic");
	topics = all_topics(lf_session_get_talk(session), -1);
	for (i = 0; i < topics->len && found == NULL; i++) {
		const LfTalkTopic *topic = g_ptr_array_index(topics, i);

		if (topic->caption != NULL && g_ascii_strcasecmp(topic->caption, caption) == 0)
			found = topic;
	}
	if (found == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "ask: no topic '%s' (see topics)",
		                                  caption);
		return;
	}
	answer = lf_talk_manager_ask(lf_session_get_talk(session), found, (LfTalkTone)tone, &error);
	if (answer == NULL) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "answer", answer);
	lrg_command_call_return_object(call, object);
}

/* the shop of the building the player is in */
static LfShop *
current_shop(
	LfSession      *session,
	LrgCommandCall *call
){
	LfShop *shop;
	gint key;

	key = lf_economy_current_building_key(session);
	shop = key != LF_BUILDING_KEY_NONE && lf_session_get_economy(session) != NULL
	       ? lf_economy_get_shop(lf_session_get_economy(session), key) : NULL;
	if (shop == NULL)
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "%s: the player is not in a shop",
		                                  lrg_command_call_get_name(call));
	return shop;
}

static void
cmd_shop(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfSession *session;
	LfShop *shop;
	LfItemCollection *stock;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (shop = current_shop(session, call)) == NULL)
		return;
	stock = lf_shop_get_stock(shop, session);
	list = json_array_new();
	for (i = 0; stock != NULL && i < lf_item_collection_get_count(stock); i++)
		json_array_add_object_element(list, lf_control_item_json(lf_item_collection_get_item(stock, i), NULL));
	object = json_object_new();
	json_object_set_array_member(object, "stock", list);
	lrg_command_call_return_object(call, object);
}

static void
cmd_buy(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) basket = NULL;
	GError *error = NULL;
	LfSession *session;
	LfShop *shop;
	LfItemCollection *stock;
	const gchar *what;
	gint64 count;
	JsonObject *object;
	guint i;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (shop = current_shop(session, call)) == NULL)
		return;
	what = lrg_command_call_get_string(call, "item");
	count = lrg_command_call_get_int(call, "count", 1);
	stock = lf_shop_get_stock(shop, session);
	basket = g_ptr_array_new();
	for (i = 0; stock != NULL && i < lf_item_collection_get_count(stock) && basket->len < (guint)count; i++) {
		LfItem *item = lf_item_collection_get_item(stock, i);
		g_autofree gchar *uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(item));
		g_autofree gchar *name = lf_item_get_name(item);

		if (g_strcmp0(uid, what[0] == '#' ? what + 1 : what) == 0 ||
		    (name != NULL && g_ascii_strcasecmp(name, what) == 0))
			g_ptr_array_add(basket, item);
	}
	if (basket->len == 0) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "buy: the shop has no '%s'", what);
		return;
	}
	if (!lf_shop_buy(shop, session, basket, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_int_member(object, "bought", basket->len);
	json_object_set_int_member(object, "gold", lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session))));
	lrg_command_call_return_object(call, object);
}

static void
cmd_sell(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) basket = NULL;
	GError *error = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (shop = current_shop(session, call)) == NULL || (item = carried(session, call)) == NULL)
		return;
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, item);
	if (!lf_shop_sell(shop, session, basket, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "sold", TRUE);
	json_object_set_int_member(object, "gold", lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session))));
	lrg_command_call_return_object(call, object);
}

static void
cmd_repair(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL || (shop = current_shop(session, call)) == NULL || (item = carried(session, call)) == NULL)
		return;
	if (!lf_shop_repair(shop, session, item, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "repairing", TRUE);
	json_object_set_int_member(object, "gold", lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session))));
	lrg_command_call_return_object(call, object);
}

/* ------------------------------------------------------------------ */
/* time, travel and the game                                             */

static void
cmd_travel(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_auto(GStrv) words = NULL;
	GError *error = NULL;
	LfTravelOptions options;
	LfTravelResult result;
	LfSession *session;
	JsonObject *object;
	guint i;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	lf_travel_options_init(&options);
	lf_travel_fill_player_options(lf_travel_get_for_session(session), session, &options);
	words = g_strsplit(lrg_command_call_has_param(call, "options") ? lrg_command_call_get_string(call, "options") : "",
	                   ",", -1);
	for (i = 0; words[i] != NULL; i++) {
		g_strstrip(words[i]);
		if (words[i][0] == '\0')
			continue;
		if (g_ascii_strcasecmp(words[i], "fast") == 0)
			options.speed_cautious = FALSE;
		else if (g_ascii_strcasecmp(words[i], "cautious") == 0)
			options.speed_cautious = TRUE;
		else if (g_ascii_strcasecmp(words[i], "camp") == 0)
			options.sleep_inn = FALSE;
		else if (g_ascii_strcasecmp(words[i], "inn") == 0)
			options.sleep_inn = TRUE;
		else if (g_ascii_strcasecmp(words[i], "foot") == 0)
			options.travel_ship = FALSE;
		else if (g_ascii_strcasecmp(words[i], "ship") == 0)
			options.travel_ship = TRUE;
		else {
			lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
			                                  "travel: unknown option '%s' (fast, cautious, camp, inn, foot, ship)",
			                                  words[i]);
			return;
		}
	}
	memset(&result, 0, sizeof(result));
	if (!lf_travel_to_place(lf_travel_get_for_session(session), session,
	                        lrg_command_call_get_string(call, "region"), lrg_command_call_get_string(call, "place"),
	                        &options, &result, &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "interrupted", result.interrupted);
	{
		LfLocation *location = lf_world_get_location(lf_session_get_world(session));

		if (location != NULL)
			json_object_set_string_member(object, "location", lf_location_get_name(location));
	}
	lrg_command_call_return_object(call, object);
}

static void
cmd_rest(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	gint mode = LF_REST_MODE_FOR_HOURS;

	(void)command;
	session = acting_session(self, call);
	if (session == NULL)
		return;
	if (lrg_command_call_has_param(call, "mode") &&
	    !lf_enum_from_nick(LF_TYPE_REST_MODE, lrg_command_call_get_string(call, "mode"), &mode)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS, "rest: unknown mode '%s'",
		                                  lrg_command_call_get_string(call, "mode"));
		return;
	}
	if (lf_session_get_rest(session) == NULL ||
	    !lf_rest_start(lf_session_get_rest(session), session, (LfRestMode)mode,
	                   (gint)lrg_command_call_get_int(call, "hours", 1), &error)) {
		if (error == NULL)
			error = g_error_new(LF_ERROR, LF_ERROR_UNSUPPORTED, "rest: no resting here");
		lf_control_fail(call, error);
		return;
	}
	lf_control_replace_pending(self, LF_CONTROL_PENDING_REST);
	lf_control_add_pending(self, lf_control_pending_new(self, LF_CONTROL_PENDING_REST, call, 0.0));
}

static void
cmd_wait(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);

	(void)command;
	if (lf_control_require_session(self, call) == NULL)
		return;
	lf_control_add_pending(self, lf_control_pending_new(self, LF_CONTROL_PENDING_WAIT, call,
	                                                    lrg_command_call_get_double(call, "seconds", 1.0)));
}

static void
cmd_save(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	const gchar *slot;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	slot = lrg_command_call_get_string(call, "slot");
	if (!lf_save_game_save(lf_session_get_save_game(session), slot, LF_SAVE_KIND_MANUAL,
	                       lrg_command_call_get_string(call, "description"), &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "slot", slot);
	json_object_set_string_member(object, "directory", lf_save_game_get_directory(lf_session_get_save_game(session)));
	lrg_command_call_return_object(call, object);
}

static void
cmd_load(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfSession *session;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(self, call);
	if (session == NULL)
		return;
	/* nothing in flight survives a load */
	lf_control_replace_pending(self, LF_CONTROL_PENDING_AGENT);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_ATTACK);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_MOVE);
	lf_control_replace_pending(self, LF_CONTROL_PENDING_REST);
	if (!lf_save_game_load(lf_session_get_save_game(session), lrg_command_call_get_string(call, "slot"), &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "slot", lrg_command_call_get_string(call, "slot"));
	lrg_command_call_return_object(call, object);
}

static void
cmd_saves(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(GPtrArray) slots = NULL;
	GError *error = NULL;
	LfSession *session;
	JsonObject *object;
	JsonArray *list;
	guint i;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	slots = lf_save_game_list_slots(lf_session_get_save_game(session), &error);
	if (slots == NULL) {
		lf_control_fail(call, error);
		return;
	}
	list = json_array_new();
	for (i = 0; i < slots->len; i++) {
		LfSaveSlotInfo *info = g_ptr_array_index(slots, i);
		JsonObject *entry = json_object_new();

		json_object_set_string_member(entry, "slot", info->slot);
		json_object_set_string_member(entry, "kind", lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)info->kind));
		json_object_set_string_member(entry, "character", info->character_name != NULL ? info->character_name : "");
		json_object_set_int_member(entry, "level", info->level);
		json_object_set_string_member(entry, "location", info->location_name != NULL ? info->location_name : "");
		json_object_set_int_member(entry, "real_time", info->real_time / G_USEC_PER_SEC);
		json_array_add_object_element(list, entry);
	}
	object = json_object_new();
	json_object_set_array_member(object, "saves", list);
	lrg_command_call_return_object(call, object);
}

static void
cmd_quest_accept(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autofree gchar *offer = NULL;
	GError *error = NULL;
	LfSession *session;
	LfQuestSessionWorld *world;
	LfNpc *npc;
	guint64 uid;
	JsonObject *object;

	(void)command;
	session = acting_session(CTL(user_data), call);
	if (session == NULL)
		return;
	world = lf_session_get_quest_world(session);
	npc = find_npc(session, lrg_command_call_get_string(call, "person"), &error);
	if (world == NULL || npc == NULL) {
		if (error == NULL)
			error = g_error_new(LF_ERROR, LF_ERROR_UNSUPPORTED, "quest-accept: no quests here");
		lf_control_fail(call, error);
		return;
	}
	offer = lrg_command_call_has_param(call, "quest") ? g_strdup(lrg_command_call_get_string(call, "quest"))
	                                                   : lf_quest_session_world_get_offer(world, npc, &error);
	if (offer == NULL) {
		if (error == NULL)
			error = g_error_new(LF_ERROR, LF_ERROR_NOT_FOUND, "quest-accept: %s offers no work",
			                    lf_npc_get_name(npc));
		lf_control_fail(call, error);
		return;
	}
	uid = lf_quest_session_world_accept_offer(world, offer, npc, &error);
	if (uid == 0) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_int_member(object, "uid", (gint64)uid);
	json_object_set_string_member(object, "quest", offer);
	lrg_command_call_return_object(call, object);
}

static void
cmd_macro(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	LfMacroRunner *runner;
	JsonObject *object;
	guint task;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	runner = lf_macro_runner_attach(session);
	if (lrg_command_call_has_param(call, "body"))
		task = lf_macro_runner_run_text(runner, "control", lrg_command_call_get_string(call, "body"), NULL, &error);
	else if (lrg_command_call_has_param(call, "name"))
		task = lf_macro_runner_run(runner, lrg_command_call_get_string(call, "name"), &error);
	else {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
		                                  "macro: give a saved macro's name or a body");
		return;
	}
	if (task == 0) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_int_member(object, "task", task);
	lrg_command_call_return_object(call, object);
}

static void
cmd_lua(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	JsonNode *result;
	const gchar *code;

	(void)command;
	code = lrg_command_call_get_string(call, "code");
	/* a bare expression is returned: "lf.player.health()" */
	if (strstr(code, "return") == NULL && strchr(code, '\n') == NULL && strchr(code, '=') == NULL &&
	    !g_str_has_prefix(code, "local ") && !g_str_has_prefix(code, "for ") && !g_str_has_prefix(code, "if ")) {
		g_autofree gchar *wrapped = g_strdup_printf("return %s", code);

		result = lf_control_eval_lua(CTL(user_data), wrapped, &error);
	} else {
		result = lf_control_eval_lua(CTL(user_data), code, &error);
	}
	if (result == NULL) {
		lf_control_fail(call, error);
		return;
	}
	lrg_command_call_return_value(call, result);
}

static void
cmd_run_script(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	g_autofree gchar *owner = NULL;
	GError *error = NULL;
	LfModHost *mods;
	JsonObject *object;

	(void)command;
	if (lf_control_require_session(self, call) == NULL)
		return;
	mods = lf_control_ensure_mod_host(self);
	lf_mod_host_set_session(mods, lf_control_get_session(self));
	/* a script of that name runs again: unload the old one first */
	{
		g_autofree gchar *base = g_path_get_basename(lrg_command_call_get_string(call, "path"));
		g_autofree gchar *old = g_strdup_printf("script:%s", base);

		lf_mod_host_unload_mod(mods, old);
	}
	owner = lf_mod_host_load_script_file(mods, lrg_command_call_get_string(call, "path"), &error);
	if (owner == NULL) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "owner", owner);
	lrg_command_call_return_object(call, object);
}

/* key=value in one argument.  FALSE when there is no '=' or the key is empty. */
static gboolean
split_assignment(
	const gchar  *text,
	gchar       **key,
	gchar       **value
){
	const gchar *eq;

	eq = strchr(text, '=');
	if (eq == NULL || eq == text)
		return FALSE;
	*key = g_strndup(text, (gsize)(eq - text));
	*value = g_strdup(eq + 1);
	return TRUE;
}

static void
cmd_set(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	GError *error = NULL;
	LfConfig *config;
	g_autofree gchar *value = NULL;
	g_autofree gchar *split_key = NULL;
	g_autofree gchar *split_value = NULL;
	JsonObject *object;
	const gchar *key;
	const gchar *setting;
	gboolean is_set;

	(void)command;
	config = self->config;
	is_set = g_strcmp0(lrg_command_call_get_name(call), "set") == 0;
	key = lrg_command_call_get_string(call, "key");
	setting = NULL;
	/* the summary promises key=value; the two-argument form stays */
	if (lrg_command_call_has_param(call, "value"))
		setting = lrg_command_call_get_string(call, "value");
	else if (is_set && key != NULL && split_assignment(key, &split_key, &split_value)) {
		key = split_key;
		setting = split_value;
	} else if (is_set) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_INVALID_PARAMS,
		                                  "set: missing required parameter value");
		return;
	}
	if (setting != NULL && !lf_config_set_from_string(config, key, setting, &error)) {
		lf_control_fail(call, error);
		return;
	}
	value = lf_config_get_value_string(config, key);
	if (value == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "%s: no option %s",
		                                  lrg_command_call_get_name(call), key);
		return;
	}
	object = json_object_new();
	json_object_set_string_member(object, "key", key);
	json_object_set_string_member(object, "value", value);
	lrg_command_call_return_object(call, object);
}

static void
cmd_answer(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	LfControl *self = CTL(user_data);
	LfUiManager *ui;
	JsonObject *object;

	(void)command;
	if (lf_control_get_game(self) == NULL) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_UNSUPPORTED, "answer: no game");
		return;
	}
	ui = lf_game_get_ui(lf_control_get_game(self));
	if (ui == NULL || lf_ui_message_box_get_count(ui) == 0) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_NOT_FOUND, "answer: no message box is showing");
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "answered",
	                               lf_ui_message_box_answer(ui, (gint)lrg_command_call_get_int(call, "button", 0)));
	lrg_command_call_return_object(call, object);
}

static void
cmd_respawn(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	GError *error = NULL;
	LfSession *session;
	JsonObject *object;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	if (!lf_session_is_player_dead(session)) {
		lrg_command_call_return_new_error(call, LRG_COMMAND_ERROR_REFUSED, "respawn: the player is alive");
		return;
	}
	if (!lf_combat_feel_respawn(lf_combat_feel_get_for_session(session), &error)) {
		lf_control_fail(call, error);
		return;
	}
	object = json_object_new();
	json_object_set_boolean_member(object, "alive", !lf_session_is_player_dead(session));
	lrg_command_call_return_object(call, object);
}

/*
 * cmd_new_game:
 * The death screen's way on when nothing is saved (lf_ui_death_screen_advance()):
 * a new game from the configured start.  A headless classic death has no
 * screen to click and no title menu, so this command is that step.  It
 * also starts again while the player is alive.  death.mode is left alone.
 */
static void
cmd_new_game(
	LrgCommand     *command,
	LrgCommandCall *call,
	gpointer        user_data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	GError *error = NULL;
	LfSession *session;
	JsonObject *object;
	const gchar *name;
	const gchar *class_name;
	const gchar *space;

	(void)command;
	session = lf_control_require_session(CTL(user_data), call);
	if (session == NULL)
		return;
	options = lf_new_game_options_new_from_config(lf_session_get_config(session));
	if (!lf_new_game_start(session, options, &error)) {
		lf_control_fail(call, error);
		return;
	}
	name = lf_session_get_player_name(session);
	class_name = lf_session_get_player_class(session);
	space = lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(lf_session_get_world(session)));
	object = json_object_new();
	json_object_set_boolean_member(object, "alive", !lf_session_is_player_dead(session));
	json_object_set_string_member(object, "character", name != NULL ? name : "");
	json_object_set_string_member(object, "class", class_name != NULL ? class_name : "");
	json_object_set_string_member(object, "space", space != NULL ? space : "");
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
	const gchar       *example,
	LrgCommandFlags    flags
){
	LrgCommand *command;

	command = lrg_command_registry_add(lf_control_get_registry(self), name, "act", summary, handler, self, NULL);
	lrg_command_set_flags(command, flags);
	if (example != NULL)
		lrg_command_set_example(command, example);
	return command;
}

static LrgCommandParam *
param(
	LrgCommand          *command,
	const gchar         *name,
	LrgCommandParamType  type,
	gboolean             required,
	const gchar         *description
){
	return lrg_command_add_param_full(command, name, type,
	                                  required ? LRG_COMMAND_PARAM_FLAG_REQUIRED : LRG_COMMAND_PARAM_FLAG_NONE,
	                                  description);
}

static void
timeout_param(LrgCommand *command)
{
	LrgCommandParam *p;

	p = param(command, "timeout", LRG_COMMAND_PARAM_NUMBER, FALSE, "game seconds before it gives up (120)");
	lrg_command_param_set_range(p, 1.0, 86400.0);
}

static void
run_param(LrgCommand *command)
{
	param(command, "run", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "run instead of walking (the agent's default: run)");
}

void
lf_control_register_act(LfControl *self)
{
	LrgCommand *command;
	LrgCommandParam *p;
	static const gchar *const directions[] = { "forward", "back", "left", "right", "up", "down", NULL };
	static const gchar *const rest_modes[] = { "for-hours", "loiter", "until-healed", NULL };

	/* --- movement --- */
	command = add(self, "walk-to", "Walk to a point (x, y, z engine metres) along a path, through doors; "
	              "completes on arrival", cmd_walk_to, "walk-to 12.0 0 4.5", LRG_COMMAND_FLAG_ASYNC);
	param(command, "x", LRG_COMMAND_PARAM_NUMBER, TRUE, "east, metres");
	param(command, "y", LRG_COMMAND_PARAM_NUMBER, TRUE, "up, metres (the walker plans on the ground)");
	param(command, "z", LRG_COMMAND_PARAM_NUMBER, TRUE, "north, metres");
	p = param(command, "tolerance", LRG_COMMAND_PARAM_NUMBER, FALSE, "metres (flat) that count as arrived (1)");
	lrg_command_param_set_range(p, 0.2, 50.0);
	run_param(command);
	timeout_param(command);

	command = add(self, "approach", "Walk to something: an entity or person (id or name), a scene object "
	              "(door, lever) by id, or 'waypoint' (the quest's next step)", cmd_approach,
	              "approach 'Rat'", LRG_COMMAND_FLAG_ASYNC);
	param(command, "what", LRG_COMMAND_PARAM_STRING, TRUE, "an id, a name, 'nearest' or 'waypoint'");
	p = param(command, "tolerance", LRG_COMMAND_PARAM_NUMBER, FALSE, "metres that count as arrived (1.6)");
	lrg_command_param_set_range(p, 0.2, 50.0);
	run_param(command);
	timeout_param(command);

	command = add(self, "follow-waypoint", "Follow a quest's waypoint (the focused one by default) until the "
	              "guidance says 'here'; a step that needs fast travel ends with 'travel: <place>' or "
	              "'travel: <place> @x,y' (pass that to travel)",
	              cmd_follow_waypoint, "follow-waypoint", LRG_COMMAND_FLAG_ASYNC);
	param(command, "quest", LRG_COMMAND_PARAM_INT, FALSE, "a quest uid (0: the focus)");
	run_param(command);
	timeout_param(command);

	command = add(self, "exit", "Leave the dungeon or building on foot (town=true: then walk to the town's "
	              "middle)", cmd_exit, "exit town=true", LRG_COMMAND_FLAG_ASYNC);
	param(command, "town", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "walk on to the middle of the town");
	run_param(command);
	timeout_param(command);

	command = add(self, "move", "Move in a direction for some seconds (forward, back, left, right; up and down "
	              "swimming or levitating)", cmd_move, "move forward 2 run=true", LRG_COMMAND_FLAG_ASYNC);
	p = param(command, "direction", LRG_COMMAND_PARAM_STRING, TRUE, "forward, back, left, right, up, down");
	lrg_command_param_set_choices(p, directions);
	p = param(command, "seconds", LRG_COMMAND_PARAM_NUMBER, FALSE, "how long (1)");
	lrg_command_param_set_range(p, 0.05, 600.0);
	param(command, "run", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "run");
	param(command, "sneak", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "sneak");

	command = add(self, "jump", "Jump (forward=true: a running jump)", cmd_jump, "jump", LRG_COMMAND_FLAG_ASYNC);
	param(command, "forward", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "jump forward");

	command = add(self, "turn", "Turn the look by degrees (positive: right)", cmd_turn, "turn 90",
	              LRG_COMMAND_FLAG_NONE);
	p = param(command, "degrees", LRG_COMMAND_PARAM_NUMBER, TRUE, "degrees to turn");
	lrg_command_param_set_range(p, -3600.0, 3600.0);

	command = add(self, "look", "Set the look: yaw (0 north, 90 east) and pitch (degrees, up positive)",
	              cmd_look, "look 180 0", LRG_COMMAND_FLAG_NONE);
	param(command, "yaw", LRG_COMMAND_PARAM_NUMBER, FALSE, "heading, degrees");
	p = param(command, "pitch", LRG_COMMAND_PARAM_NUMBER, FALSE, "pitch, degrees");
	lrg_command_param_set_range(p, -89.0, 89.0);

	command = add(self, "face", "Look at an entity, a person, an object or the waypoint", cmd_face,
	              "face nearest", LRG_COMMAND_FLAG_NONE);
	param(command, "what", LRG_COMMAND_PARAM_STRING, TRUE, "an id, a name, 'nearest' or 'waypoint'");

	add(self, "stop", "Stop walking, moving, attacking and auto-attack", cmd_stop, "stop", LRG_COMMAND_FLAG_NONE);

	command = add(self, "activate", "Use what is in front (a door, a lever, a chest, a person) or a scene "
	              "object or person by id", cmd_activate, "activate 12345", LRG_COMMAND_FLAG_NONE);
	param(command, "id", LRG_COMMAND_PARAM_STRING, FALSE, "a scene object's or person's load id (or a "
	      "person's name); none: along the look");

	/* --- combat --- */
	command = add(self, "attack", "Attack a foe until it dies: walks to it, faces it, swings (also makes it "
	              "the tab target); completes when it is dead", cmd_attack, "attack nearest",
	              LRG_COMMAND_FLAG_ASYNC);
	param(command, "target", LRG_COMMAND_PARAM_STRING, FALSE, "'nearest' (default), 'target', an id or a name");
	timeout_param(command);

	command = add(self, "fight", "Fight every hostile foe within a radius (the agent's fight); completes when "
	              "none is left", cmd_fight, "fight 20", LRG_COMMAND_FLAG_ASYNC);
	p = param(command, "radius", LRG_COMMAND_PARAM_NUMBER, FALSE, "metres (14)");
	lrg_command_param_set_range(p, 1.0, 200.0);
	run_param(command);
	timeout_param(command);

	command = add(self, "target", "Without an argument: the tab target, the focus and auto-attack; with one, "
	              "set the target: an id or a name, 'nearest', 'next', 'previous', 'friend', a macro unit "
	              "('focus', 'party1'), or 'clear'", cmd_target, "target next", LRG_COMMAND_FLAG_NONE);
	param(command, "what", LRG_COMMAND_PARAM_STRING, FALSE, "what to target");

	command = add(self, "auto-attack", "Start or stop auto-attack on the tab target (combat.tab-targeting)",
	              cmd_auto_attack, "auto-attack on", LRG_COMMAND_FLAG_NONE);
	param(command, "on", LRG_COMMAND_PARAM_BOOLEAN, FALSE, "on (default) or off");

	command = add(self, "swing", "One melee swing along the look (ready the weapon first)", cmd_swing, "swing",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "direction", LRG_COMMAND_PARAM_STRING, FALSE, "a swing direction nick (down by default)");

	command = add(self, "cast", "Cast a spell by name or '#N' (the spellbook's index), aimed at a target "
	              "when given", cmd_cast, "cast 'Fireball' nearest", LRG_COMMAND_FLAG_NONE);
	param(command, "spell", LRG_COMMAND_PARAM_STRING, TRUE, "the spell");
	param(command, "target", LRG_COMMAND_PARAM_STRING, FALSE, "an id, a name or 'nearest'");

	/* --- items --- */
	command = add(self, "equip", "Equip a carried item (uid or name)", cmd_equip, "equip 'Dagger'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	command = add(self, "unequip", "Take off a worn item (uid or name)", cmd_equip, "unequip 'Dagger'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	command = add(self, "use-item", "Use a carried item: drink a potion, read a book, use a magic item",
	              cmd_use_item, "use-item 'Potion of Healing'", LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");

	command = add(self, "loot", "Take everything from a body or pile (by id, else the nearest within 2.5 m)",
	              cmd_loot, "loot", LRG_COMMAND_FLAG_NONE);
	param(command, "id", LRG_COMMAND_PARAM_INT, FALSE, "a container's id (nearby lists them)");

	command = add(self, "loot-all", "Walk to and empty every body and treasure pile within a radius",
	              cmd_loot_all, "loot-all 15", LRG_COMMAND_FLAG_ASYNC);
	p = param(command, "radius", LRG_COMMAND_PARAM_NUMBER, FALSE, "metres (12)");
	lrg_command_param_set_range(p, 1.0, 200.0);
	run_param(command);
	timeout_param(command);

	/* --- people and shops --- */
	command = add(self, "talk", "Start a conversation (id or name)", cmd_talk, "talk 'Lord'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "person", LRG_COMMAND_PARAM_STRING, TRUE, "id or name");
	command = add(self, "topics", "The open conversation's topics (one question: where-is, tell-me-about, ...)",
	              cmd_topics, "topics", LRG_COMMAND_FLAG_READ_ONLY);
	param(command, "question", LRG_COMMAND_PARAM_STRING, FALSE, "a question nick");
	command = add(self, "ask", "Ask about a topic of the open conversation", cmd_ask, "ask 'Work'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "topic", LRG_COMMAND_PARAM_STRING, TRUE, "the topic's caption");
	param(command, "tone", LRG_COMMAND_PARAM_STRING, FALSE, "polite, normal (default) or blunt");
	command = add(self, "quest-accept", "Take the work a person offers (or a named quest)", cmd_quest_accept,
	              "quest-accept 'Guildmaster'", LRG_COMMAND_FLAG_NONE);
	param(command, "person", LRG_COMMAND_PARAM_STRING, TRUE, "the questor: id or name");
	param(command, "quest", LRG_COMMAND_PARAM_STRING, FALSE, "a quest name (default: what they offer)");

	add(self, "shop", "The stock of the shop the player is in", cmd_shop, "shop", LRG_COMMAND_FLAG_READ_ONLY);
	command = add(self, "buy", "Buy from the shop the player is in (uid or name)", cmd_buy, "buy 'Arrow' 20",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	p = param(command, "count", LRG_COMMAND_PARAM_INT, FALSE, "how many (1)");
	lrg_command_param_set_range(p, 1.0, 100.0);
	command = add(self, "sell", "Sell a carried item to the shop the player is in", cmd_sell, "sell 'Ruby'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");
	command = add(self, "repair", "Leave a carried item for repair at the shop the player is in", cmd_repair,
	              "repair 'Longsword'", LRG_COMMAND_FLAG_NONE);
	param(command, "item", LRG_COMMAND_PARAM_STRING, TRUE, "uid or name");

	/* --- time, travel and the game --- */
	command = add(self, "travel", "Fast travel to a place (a region's location, or a map pixel "
	              "@x,y when the name is not a location)", cmd_travel,
	              "travel 'Daggerfall' options=fast,inn", LRG_COMMAND_FLAG_NONE);
	param(command, "place", LRG_COMMAND_PARAM_STRING, TRUE, "a location name, @x,y, or 'name @x,y'");
	param(command, "region", LRG_COMMAND_PARAM_STRING, FALSE, "its region (the current one by default)");
	param(command, "options", LRG_COMMAND_PARAM_STRING, FALSE, "comma separated: fast, cautious, camp, inn, foot, "
	      "ship");

	command = add(self, "rest", "Rest (completes when the rest ends)", cmd_rest, "rest 8 until-healed",
	              LRG_COMMAND_FLAG_ASYNC);
	p = param(command, "hours", LRG_COMMAND_PARAM_INT, FALSE, "hours (1)");
	lrg_command_param_set_range(p, 0.0, 999.0);
	p = param(command, "mode", LRG_COMMAND_PARAM_STRING, FALSE, "for-hours (default), loiter, until-healed");
	lrg_command_param_set_choices(p, rest_modes);

	command = add(self, "wait", "Let game time pass (seconds of simulation); completes then", cmd_wait,
	              "wait 5", LRG_COMMAND_FLAG_ASYNC);
	p = param(command, "seconds", LRG_COMMAND_PARAM_NUMBER, TRUE, "seconds");
	lrg_command_param_set_range(p, 0.0, 86400.0);

	command = add(self, "save", "Save the game into a slot", cmd_save, "save agent-1 'Before the dungeon'",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "slot", LRG_COMMAND_PARAM_STRING, TRUE, "the slot's name");
	param(command, "description", LRG_COMMAND_PARAM_STRING, FALSE, "a player-visible name");
	command = add(self, "load", "Load a save slot over the running game", cmd_load, "load agent-1",
	              LRG_COMMAND_FLAG_DESTRUCTIVE);
	param(command, "slot", LRG_COMMAND_PARAM_STRING, TRUE, "the slot's name");
	add(self, "saves", "The save slots: name, kind, character, level, location, when", cmd_saves, "saves",
	    LRG_COMMAND_FLAG_READ_ONLY);

	command = add(self, "macro", "Run a saved macro (name) or a macro body (body)", cmd_macro,
	              "macro body='/cast Heal'", LRG_COMMAND_FLAG_NONE);
	param(command, "name", LRG_COMMAND_PARAM_STRING, FALSE, "a saved macro's id or name");
	param(command, "body", LRG_COMMAND_PARAM_STRING, FALSE, "a macro body (slash commands, one per line)");

	command = add(self, "lua", "Run Lua with the full lf.* API (a function body; a bare expression is "
	              "returned)", cmd_lua, "lua 'lf.player.health()'", LRG_COMMAND_FLAG_NONE);
	lrg_command_add_param_full(command, "code", LRG_COMMAND_PARAM_STRING,
	                           LRG_COMMAND_PARAM_FLAG_REQUIRED | LRG_COMMAND_PARAM_FLAG_REST, "Lua");

	command = add(self, "run-script", "Load and run a script file (.lua, .py, .js, .c) with the lf.* API; "
	              "a script of that name already loaded is replaced", cmd_run_script, "run-script ~/grind.lua",
	              LRG_COMMAND_FLAG_NONE);
	param(command, "path", LRG_COMMAND_PARAM_STRING, TRUE, "the script's path");

	command = add(self, "set", "Set an option (key=value, or key then value) and read it back", cmd_set,
	              "set death.mode=respawn", LRG_COMMAND_FLAG_NONE);
	param(command, "key", LRG_COMMAND_PARAM_STRING, TRUE, "a dotted option, or key=value");
	lrg_command_add_param_full(command, "value", LRG_COMMAND_PARAM_STRING,
	                           LRG_COMMAND_PARAM_FLAG_REST, "the value, when not given as key=value");
	command = add(self, "get", "Read an option", cmd_set, "get camera.mode", LRG_COMMAND_FLAG_READ_ONLY);
	param(command, "key", LRG_COMMAND_PARAM_STRING, TRUE, "a dotted option");

	command = add(self, "answer", "Answer the message box showing (a quest's question, a confirmation; headless too): a button index, "
	              "-1 dismisses",
	              cmd_answer, "answer 0", LRG_COMMAND_FLAG_NONE);
	p = param(command, "button", LRG_COMMAND_PARAM_INT, TRUE, "the button");
	lrg_command_param_set_range(p, -1.0, 32.0);

	add(self, "respawn", "Come back after a death (death.mode respawn): at the respawn point with the "
	    "death.* penalties", cmd_respawn, "respawn", LRG_COMMAND_FLAG_NONE);
	add(self, "new-game", "Start a new game in this session (the configured start). After a classic "
	    "death with no save, this is how a headless game goes on", cmd_new_game, "new-game",
	    LRG_COMMAND_FLAG_DESTRUCTIVE);
}
