/*
 * lf-script-api-roads-private.h - the lf.travel.* functions of real-time travel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Defined in lf-script-api-roads.c
 * (M10, U10.2) and listed in the travel area's table
 * (lf-script-api-travel.c) so they nest as lf.travel.*.
 */

#ifndef LF_SCRIPT_API_ROADS_PRIVATE_H
#define LF_SCRIPT_API_ROADS_PRIVATE_H

#include "scripting/lf-script-api-private.h"

G_BEGIN_DECLS

#define LF_SCRIPT_API_ROADS_TRAVEL_HOST(fn) \
	G_GNUC_INTERNAL gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                            GValue *return_value, gpointer user_data, GError **error);

LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_realtime)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_realtime_to)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_realtime_point)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_autopilot)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_resume)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_cancel)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_journey)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_stopped_by)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_stop_place)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_destination)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_mode)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_rate)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_on_road)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_distance)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_remaining)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_travelled)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_rested)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_nights)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_approached)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_discover_nearby)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_clock)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_speed)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_view)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_portal_give)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_portal_bind)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_portal_count)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_portal_place)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_portal_go)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_carriages)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_fares)
LF_SCRIPT_API_ROADS_TRAVEL_HOST(lf_script_journey_ride)

/* the travel table's entries, in order */
#define LF_SCRIPT_API_ROADS_TRAVEL_ENTRIES \
	{ "lf_travel_realtime", lf_script_journey_realtime }, \
	{ "lf_travel_realtime_to", lf_script_journey_realtime_to }, \
	{ "lf_travel_realtime_point", lf_script_journey_realtime_point }, \
	{ "lf_travel_autopilot", lf_script_journey_autopilot }, \
	{ "lf_travel_resume", lf_script_journey_resume }, \
	{ "lf_travel_cancel", lf_script_journey_cancel }, \
	{ "lf_travel_journey", lf_script_journey_journey }, \
	{ "lf_travel_stopped_by", lf_script_journey_stopped_by }, \
	{ "lf_travel_stop_place", lf_script_journey_stop_place }, \
	{ "lf_travel_destination", lf_script_journey_destination }, \
	{ "lf_travel_mode", lf_script_journey_mode }, \
	{ "lf_travel_rate", lf_script_journey_rate }, \
	{ "lf_travel_on_road", lf_script_journey_on_road }, \
	{ "lf_travel_distance", lf_script_journey_distance }, \
	{ "lf_travel_remaining", lf_script_journey_remaining }, \
	{ "lf_travel_travelled", lf_script_journey_travelled }, \
	{ "lf_travel_rested", lf_script_journey_rested }, \
	{ "lf_travel_nights", lf_script_journey_nights }, \
	{ "lf_travel_approached", lf_script_journey_approached }, \
	{ "lf_travel_discover_nearby", lf_script_journey_discover_nearby }, \
	{ "lf_travel_clock", lf_script_journey_clock }, \
	{ "lf_travel_speed", lf_script_journey_speed }, \
	{ "lf_travel_view", lf_script_journey_view }, \
	{ "lf_travel_portal_give", lf_script_journey_portal_give }, \
	{ "lf_travel_portal_bind", lf_script_journey_portal_bind }, \
	{ "lf_travel_portal_count", lf_script_journey_portal_count }, \
	{ "lf_travel_portal_place", lf_script_journey_portal_place }, \
	{ "lf_travel_portal_go", lf_script_journey_portal_go }, \
	{ "lf_travel_carriages", lf_script_journey_carriages }, \
	{ "lf_travel_fares", lf_script_journey_fares }, \
	{ "lf_travel_ride", lf_script_journey_ride },

G_END_DECLS

#endif /* LF_SCRIPT_API_ROADS_PRIVATE_H */
