/*
 * lf-travel-time.h - overland travel time and cost (fast travel)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.1).  Ported from Daggerfall Unity's
 * TravelTimeCalculator (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  See docs/travel/fast-travel.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRAVEL_TIME_H
#define LF_TRAVEL_TIME_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LF_TRAVEL_MINUTES_PER_DAY:
 *
 * Game minutes in a day (the travel popup counts days).
 */
#define LF_TRAVEL_MINUTES_PER_DAY (1440)

/**
 * LF_TRAVEL_INN_COST:
 *
 * Gold pieces per night at an inn (TravelTimeCalculator.CalculateTripCost).
 */
#define LF_TRAVEL_INN_COST (5)

/**
 * LF_TRAVEL_SHIP_COST:
 *
 * Gold per started 24 ocean pixels of passage on a ship the player does
 * not own.
 */
#define LF_TRAVEL_SHIP_COST (25)

/**
 * LfTravelOptions:
 * @speed_cautious: travel cautiously (%TRUE) or recklessly (%FALSE,
 *   half the time; cautious arrivals are rested and avoid the night)
 * @sleep_inn: stay at inns (%TRUE, costs gold) or camp out (%FALSE,
 *   300/256 of the time)
 * @travel_ship: take a ship across water (%FALSE: on foot or horse;
 *   ocean pixels are five times slower)
 * @has_horse: the player owns a horse (twice as fast over land)
 * @has_cart: the player owns a small cart (4/3 as fast; a horse wins)
 * @has_ship: the player owns a ship (free passage)
 * @free_tavern_rooms: inns are free (DFU: knightly order members)
 *
 * The choices of the travel popup (Daggerfall Unity's
 * DaggerfallTravelPopUp) and what the player owns.  Plain value type;
 * initialize with lf_travel_options_init().
 */
typedef struct {
	gboolean speed_cautious;
	gboolean sleep_inn;
	gboolean travel_ship;
	gboolean has_horse;
	gboolean has_cart;
	gboolean has_ship;
	gboolean free_tavern_rooms;
} LfTravelOptions;

#define LF_TYPE_TRAVEL_OPTIONS (lf_travel_options_get_type())

GType
lf_travel_options_get_type(void) G_GNUC_CONST;

/**
 * lf_travel_options_init:
 * @options: (out caller-allocates): the options to fill
 *
 * The popup's defaults: cautious, inns, by ship, owning nothing.
 */
void
lf_travel_options_init(LfTravelOptions *options);

/**
 * lf_travel_options_copy:
 * @options: an #LfTravelOptions
 *
 * Returns: (transfer full): a copy
 */
LfTravelOptions *
lf_travel_options_copy(const LfTravelOptions *options);

/**
 * lf_travel_options_free:
 * @options: (nullable): an #LfTravelOptions from lf_travel_options_copy()
 */
void
lf_travel_options_free(LfTravelOptions *options);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTravelOptions, lf_travel_options_free)

/**
 * LfTravelPlan:
 * @from_x: start map pixel X
 * @from_y: start map pixel Y
 * @to_x: destination map pixel X
 * @to_y: destination map pixel Y
 * @minutes: game minutes the trip takes
 * @days: days the popup shows: whole days, one more for a remainder
 *   (Daggerfall Unity; classic always adds one)
 * @ocean_pixels: ocean map pixels crossed
 * @pieces_cost: gold pieces paid at inns
 * @total_cost: everything: inns plus ship passage
 * @options: the options the plan was computed with
 *
 * One computed trip (the travel popup's labels).  Plain value type;
 * lf_travel_plan_compute() fills it.
 */
typedef struct {
	gint             from_x;
	gint             from_y;
	gint             to_x;
	gint             to_y;
	gint             minutes;
	gint             days;
	gint             ocean_pixels;
	gint             pieces_cost;
	gint             total_cost;
	LfTravelOptions  options;
} LfTravelPlan;

#define LF_TYPE_TRAVEL_PLAN (lf_travel_plan_get_type())

GType
lf_travel_plan_get_type(void) G_GNUC_CONST;

/**
 * lf_travel_plan_copy:
 * @plan: an #LfTravelPlan
 *
 * Returns: (transfer full): a copy
 */
LfTravelPlan *
lf_travel_plan_copy(const LfTravelPlan *plan);

/**
 * lf_travel_plan_free:
 * @plan: (nullable): an #LfTravelPlan from lf_travel_plan_copy()
 */
