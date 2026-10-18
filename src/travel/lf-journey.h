/*
 * lf-journey.h - real-time travel: accelerated journeys, the road autopilot,
 * inns and camps, discovery on approach
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2.  Re-derived from Travel Options (Hazelnut, MIT
 * License, Copyright (C) 2020 Hazelnut; PlayerAutoPilot.cs Copyright
 * (C) 2019 Jedidia, MIT License) as Daggerfall Online ported it
 * (travelOptions.js, travelAutopilot.js, travelThreat.js; MIT License,
 * Copyright (c) 2026 Lattymoy): a journey is walked or ridden through
 * the streamed world with the traveller and the calendar accelerated
 * (x100 on a road, x60 off it), stopped by meaningful encounters, low
 * health and places on the way, resting at inns or in camp at night.
 * See docs/travel/realtime.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_JOURNEY_H
#define LF_JOURNEY_H

#include <glib-object.h>

#include "lf-types.h"
#include "travel/lf-roads.h"

G_BEGIN_DECLS

/**
 * LF_JOURNEY_SAVE_SECTION:
 * The save game section of the journey, the Portal Stone's places and
 * the dungeons discovered on approach.
 */
#define LF_JOURNEY_SAVE_SECTION "journey"

/**
 * LF_JOURNEY_OPEN_SHARE:
 * The share of the road rate a journey runs at off the road (Travel
 * Options as Daggerfall Online's RATE-LAW set it: x100 on a road, x60
 * elsewhere).
 */
#define LF_JOURNEY_OPEN_SHARE (0.6)

/**
 * LF_JOURNEY_THREAT_RATE:
 * The time compression a journey slows to while a hostile foe is within
 * %LF_JOURNEY_THREAT_RANGE (Daggerfall Online's JOURNEY_FOE_PACE).
 */
#define LF_JOURNEY_THREAT_RATE (5.0)

/**
 * LF_JOURNEY_THREAT_RANGE:
 * Metres within which a hostile foe slows a journey.
 */
#define LF_JOURNEY_THREAT_RANGE (200.0)

/**
 * LF_JOURNEY_ENCOUNTER_RANGE:
 * Metres within which a hostile foe stops a journey (unless the
 * traveller slips past it).
 */
#define LF_JOURNEY_ENCOUNTER_RANGE (80.0)

/**
 * LF_JOURNEY_MAX_AVOID:
 * The highest percent chance to slip past a foe: Travel Options' avoid
 * roll is Luck + Stealth - 50, at most this.
 */
#define LF_JOURNEY_MAX_AVOID (50)

/**
 * LF_JOURNEY_LOW_HEALTH:
 * A journey stops when health falls below this share of its maximum.
 */
#define LF_JOURNEY_LOW_HEALTH (0.25)

/**
 * LF_JOURNEY_INN_COST:
 * Gold a night at an inn on the way costs.
 */
#define LF_JOURNEY_INN_COST (10)

/**
 * LF_JOURNEY_REST_HOUR:
 * From this hour on (and before %LF_JOURNEY_WAKE_HOUR) a journey stops
 * for the night.
 */
#define LF_JOURNEY_REST_HOUR (21)

/**
 * LF_JOURNEY_WAKE_HOUR:
 * The hour a rested traveller sets out again.
 */
#define LF_JOURNEY_WAKE_HOUR (7)

/**
 * LF_JOURNEY_CAMP_AMBUSH_CHANCE:
 * Percent chance that a night in camp is ambushed by a pack.
 */
#define LF_JOURNEY_CAMP_AMBUSH_CHANCE (10)

/**
 * LF_JOURNEY_PACK_CHANCE:
 * Percent chance that a foe that stops a journey on the open road runs
 * with a pack (one or two more of the place's foes).
 */
#define LF_JOURNEY_PACK_CHANCE (35)

/**
 * LF_JOURNEY_RIDE_BASE:
 * The riding speed base (Daggerfall Unity's dfRideBase): a horse walks
 * (Speed + 375) / 39.5 metres a second.
 */
#define LF_JOURNEY_RIDE_BASE (375.0)

