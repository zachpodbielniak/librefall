/*
 * lf-script-api-npc.c - lf.npc.*: the people of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.3 (m6-npcs) owns it.
 *
 *   count() -> int                   people in the active space
 *   id(index) -> string | nil        a person's load id (0 based)
 *   name(load_id) -> string | nil    a person's name
 *   service(load_id) -> string       LfNpcService nick of a person
 *   click(load_id) -> bool           clicks a person as the player would
 *                                    (talk mode)
 *   kind(load_id) -> string          LfNpcKind nick (static, mobile, guard)
 *   faction(load_id) -> int          the person's faction id
 *   building(load_id) -> int         packed building key, -1 outside
 *   race(load_id) -> string          LfRace nick
 *   distance(load_id) -> number      metres from the player's feet
 *   kill(load_id) -> bool            marks the person dead (crimes are the
 *                                    crime system's business)
 *   mobile_count() -> int            townsfolk walking now
 *   max_population() -> int          the most townsfolk the town allows
 *   spawn_guards([count]) -> int     city watch near the player (0 or no
 *                                    count: 2 .. 5); errors outside towns
 *   refresh()                        places the people of the space again
 *   face(load_id) -> true            turns the player to look at a person
 *                                    (level: yaw only, pitch 0)
 *
 * M7 polish (window checks that photograph people):
 *
 *   position(load_id) -> string      "x,y,z", engine space (the feet)
 *   in_sight(load_id) -> bool        nothing of the world's collision
 *                                    lies between the player's eye and
 *                                    the person's head
 *   bearing(load_id) -> number       degrees from the player's view
 *                                    direction to the person, -180 ..
 *                                    180, in the sense of the engine yaw
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"
#include "entity/lf-npc-private.h"

#include <math.h>

/* the person named by argument 0, or NULL with @error set */
static LfNpc *
require_npc(
	LfSession     *session,
	const gchar   *name,
	const GValue  *args,
	GError       **error
){
	LfNpc *npc;
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, 0, &load_id, error))
		return NULL;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no such person", name);
	return npc;
}

static gboolean
host_npc_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.npc.count", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_npc_manager_get_count(lf_session_get_npcs(session)));
	return TRUE;
}

static gboolean
host_npc_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gint index;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.id", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.npc.id", args, 0, &index, error))
		return FALSE;
	npc = index >= 0 ? lf_npc_manager_get_npc(lf_session_get_npcs(session), (guint)index) : NULL;
	if (npc != NULL)
		lf_script_return_load_id(return_value, lf_npc_get_load_id(npc));
	return TRUE;
}

static gboolean
host_npc_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.name", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.name", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc != NULL && lf_npc_get_name(npc) != NULL)
		lf_script_return_string(return_value, lf_npc_get_name(npc));
	return TRUE;
}

static gboolean
host_npc_service(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.service", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.service", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.npc.service: no such person");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_NPC_SERVICE, (gint)lf_npc_get_service(npc)));
	return TRUE;
}

static gboolean
host_npc_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;
	gint mode;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.click", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.npc.click", args, 0, &load_id, error))
		return FALSE;
	/* M7: the activation mode (a "steal" click pickpockets) */
	if (!lf_script_optional_nick("lf.npc.click", LF_TYPE_ACTIVATION_MODE, args, n_args, 1,
	                             (gint)LF_ACTIVATION_MODE_TALK, &mode, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.npc.click: no such person");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_npc_manager_click(lf_session_get_npcs(session), session, npc, (LfActivationMode)mode, error));
	return error == NULL || *error == NULL;
}

static gboolean
host_npc_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.kind", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.kind", args, error);
	if (npc == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_NPC_KIND, (gint)lf_npc_get_kind(npc)));
	return TRUE;
}

static gboolean
host_npc_faction(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.faction", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.faction", args, error);
	if (npc == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_npc_get_faction_id(npc));
	return TRUE;
}

static gboolean
host_npc_building(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.building", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.building", args, error);
	if (npc == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_npc_get_building_key(npc));
	return TRUE;
}

static gboolean
host_npc_race(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.race", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.race", args, error);
	if (npc == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_RACE, (gint)lf_npc_get_race(npc)));
	return TRUE;
}

static gboolean
host_npc_distance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gfloat feet[3];
	gfloat at[3];

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.distance", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.distance", args, error);
	if (npc == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_npc_get_position(npc, at);
	lf_script_return_double(return_value,
	                        sqrt((gdouble)((at[0] - feet[0]) * (at[0] - feet[0]) +
	                                       (at[1] - feet[1]) * (at[1] - feet[1]) +
	                                       (at[2] - feet[2]) * (at[2] - feet[2]))));
	return TRUE;
}

/*
 * lf.npc.face(load_id) -> true
 * The player looks at the person, level (a window check photographs a
 * townsperson on the street); lf.player.face() does the same for scene
 * objects.
 */
