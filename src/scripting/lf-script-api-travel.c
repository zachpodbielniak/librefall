/*
 * lf-script-api-travel.c - lf.travel.*: fast travel and random encounters
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 lane travel), bound as the
 * nested table lf.travel and the flat names lf_travel_* (registered by
 * the M6 contract in LF_SCRIPT_API_MODULES).  Everything works on the
 * session the API learnt from world-ready (or the mod host):
 *
 *   x(), y()                    the player's map pixel
 *   can_travel()                the travel map's rules allow a trip
 *   time(x, y [, cautious, inn, ship])   minutes of a trip (the popup's
 *                               choices: cautious, inns and ship default
 *                               to true)
 *   days(x, y [, ...])          the popup's day count
 *   cost(x, y [, ...])          the trip's gold
 *   go(x, y [, ...])            lf_travel_execute(); errors on refusal;
 *                               returns true when an encounter stopped
 *                               the trip
 *   go_to(name [, region])      the same to a location by name
 *   discover(x, y)              the location shows on the travel map
 *   discovered()                locations the player discovered
 *   reveal(on)                  show every location (not saved)
 *   ambushes(on)                trips may be interrupted
 *   owns_ship(on)               the player owns a ship
 *   encounters(on)              wandering monsters spawn
 *   spawn_encounter([table])    a random encounter now (its load id)
 *   encounter_count()           random encounters so far
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "travel/lf-travel-time.h"
#include "travel/lf-travel.h"
#include "travel/lf-encounters.h"
#include "scripting/lf-script-api-roads-private.h"

/* the session, or an error */
static LfSession *
require_session(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	return lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
}

/* argument @index as a boolean; absent or nil gives @fallback */
static gboolean
optional_bool(
	const GValue *args,
	guint         n_args,
	guint         index,
	gboolean      fallback
){
	if (index >= n_args || !G_IS_VALUE(&args[index]))
		return fallback;
	return lf_script_value_is_truthy(&args[index]);
}

/* x, y and the optional choices of a trip */
static gboolean
read_trip(
	const gchar      *name,
	const GValue     *args,
	guint             n_args,
	gint             *out_x,
	gint             *out_y,
	LfTravelOptions  *out_choices,
	GError          **error
){
	gdouble x;
	gdouble y;

	if (!lf_script_check_arity(name, n_args, 2, 5, error) ||
	    !lf_script_require_number(name, args, 0, &x, error) ||
	    !lf_script_require_number(name, args, 1, &y, error))
		return FALSE;
	*out_x = (gint)x;
	*out_y = (gint)y;
	lf_travel_options_init(out_choices);
	out_choices->speed_cautious = optional_bool(args, n_args, 2, TRUE);
	out_choices->sleep_inn = optional_bool(args, n_args, 3, TRUE);
	out_choices->travel_ship = optional_bool(args, n_args, 4, TRUE);
	return TRUE;
}

/* a plan of the session's travel for the arguments */
static gboolean
plan_trip(
	gpointer          user_data,
	const gchar      *name,
	guint             n_args,
	const GValue     *args,
	LfSession       **out_session,
	LfTravelPlan     *out_plan,
	GError          **error
){
	LfTravelOptions choices;
	LfSession *session;
	gint x;
	gint y;

	if (!read_trip(name, args, n_args, &x, &y, &choices, error))
		return FALSE;
	session = require_session(user_data, name, error);
	if (session == NULL)
		return FALSE;
	if (!lf_travel_plan(lf_travel_get_for_session(session), session, x, y, &choices, out_plan,
	                    error))
		return FALSE;
	if (out_session != NULL)
		*out_session = session;
	return TRUE;
}

static gboolean
host_travel_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint x;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.travel.x", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.x", error);
	if (session == NULL)
		return FALSE;
	if (lf_travel_get_player_pixel(session, &x, NULL))
		lf_script_return_int(return_value, x);
	return TRUE;
}

static gboolean
host_travel_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint y;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.travel.y", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.y", error);
	if (session == NULL)
		return FALSE;
	if (lf_travel_get_player_pixel(session, NULL, &y))
		lf_script_return_int(return_value, y);
	return TRUE;
}