/**
 * LF_JOURNEY_CARRIAGE_SPEED:
 * Metres a second a carriage's team walks (a horse of Speed 50).
 */
#define LF_JOURNEY_CARRIAGE_SPEED ((50.0 + LF_JOURNEY_RIDE_BASE) / 39.5)

/**
 * LfJourneyMode:
 * @LF_JOURNEY_MODE_WALK: on foot (nick "walk")
 * @LF_JOURNEY_MODE_RIDE: on horseback (nick "ride")
 * @LF_JOURNEY_MODE_CARRIAGE: a carriage's passenger (nick "carriage")
 * How the traveller goes.  Values are append-only.
 */
typedef enum {
	LF_JOURNEY_MODE_WALK,
	LF_JOURNEY_MODE_RIDE,
	LF_JOURNEY_MODE_CARRIAGE
} LfJourneyMode;

GType lf_journey_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_JOURNEY_MODE (lf_journey_mode_get_type())

/**
 * LfJourneyState:
 * @LF_JOURNEY_STATE_IDLE: no journey (nick "idle")
 * @LF_JOURNEY_STATE_TRAVELLING: on the way (nick "travelling")
 * @LF_JOURNEY_STATE_STOPPED: stopped part way; lf_journey_resume()
 *   goes on (nick "stopped")
 * @LF_JOURNEY_STATE_ARRIVED: the journey reached its end (nick
 *   "arrived")
 * Values are append-only.
 */
typedef enum {
	LF_JOURNEY_STATE_IDLE,
	LF_JOURNEY_STATE_TRAVELLING,
	LF_JOURNEY_STATE_STOPPED,
	LF_JOURNEY_STATE_ARRIVED
} LfJourneyState;

GType lf_journey_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_JOURNEY_STATE (lf_journey_state_get_type())

/**
 * LfJourneyStop:
 * @LF_JOURNEY_STOP_NONE: nothing stopped it (nick "none")
 * @LF_JOURNEY_STOP_ARRIVED: the destination was reached (nick
 *   "arrived")
 * @LF_JOURNEY_STOP_CANCELLED: lf_journey_cancel() (nick "cancelled")
 * @LF_JOURNEY_STOP_INPUT: the player pressed a movement key (nick
 *   "input")
 * @LF_JOURNEY_STOP_ENCOUNTER: a hostile foe came within
 *   %LF_JOURNEY_ENCOUNTER_RANGE (nick "encounter")
 * @LF_JOURNEY_STOP_HEALTH: health fell below %LF_JOURNEY_LOW_HEALTH
 *   (nick "health")
 * @LF_JOURNEY_STOP_PLACE: the journey reached a place on the way (nick
 *   "place")
 * @LF_JOURNEY_STOP_AMBUSH: a pack fell on the camp (nick "ambush")
 * @LF_JOURNEY_STOP_BLOCKED: the journey cannot go on (indoors, no
 *   ground ahead, water; nick "blocked")
 * @LF_JOURNEY_STOP_DEATH: the traveller died (nick "death")
 * @LF_JOURNEY_STOP_JUNCTION: the followed road reached a junction or
 *   its end (nick "junction")
 * @LF_JOURNEY_STOP_LOADED: the journey was restored from a save, paused
 *   (nick "loaded")
 * Why a journey stopped (field "reason" of %LF_HOOK_TRAVEL_STOPPED).
 * Values are append-only.
 */
typedef enum {
	LF_JOURNEY_STOP_NONE,
	LF_JOURNEY_STOP_ARRIVED,
	LF_JOURNEY_STOP_CANCELLED,
	LF_JOURNEY_STOP_INPUT,
	LF_JOURNEY_STOP_ENCOUNTER,
	LF_JOURNEY_STOP_HEALTH,
	LF_JOURNEY_STOP_PLACE,
	LF_JOURNEY_STOP_AMBUSH,
	LF_JOURNEY_STOP_BLOCKED,
	LF_JOURNEY_STOP_DEATH,
	LF_JOURNEY_STOP_JUNCTION,
	LF_JOURNEY_STOP_LOADED
} LfJourneyStop;

