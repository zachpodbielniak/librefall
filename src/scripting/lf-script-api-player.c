/*
 * lf-script-api-player.c - lf.player.*: position, look, movement, activation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M2, U2.8), bound as the nested
 * table lf.player and as the flat names lf_player_*.  It steers the
 * player of the session the API learnt from world-ready:
 *
 *   x(), y(), z(), yaw(), pitch()          feet position, look direction
 *   look(yaw, pitch), face(id)             set the look direction
 *   teleport(x, y, z), approach(id[, d])   move the feet in the current space
 *   move(forward, right[, run]), stop()    latch movement input
 *   jump(), crouch(on), sneak(on)
 *   walk_to(x, z[, tolerance]), walking()  steer each tick until there
 *   fly_to(x, y, z[, tolerance]), flying() the same through the air along
 *                                          lf_flight_path_find() while the
 *                                          player levitates
 *   state(), grounded()                    the motor
 *   activate()                             along the look direction
 *   name(), class()                        the character
 *   attack([direction]), ready_weapon([on]) M3 (U3.5): melee
 *   weapon_ready(), health(), max_health(), dead()
 *   mode(), water_depth()                  the motor's LfMotorMode and
 *                                          LfWaterDepth nicks (M7 contract,
 *                                          movement lane)
 *   breath(), max_breath(), slipping()     LfMovement's breath, the motor
 *                                          sliding down a wall
 *
 * Movement input is latched: the script's LfMotorInput lives in the
 * LfScriptApi and is handed to lf_session_set_player_input() on every
 * change, so it stays in force for the following ticks.  The first
 * latch connects one pre-update handler (owned by the script,
 * input_tick()) that hands the latched input over again before every
 * tick while any of it is active: a windowed game writes the keyboard's
 * input into the session at the start of every frame, which would
 * otherwise undo a script's move() after one tick.  Once the script
 * stops, the keyboard has the player again.  The same handler steers
 * walk_to(): it turns the look towards the target and walks forward
 * until within tolerance.  fly_to() plans a route through the space's
 * collision first (lf_flight_path_find()) and then turns the look,
 * pitch included, towards each waypoint in turn: a levitating motor
 * flies along the look, so the player follows the route.
 *
 * Engine space: Y up, 1 unit = 40 Daggerfall units, yaw 0 looks along +Z
 * and the view direction is (sin yaw cos pitch, sin pitch,
 * cos yaw cos pitch), as LfCameraRig.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>
#include <string.h>

/* default distance lf.player.approach() keeps from an object's centre */
#define LF_SCRIPT_APPROACH_DISTANCE (1.5f)

/* how far below the aim point approach() looks for a floor */
#define LF_SCRIPT_APPROACH_PROBE_DROP (6.0f)

/* a fly_to() waypoint before the last is passed within this many metres */
#define LF_SCRIPT_FLY_REACH (0.3f)

/* the session (LF_ERROR_UNSUPPORTED without one) */
static LfSession *
require_session(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	return lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
}

/* the session's motor, or LF_ERROR_UNSUPPORTED before it has one */
static LfPlayerMotor *
require_motor(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayerMotor *motor;

	session = require_session(user_data, name, error);
	if (session == NULL)
		return NULL;
	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the session has no player motor yet", name);
	return motor;
}

/* hands the script's latched input to the session */
static void
push_input(LfScriptApi *self)
{
	if (self->session != NULL)
		lf_session_set_player_input(self->session, &self->input);
}

static gboolean
input_tick(
	LfHookEvent *event,
	gpointer     user_data
);

/*
 * ensure_input_handler:
 * One input_tick() pre-update handler per script, owned by it (so
 * unloading the script removes it), connected on the first latch.
 */
static void
ensure_input_handler(LfScriptApi *self)
{
	if (self->walk_handler != 0)
		return;
	self->walk_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE,
	                                              self->owner, input_tick,
	                                              g_object_ref(self), g_object_unref,
	                                              LF_HOOK_PRIORITY_LATE);
}