void
lf_travel_plan_free(LfTravelPlan *plan);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTravelPlan, lf_travel_plan_free)

/**
 * lf_travel_time_calculate:
 * @maps: MAPS.BSA with CLIMATE.PAK attached (the terrain of each pixel)
 * @from_x: start map pixel X
 * @from_y: start map pixel Y
 * @to_x: destination map pixel X
 * @to_y: destination map pixel Y
 * @options: the travel options
 * @out_ocean_pixels: (out) (optional): ocean pixels crossed
 *
 * TravelTimeCalculator.CalculateTravelTime: walks the classic line of
 * map pixels from the start to the destination (the start pixel is not
 * counted, the destination is) and adds each pixel's minutes: over land
 * ((102 x transport) >> 8) x (512 - terrain modifier) >> 8 with the
 * transport 256 on foot, 192 with a cart, 128 with a horse and the
 * terrain modifiers 240 (desert), 220 (mountain), 200 (rainforest,
 * swamp), 230 (subtropical), 250 (woodlands); over ocean 51 by ship,
 * else 255.  Camping out multiplies each step by 300/256, reckless
 * travel halves the total.  Pixels without climate data count as
 * woodlands (%LF_CLIMATE_DEFAULT).
 *
 * Returns: the trip's game minutes (0 for the same pixel)
 */
gint
lf_travel_time_calculate(
	LfMapsFile             *maps,
	gint                    from_x,
	gint                    from_y,
	gint                    to_x,
	gint                    to_y,
	const LfTravelOptions  *options,
	gint                   *out_ocean_pixels
);

/**
 * lf_travel_time_calculate_cost:
 * @minutes: the trip's minutes
 * @ocean_pixels: ocean pixels crossed
 * @options: the travel options
 * @out_pieces_cost: (out) (optional): gold pieces paid at inns
 * @out_total_cost: (out) (optional): inns plus ship passage
 *
 * TravelTimeCalculator.CalculateTripCost: with inns (and no free
 * rooms) %LF_TRAVEL_INN_COST per full day of land travel plus one
 * night; by ship without owning one %LF_TRAVEL_SHIP_COST per started 24
 * ocean pixels.
 */
void
lf_travel_time_calculate_cost(
	gint                    minutes,
	gint                    ocean_pixels,
	const LfTravelOptions  *options,
	gint                   *out_pieces_cost,
	gint                   *out_total_cost
);

/**
 * lf_travel_time_days:
 * @minutes: the trip's minutes
 *
 * The popup's day count: whole days plus one for a remainder.
 *
 * Returns: the days
 */
gint
lf_travel_time_days(gint minutes);

/**
 * lf_travel_plan_compute:
 * @maps: MAPS.BSA with CLIMATE.PAK attached
 * @from_x: start map pixel X
 * @from_y: start map pixel Y
 * @to_x: destination map pixel X
 * @to_y: destination map pixel Y
 * @options: (nullable): the travel options, %NULL for the defaults
 * @out_plan: (out caller-allocates): the plan
 *
 * lf_travel_time_calculate(), lf_travel_time_days() and
 * lf_travel_time_calculate_cost() in one record.
 */
void
lf_travel_plan_compute(
	LfMapsFile             *maps,
	gint                    from_x,
	gint                    from_y,
	gint                    to_x,
	gint                    to_y,
	const LfTravelOptions  *options,
	LfTravelPlan           *out_plan
);

/**
 * lf_travel_plan_get_point:
 * @plan: a computed plan
 * @maps: the MAPS.BSA it was computed with
 * @minutes: game minutes into the trip
 * @out_x: (out) (optional): map pixel X reached
 * @out_y: (out) (optional): map pixel Y reached
 *
 * Where the traveller is after @minutes on the plan's line of pixels
 * (scaled like the plan: camping, reckless travel), used to stop a trip
 * part way (a random encounter).  0 or less gives the start, the
 * plan's minutes or more the destination.
 *
 * Returns: the minutes actually spent to reach that pixel (at most
 *   @minutes, the whole trip for the destination)
 */
gint
lf_travel_plan_get_point(
	const LfTravelPlan *plan,
	LfMapsFile         *maps,
	gint                minutes,
	gint               *out_x,
	gint               *out_y
);

G_END_DECLS

#endif /* LF_TRAVEL_TIME_H */
