/*
 * lf-script-api-roads.c - lf.roads.* and lf.travel.*'s real-time travel,
 * the road autopilot, the Portal Stone and the gate carriages
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The roads area module of the lf.* script API (M10 unit U10.2,
 * docs/travel/realtime.org), lf_roads_*.  Its lf_travel_* functions are
 * listed in the travel area's table (lf-script-api-travel.c, through
 * lf-script-api-roads-private.h) so they join lf.travel.*.
 * Functions that set out return true, or the refusal as a string.
 *
 *   lf.roads.ready() -> bool             the network is built
 *   lf.roads.build() -> bool             builds it (or reads the cache)
 *   lf.roads.painted() -> bool           the terrain paints it (travel.roads)
 *   lf.roads.kind(x, y) -> string        "road", "track" or "none"
 *   lf.roads.mask(x, y) -> int           the compass bits of roads and tracks
 *   lf.roads.nearest(x, y, r) -> string  "x,y" of the nearest path, or nil
 *   lf.roads.route(fx, fy, tx, ty) -> string
 *                                        "points,distance,cost,share", or nil
 *   lf.roads.stats() -> string           "roads,tracks,unrouted"
 *   lf.travel.realtime(x, y [, mode]) -> true or why not
 *   lf.travel.realtime_to(name [, mode]) -> true or why not
 *   lf.travel.realtime_point(world_x, world_z [, mode]) -> true or why not
 *   lf.travel.autopilot() -> true or why not   follow the road
 *   lf.travel.resume() -> true or why not
 *   lf.travel.cancel()
 *   lf.travel.journey() -> string        the state: "idle", "travelling", ...
 *   lf.travel.stopped_by() -> string     the last stop's reason
 *   lf.travel.stop_place() -> string     the place that stopped it, or nil
 *   lf.travel.destination() -> string    or nil
 *   lf.travel.mode() -> string           "walk", "ride", "carriage"
 *   lf.travel.rate() -> number           the time compression now
 *   lf.travel.on_road() -> bool
 *   lf.travel.distance() -> number       metres carried
 *   lf.travel.remaining() -> number      metres left
 *   lf.travel.travelled() -> number      game seconds on the move
 *   lf.travel.rested() -> number         game seconds at inns and camps
 *   lf.travel.nights() -> string         "inns,camps"
 *   lf.travel.discover_nearby() -> int   dungeons discovered now
 *   lf.travel.approached() -> int        dungeons discovered on approach
 *   lf.travel.clock() -> number          the game clock, seconds since year 0
 *   lf.travel.speed([mode]) -> number    metres a second at normal speed
 *   lf.travel.view([open]) -> bool       the travel view (windowed game only)
 *   lf.travel.portal_give() -> bool      a Portal Stone in the pack
 *   lf.travel.portal_bind() -> int or why not   the place's index (0-based)
 *   lf.travel.portal_count() -> int
 *   lf.travel.portal_place(i) -> string  or nil
 *   lf.travel.portal_go(i) -> true or why not
 *   lf.travel.carriages() -> int         gate blocks patched
 *   lf.travel.fares() -> string          "name:gold:days;..." nearest first
 *   lf.travel.ride(i [, realtime]) -> true or why not
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-roads-private.h"

#include <math.h>
#include <string.h>

/* the session after an arity check */
static LfSession *
session_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	return lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
}

static LfJourney *
journey_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfJourney *journey;

	session = session_of(user_data, name, n_args, min_args, max_args, error);
	if (session == NULL)
		return NULL;
	journey = lf_journey_get_for_session(session);
	if (journey == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no journey", name);
	return journey;
}

/* an integer argument */
static gboolean
int_arg(
	const gchar  *name,
	const GValue *args,
	guint         index,
	gint         *out,
	GError      **error
){
	gdouble v;

	if (!lf_script_require_number(name, args, index, &v, error))
		return FALSE;
	*out = (gint)v;
	return TRUE;
}

/* an optional mode argument (default "walk") */
static gboolean
mode_arg(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	LfJourneyMode *out,
	GError       **error
){
	const gchar *nick;
	gint value;

	*out = LF_JOURNEY_MODE_WALK;
	if (n_args <= index)
		return TRUE;
	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_JOURNEY_MODE, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no mode \"%s\"", name, nick);
		return FALSE;
	}
	*out = (LfJourneyMode)value;
	return TRUE;
}

/* true, or the refusal's text */
static void
return_outcome(
	GValue   *out,
	gboolean  ok,
	GError   *refused
){
	if (ok)
		lf_script_return_boolean(out, TRUE);
	else
		lf_script_return_string(out, refused != NULL ? refused->message : "refused");
}