/*
 * lf_script_api_player_latch:
 * U8.7 (lf-script-api-player-actions.c): hands the latched input over
 * now and keeps doing so before every tick, as lf.player.move() does.
 */
void
lf_script_api_player_latch(LfScriptApi *self)
{
	ensure_input_handler(self);
	push_input(self);
}

/* the player's eye: the motor's, or the feet plus a standing eye height */
static void
player_eye(
	LfSession *session,
	gfloat    *eye
){
	LfPlayerMotor *motor;

	motor = lf_session_get_player_motor(session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
		return;
	}
	lf_session_get_player_position(session, eye);
	eye[1] += LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
}

/* turns the look from the eye towards @target (yaw and pitch, degrees) */
static void
look_towards(
	LfSession    *session,
	const gfloat *target
){
	gfloat eye[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;
	gdouble yaw;
	gdouble pitch;

	player_eye(session, eye);
	dx = (gdouble)(target[0] - eye[0]);
	dy = (gdouble)(target[1] - eye[1]);
	dz = (gdouble)(target[2] - eye[2]);
	yaw = atan2(dx, dz) * 180.0 / G_PI;
	pitch = atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI;
	lf_session_set_player_look(session, (gfloat)yaw, (gfloat)pitch);
}

/* =========================================================================
 * Position and look
 * ========================================================================= */

/* shared body of x(), y(), z() */
static gboolean
player_axis(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         axis,
	GValue       *return_value,
	GError      **error
){
	LfSession *session;
	gfloat feet[3];

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, name, error);
	if (session == NULL)
		return FALSE;

	lf_session_get_player_position(session, feet);
	lf_script_return_double(return_value, (gdouble)feet[axis]);
	return TRUE;
}

static gboolean
host_player_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return player_axis(user_data, "lf.player.x", n_args, 0, return_value, error);
}

static gboolean
host_player_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return player_axis(user_data, "lf.player.y", n_args, 1, return_value, error);
}

static gboolean
host_player_z(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return player_axis(user_data, "lf.player.z", n_args, 2, return_value, error);
}

/* shared body of yaw() and pitch() */
static gboolean
player_look_component(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	gboolean      want_pitch,
	GValue       *return_value,
	GError      **error
){
	LfSession *session;
	gfloat yaw;
	gfloat pitch;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, name, error);
	if (session == NULL)
		return FALSE;

	lf_session_get_player_look(session, &yaw, &pitch);
	lf_script_return_double(return_value, (gdouble)(want_pitch ? pitch : yaw));
	return TRUE;
}

static gboolean
host_player_yaw(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return player_look_component(user_data, "lf.player.yaw", n_args, FALSE, return_value, error);
}

static gboolean
host_player_pitch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return player_look_component(user_data, "lf.player.pitch", n_args, TRUE, return_value, error);
}

/* lf.player.look(yaw[, pitch]) -> true; pitch defaults to level */
static gboolean
host_player_look(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gdouble yaw;
	gdouble pitch;

	(void)scripting;
	if (!lf_script_check_arity("lf.player.look", n_args, 1, 2, error) ||
	    !lf_script_require_number("lf.player.look", args, 0, &yaw, error))
		return FALSE;
	pitch = 0.0;
	if (n_args == 2 && !lf_script_require_number("lf.player.look", args, 1, &pitch, error))
		return FALSE;
	if (!isfinite(yaw) || !isfinite(pitch)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.player.look: angles must be finite");
		return FALSE;
	}
	session = require_session(user_data, "lf.player.look", error);
	if (session == NULL)
		return FALSE;

	lf_session_set_player_look(session, (gfloat)yaw, (gfloat)pitch);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.player.teleport(x, y, z) -> true; within the current space */
static gboolean
host_player_teleport(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gfloat feet[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.player.teleport", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.player.teleport", args, 0, feet, error))
		return FALSE;
	if (!isfinite(feet[0]) || !isfinite(feet[1]) || !isfinite(feet[2])) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.player.teleport: the position must be finite");
		return FALSE;
	}
	session = require_session(user_data, "lf.player.teleport", error);
	if (session == NULL)
		return FALSE;

	lf_session_teleport_player(session, feet);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the object named by argument 0, with the world it lives in */