GType lf_journey_stop_get_type(void) G_GNUC_CONST;
#define LF_TYPE_JOURNEY_STOP (lf_journey_stop_get_type())

/**
 * LfJourneyRest:
 * @LF_JOURNEY_REST_INN: a night at an inn (nick "inn")
 * @LF_JOURNEY_REST_CAMP: a night in camp (nick "camp")
 * How a journey spent a night (#LfJourney::rested).
 */
typedef enum {
	LF_JOURNEY_REST_INN,
	LF_JOURNEY_REST_CAMP
} LfJourneyRest;

GType lf_journey_rest_get_type(void) G_GNUC_CONST;
#define LF_TYPE_JOURNEY_REST (lf_journey_rest_get_type())

#define LF_TYPE_JOURNEY (lf_journey_get_type())

G_DECLARE_FINAL_TYPE(LfJourney, lf_journey, LF, JOURNEY, GObject)

/**
 * LfJourney:
 * A session's real-time travel (object data of the session, attached
 * by lf_session_new()).  Every tick (%LF_HOOK_PRE_UPDATE) a journey,
 * in this order:
 *
 * 1. discovers dungeons within `travel.discovery-radius` (with
 *    `travel.discover-on-approach`, journey or not);
 * 2. stops for death, the inside of a building or dungeon, health below
 *    %LF_JOURNEY_LOW_HEALTH;
 * 3. weighs the hostile foes: within %LF_JOURNEY_ENCOUNTER_RANGE a foe
 *    not met before stops it unless the avoid roll (Luck + Stealth -
 *    50, at most %LF_JOURNEY_MAX_AVOID percent) slips past; a stopping
 *    foe on the open road may run with a pack; within
 *    %LF_JOURNEY_THREAT_RANGE the journey slows to
 *    %LF_JOURNEY_THREAT_RATE;
 * 4. rests the night (`travel.rest`): from %LF_JOURNEY_REST_HOUR an
 *    inn of a town on or beside its pixel (%LF_JOURNEY_INN_COST gold)
 *    or a camp (ambushed by a pack %LF_JOURNEY_CAMP_AMBUSH_CHANCE
 *    percent of nights) until %LF_JOURNEY_WAKE_HOUR, health, fatigue
 *    and magicka restored;
 * 5. moves the traveller: an accelerated journey carries the player
 *    along the route's map pixel centres (where the roads run) at the
 *    mode's speed times the rate (`travel.max-rate` on a road or track,
 *    %LF_JOURNEY_OPEN_SHARE of it off one), held while the land ahead
 *    is still loading, and raises the clock by the same rate; the road
 *    autopilot steers the player motor itself at normal speed;
 * 6. stops at each place it enters on the way (`travel.stop-at-places`)
 *    and at the destination.
 *
 * Any pressed movement action (%LF_HOOK_INPUT_ACTION) stops it.
 * %LF_HOOK_TRAVEL_STARTED and %LF_HOOK_TRAVEL_STOPPED report it.
 */

/**
 * LfJourney::started:
 * @journey: the #LfJourney
 * A journey set out (or resumed).
 */

/**
 * LfJourney::stopped:
 * @journey: the #LfJourney
 * @reason: the #LfJourneyStop
 * The journey stopped.
 */

/**
 * LfJourney::rested:
 * @journey: the #LfJourney
 * @rest: the #LfJourneyRest
 * @hours: game hours slept
 * The journey spent a night.
 */

/**
 * LfJourney::discovered:
 * @journey: the #LfJourney
 * @name: the place's name
 * @map_x: its map pixel X
 * @map_y: its map pixel Y
 * A dungeon was discovered on approach.
 */

/**
 * lf_journey_attach:
 * @session: a session
 * Creates the session's journey (once; later calls return it), with
 * its save section %LF_JOURNEY_SAVE_SECTION, and with `travel.roads`
 * on gives the world the road network (lf_journey_ensure_roads()).
 * Returns: (transfer none): the journey
 */
LfJourney *
lf_journey_attach(LfSession *session);

/**
 * lf_journey_get_for_session:
 * @session: a session
 * Returns: (transfer none) (nullable): the session's journey
 */