/* =========================================================================
 * lf.roads
 * ========================================================================= */

static LfRoadNetwork *
roads_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         n,
	GError      **error
){
	LfJourney *journey;

	journey = journey_of(user_data, name, n_args, n, n, error);
	if (journey == NULL)
		return NULL;
	return lf_journey_ensure_roads(journey, error);
}

static gboolean
host_roads_ready(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfJourney *journey;

	(void)scripting;
	(void)args;
	journey = journey_of(user_data, "lf.roads.ready", n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_journey_get_roads(journey) != NULL);
	return TRUE;
}

static gboolean
host_roads_build(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;

	(void)scripting;
	(void)args;
	journey = journey_of(user_data, "lf.roads.build", n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_journey_ensure_roads(journey, &refused) != NULL);
	return TRUE;
}

static gboolean
host_roads_painted(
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
	session = session_of(user_data, "lf.roads.painted", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_get_roads(lf_session_get_world(session)) != NULL);
	return TRUE;
}

static gboolean
host_roads_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRoadNetwork *roads;
	gint x;
	gint y;

	(void)scripting;
	roads = roads_of(user_data, "lf.roads.kind", n_args, 2, error);
	if (roads == NULL || !int_arg("lf.roads.kind", args, 0, &x, error) ||
	    !int_arg("lf.roads.kind", args, 1, &y, error))
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ROAD_KIND, (gint)lf_road_network_get_kind(roads, x, y)));
	return TRUE;
}

static gboolean
host_roads_mask(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRoadNetwork *roads;
	gint x;
	gint y;

	(void)scripting;
	roads = roads_of(user_data, "lf.roads.mask", n_args, 2, error);
	if (roads == NULL || !int_arg("lf.roads.mask", args, 0, &x, error) ||
	    !int_arg("lf.roads.mask", args, 1, &y, error))
		return FALSE;
	lf_script_return_int(return_value, lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_ROAD) |
	                                   lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_TRACK));
	return TRUE;
}

static gboolean
host_roads_nearest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRoadNetwork *roads;
	gint x;
	gint y;
	gint r;
	gint ox;
	gint oy;

	(void)scripting;
	roads = roads_of(user_data, "lf.roads.nearest", n_args, 3, error);
	if (roads == NULL || !int_arg("lf.roads.nearest", args, 0, &x, error) ||
	    !int_arg("lf.roads.nearest", args, 1, &y, error) ||
	    !int_arg("lf.roads.nearest", args, 2, &r, error))
		return FALSE;
	if (lf_road_network_find_nearest(roads, x, y, MAX(r, 0), LF_ROAD_KIND_TRACK, &ox, &oy)) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("%d,%d", ox, oy);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