static gboolean
require_object(
	gpointer            user_data,
	const gchar        *name,
	const GValue       *args,
	LfScriptObjectRef  *out,
	GError            **error
){
	LfWorld *world;
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, 0, &load_id, error))
		return FALSE;
	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), name, error);
	if (world == NULL)
		return FALSE;
	if (!lf_script_world_find_object(world, load_id, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no object %" G_GUINT64_FORMAT " in the active space", name, load_id);
		return FALSE;
	}
	return TRUE;
}

/* lf.player.face(id) -> true; looks at the object's centre */
static gboolean
host_player_face(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptObjectRef ref;
	gfloat center[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.player.face", n_args, 1, 1, error) ||
	    !require_object(user_data, "lf.player.face", args, &ref, error))
		return FALSE;

	lf_script_object_center(&ref, center);
	look_towards(LF_SCRIPT_API(user_data)->session, center);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * lf.player.approach(id[, distance]) -> true
 * Stands the player @distance engine units (default 1.5, inside the
 * 128 Daggerfall unit reach) from the object's centre on the side the
 * player is on now, feet on the first floor below the centre (the
 * collision world's ground probe; without one, half a body below the
 * centre), and faces the object.  A following lf.player.activate()
 * then exercises the real ray cast.
 */
static gboolean
host_player_approach(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfScriptObjectRef ref;
	LfCollisionWorld *collision;
	gfloat center[3];
	gfloat feet[3];
	gfloat probe[3];
	gfloat target[3];
	gfloat height;
	gfloat yaw;
	gdouble distance;
	gdouble dx;
	gdouble dz;
	gdouble length;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.approach", n_args, 1, 2, error) ||
	    !require_object(user_data, "lf.player.approach", args, &ref, error))
		return FALSE;
	distance = (gdouble)LF_SCRIPT_APPROACH_DISTANCE;
	if (n_args == 2 &&
	    (!lf_script_require_number("lf.player.approach", args, 1, &distance, error)))
		return FALSE;
	if (!isfinite(distance) || distance < 0.0 || distance > 100.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.player.approach: distance must be within 0..100");
		return FALSE;
	}

	/* --- the horizontal direction from the object towards the player --- */
	lf_script_object_center(&ref, center);
	lf_session_get_player_position(self->session, feet);
	dx = (gdouble)(feet[0] - center[0]);
	dz = (gdouble)(feet[2] - center[2]);
	length = sqrt(dx * dx + dz * dz);
	if (length < 1e-3) {
		/* standing on it: step back against the look direction */
		lf_session_get_player_look(self->session, &yaw, NULL);
		dx = -sin((gdouble)yaw * G_PI / 180.0);
		dz = -cos((gdouble)yaw * G_PI / 180.0);
		length = 1.0;
	}
	target[0] = center[0] + (gfloat)(dx / length * distance);
	target[2] = center[2] + (gfloat)(dz / length * distance);

	/* --- feet on the floor below the aim point --- */
	target[1] = center[1] - 0.5f * LF_PLAYER_MOTOR_STANDING_HEIGHT;
	collision = lf_world_get_collision(lf_session_get_world(self->session));
	probe[0] = target[0];
	probe[1] = center[1] + 0.5f;
	probe[2] = target[2];
	if (collision != NULL &&
	    lf_collision_world_probe_ground(collision, probe, LF_SCRIPT_APPROACH_PROBE_DROP, &height))
		target[1] = height;

	lf_session_teleport_player(self->session, target);
	look_towards(self->session, center);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * Movement
 * ========================================================================= */

/* reads a movement axis argument, clamped to -1..1 */
static gboolean
require_axis(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gfloat        *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	if (!isfinite(value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be finite",
		            name, index + 1);
		return FALSE;
	}
	*out = (gfloat)CLAMP(value, -1.0, 1.0);
	return TRUE;
}

/* lf.player.move(forward, right[, run]) -> true; latched until changed */
static gboolean
host_player_move(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	gfloat forward;
	gfloat right;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.move", n_args, 2, 3, error) ||
	    !require_axis("lf.player.move", args, 0, &forward, error) ||
	    !require_axis("lf.player.move", args, 1, &right, error) ||
	    require_session(user_data, "lf.player.move", error) == NULL)
		return FALSE;

	/* explicit movement replaces a walk_to() or fly_to() in progress */
	self->walking = FALSE;
	self->flying = FALSE;
	self->input.forward = forward;
	self->input.right = right;
	self->input.run = n_args == 3 && lf_script_value_is_truthy(&args[2]);
	push_input(self);
	ensure_input_handler(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.player.stop() -> true; clears movement (crouch and sneak stay) */
static gboolean
host_player_stop(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.stop", n_args, 0, 0, error) ||
	    require_session(user_data, "lf.player.stop", error) == NULL)
		return FALSE;

	self->walking = FALSE;
	self->flying = FALSE;
	self->input.forward = 0.0f;
	self->input.right = 0.0f;
	self->input.up = 0.0f;
	self->input.run = FALSE;
	self->input.jump = FALSE;
	self->jump_pending = FALSE;
	push_input(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.player.jump() -> true; the session consumes the jump at the next tick */
static gboolean
host_player_jump(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.jump", n_args, 0, 0, error) ||
	    require_session(user_data, "lf.player.jump", error) == NULL)
		return FALSE;

	/*
	 * only this hand-over and the next tick's (input_tick(), after a
	 * windowed frame replaced the session's input) carry the jump;
	 * later changes must not repeat it
	 */
	self->input.jump = TRUE;
	push_input(self);
	self->input.jump = FALSE;
	self->jump_pending = TRUE;
	ensure_input_handler(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* shared body of crouch(on) and sneak(on) */
static gboolean
player_toggle(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	gboolean       crouch,
	GValue        *return_value,
	GError       **error
){
	LfScriptApi *self;
	gboolean on;

	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity(name, n_args, 0, 1, error) ||
	    require_session(user_data, name, error) == NULL)
		return FALSE;

	/* no argument means "on", like a key press */
	on = n_args == 0 || lf_script_value_is_truthy(&args[0]);
	if (crouch)
		self->input.crouch = on;
	else
		self->input.sneak = on;
	push_input(self);
	ensure_input_handler(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_player_crouch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return player_toggle(user_data, "lf.player.crouch", n_args, args, TRUE, return_value, error);
}

static gboolean
host_player_sneak(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return player_toggle(user_data, "lf.player.sneak", n_args, args, FALSE, return_value, error);
}

/* TRUE while the latched input moves, crouches or sneaks the player */
static gboolean
input_active(const LfMotorInput *input)
{
	return input->forward != 0.0f || input->right != 0.0f || input->up != 0.0f ||
	       input->run || input->crouch || input->sneak || input->jump_held;
}

/*
 * fly_tick:
 * One tick of a fly_to(): waypoints within reach (the last within the
 * caller's tolerance) are passed; the look turns to the next one, pitch
 * included, and the player moves forward; past the last one the flight
 * ends and the movement stops.
 */
static void
fly_tick(LfScriptApi *self)
{
	gfloat feet[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;
	gdouble flat;

	dx = 0.0;
	dy = 0.0;
	dz = 0.0;
	lf_session_get_player_position(self->session, feet);
	while (self->fly_index < self->fly_count) {
		const gfloat *w;
		gfloat reach;

		w = self->fly_points + self->fly_index * 3;
		reach = self->fly_index + 1 == self->fly_count ? self->fly_tolerance : LF_SCRIPT_FLY_REACH;
		dx = (gdouble)(w[0] - feet[0]);
		dy = (gdouble)(w[1] - feet[1]);
		dz = (gdouble)(w[2] - feet[2]);
		if (sqrt(dx * dx + dy * dy + dz * dz) > (gdouble)reach)
			break;
		self->fly_index++;
	}
	if (self->fly_index >= self->fly_count) {
		self->flying = FALSE;
		self->input.forward = 0.0f;
		self->input.right = 0.0f;
		push_input(self);
		return;
	}
	flat = sqrt(dx * dx + dz * dz);
	lf_session_set_player_look(self->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, flat) * 180.0 / G_PI));
	self->input.forward = 1.0f;
	self->input.right = 0.0f;
	push_input(self);
}

/*
 * input_tick:
 * The script's pre-update handler: before the motor steps, a pending
 * jump goes over once, an active latched input goes over again (see the
 * file comment), and a walk_to() turns towards its target (pitch kept)
 * and walks forward; within tolerance it stops and reports the arrival
 * through lf.player.walking().
 */
static gboolean
input_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfScriptApi *self;
	gfloat feet[3];
	gfloat pitch;
	gdouble dx;
	gdouble dz;

	(void)event;
	self = LF_SCRIPT_API(user_data);
	if (self->session == NULL)
		return FALSE;
	if (self->jump_pending) {
		self->jump_pending = FALSE;
		self->input.jump = TRUE;
		push_input(self);
		self->input.jump = FALSE;
	}
	if (self->flying) {
		fly_tick(self);
		return FALSE;
	}
	if (!self->walking) {
		if (input_active(&self->input))
			push_input(self);
		return FALSE;
	}

	lf_session_get_player_position(self->session, feet);
	dx = (gdouble)(self->walk_target[0] - feet[0]);
	dz = (gdouble)(self->walk_target[1] - feet[2]);
	if (sqrt(dx * dx + dz * dz) <= (gdouble)self->walk_tolerance) {
		self->walking = FALSE;
		self->input.forward = 0.0f;
		self->input.right = 0.0f;
		push_input(self);
		return FALSE;
	}

	lf_session_get_player_look(self->session, NULL, &pitch);
	lf_session_set_player_look(self->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI), pitch);
	self->input.forward = 1.0f;
	self->input.right = 0.0f;
	push_input(self);
	return FALSE;
}

/* lf.player.walk_to(x, z[, tolerance]) -> true; returns at once */
static gboolean
host_player_walk_to(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	gdouble x;
	gdouble z;
	gdouble tolerance;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.walk_to", n_args, 2, 3, error) ||
	    !lf_script_require_number("lf.player.walk_to", args, 0, &x, error) ||
	    !lf_script_require_number("lf.player.walk_to", args, 1, &z, error))
		return FALSE;
	tolerance = 0.5;
	if (n_args == 3 && !lf_script_require_number("lf.player.walk_to", args, 2, &tolerance, error))
		return FALSE;
	if (!isfinite(x) || !isfinite(z) || !isfinite(tolerance) || tolerance <= 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.player.walk_to: x, z must be finite and tolerance positive");
		return FALSE;
	}
	if (require_session(user_data, "lf.player.walk_to", error) == NULL)
		return FALSE;

	ensure_input_handler(self);
	self->walk_target[0] = (gfloat)x;
	self->walk_target[1] = (gfloat)z;
	self->walk_tolerance = (gfloat)tolerance;
	self->walking = TRUE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.player.fly_to(x, y, z[, tolerance]) -> bool; false without a route */
static gboolean
host_player_fly_to(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) path_error = NULL;
	LfScriptApi *self;
	LfSession *session;
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;
	gfloat *points;
	gfloat feet[3];
	gfloat goal[3];
	gdouble tolerance;
	guint n_floats;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.player.fly_to", n_args, 3, 4, error) ||
	    !lf_script_require_position("lf.player.fly_to", args, 0, goal, error))
		return FALSE;
	tolerance = 0.3;
	if (n_args == 4 && !lf_script_require_number("lf.player.fly_to", args, 3, &tolerance, error))
		return FALSE;
	if (!isfinite(goal[0]) || !isfinite(goal[1]) || !isfinite(goal[2]) || !isfinite(tolerance) ||
	    tolerance <= 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.player.fly_to: x, y, z must be finite and tolerance positive");
		return FALSE;
	}
	session = require_session(user_data, "lf.player.fly_to", error);
	if (session == NULL)
		return FALSE;

	/* --- the route through the space's collision --- */
	motor = lf_session_get_player_motor(session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	lf_session_get_player_position(session, feet);
	points = collision != NULL
	         ? lf_flight_path_find(collision, feet, goal, LF_PLAYER_MOTOR_RADIUS,
	                               LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f, 0, &n_floats, &path_error)
	         : NULL;
	if (points == NULL) {
		if (path_error != NULL)
			g_debug("lf.player.fly_to: %s", path_error->message);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}

	/* --- steered by input_tick() from the first waypoint after the start --- */
	ensure_input_handler(self);
	g_free(self->fly_points);
	self->fly_points = points;
	self->fly_count = n_floats / 3;
	self->fly_index = 1;
	self->fly_tolerance = (gfloat)tolerance;
	self->walking = FALSE;
	self->flying = TRUE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.player.flying() -> true while a fly_to() has not arrived */
static gboolean
host_player_flying(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.flying", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_boolean(return_value, LF_SCRIPT_API(user_data)->flying);
	return TRUE;
}

/* lf.player.walking() -> true while a walk_to() has not arrived */
static gboolean
host_player_walking(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.walking", n_args, 0, 0, error))
		return FALSE;

	lf_script_return_boolean(return_value, LF_SCRIPT_API(user_data)->walking);
	return TRUE;
}

/* =========================================================================
 * Motor, activation, character
 * ========================================================================= */

/* lf.player.state() -> LfMotorState nick */
static gboolean
host_player_state(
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
	if (!lf_script_check_arity("lf.player.state", n_args, 0, 0, error))
		return FALSE;
	motor = require_motor(user_data, "lf.player.state", error);
	if (motor == NULL)
		return FALSE;

	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_MOTOR_STATE, (gint)lf_player_motor_get_state(motor)));
	return TRUE;
}