LfJourney *
lf_journey_get_for_session(LfSession *session);

/**
 * lf_journey_ensure_roads:
 * @self: a journey
 * @error: return location for a #GError
 * The road network of the session's data, read from or built into the
 * cache (lf_road_network_load_cached()) on first use; routes need it
 * even with `travel.roads` off (it is then not painted).
 * Returns: (transfer none) (nullable): the network, %NULL with
 *   %LF_ERROR_NOT_FOUND without WOODS.WLD
 */
LfRoadNetwork *
lf_journey_ensure_roads(
	LfJourney  *self,
	GError    **error
);

/**
 * lf_journey_set_roads:
 * @self: a journey
 * @roads: (nullable): a network (tests, tools), %NULL to drop it
 * Uses @roads for routes (and, with `travel.roads`, the terrain).
 */
void
lf_journey_set_roads(
	LfJourney     *self,
	LfRoadNetwork *roads
);

/**
 * lf_journey_get_roads:
 * @self: a journey
 * Returns: (transfer none) (nullable): the network routes use now
 */
LfRoadNetwork *
lf_journey_get_roads(LfJourney *self);

/**
 * lf_journey_start:
 * @self: a journey
 * @route: the map pixels to go through (the first is where the player
 *   is)
 * @mode: on foot, riding or by carriage
 * @accelerated: %TRUE for an accelerated journey, %FALSE for the road
 *   autopilot at normal speed
 * @destination: (nullable): the place it goes to (it arrives on
 *   entering the route's last pixel); %NULL ends at the last pixel's
 *   centre (or at lf_journey_start_to_point()'s spot)
 * @error: return location for a #GError
 * Sets out.  Refused (%LF_ERROR_NOT_ALLOWED) indoors, dead, with a
 * hostile foe within %LF_TRAVEL_ENEMY_RANGE, or while the session is
 * still without an exterior.
 * Returns: %TRUE when the journey set out
 */
gboolean
lf_journey_start(
	LfJourney     *self,
	LfRoadRoute   *route,
	LfJourneyMode  mode,
	gboolean       accelerated,
	const gchar   *destination,
	GError       **error
);

/**
 * lf_journey_travel_to:
 * @self: a journey
 * @map_x: destination map pixel X
 * @map_y: destination map pixel Y
 * @mode: how to go
 * @error: return location for a #GError
 * An accelerated journey along lf_road_network_find_route() from the
 * player's pixel; a location at the pixel is the destination.
 * Returns: %TRUE when it set out
 */
gboolean
lf_journey_travel_to(
	LfJourney     *self,
	gint           map_x,
	gint           map_y,
	LfJourneyMode  mode,
	GError       **error
);

/**
 * lf_journey_travel_to_location:
 * @self: a journey
 * @region_name: (nullable): the region, %NULL to search all
 * @location_name: the location (any case)
 * @mode: how to go
 * @error: return location for a #GError
 * lf_journey_travel_to() to the location's pixel.
 * Returns: %TRUE when it set out; %LF_ERROR_NOT_FOUND for an unknown
 *   location
 */
gboolean
lf_journey_travel_to_location(
	LfJourney     *self,
	const gchar   *region_name,
	const gchar   *location_name,
	LfJourneyMode  mode,
	GError       **error
);

/**
 * lf_journey_travel_to_point:
 * @self: a journey
 * @world_x: Daggerfall world X of the spot
 * @world_z: Daggerfall world Z
 * @mode: how to go
 * @error: return location for a #GError
 * The travel view's click: an accelerated journey to the spot, by the
 * roads between its pixel and the player's, ending on the spot.
 * Returns: %TRUE when it set out
 */
gboolean
lf_journey_travel_to_point(
	LfJourney     *self,
	gdouble        world_x,
	gdouble        world_z,
	LfJourneyMode  mode,
	GError       **error
);