static gboolean
host_roads_route(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfRoadRoute) route = NULL;
	g_autofree gchar *text = NULL;
	LfRoadNetwork *roads;
	gint v[4];
	guint i;

	(void)scripting;
	roads = roads_of(user_data, "lf.roads.route", n_args, 4, error);
	if (roads == NULL)
		return FALSE;
	for (i = 0; i < 4; i++) {
		if (!int_arg("lf.roads.route", args, i, &v[i], error))
			return FALSE;
	}
	route = lf_road_network_find_route(roads, v[0], v[1], v[2], v[3], NULL);
	if (route == NULL)
		return TRUE;
	text = g_strdup_printf("%u,%.3f,%.3f,%.3f", lf_road_route_get_length(route),
	                       lf_road_route_get_distance(route), lf_road_route_get_cost(route),
	                       lf_road_route_get_road_share(route));
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_roads_stats(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfRoadNetwork *roads;
	LfRoadStats s;

	(void)scripting;
	(void)args;
	roads = roads_of(user_data, "lf.roads.stats", n_args, 0, error);
	if (roads == NULL)
		return FALSE;
	lf_road_network_get_stats(roads, &s);
	text = g_strdup_printf("%u,%u,%u", s.road_pixels, s.track_pixels, s.unrouted);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* =========================================================================
 * lf.travel: journeys
 * ========================================================================= */

gboolean
lf_script_journey_realtime(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;
	LfJourneyMode mode;
	gint x;
	gint y;

	(void)scripting;
	journey = journey_of(user_data, "lf.travel.realtime", n_args, 2, 3, error);
	if (journey == NULL || !int_arg("lf.travel.realtime", args, 0, &x, error) ||
	    !int_arg("lf.travel.realtime", args, 1, &y, error) ||
	    !mode_arg("lf.travel.realtime", n_args, args, 2, &mode, error))
		return FALSE;
	return_outcome(return_value, lf_journey_travel_to(journey, x, y, mode, &refused), refused);
	return TRUE;
}

gboolean
lf_script_journey_realtime_to(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;
	LfJourneyMode mode;
	const gchar *name;

	(void)scripting;
	journey = journey_of(user_data, "lf.travel.realtime_to", n_args, 1, 2, error);
	if (journey == NULL)
		return FALSE;
	name = lf_script_require_string("lf.travel.realtime_to", args, 0, error);
	if (name == NULL || !mode_arg("lf.travel.realtime_to", n_args, args, 1, &mode, error))
		return FALSE;
	return_outcome(return_value, lf_journey_travel_to_location(journey, NULL, name, mode, &refused), refused);
	return TRUE;
}

gboolean
lf_script_journey_realtime_point(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;
	LfJourneyMode mode;
	gdouble wx;
	gdouble wz;

	(void)scripting;
	journey = journey_of(user_data, "lf.travel.realtime_point", n_args, 2, 3, error);
	if (journey == NULL || !lf_script_require_number("lf.travel.realtime_point", args, 0, &wx, error) ||
	    !lf_script_require_number("lf.travel.realtime_point", args, 1, &wz, error) ||
	    !mode_arg("lf.travel.realtime_point", n_args, args, 2, &mode, error))
		return FALSE;
	return_outcome(return_value, lf_journey_travel_to_point(journey, wx, wz, mode, &refused), refused);
	return TRUE;
}

gboolean
lf_script_journey_autopilot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;

	(void)scripting;
	(void)args;
	journey = journey_of(user_data, "lf.travel.autopilot", n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	return_outcome(return_value, lf_journey_follow_road(journey, &refused), refused);
	return TRUE;
}

gboolean
lf_script_journey_resume(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfJourney *journey;

	(void)scripting;
	(void)args;
	journey = journey_of(user_data, "lf.travel.resume", n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	return_outcome(return_value, lf_journey_resume(journey, &refused), refused);
	return TRUE;
}

gboolean
lf_script_journey_cancel(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfJourney *journey;

	(void)scripting;
	(void)args;
	(void)return_value;
	journey = journey_of(user_data, "lf.travel.cancel", n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	lf_journey_cancel(journey, LF_JOURNEY_STOP_CANCELLED);
	return TRUE;
}

/* the getters: one function per value */
typedef enum {
	GET_STATE,
	GET_STOP,
	GET_STOP_PLACE,
	GET_DESTINATION,
	GET_MODE,
	GET_RATE,
	GET_ON_ROAD,
	GET_DISTANCE,
	GET_REMAINING,
	GET_TRAVELLED,
	GET_RESTED,
	GET_NIGHTS,
	GET_APPROACHED,
	GET_DISCOVER
} Getter;

static gboolean
getter(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	GValue       *out,
	Getter        what,
	GError      **error
){
	LfJourney *journey;

	journey = journey_of(user_data, name, n_args, 0, 0, error);
	if (journey == NULL)
		return FALSE;
	switch (what) {
	case GET_STATE:
		lf_script_return_string(out, lf_enum_to_nick(LF_TYPE_JOURNEY_STATE, (gint)lf_journey_get_state(journey)));
		break;
	case GET_STOP:
		lf_script_return_string(out, lf_enum_to_nick(LF_TYPE_JOURNEY_STOP, (gint)lf_journey_get_stop(journey)));
		break;
	case GET_STOP_PLACE:
		lf_script_return_string(out, lf_journey_get_stop_place(journey));
		break;
	case GET_DESTINATION:
		lf_script_return_string(out, lf_journey_get_destination(journey, NULL, NULL));
		break;
	case GET_MODE:
		lf_script_return_string(out, lf_enum_to_nick(LF_TYPE_JOURNEY_MODE, (gint)lf_journey_get_mode(journey)));
		break;
	case GET_RATE:
		lf_script_return_double(out, lf_journey_get_rate(journey));
		break;
	case GET_ON_ROAD:
		lf_script_return_boolean(out, lf_journey_is_on_road(journey));
		break;
	case GET_DISTANCE:
		lf_script_return_double(out, lf_journey_get_distance(journey));
		break;
	case GET_REMAINING:
		lf_script_return_double(out, lf_journey_get_remaining(journey));
		break;
	case GET_TRAVELLED:
		lf_script_return_double(out, lf_journey_get_travelled_seconds(journey));
		break;
	case GET_RESTED:
		lf_script_return_double(out, lf_journey_get_rested_seconds(journey));
		break;
	case GET_NIGHTS:
		{
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("%u,%u", lf_journey_get_inn_nights(journey),
			                       lf_journey_get_camp_nights(journey));
			lf_script_return_string(out, text);
		}
		break;
	case GET_APPROACHED:
		lf_script_return_int(out, lf_journey_get_discovered_count(journey));
		break;
	case GET_DISCOVER:
		lf_script_return_int(out, lf_journey_discover_nearby(journey));
		break;
	default:
		break;
	}
	return TRUE;
}

#define GETTER(fn, lname, what) \
	gboolean \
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
		return getter(user_data, lname, n_args, return_value, what, error); \
	}

GETTER(lf_script_journey_journey, "lf.travel.journey", GET_STATE)
GETTER(lf_script_journey_stopped_by, "lf.travel.stopped_by", GET_STOP)
GETTER(lf_script_journey_stop_place, "lf.travel.stop_place", GET_STOP_PLACE)
GETTER(lf_script_journey_destination, "lf.travel.destination", GET_DESTINATION)
GETTER(lf_script_journey_mode, "lf.travel.mode", GET_MODE)
GETTER(lf_script_journey_rate, "lf.travel.rate", GET_RATE)
GETTER(lf_script_journey_on_road, "lf.travel.on_road", GET_ON_ROAD)
GETTER(lf_script_journey_distance, "lf.travel.distance", GET_DISTANCE)
GETTER(lf_script_journey_remaining, "lf.travel.remaining", GET_REMAINING)
GETTER(lf_script_journey_travelled, "lf.travel.travelled", GET_TRAVELLED)
GETTER(lf_script_journey_rested, "lf.travel.rested", GET_RESTED)
GETTER(lf_script_journey_nights, "lf.travel.nights", GET_NIGHTS)
GETTER(lf_script_journey_approached, "lf.travel.approached", GET_APPROACHED)
GETTER(lf_script_journey_discover_nearby, "lf.travel.discover_nearby", GET_DISCOVER)

/* lf.travel.view([open]) -> bool: the travel view (the windowed game) */
gboolean
lf_script_journey_view(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;

	(void)scripting;
	if (!lf_script_check_arity("lf.travel.view", n_args, 0, 1, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.travel.view", error);
	if (game == NULL)
		return FALSE;
	if (n_args > 0)
		lf_game_set_travel_view(game, G_VALUE_HOLDS_BOOLEAN(&args[0]) && g_value_get_boolean(&args[0]));
	lf_script_return_boolean(return_value, lf_game_get_travel_view(game));
	return TRUE;
}

/* lf.travel.speed([mode]) -> number: metres a real second at normal speed */
gboolean
lf_script_journey_speed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfJourney *journey;
	LfJourneyMode mode;

	(void)scripting;
	journey = journey_of(user_data, "lf.travel.speed", n_args, 0, 1, error);
	if (journey == NULL || !mode_arg("lf.travel.speed", n_args, args, 0, &mode, error))
		return FALSE;
	lf_script_return_double(return_value, lf_journey_get_speed(journey, mode));
	return TRUE;
}

/* lf.travel.clock() -> number: the game clock, seconds since year 0 */
gboolean
lf_script_journey_clock(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfWorldTime *clock;

	(void)scripting;
	(void)args;
	session = session_of(user_data, "lf.travel.clock", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	clock = lf_session_get_world_time(session);
	lf_script_return_double(return_value, (gdouble)lf_world_time_to_seconds(clock) +
	                                      (lf_world_time_get_second(clock) -
	                                       floor(lf_world_time_get_second(clock))));
	return TRUE;
}

/* =========================================================================
 * lf.travel: the Portal Stone
 * ========================================================================= */

static LfPortalStone *
stone_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         n,
	GError      **error
){
	LfSession *session;
	LfPortalStone *stone;

	session = session_of(user_data, name, n_args, n, n, error);
	if (session == NULL)
		return NULL;
	stone = lf_portal_stone_get_for_session(session);
	if (stone == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no Portal Stone", name);
	return stone;
}

gboolean
lf_script_journey_portal_give(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPortalStone *stone;

	(void)scripting;
	(void)args;
	stone = stone_of(user_data, "lf.travel.portal_give", n_args, 0, error);
	if (stone == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_portal_stone_give(stone, NULL) != NULL);
	return TRUE;
}

gboolean
lf_script_journey_portal_bind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfPortalStone *stone;
	gint index;

	(void)scripting;
	(void)args;
	stone = stone_of(user_data, "lf.travel.portal_bind", n_args, 0, error);
	if (stone == NULL)
		return FALSE;
	index = lf_portal_stone_bind_here(stone, &refused);
	if (index >= 0)
		lf_script_return_int(return_value, index);
	else
		lf_script_return_string(return_value, refused->message);
	return TRUE;
}

gboolean
lf_script_journey_portal_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPortalStone *stone;

	(void)scripting;
	(void)args;
	stone = stone_of(user_data, "lf.travel.portal_count", n_args, 0, error);
	if (stone == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_portal_stone_get_count(stone));
	return TRUE;
}

gboolean
lf_script_journey_portal_place(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPortalStone *stone;
	gint index;

	(void)scripting;
	stone = stone_of(user_data, "lf.travel.portal_place", n_args, 1, error);
	if (stone == NULL || !int_arg("lf.travel.portal_place", args, 0, &index, error))
		return FALSE;
	if (index >= 0)
		lf_script_return_string(return_value, lf_portal_stone_get_bind(stone, (guint)index, NULL, NULL));
	return TRUE;
}

gboolean
lf_script_journey_portal_go(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfPortalStone *stone;
	gint index;

	(void)scripting;
	stone = stone_of(user_data, "lf.travel.portal_go", n_args, 1, error);
	if (stone == NULL || !int_arg("lf.travel.portal_go", args, 0, &index, error))
		return FALSE;
	return_outcome(return_value, index >= 0 && lf_portal_stone_travel(stone, (guint)index, &refused),
	               refused);
	return TRUE;
}

/* =========================================================================
 * lf.travel: carriages
 * ========================================================================= */

static LfCarriages *
carriages_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfCarriages *carriages;

	session = session_of(user_data, name, n_args, min_args, max_args, error);
	if (session == NULL)
		return NULL;
	carriages = lf_carriages_get_for_session(session);
	if (carriages == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no carriages", name);
	return carriages;
}

gboolean
lf_script_journey_carriages(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCarriages *carriages;

	(void)scripting;
	(void)args;
	carriages = carriages_of(user_data, "lf.travel.carriages", n_args, 0, 0, error);
	if (carriages == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_carriages_get_installed(carriages));
	return TRUE;
}

gboolean
lf_script_journey_fares(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) fares = NULL;
	g_autoptr(GString) text = NULL;
	LfCarriages *carriages;
	guint i;

	(void)scripting;
	(void)args;
	carriages = carriages_of(user_data, "lf.travel.fares", n_args, 0, 0, error);
	if (carriages == NULL)
		return FALSE;
	fares = lf_carriages_list_fares(carriages, NULL);
	if (fares == NULL)
		return TRUE;
	text = g_string_new(NULL);
	for (i = 0; i < fares->len; i++) {
		const LfCarriageFare *f;

		f = (const LfCarriageFare *)g_ptr_array_index(fares, i);
		g_string_append_printf(text, "%s%s:%d:%d", i > 0 ? ";" : "", f->name, f->gold, f->days);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

gboolean
lf_script_journey_ride(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) fares = NULL;
	g_autoptr(GError) refused = NULL;
	LfCarriages *carriages;
	gboolean realtime;
	gint index;

	(void)scripting;
	carriages = carriages_of(user_data, "lf.travel.ride", n_args, 1, 2, error);
	if (carriages == NULL || !int_arg("lf.travel.ride", args, 0, &index, error))
		return FALSE;
	realtime = n_args > 1 && G_VALUE_HOLDS_BOOLEAN(&args[1]) && g_value_get_boolean(&args[1]);
	fares = lf_carriages_list_fares(carriages, &refused);
	if (fares == NULL || index < 0 || (guint)index >= fares->len) {
		lf_script_return_string(return_value, refused != NULL ? refused->message : "no such fare");
		return TRUE;
	}
	return_outcome(return_value,
	               lf_carriages_ride(carriages, (const LfCarriageFare *)g_ptr_array_index(fares, (guint)index),
	                                 realtime, &refused), refused);
	return TRUE;
}

const LfHostFunction lf_script_api_roads_functions[] = {
	{ "lf_roads_ready", host_roads_ready },
	{ "lf_roads_build", host_roads_build },
	{ "lf_roads_painted", host_roads_painted },
	{ "lf_roads_kind", host_roads_kind },
	{ "lf_roads_mask", host_roads_mask },
	{ "lf_roads_nearest", host_roads_nearest },
	{ "lf_roads_route", host_roads_route },
	{ "lf_roads_stats", host_roads_stats },
	{ NULL, NULL }
};