/* lf.player.grounded() -> standing on ground */
static gboolean
host_player_grounded(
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
	if (!lf_script_check_arity("lf.player.grounded", n_args, 0, 0, error))
		return FALSE;
	motor = require_motor(user_data, "lf.player.grounded", error);
	if (motor == NULL)
		return FALSE;

	lf_script_return_boolean(return_value, lf_player_motor_is_grounded(motor));
	return TRUE;
}

/* lf.player.activate() -> LfActivationOutcome nick ("exited", "nothing", ...) */
static gboolean
host_player_activate(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfActivationResult result;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.activate", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.player.activate", error);
	if (session == NULL)
		return FALSE;

	memset(&result, 0, sizeof(result));
	if (!lf_session_activate(session, &result, error))
		return FALSE;
	lf_script_return_outcome(return_value, &result);
	return TRUE;
}

/* lf.player.name() -> the character's name, or nil before a game */
static gboolean
host_player_name(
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
	if (!lf_script_check_arity("lf.player.name", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.player.name", error);
	if (session == NULL)
		return FALSE;

	lf_script_return_string(return_value, lf_session_get_player_name(session));
	return TRUE;
}

/* lf.player.class() -> the character's class name, or nil before a game */
static gboolean
host_player_class(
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
	if (!lf_script_check_arity("lf.player.class", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.player.class", error);
	if (session == NULL)
		return FALSE;

	lf_script_return_string(return_value, lf_session_get_player_class(session));
	return TRUE;
}

/* --- M3 (U3.5): combat --- */

/* the session's melee, or LF_ERROR_UNSUPPORTED without one */
static LfMelee *
require_melee(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfMelee *melee;

	session = require_session(user_data, name, error);
	if (session == NULL)
		return NULL;
	melee = lf_session_get_melee(session);
	if (melee == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the session has no melee", name);
	return melee;
}

/* the session's player entity, or LF_ERROR_UNSUPPORTED without one */
static LfEntity *
require_player_entity(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = require_session(user_data, name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the session has no player", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/*
 * lf.player.attack([direction]) -> true when a swing started.  The
 * direction is an LfSwingDirection nick ("down", "left", "up-right",
 * ...); none or nil swings in a random direction as click mode.  A
 * sheathed weapon is drawn first.  The hit lands at the swing's hit
 * frame, a few ticks later.
 */
static gboolean
host_player_attack(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMelee *melee;
	gint direction;

	(void)scripting;
	if (!lf_script_check_arity("lf.player.attack", n_args, 0, 1, error))
		return FALSE;
	melee = require_melee(user_data, "lf.player.attack", error);
	if (melee == NULL)
		return FALSE;

	direction = LF_SWING_DIRECTION_NONE;
	if (n_args == 1 && lf_script_value_get_string(&args[0]) != NULL &&
	    !lf_enum_from_nick(LF_TYPE_SWING_DIRECTION, lf_script_value_get_string(&args[0]),
	                       &direction)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.player.attack: unknown direction '%s'",
		            lf_script_value_get_string(&args[0]));
		return FALSE;
	}
	if (!lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	lf_script_return_boolean(return_value, lf_melee_attack(melee, (LfSwingDirection)direction));
	return TRUE;
}

/* lf.player.ready_weapon([on]) -> whether the weapon is drawn now;
 * without an argument it toggles, as the ready-weapon key */
static gboolean
host_player_ready_weapon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMelee *melee;

	(void)scripting;
	if (!lf_script_check_arity("lf.player.ready_weapon", n_args, 0, 1, error))
		return FALSE;
	melee = require_melee(user_data, "lf.player.ready_weapon", error);
	if (melee == NULL)
		return FALSE;

	if (n_args == 0 || lf_script_value_is_truthy(&args[0]) != lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	lf_script_return_boolean(return_value, lf_melee_is_ready(melee));
	return TRUE;
}

/* lf.player.weapon_ready() -> true while the weapon is drawn */
static gboolean
host_player_weapon_ready(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMelee *melee;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.weapon_ready", n_args, 0, 0, error))
		return FALSE;
	melee = require_melee(user_data, "lf.player.weapon_ready", error);
	if (melee == NULL)
		return FALSE;

	lf_script_return_boolean(return_value, lf_melee_is_ready(melee));
	return TRUE;
}

/* lf.player.health() -> current health points */
static gboolean
host_player_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.health", n_args, 0, 0, error))
		return FALSE;
	player = require_player_entity(user_data, "lf.player.health", error);
	if (player == NULL)
		return FALSE;

	lf_script_return_int(return_value, lf_entity_get_health(player));
	return TRUE;
}

/* lf.player.max_health() -> maximum health points */
static gboolean
host_player_max_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.max_health", n_args, 0, 0, error))
		return FALSE;
	player = require_player_entity(user_data, "lf.player.max_health", error);
	if (player == NULL)
		return FALSE;

	lf_script_return_int(return_value, lf_entity_get_max_health(player));
	return TRUE;
}

/* lf.player.dead() -> true after the player died (lf_session_is_player_dead()) */
static gboolean
host_player_dead(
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
	if (!lf_script_check_arity("lf.player.dead", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.player.dead", error);
	if (session == NULL)
		return FALSE;

	lf_script_return_boolean(return_value, lf_session_is_player_dead(session));
	return TRUE;
}

/* --- M7 contract: movement lane --- */

static gboolean
host_player_mode(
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
	if (!lf_script_check_arity("lf.player.mode", n_args, 0, 0, error))
		return FALSE;
	motor = require_motor(user_data, "lf.player.mode", error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_MOTOR_MODE, (gint)lf_player_motor_get_mode(motor)));
	return TRUE;
}

static gboolean
host_player_water_depth(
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
	if (!lf_script_check_arity("lf.player.water_depth", n_args, 0, 0, error))
		return FALSE;
	motor = require_motor(user_data, "lf.player.water_depth", error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_WATER_DEPTH,
	                                        (gint)lf_player_motor_get_water_depth(motor)));
	return TRUE;
}

/* the session's movement rules */
static LfMovement *
require_movement(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfMovement *movement;

	session = require_session(user_data, name, error);
	if (session == NULL)
		return NULL;
	movement = lf_session_get_movement(session);
	if (movement == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no movement rules",
		            name);
	return movement;
}

static gboolean
host_player_breath(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMovement *movement;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.breath", n_args, 0, 0, error))
		return FALSE;
	movement = require_movement(user_data, "lf.player.breath", error);
	if (movement == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_movement_get_breath(movement));
	return TRUE;
}

static gboolean
host_player_max_breath(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMovement *movement;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.max_breath", n_args, 0, 0, error))
		return FALSE;
	movement = require_movement(user_data, "lf.player.max_breath", error);
	if (movement == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_movement_get_max_breath(movement));
	return TRUE;
}

static gboolean
host_player_slipping(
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
	if (!lf_script_check_arity("lf.player.slipping", n_args, 0, 0, error))
		return FALSE;
	motor = require_motor(user_data, "lf.player.slipping", error);
	if (motor == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_motor_is_slipping(motor));
	return TRUE;
}

const LfHostFunction lf_script_api_player_functions[] = {
	{ "lf_player_x", host_player_x },
	{ "lf_player_y", host_player_y },
	{ "lf_player_z", host_player_z },
	{ "lf_player_yaw", host_player_yaw },
	{ "lf_player_pitch", host_player_pitch },
	{ "lf_player_look", host_player_look },
	{ "lf_player_face", host_player_face },
	{ "lf_player_teleport", host_player_teleport },
	{ "lf_player_approach", host_player_approach },
	{ "lf_player_move", host_player_move },
	{ "lf_player_stop", host_player_stop },
	{ "lf_player_jump", host_player_jump },
	{ "lf_player_crouch", host_player_crouch },
	{ "lf_player_sneak", host_player_sneak },
	{ "lf_player_walk_to", host_player_walk_to },
	{ "lf_player_walking", host_player_walking },
	{ "lf_player_fly_to", host_player_fly_to },
	{ "lf_player_flying", host_player_flying },
	{ "lf_player_state", host_player_state },
	{ "lf_player_grounded", host_player_grounded },
	{ "lf_player_activate", host_player_activate },
	{ "lf_player_name", host_player_name },
	{ "lf_player_class", host_player_class },
	{ "lf_player_attack", host_player_attack },
	{ "lf_player_ready_weapon", host_player_ready_weapon },
	{ "lf_player_weapon_ready", host_player_weapon_ready },
	{ "lf_player_health", host_player_health },
	{ "lf_player_max_health", host_player_max_health },
	{ "lf_player_dead", host_player_dead },
	/* M7 contract: movement lane */
	{ "lf_player_mode", host_player_mode },
	{ "lf_player_water_depth", host_player_water_depth },
	{ "lf_player_breath", host_player_breath },
	{ "lf_player_max_breath", host_player_max_breath },
	{ "lf_player_slipping", host_player_slipping },
	/* U8.7: every action a player has (lf-script-api-player-actions.c) */
	{ "lf_player_run", lf_script_player_run },
	{ "lf_player_walk", lf_script_player_walk },
	{ "lf_player_turn", lf_script_player_turn },
	{ "lf_player_rise", lf_script_player_rise },
	{ "lf_player_face_entity", lf_script_player_face_entity },
	{ "lf_player_attack_at", lf_script_player_attack_at },
	{ "lf_player_cast", lf_script_player_cast },
	{ "lf_player_use_item", lf_script_player_use_item },
	{ "lf_player_equip", lf_script_player_equip },
	{ "lf_player_unequip", lf_script_player_unequip },
	{ "lf_player_loot", lf_script_player_loot },
	{ "lf_player_talk", lf_script_player_talk },
	{ "lf_player_topics", lf_script_player_topics },
	{ "lf_player_ask", lf_script_player_ask },
	{ "lf_player_buy", lf_script_player_buy },
	{ "lf_player_sell", lf_script_player_sell },
	{ "lf_player_rest", lf_script_player_rest },
	{ "lf_player_travel", lf_script_player_travel },
	{ "lf_player_answer", lf_script_player_answer },
	{ "lf_player_message", lf_script_player_message },
	{ "lf_player_play_itself_task", lf_script_player_play_itself_task },
	{ "lf_player_autoplay", lf_script_player_autoplay },
	{ "lf_player_stop_playing", lf_script_player_stop_playing },
	{ NULL, NULL }
};
