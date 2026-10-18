/*
 * lf-script-api-gates.c - lf.gates.*: Oblivion gates (M13, U13.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.gates and the flat names lf_gates_*: whether a gate is open and
 * where, opening and closing one, its portal's and its sigil's
 * positions, entering and leaving its plane, the sigil, the raids, the
 * scheduler's next opening.  See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's gates (LF_ERROR_UNSUPPORTED without them) */
static LfGates *
require_gates(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfGates *gates;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	gates = lf_gates_get_for_session(session);
	if (gates == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no gates", name);
	return gates;
}

/* the common head of a host function taking no arguments */
#define GATES_HEAD(fname) \
	LfGates *gates; \
	(void)scripting; \
	if (!lf_script_check_arity(fname, n_args, 0, 0, error)) \
		return FALSE; \
	gates = require_gates(user_data, fname, error); \
	if (gates == NULL) \
		return FALSE

/* lf.gates.enabled() -> gates.enabled */
static gboolean
host_gates_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.enabled");
	(void)args;
	lf_script_return_boolean(return_value, lf_gates_is_enabled(gates));
	return TRUE;
}

/* lf.gates.id() -> the open gate's number, 0 when none is open */
static gboolean
host_gates_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfGate) gate = NULL;
	GATES_HEAD("lf.gates.id");

	(void)args;
	gate = lf_gates_get_open(gates);
	lf_script_return_int(return_value, gate != NULL ? (gint64)gate->id : 0);
	return TRUE;
}

/* lf.gates.town() -> the open gate's town, nil when none is open */
static gboolean
host_gates_town(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfGate) gate = NULL;
	GATES_HEAD("lf.gates.town");

	(void)args;
	gate = lf_gates_get_open(gates);
	lf_script_return_string(return_value, gate != NULL ? gate->town : NULL);
	return TRUE;
}

/* lf.gates.map_x() / map_y() -> the open gate's town's map pixel, nil none */
static gboolean
map_axis(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	gboolean      y,
	GValue       *return_value,
	GError      **error
){
	g_autoptr(LfGate) gate = NULL;
	LfGates *gates;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	gates = require_gates(user_data, name, error);
	if (gates == NULL)
		return FALSE;
	gate = lf_gates_get_open(gates);
	if (gate != NULL)
		lf_script_return_int(return_value, y ? gate->map_y : gate->map_x);
	return TRUE;
}

static gboolean
host_gates_map_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return map_axis(user_data, "lf.gates.map_x", n_args, FALSE, return_value, error);
}

static gboolean
host_gates_map_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return map_axis(user_data, "lf.gates.map_y", n_args, TRUE, return_value, error);
}

/* lf.gates.open([region, location]) -> the new gate's number */
static gboolean
host_gates_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfGate) gate = NULL;
	LfGates *gates;

	(void)scripting;
	if (!lf_script_check_arity("lf.gates.open", n_args, 0, 2, error))
		return FALSE;
	if (n_args == 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.gates.open: give both region and location, or none");
		return FALSE;
	}
	gates = require_gates(user_data, "lf.gates.open", error);
	if (gates == NULL)
		return FALSE;
	if (n_args == 2) {
		gdouble region;
		gdouble location;

		if (!lf_script_require_number("lf.gates.open", args, 0, &region, error) ||
		    !lf_script_require_number("lf.gates.open", args, 1, &location, error))
			return FALSE;
		gate = lf_gates_open_at(gates, (gint)region, (gint)location, error);
	} else {
		gate = lf_gates_open_near_player(gates, error);
	}
	if (gate == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)gate->id);
	return TRUE;
}

/* lf.gates.close() -> true when a gate closed (reason "script") */
static gboolean
host_gates_close(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.close");
	(void)args;
	lf_script_return_boolean(return_value, lf_gates_close(gates, LF_GATE_CLOSE_SCRIPT));
	return TRUE;
}

