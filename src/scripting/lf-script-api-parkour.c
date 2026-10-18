/*
 * lf-script-api-parkour.c - lf.parkour.*: parkour and climbing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M10 unit U10.4).  The player
 * motor's parkour (docs/physics/parkour.org): its state, the grip, what
 * the ledge sensor sees, and the moves a play script drives to climb a
 * city wall and cross roofs.  Movement itself stays lf.player.*.
 *
 *   state() -> string               "none", "mantle", "clamber", "vault",
 *                                   "hang", "climb", "lower", "leap", "flight"
 *   enabled() -> bool               parkour is on for the motor
 *   set_enabled(on) -> true         sets enhancements.parkour (this run)
 *   grip() -> number                the grip left, 0..1
 *   set_grip(g) -> true             sets it (tests)
 *   progress() -> number            the move in flight 0..1, -1 for none
 *   sense() -> string               what the ledge sensor sees ahead: "lip",
 *                                   "no-wall", "no-lip", "stair", "no-top"
 *   ledge_height() -> number        that lip over the feet, -1 for none
 *   ledge_depth() -> number         its top's depth, -1 for none
 *   ledge_stand() -> bool           a landing on it fits
 *   holding() -> bool               hanging or free-climbing
 *   lip_y() -> number               the lip (or face) held, engine Y; 0 when
 *                                   nothing is held
 *   grab(on) -> true                holds (or lets go of) the jump key: in the
 *                                   air a lip in reach is caught
 *   mantle_now() -> bool            the move a Jump would start now
 *   release() -> bool               lets go of a hang or a climb
 *   leap(way) -> bool               "up", "left", "right", "back"
 *   climb_down() -> bool            backwards off the edge into a hang
 *   ray(x, y, z, dx, dy, dz, max) -> number
 *                                   the distance to the first solid geometry (door trigger boxes do not count)
 *                                   along the ray, -1 for none within max
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "physics/lf-physics-private.h"

#define PARKOUR_KEY "enhancements-parkour"

/* the session's player motor (after an arity check), or an error */
static LfPlayerMotor *
require_motor(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfPlayerMotor *motor;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: no player motor", name);
	return motor;
}

/* lf.parkour.state() -> string */
static gboolean
host_parkour_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.state", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PARKOUR_STATE,
	                                                       (gint)lf_player_motor_get_parkour_state(motor)));
	return TRUE;
}

/* lf.parkour.enabled() -> bool */
static gboolean
host_parkour_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.enabled", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_get_parkour(motor) != LF_PARKOUR_NONE);
	return TRUE;
}

/* lf.parkour.set_enabled(on) -> true */
static gboolean
host_parkour_set_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfSession *session;
	LfMovement *movement;
	LfConfig *config;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (require_motor(user_data, "lf.parkour.set_enabled", n_args, 1, 1, error) == NULL)
		return FALSE;
	session = lf_script_api_require_session(self, "lf.parkour.set_enabled", error);
	config = lf_session_get_config(session);
	if (config == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.parkour.set_enabled: no configuration");
		return FALSE;
	}
	g_object_set(config, PARKOUR_KEY, lf_script_value_is_truthy(&args[0]), NULL);
	movement = lf_session_get_movement(session);
	if (movement != NULL)
		lf_movement_sync(movement);
	else
		lf_player_motor_set_parkour(lf_session_get_player_motor(session), lf_movement_parkour_flags(config));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.parkour.grip() -> number */
static gboolean
host_parkour_grip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.grip", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_player_motor_get_grip(motor));
	return TRUE;
}

/* lf.parkour.set_grip(g) -> true */
static gboolean
host_parkour_set_grip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;
	gdouble grip;

	(void)scripting;
	motor = require_motor(user_data, "lf.parkour.set_grip", n_args, 1, 1, error);
	if (motor == NULL || !lf_script_require_number("lf.parkour.set_grip", args, 0, &grip, error))
		return FALSE;
	lf_player_motor_set_grip(motor, (gfloat)grip);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.parkour.progress() -> number */
static gboolean
host_parkour_progress(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.progress", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_player_motor_get_parkour_progress(motor));
	return TRUE;
}

/* the sensor's answer ahead of the player */
static LfPlayerMotor *
sense(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	LfLedge      *ledge,
	gboolean     *found,
	GError      **error
){
	LfPlayerMotor *motor;

	motor = require_motor(user_data, name, n_args, 0, 0, error);
	if (motor != NULL)
		*found = lf_player_motor_parkour_sense(motor, ledge);
	return motor;
}

/* lf.parkour.sense() -> string */
static gboolean
host_parkour_sense(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedge ledge;
	gboolean found;

	(void)scripting;
	(void)args;
	if (sense(user_data, "lf.parkour.sense", n_args, &ledge, &found, error) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LEDGE_RESULT, (gint)ledge.result));
	return TRUE;
}

/* lf.parkour.ledge_height() -> number */
static gboolean
host_parkour_ledge_height(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedge ledge;
	gboolean found;

	(void)scripting;
	(void)args;
	if (sense(user_data, "lf.parkour.ledge_height", n_args, &ledge, &found, error) == NULL)
		return FALSE;
	lf_script_return_double(return_value, found ? (gdouble)ledge.height : -1.0);
	return TRUE;
}