/**
 * lf_journey_follow_road:
 * @self: a journey
 * @error: return location for a #GError
 * The road autopilot (Travel Options' follow key): from the road or
 * track the player stands on or beside, the way that best matches the
 * player's heading is walked by the motor at normal speed to the next
 * junction or the road's end (%LF_JOURNEY_STOP_JUNCTION).
 * Returns: %TRUE when it set out; %LF_ERROR_NOT_FOUND with no road
 *   within a map pixel
 */
gboolean
lf_journey_follow_road(
	LfJourney  *self,
	GError    **error
);

/**
 * lf_journey_cancel:
 * @self: a journey
 * @reason: why (%LF_JOURNEY_STOP_CANCELLED or %LF_JOURNEY_STOP_INPUT)
 * Stops a journey that is travelling; a stopped one is ended (its
 * route forgotten).
 */
void
lf_journey_cancel(
	LfJourney     *self,
	LfJourneyStop  reason
);

/**
 * lf_journey_resume:
 * @self: a journey
 * @error: return location for a #GError
 * Goes on with a stopped journey; the foes and places that stopped it
 * do not stop it again.
 * Returns: %TRUE when it goes on; %LF_ERROR_NOT_FOUND without a stopped
 *   journey, or the refusals of lf_journey_start()
 */
gboolean
lf_journey_resume(
	LfJourney  *self,
	GError    **error
);

/**
 * lf_journey_get_state:
 * @self: a journey
 * Returns: the state
 */
LfJourneyState
lf_journey_get_state(LfJourney *self);

/**
 * lf_journey_get_stop:
 * @self: a journey
 * Returns: why the last journey stopped
 */
LfJourneyStop
lf_journey_get_stop(LfJourney *self);

/**
 * lf_journey_get_stop_place:
 * @self: a journey
 * Returns: (transfer none) (nullable): the place that stopped it
 */
const gchar *
lf_journey_get_stop_place(LfJourney *self);

/**
 * lf_journey_get_mode:
 * @self: a journey
 * Returns: the mode of the current (or last) journey
 */
LfJourneyMode
lf_journey_get_mode(LfJourney *self);

/**
 * lf_journey_is_accelerated:
 * @self: a journey
 * Returns: %TRUE for an accelerated journey, %FALSE for the autopilot
 */
gboolean
lf_journey_is_accelerated(LfJourney *self);

/**
 * lf_journey_get_rate:
 * @self: a journey
 * Returns: the time compression of the last tick (1 while held or for
 *   the autopilot, 0 when not travelling)
 */
gdouble
lf_journey_get_rate(LfJourney *self);

/**
 * lf_journey_is_holding:
 * @self: a journey
 * Returns: %TRUE while the journey waits for the land ahead to load
 */
gboolean
lf_journey_is_holding(LfJourney *self);

/**
 * lf_journey_is_on_road:
 * @self: a journey
 * Returns: %TRUE when the current leg runs on a road or track
 */
gboolean
lf_journey_is_on_road(LfJourney *self);

/**
 * lf_journey_get_destination:
 * @self: a journey
 * @out_x: (out) (optional): the goal's map pixel X
 * @out_y: (out) (optional): the goal's map pixel Y
 * Returns: (transfer none) (nullable): the destination's name
 */
const gchar *
lf_journey_get_destination(
	LfJourney *self,
	gint      *out_x,
	gint      *out_y
);

/**
 * lf_journey_get_route:
 * @self: a journey
 * Returns: (transfer none) (nullable): the route of the current or last
 *   journey
 */
LfRoadRoute *
lf_journey_get_route(LfJourney *self);

/**
 * lf_journey_get_next_point:
 * @self: a journey
 * Returns: the index of the route point it heads for
 */
guint
lf_journey_get_next_point(LfJourney *self);

/**
 * lf_journey_get_travelled_seconds:
 * @self: a journey
 * Returns: game seconds the journey spent on the move
 */
gdouble
lf_journey_get_travelled_seconds(LfJourney *self);

/**
 * lf_journey_get_rested_seconds:
 * @self: a journey
 * Returns: game seconds the journey spent at inns and in camp
 */
gdouble
lf_journey_get_rested_seconds(LfJourney *self);

/**
 * lf_journey_get_distance:
 * @self: a journey
 * Returns: metres the journey carried the traveller
 */