/* lf.gates.enter() -> true in the plane */
static gboolean
host_gates_enter(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.enter");
	(void)args;
	if (!lf_gates_enter(gates, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gates.leave() -> true back in the street */
static gboolean
host_gates_leave(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.leave");
	(void)args;
	if (!lf_gates_leave_plane(gates, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gates.in_plane() -> true in an Oblivion plane */
static gboolean
host_gates_in_plane(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.in_plane");
	(void)args;
	lf_script_return_boolean(return_value, lf_gates_is_in_plane(gates));
	return TRUE;
}

/* lf.gates.take_sigil() -> true when the gate closed */
static gboolean
host_gates_take_sigil(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.take_sigil");
	(void)args;
	if (!lf_gates_take_sigil(gates, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gates.raid() -> Daedra that came out near the player */
static gboolean
host_gates_raid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.raid");
	(void)args;
	lf_script_return_int(return_value, lf_gates_raid(gates));
	return TRUE;
}

/* lf.gates.raiders() -> raiders alive in the active space */
static gboolean
host_gates_raiders(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.raiders");
	(void)args;
	lf_script_return_int(return_value, lf_gates_get_raiders(gates));
	return TRUE;
}

/* lf.gates.warden() -> the warden's load id, nil before it stood */
static gboolean
host_gates_warden(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	guint64 warden;
	GATES_HEAD("lf.gates.warden");

	(void)args;
	warden = lf_gates_get_warden(gates);
	if (warden != 0)
		lf_script_return_load_id(return_value, warden);
	return TRUE;
}

/* the portal's foot (@sigil 0), the sigil's centre (1) or its approach (2), axis @axis; nil when unknown */
static gboolean
position_axis(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	gint          sigil,
	guint         axis,
	GValue       *return_value,
	GError      **error
){
	LfGates *gates;
	gfloat point[3];
	gboolean known;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	gates = require_gates(user_data, name, error);
	if (gates == NULL)
		return FALSE;
	if (sigil == 2)
		known = lf_gates_get_sigil_approach(gates, point);
	else
		known = sigil ? lf_gates_get_sigil_position(gates, point) : lf_gates_get_position(gates, point);
	if (known)
		lf_script_return_double(return_value, (gdouble)point[axis]);
	return TRUE;
}

#define POSITION_HOST(fn, fname, sigil, axis) \
	static gboolean \
	fn( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	){ \
		(void)scripting; \
		(void)args; \
		return position_axis(user_data, fname, n_args, sigil, axis, return_value, error); \
	}

/* lf.gates.x() / y() / z(): the portal's foot in the street, nil else */
POSITION_HOST(host_gates_x, "lf.gates.x", FALSE, 0)
POSITION_HOST(host_gates_y, "lf.gates.y", FALSE, 1)
POSITION_HOST(host_gates_z, "lf.gates.z", FALSE, 2)
/* lf.gates.sigil_x() / sigil_y() / sigil_z(): the sigil in the plane */
POSITION_HOST(host_gates_sigil_x, "lf.gates.sigil_x", TRUE, 0)
POSITION_HOST(host_gates_sigil_y, "lf.gates.sigil_y", TRUE, 1)
POSITION_HOST(host_gates_sigil_z, "lf.gates.sigil_z", TRUE, 2)
/* lf.gates.approach_x() / approach_y() / approach_z(): open floor before the sigil */
POSITION_HOST(host_gates_approach_x, "lf.gates.approach_x", 2, 0)
POSITION_HOST(host_gates_approach_y, "lf.gates.approach_y", 2, 1)
POSITION_HOST(host_gates_approach_z, "lf.gates.approach_z", 2, 2)

/* lf.gates.next_opening() -> game seconds of the next scheduled gate, nil none */
static gboolean
host_gates_next_opening(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	guint64 seconds;
	GATES_HEAD("lf.gates.next_opening");

	(void)args;
	if (lf_gates_get_next_opening(gates, &seconds))
		lf_script_return_double(return_value, (gdouble)seconds);
	return TRUE;
}

/* lf.gates.closed() -> gates the character closed with their sigils */
static gboolean
host_gates_closed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.closed");
	(void)args;
	lf_script_return_int(return_value, lf_gates_get_closed_count(gates));
	return TRUE;
}

/* lf.gates.raids() -> raids the open gate sent, 0 none open */
static gboolean
host_gates_raids(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfGate) gate = NULL;
	GATES_HEAD("lf.gates.raids");

	(void)args;
	gate = lf_gates_get_open(gates);
	lf_script_return_int(return_value, gate != NULL ? gate->raids : 0);
	return TRUE;
}

/* lf.gates.slain() -> Daedra of the open gate's plane killed */
static gboolean
host_gates_slain(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfGate) gate = NULL;
	GATES_HEAD("lf.gates.slain");

	(void)args;
	gate = lf_gates_get_open(gates);
	lf_script_return_int(return_value, gate != NULL ? gate->slain : 0);
	return TRUE;
}

/* lf.gates.announcement() -> the herald's last text, nil none */
static gboolean
host_gates_announcement(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GATES_HEAD("lf.gates.announcement");
	(void)args;
	lf_script_return_string(return_value, lf_gates_get_last_announcement(gates));
	return TRUE;
}

const LfHostFunction lf_script_api_gates_functions[] = {
	{ "lf_gates_enabled", host_gates_enabled },
	{ "lf_gates_id", host_gates_id },
	{ "lf_gates_town", host_gates_town },
	{ "lf_gates_map_x", host_gates_map_x },
	{ "lf_gates_map_y", host_gates_map_y },
	{ "lf_gates_open", host_gates_open },
	{ "lf_gates_close", host_gates_close },
	{ "lf_gates_enter", host_gates_enter },
	{ "lf_gates_leave", host_gates_leave },
	{ "lf_gates_in_plane", host_gates_in_plane },
	{ "lf_gates_take_sigil", host_gates_take_sigil },
	{ "lf_gates_raid", host_gates_raid },
	{ "lf_gates_raiders", host_gates_raiders },
	{ "lf_gates_warden", host_gates_warden },
	{ "lf_gates_x", host_gates_x },
	{ "lf_gates_y", host_gates_y },
	{ "lf_gates_z", host_gates_z },
	{ "lf_gates_sigil_x", host_gates_sigil_x },
	{ "lf_gates_sigil_y", host_gates_sigil_y },
	{ "lf_gates_sigil_z", host_gates_sigil_z },
	{ "lf_gates_approach_x", host_gates_approach_x },
	{ "lf_gates_approach_y", host_gates_approach_y },
	{ "lf_gates_approach_z", host_gates_approach_z },
	{ "lf_gates_next_opening", host_gates_next_opening },
	{ "lf_gates_closed", host_gates_closed },
	{ "lf_gates_raids", host_gates_raids },
	{ "lf_gates_slain", host_gates_slain },
	{ "lf_gates_announcement", host_gates_announcement },
	{ NULL, NULL }
};