/* lf.parkour.ledge_depth() -> number */
static gboolean
host_parkour_ledge_depth(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedge ledge;
	gboolean found;

	(void)scripting;
	(void)args;
	if (sense(user_data, "lf.parkour.ledge_depth", n_args, &ledge, &found, error) == NULL)
		return FALSE;
	lf_script_return_double(return_value, found ? (gdouble)ledge.depth : -1.0);
	return TRUE;
}

/* lf.parkour.ledge_stand() -> bool */
static gboolean
host_parkour_ledge_stand(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLedge ledge;
	gboolean found;

	(void)scripting;
	(void)args;
	if (sense(user_data, "lf.parkour.ledge_stand", n_args, &ledge, &found, error) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, found && ledge.can_stand);
	return TRUE;
}

/* lf.parkour.holding() -> bool */
static gboolean
host_parkour_holding(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;
	LfLedge hold;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.holding", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_get_parkour_hold(motor, &hold));
	return TRUE;
}

/* lf.parkour.lip_y() -> number */
static gboolean
host_parkour_lip_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;
	LfLedge hold;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.lip_y", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_double(return_value,
	                        lf_player_motor_get_parkour_hold(motor, &hold) ? (gdouble)hold.lip_y : 0.0);
	return TRUE;
}

/* lf.parkour.grab(on) -> true: the latched input's jump key held */
static gboolean
host_parkour_grab(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfSession *session;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (require_motor(user_data, "lf.parkour.grab", n_args, 1, 1, error) == NULL)
		return FALSE;
	session = lf_script_api_require_session(self, "lf.parkour.grab", error);
	self->input.jump_held = lf_script_value_is_truthy(&args[0]);
	lf_session_set_player_input(session, &self->input);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.parkour.mantle_now() -> bool */
static gboolean
host_parkour_mantle_now(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.mantle_now", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_parkour_mantle_now(motor));
	return TRUE;
}

/* lf.parkour.release() -> bool */
static gboolean
host_parkour_release(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.release", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_parkour_release(motor));
	return TRUE;
}

/* lf.parkour.leap(way) -> bool */
static gboolean
host_parkour_leap(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;
	const gchar *way;
	gint value;

	(void)scripting;
	motor = require_motor(user_data, "lf.parkour.leap", n_args, 1, 1, error);
	if (motor == NULL)
		return FALSE;
	way = lf_script_require_string("lf.parkour.leap", args, 0, error);
	if (way == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_PARKOUR_LEAP, way, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.parkour.leap: unknown way '%s' (up, left, right, back)", way);
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_player_motor_parkour_leap(motor, (LfParkourLeap)value));
	return TRUE;
}

/* lf.parkour.climb_down() -> bool */
static gboolean
host_parkour_climb_down(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;

	(void)scripting;
	(void)args;
	motor = require_motor(user_data, "lf.parkour.climb_down", n_args, 0, 0, error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_parkour_climb_down(motor));
	return TRUE;
}

/* lf.parkour.ray(x, y, z, dx, dy, dz, max) -> number */
static gboolean
host_parkour_ray(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayerMotor *motor;
	LfCollisionWorld *world;
	LfCollisionHit hit;
	gdouble v[7];
	gfloat origin[3];
	gfloat dir[3];
	guint i;

	(void)scripting;
	motor = require_motor(user_data, "lf.parkour.ray", n_args, 7, 7, error);
	if (motor == NULL)
		return FALSE;
	for (i = 0; i < 7; i++)
		if (!lf_script_require_number("lf.parkour.ray", args, i, &v[i], error))
			return FALSE;
	world = lf_player_motor_get_collision_world(motor);
	for (i = 0; i < 3; i++) {
		origin[i] = (gfloat)v[i];
		dir[i] = (gfloat)v[3 + i];
	}
	if (world == NULL || !(v[6] > 0.0) ||
	    !lf_collision_world_raycast_solid(world, origin, dir, (gfloat)v[6], &hit)) {
		lf_script_return_double(return_value, -1.0);
		return TRUE;
	}
	lf_script_return_double(return_value, (gdouble)hit.distance);
	return TRUE;
}

const LfHostFunction lf_script_api_parkour_functions[] = {
	{ "lf_parkour_state", host_parkour_state },
	{ "lf_parkour_enabled", host_parkour_enabled },
	{ "lf_parkour_set_enabled", host_parkour_set_enabled },
	{ "lf_parkour_grip", host_parkour_grip },
	{ "lf_parkour_set_grip", host_parkour_set_grip },
	{ "lf_parkour_progress", host_parkour_progress },
	{ "lf_parkour_sense", host_parkour_sense },
	{ "lf_parkour_ledge_height", host_parkour_ledge_height },
	{ "lf_parkour_ledge_depth", host_parkour_ledge_depth },
	{ "lf_parkour_ledge_stand", host_parkour_ledge_stand },
	{ "lf_parkour_holding", host_parkour_holding },
	{ "lf_parkour_lip_y", host_parkour_lip_y },
	{ "lf_parkour_grab", host_parkour_grab },
	{ "lf_parkour_mantle_now", host_parkour_mantle_now },
	{ "lf_parkour_release", host_parkour_release },
	{ "lf_parkour_leap", host_parkour_leap },
	{ "lf_parkour_climb_down", host_parkour_climb_down },
	{ "lf_parkour_ray", host_parkour_ray },
	{ NULL, NULL }
};
