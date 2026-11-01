/*
 * lf-script-api-agent.c - lf.agent.*: the player on autopilot
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.7), bound as the
 * nested table lf.agent and the flat names lf_agent_*.  It drives the
 * session's #LfAgent (src/agent/lf-agent.h):
 *
 *   go_to(x, y, z[, tolerance]) -> bool    walk there (grid inside,
 *                                          straight with avoidance out)
 *   goto_waypoint([uid]) -> bool           follow the quest guidance's
 *                                          waypoint (0 / nil: the focus)
 *   fight([radius]) -> bool                fight the foes nearby
 *   loot([radius]) -> bool                 take everything from bodies
 *                                          and treasure nearby
 *   exit() -> bool                         leave the dungeon or building
 *   return_to_town() -> bool               exit, then the location's middle
 *   stop()                                 cancel the goal
 *   busy() -> bool, goal() -> nick, status() -> nick, message() -> string|nil
 *   set_running(on), set_timeout(seconds)
 *   set_flight(on[, spell])                fly where nothing else reaches
 *                                          (M24; spell default "Levitate")
 *   travel_mode([mode]) -> nick            what a waypoint step across the
 *                                          map does: "stop" (default),
 *                                          "walk", "fast"
 *   looted() -> int, kills() -> int        what loot() and fight() did
 *
 * Every goal call returns at once with true (started) or raises.  In
 * Lua, called inside a task (lf.spawn / play_itself), the goal calls
 * wait until the goal ended and return lf.agent.status() == "done" (the
 * wrappers are installed after the coroutine library,
 * lf_script_api_install()); other backends poll busy() from their step
 * functions.  The name go_to (not goto) keeps clear of Lua's keyword.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* one host function's signature */
#define AGENT_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's agent, created on first use */
static LfAgent *
require_agent(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	return session != NULL ? lf_agent_ensure_for_session(session) : NULL;
}

/* an optional numeric argument; nil or absent gives @fallback */
static gboolean
optional_number(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gdouble        fallback,
	gdouble       *out,
	GError       **error
){
	*out = fallback;
	if (index >= n_args || !G_IS_VALUE(&args[index]) ||
	    (G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL))
		return TRUE;
	return lf_script_require_number(name, args, index, out, error);
}