gdouble
lf_journey_get_distance(LfJourney *self);

/**
 * lf_journey_get_remaining:
 * @self: a journey
 * Returns: metres left along the route (0 without a journey)
 */
gdouble
lf_journey_get_remaining(LfJourney *self);

/**
 * lf_journey_get_speed:
 * @self: a journey
 * @mode: a mode
 * Returns: metres a real second the traveller covers at normal speed
 *   in @mode (the motor's walking speed on foot, (Speed +
 *   %LF_JOURNEY_RIDE_BASE) / 39.5 riding, %LF_JOURNEY_CARRIAGE_SPEED by
 *   carriage)
 */
gdouble
lf_journey_get_speed(
	LfJourney     *self,
	LfJourneyMode  mode
);

/**
 * lf_journey_get_inn_nights:
 * @self: a journey
 * Returns: nights spent at inns by the current or last journey
 */
guint
lf_journey_get_inn_nights(LfJourney *self);

/**
 * lf_journey_get_camp_nights:
 * @self: a journey
 * Returns: nights spent in camp by the current or last journey
 */
guint
lf_journey_get_camp_nights(LfJourney *self);

/**
 * lf_journey_avoid_chance:
 * @luck: the traveller's Luck
 * @stealth: the traveller's Stealth skill
 * Travel Options' avoid roll as the mod's code runs it.
 * Returns: the percent chance to slip past a foe: Luck + Stealth - 50,
 *   clamped to 0 .. %LF_JOURNEY_MAX_AVOID
 */
gint
lf_journey_avoid_chance(
	gint luck,
	gint stealth
);

/**
 * lf_journey_road_rate:
 * @max_rate: `travel.max-rate`
 * @on_road: whether the leg runs on a road or track
 * @threat: whether a hostile foe is within %LF_JOURNEY_THREAT_RANGE
 * Returns: the time compression of a leg: @max_rate on a road,
 *   %LF_JOURNEY_OPEN_SHARE of it off one (at least 1), at most
 *   %LF_JOURNEY_THREAT_RATE under threat
 */
gdouble
lf_journey_road_rate(
	gdouble  max_rate,
	gboolean on_road,
	gboolean threat
);

/**
 * lf_journey_discover_nearby:
 * @self: a journey
 * Discovers every dungeon within `travel.discovery-radius` of the
 * player now (the tick does it twice a second with
 * `travel.discover-on-approach`).
 * Returns: the dungeons newly discovered
 */
guint
lf_journey_discover_nearby(LfJourney *self);

/**
 * lf_journey_get_discovered_count:
 * @self: a journey
 * Returns: dungeons discovered on approach so far
 */
guint
lf_journey_get_discovered_count(LfJourney *self);

/**
 * lf_journey_save_state:
 * @self: a journey
 * Returns: (transfer full): `a{sv}`: "state", "mode", "accelerated",
 *   "stop" (nicks and a boolean), "route" (`a(iiy)`: map pixel X, Y,
 *   kind), "next" (u), "destination", "dest-x", "dest-y", "has-point",
 *   "point-x", "point-z", "travelled", "rested", "distance", "inn",
 *   "camp", "last-rest" (game seconds), "passed" (`au`, pixel ids),
 *   "discovered" (`au`), plus the Portal Stone's "portal" (`a(siidd)`)
 */
GVariant *
lf_journey_save_state(LfJourney *self);

/**
 * lf_journey_restore_state:
 * @self: a journey
 * @state: a state from lf_journey_save_state()
 * @error: return location for a #GError
 * Validates everything before applying; nothing changes on failure.  A
 * journey saved on the way comes back stopped (%LF_JOURNEY_STOP_LOADED)
 * for lf_journey_resume().
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_journey_restore_state(
	LfJourney  *self,
	GVariant   *state,
	GError    **error
);

/**
 * lf_journey_clear:
 * @self: a journey
 * Forgets the journey, the places and foes it met and the dungeons
 * discovered on approach (a new game).
 */
void
lf_journey_clear(LfJourney *self);

G_END_DECLS

#endif /* LF_JOURNEY_H */