static gboolean
host_npc_face(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gfloat feet[3];
	gfloat at[3];
	gdouble yaw;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.face", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.face", args, error);
	if (npc == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_npc_get_position(npc, at);
	/* engine yaw: 0 looks along +Z, 90 along +X (lf_entity_yaw_towards) */
	yaw = atan2((gdouble)(at[0] - feet[0]), (gdouble)(at[2] - feet[2])) * 180.0 / G_PI;
	lf_session_set_player_look(session, (gfloat)yaw, 0.0f);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the person's head above the feet, metres (sight checks aim there:
 * the face shows over a tavern's counter) */
#define NPC_CHEST (1.5f)

/* a hit this much short of the person still counts as in sight */
#define SIGHT_SLACK (0.3f)

static gboolean
host_npc_position(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfNpc *npc;
	gfloat at[3];

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.position", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.position", args, error);
	if (npc == NULL)
		return FALSE;
	lf_npc_get_position(npc, at);
	text = g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/*
 * lf.npc.in_sight(load_id) -> bool
 * One ray of the world's collision (walls, doors, objects) from the
 * player's eye to the person's head (1.5 m): a window check asserts the person
 * it photographs is not behind a house.
 */
static gboolean
host_npc_in_sight(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCollisionHit hit;
	LfPlayerMotor *motor;
	LfSession *session;
	LfWorld *world;
	LfNpc *npc;
	gfloat eye[3];
	gfloat at[3];
	gfloat dir[3];
	gfloat distance;
	gboolean clear;
	guint i;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.in_sight", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.in_sight", args, error);
	if (npc == NULL)
		return FALSE;
	lf_session_get_player_position(session, eye);
	eye[1] += 1.6f;
	motor = lf_session_get_player_motor(session);
	if (motor != NULL)
		lf_player_motor_get_eye_position(motor, eye);
	lf_npc_get_position(npc, at);
	at[1] += NPC_CHEST;
	for (i = 0; i < 3; i++)
		dir[i] = at[i] - eye[i];
	distance = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	clear = TRUE;
	world = lf_session_get_world(session);
	if (distance > SIGHT_SLACK && world != NULL && lf_world_get_collision(world) != NULL) {
		for (i = 0; i < 3; i++)
			dir[i] /= distance;
		clear = !lf_collision_world_raycast(lf_world_get_collision(world), eye, dir,
		                                    distance - SIGHT_SLACK, &hit);
	}
	lf_script_return_boolean(return_value, clear);
	return TRUE;
}

/*
 * lf.npc.bearing(load_id) -> degrees
 * The horizontal angle from where the player looks to the person
 * (engine yaw: 0 along +Z, 90 along +X), wrapped to -180 .. 180.
 */
static gboolean
host_npc_bearing(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gfloat feet[3];
	gfloat at[3];
	gfloat yaw;
	gdouble towards;
	gdouble bearing;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.bearing", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.bearing", args, error);
	if (npc == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, NULL);
	lf_npc_get_position(npc, at);
	towards = atan2((gdouble)(at[0] - feet[0]), (gdouble)(at[2] - feet[2])) * 180.0 / G_PI;
	bearing = fmod(towards - (gdouble)yaw, 360.0);
	if (bearing > 180.0)
		bearing -= 360.0;
	else if (bearing < -180.0)
		bearing += 360.0;
	lf_script_return_double(return_value, bearing);
	return TRUE;
}

static gboolean
host_npc_kill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	gboolean alive;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.kill", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	npc = require_npc(session, "lf.npc.kill", args, error);
	if (npc == NULL)
		return FALSE;
	alive = !lf_npc_is_dead(npc);
	lf_npc_kill(npc);
	lf_script_return_boolean(return_value, alive);
	return TRUE;
}

static gboolean
host_npc_mobile_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.npc.mobile_count", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lf_npc_manager_get_mobile_count(lf_session_get_npcs(session)));
	return TRUE;
}

static gboolean
host_npc_max_population(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.npc.max_population", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lf_npc_manager_get_max_population(lf_session_get_npcs(session)));
	return TRUE;
}

static gboolean
host_npc_spawn_guards(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint count;
	guint spawned;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.npc.spawn_guards", n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	count = 0;
	if (n_args > 0 && !lf_script_m6_require_int("lf.npc.spawn_guards", args, 0, &count, error))
		return FALSE;
	spawned = lf_npc_manager_spawn_guards(lf_session_get_npcs(session), session,
	                                      (guint)MAX(count, 0), error);
	if (error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)spawned);
	return TRUE;
}

static gboolean
host_npc_refresh(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	(void)return_value;
	session = lf_script_m6_session(user_data, "lf.npc.refresh", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_npc_manager_place(lf_session_get_npcs(session), session);
	return TRUE;
}

const LfHostFunction lf_script_api_npc_functions[] = {
	{ "lf_npc_count", host_npc_count },
	{ "lf_npc_id", host_npc_id },
	{ "lf_npc_name", host_npc_name },
	{ "lf_npc_service", host_npc_service },
	{ "lf_npc_click", host_npc_click },
	{ "lf_npc_kind", host_npc_kind },
	{ "lf_npc_faction", host_npc_faction },
	{ "lf_npc_building", host_npc_building },
	{ "lf_npc_race", host_npc_race },
	{ "lf_npc_distance", host_npc_distance },
	{ "lf_npc_kill", host_npc_kill },
	{ "lf_npc_mobile_count", host_npc_mobile_count },
	{ "lf_npc_max_population", host_npc_max_population },
	{ "lf_npc_spawn_guards", host_npc_spawn_guards },
	{ "lf_npc_refresh", host_npc_refresh },
	{ "lf_npc_face", host_npc_face },
	{ "lf_npc_position", host_npc_position },
	{ "lf_npc_in_sight", host_npc_in_sight },
	{ "lf_npc_bearing", host_npc_bearing },
	{ NULL, NULL }
};