static gboolean
host_travel_can_travel(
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
	if (!lf_script_check_arity("lf.travel.can_travel", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.can_travel", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_travel_check_can_travel(session, NULL));
	return TRUE;
}

static gboolean
host_travel_time(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTravelPlan plan;

	(void)scripting;
	if (!plan_trip(user_data, "lf.travel.time", n_args, args, NULL, &plan, error))
		return FALSE;
	lf_script_return_int(return_value, plan.minutes);
	return TRUE;
}

static gboolean
host_travel_days(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTravelPlan plan;

	(void)scripting;
	if (!plan_trip(user_data, "lf.travel.days", n_args, args, NULL, &plan, error))
		return FALSE;
	lf_script_return_int(return_value, plan.days);
	return TRUE;
}

static gboolean
host_travel_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTravelPlan plan;

	(void)scripting;
	if (!plan_trip(user_data, "lf.travel.cost", n_args, args, NULL, &plan, error))
		return FALSE;
	lf_script_return_int(return_value, plan.total_cost);
	return TRUE;
}

static gboolean
host_travel_go(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTravelResult result;
	LfTravelPlan plan;
	LfSession *session;

	(void)scripting;
	session = NULL;
	if (!plan_trip(user_data, "lf.travel.go", n_args, args, &session, &plan, error))
		return FALSE;
	if (!lf_travel_execute(lf_travel_get_for_session(session), session, &plan, &result, error))
		return FALSE;
	lf_script_return_boolean(return_value, result.interrupted);
	return TRUE;
}

static gboolean
host_travel_go_to(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTravelResult result;
	LfSession *session;
	const gchar *location;
	const gchar *region;

	(void)scripting;
	if (!lf_script_check_arity("lf.travel.go_to", n_args, 1, 2, error))
		return FALSE;
	location = lf_script_require_string("lf.travel.go_to", args, 0, error);
	if (location == NULL)
		return FALSE;
	region = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	session = require_session(user_data, "lf.travel.go_to", error);
	if (session == NULL)
		return FALSE;
	if (!lf_travel_to_location(lf_travel_get_for_session(session), session, region, location,
	                           NULL, &result, error))
		return FALSE;
	lf_script_return_boolean(return_value, result.interrupted);
	return TRUE;
}

static gboolean
host_travel_discover(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gdouble x;
	gdouble y;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.travel.discover", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.travel.discover", args, 0, &x, error) ||
	    !lf_script_require_number("lf.travel.discover", args, 1, &y, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.discover", error);
	if (session == NULL)
		return FALSE;
	lf_travel_discover(lf_travel_get_for_session(session), (gint)x, (gint)y);
	return TRUE;
}

static gboolean
host_travel_discovered(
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
	if (!lf_script_check_arity("lf.travel.discovered", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.discovered", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_travel_get_discovered_count(lf_travel_get_for_session(session)));
	return TRUE;
}

/* the switches: one boolean argument */
static gboolean
switch_argument(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	LfSession    **out_session,
	gboolean      *out_on,
	GError       **error
){
	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	*out_session = require_session(user_data, name, error);
	if (*out_session == NULL)
		return FALSE;
	*out_on = lf_script_value_is_truthy(&args[0]);
	return TRUE;
}

static gboolean
host_travel_reveal(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gboolean on;

	(void)scripting;
	(void)return_value;
	if (!switch_argument(user_data, "lf.travel.reveal", n_args, args, &session, &on, error))
		return FALSE;
	lf_travel_set_reveal_all(lf_travel_get_for_session(session), on);
	return TRUE;
}

static gboolean
host_travel_ambushes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gboolean on;

	(void)scripting;
	(void)return_value;
	if (!switch_argument(user_data, "lf.travel.ambushes", n_args, args, &session, &on, error))
		return FALSE;
	lf_travel_set_encounters(lf_travel_get_for_session(session), on);
	return TRUE;
}

static gboolean
host_travel_owns_ship(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gboolean on;

	(void)scripting;
	(void)return_value;
	if (!switch_argument(user_data, "lf.travel.owns_ship", n_args, args, &session, &on, error))
		return FALSE;
	lf_travel_set_owns_ship(lf_travel_get_for_session(session), on);
	return TRUE;
}

static gboolean
host_travel_encounters(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gboolean on;

	(void)scripting;
	(void)return_value;
	if (!switch_argument(user_data, "lf.travel.encounters", n_args, args, &session, &on, error))
		return FALSE;
	lf_encounters_set_enabled(lf_encounters_get_for_session(session), on);
	return TRUE;
}

static gboolean
host_travel_spawn_encounter(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEnemy *enemy;
	gdouble table;

	(void)scripting;
	table = -1.0;
	if (!lf_script_check_arity("lf.travel.spawn_encounter", n_args, 0, 1, error))
		return FALSE;
	if (n_args > 0 && G_IS_VALUE(&args[0]) &&
	    !lf_script_require_number("lf.travel.spawn_encounter", args, 0, &table, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.spawn_encounter", error);
	if (session == NULL)
		return FALSE;
	enemy = lf_encounters_spawn(lf_encounters_get_for_session(session), session, (gint)table,
	                            error);
	if (enemy == NULL)
		return FALSE;
	lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(enemy)));
	return TRUE;
}

static gboolean
host_travel_encounter_count(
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
	if (!lf_script_check_arity("lf.travel.encounter_count", n_args, 0, 0, error))
		return FALSE;
	session = require_session(user_data, "lf.travel.encounter_count", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_encounters_get_spawn_count(lf_encounters_get_for_session(session)));
	return TRUE;
}

const LfHostFunction lf_script_api_travel_functions[] = {
	{ "lf_travel_x", host_travel_x },
	{ "lf_travel_y", host_travel_y },
	{ "lf_travel_can_travel", host_travel_can_travel },
	{ "lf_travel_time", host_travel_time },
	{ "lf_travel_days", host_travel_days },
	{ "lf_travel_cost", host_travel_cost },
	{ "lf_travel_go", host_travel_go },
	{ "lf_travel_go_to", host_travel_go_to },
	{ "lf_travel_discover", host_travel_discover },
	{ "lf_travel_discovered", host_travel_discovered },
	{ "lf_travel_reveal", host_travel_reveal },
	{ "lf_travel_ambushes", host_travel_ambushes },
	{ "lf_travel_owns_ship", host_travel_owns_ship },
	{ "lf_travel_encounters", host_travel_encounters },
	{ "lf_travel_spawn_encounter", host_travel_spawn_encounter },
	{ "lf_travel_encounter_count", host_travel_encounter_count },
	/* M10 (U10.2): real-time travel, the Portal Stone, the carriages */
	LF_SCRIPT_API_ROADS_TRAVEL_ENTRIES
	{ NULL, NULL }
};