AGENT_HOST(host_agent_go_to)
{
	LfAgent *agent;
	gfloat point[3];
	gdouble tolerance;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.go_to", n_args, 3, 4, error);
	if (agent == NULL || !lf_script_require_position("lf.agent.go_to", args, 0, point, error) ||
	    !optional_number("lf.agent.go_to", args, n_args, 3, 0.75, &tolerance, error) ||
	    !lf_agent_goto(agent, point, (gfloat)tolerance, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_goto_waypoint)
{
	LfAgent *agent;
	guint64 uid;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.goto_waypoint", n_args, 0, 1, error);
	if (agent == NULL)
		return FALSE;
	uid = 0;
	if (n_args == 1 && G_IS_VALUE(&args[0]) &&
	    !(G_VALUE_HOLDS_POINTER(&args[0]) && g_value_get_pointer(&args[0]) == NULL) &&
	    !lf_script_require_load_id("lf.agent.goto_waypoint", args, 0, &uid, error))
		return FALSE;
	if (!lf_agent_goto_waypoint(agent, uid, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_fight)
{
	LfAgent *agent;
	gdouble radius;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.fight", n_args, 0, 1, error);
	if (agent == NULL || !optional_number("lf.agent.fight", args, n_args, 0, 0.0, &radius, error) ||
	    !lf_agent_fight(agent, (gfloat)radius, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_loot)
{
	LfAgent *agent;
	gdouble radius;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.loot", n_args, 0, 1, error);
	if (agent == NULL || !optional_number("lf.agent.loot", args, n_args, 0, 0.0, &radius, error) ||
	    !lf_agent_loot(agent, (gfloat)radius, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_exit)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.exit", n_args, 0, 0, error);
	if (agent == NULL || !lf_agent_exit(agent, FALSE, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_return_to_town)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.return_to_town", n_args, 0, 0, error);
	if (agent == NULL || !lf_agent_exit(agent, TRUE, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_stop)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.stop", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_agent_stop(agent);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_busy)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.busy", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_agent_is_busy(agent));
	return TRUE;
}

AGENT_HOST(host_agent_goal)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.goal", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_AGENT_GOAL, (gint)lf_agent_get_goal(agent)));
	return TRUE;
}

AGENT_HOST(host_agent_status)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.status", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_AGENT_STATUS, (gint)lf_agent_get_status(agent)));
	return TRUE;
}

AGENT_HOST(host_agent_message)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.message", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_agent_get_message(agent));
	return TRUE;
}

AGENT_HOST(host_agent_set_running)
{
	LfAgent *agent;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.set_running", n_args, 1, 1, error);
	if (agent == NULL)
		return FALSE;
	lf_agent_set_running(agent, lf_script_value_is_truthy(&args[0]));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_set_flight)
{
	LfAgent *agent;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.set_flight", n_args, 1, 2, error);
	if (agent == NULL)
		return FALSE;
	lf_agent_set_flight(agent, lf_script_value_is_truthy(&args[0]),
	                    n_args >= 2 && G_VALUE_HOLDS_STRING(&args[1]) ? g_value_get_string(&args[1]) : NULL);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_set_timeout)
{
	LfAgent *agent;
	gdouble seconds;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.set_timeout", n_args, 1, 1, error);
	if (agent == NULL || !lf_script_require_number("lf.agent.set_timeout", args, 0, &seconds, error))
		return FALSE;
	lf_agent_set_timeout(agent, seconds);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

AGENT_HOST(host_agent_travel_mode)
{
	LfAgent *agent;
	const gchar *nick;
	gint value;

	(void)scripting;
	agent = require_agent(user_data, "lf.agent.travel_mode", n_args, 0, 1, error);
	if (agent == NULL)
		return FALSE;
	if (n_args == 1) {
		nick = lf_script_require_string("lf.agent.travel_mode", args, 0, error);
		if (nick == NULL)
			return FALSE;
		if (!lf_enum_from_nick(LF_TYPE_AGENT_TRAVEL, nick, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.agent.travel_mode: unknown mode \"%s\" (stop, walk, fast)", nick);
			return FALSE;
		}
		lf_agent_set_travel(agent, (LfAgentTravel)value);
	}
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_AGENT_TRAVEL, (gint)lf_agent_get_travel(agent)));
	return TRUE;
}

AGENT_HOST(host_agent_looted)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.looted", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_agent_get_looted(agent));
	return TRUE;
}

AGENT_HOST(host_agent_kills)
{
	LfAgent *agent;

	(void)scripting;
	(void)args;
	agent = require_agent(user_data, "lf.agent.kills", n_args, 0, 0, error);
	if (agent == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_agent_get_kills(agent));
	return TRUE;
}

const LfHostFunction lf_script_api_agent_functions[] = {
	{ "lf_agent_go_to", host_agent_go_to },
	{ "lf_agent_goto_waypoint", host_agent_goto_waypoint },
	{ "lf_agent_fight", host_agent_fight },
	{ "lf_agent_loot", host_agent_loot },
	{ "lf_agent_exit", host_agent_exit },
	{ "lf_agent_return_to_town", host_agent_return_to_town },
	{ "lf_agent_stop", host_agent_stop },
	{ "lf_agent_busy", host_agent_busy },
	{ "lf_agent_goal", host_agent_goal },
	{ "lf_agent_status", host_agent_status },
	{ "lf_agent_message", host_agent_message },
	{ "lf_agent_set_running", host_agent_set_running },
	{ "lf_agent_set_flight", host_agent_set_flight },
	{ "lf_agent_set_timeout", host_agent_set_timeout },
	{ "lf_agent_travel_mode", host_agent_travel_mode },
	{ "lf_agent_looted", host_agent_looted },
	{ "lf_agent_kills", host_agent_kills },
	{ NULL, NULL }
};
