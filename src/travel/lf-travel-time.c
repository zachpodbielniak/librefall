/*
 * lf-travel-time.c - overland travel time and cost (fast travel)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's TravelTimeCalculator (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity), which reproduces
 * classic Daggerfall's integer arithmetic exactly; the golden values in
 * tests/test-travel.c come from that arithmetic.  See
 * docs/travel/fast-travel.org and docs/licenses.org.
 */

#include "librefall.h"
#include "travel/lf-travel-time.h"

#include <string.h>

/*
 * TravelTimeCalculator.climateIndices: CLIMATE.PAK value - 223 (ocean)
 * to the index of terrain_modifiers.
 */
static const guint8 climate_indices[10] = { 0, 0, 0, 1, 2, 3, 4, 5, 5, 5 };

/* TravelTimeCalculator.terrainMovementModifiers */
static const guint8 terrain_modifiers[6] = { 240, 220, 200, 200, 230, 250 };

/* minutes of one ocean pixel, by ship or not */
#define OCEAN_MINUTES_SHIP (51)
#define OCEAN_MINUTES_SWIM (255)

/* --- boxed value types --- */

LfTravelOptions *
lf_travel_options_copy(const LfTravelOptions *options)
{
	g_return_val_if_fail(options != NULL, NULL);

	return (LfTravelOptions *)g_memdup2(options, sizeof(LfTravelOptions));
}

void
lf_travel_options_free(LfTravelOptions *options)
{
	g_free(options);
}

G_DEFINE_BOXED_TYPE(LfTravelOptions, lf_travel_options, lf_travel_options_copy,
                    lf_travel_options_free)

LfTravelPlan *
lf_travel_plan_copy(const LfTravelPlan *plan)
{
	g_return_val_if_fail(plan != NULL, NULL);

	return (LfTravelPlan *)g_memdup2(plan, sizeof(LfTravelPlan));
}

void
lf_travel_plan_free(LfTravelPlan *plan)
{
	g_free(plan);
}

G_DEFINE_BOXED_TYPE(LfTravelPlan, lf_travel_plan, lf_travel_plan_copy, lf_travel_plan_free)

/*
 * lf_travel_options_init:
 * DaggerfallTravelPopUp's initial toggles: cautious, inns, ship.
 */
void
lf_travel_options_init(LfTravelOptions *options)
{
	g_return_if_fail(options != NULL);

	memset(options, 0, sizeof(*options));
	options->speed_cautious = TRUE;
	options->sleep_inn = TRUE;
	options->travel_ship = TRUE;
}

/* --- the line of pixels --- */

/*
 * PathWalk:
 * CalculateTravelTime's loop state: the classic line algorithm steps
 * one pixel along the longer axis every move and one along the shorter
 * axis whenever the accumulated shorter distance passes the longer one
 * (strictly greater, as classic).
 */
typedef struct {
	gint x;
	gint y;
	gint abs_x;
	gint abs_y;
	gint dir_x;
	gint dir_y;
	gint furthest;
	gint moves;
	gint shorter;
} PathWalk;

static void
path_init(
	PathWalk *walk,
	gint      from_x,
	gint      from_y,
	gint      to_x,
	gint      to_y
){
	gint dx;
	gint dy;

	dx = to_x - from_x;
	dy = to_y - from_y;
	walk->x = from_x;
	walk->y = from_y;
	walk->abs_x = ABS(dx);
	walk->abs_y = ABS(dy);
	walk->dir_x = dx >= 0 ? 1 : -1;
	walk->dir_y = dy >= 0 ? 1 : -1;
	walk->furthest = walk->abs_x <= walk->abs_y ? walk->abs_y : walk->abs_x;
	walk->moves = 0;
	walk->shorter = 0;
}

/* one move; FALSE when the destination was already reached */
static gboolean
path_step(PathWalk *walk)
{
	if (walk->moves >= walk->furthest)
		return FALSE;

	if (walk->furthest == walk->abs_x) {
		walk->x += walk->dir_x;
		walk->shorter += walk->abs_y;
		if (walk->shorter > walk->abs_x) {
			walk->shorter -= walk->abs_x;
			walk->y += walk->dir_y;
		}
	} else {
		walk->y += walk->dir_y;
		walk->shorter += walk->abs_x;
		if (walk->shorter > walk->abs_y) {
			walk->shorter -= walk->abs_y;
			walk->x += walk->dir_x;
		}
	}
	walk->moves++;
	return TRUE;
}

/*
 * pixel_minutes:
 * The minutes of entering one pixel, before the reckless halving.
 * Unknown climate (out of range, no CLIMATE.PAK) counts as the default
 * woodlands; Daggerfall Unity would index past its table there.
 */
static gint
pixel_minutes(
	LfMapsFile            *maps,
	gint                   x,
	gint                   y,
	const LfTravelOptions *options,
	gboolean              *out_ocean
){
	gint transport;
	gint terrain;
	gint minutes;

	if (options->has_horse)
		transport = 128;
	else if (options->has_cart)
		transport = 192;
	else
		transport = 256;

	terrain = maps != NULL ? lf_maps_file_get_climate_index(maps, x, y) : -1;
	if (terrain < LF_CLIMATE_OCEAN || terrain > LF_CLIMATE_HAUNTED_WOODLANDS)
		terrain = LF_CLIMATE_DEFAULT;

	*out_ocean = terrain == LF_CLIMATE_OCEAN;
	if (*out_ocean) {
		minutes = options->travel_ship ? OCEAN_MINUTES_SHIP : OCEAN_MINUTES_SWIM;
	} else {
		gint modifier;

		modifier = terrain_modifiers[climate_indices[terrain - LF_CLIMATE_OCEAN]];
		minutes = (((102 * transport) >> 8) * (256 - modifier + 256)) >> 8;
	}
	if (!options->sleep_inn)
		minutes = (300 * minutes) >> 8;
	return minutes;
}

/*
 * lf_travel_time_calculate:
 * CalculateTravelTime; the start pixel itself is not entered.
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
){
	LfTravelOptions defaults;
	PathWalk walk;
	gint total;
	gint ocean;

	g_return_val_if_fail(maps == NULL || LF_IS_MAPS_FILE(maps), 0);

	if (options == NULL) {
		lf_travel_options_init(&defaults);
		options = &defaults;
	}

	total = 0;
	ocean = 0;
	path_init(&walk, from_x, from_y, to_x, to_y);
	while (path_step(&walk)) {
		gboolean is_ocean;

		total += pixel_minutes(maps, walk.x, walk.y, options, &is_ocean);
		if (is_ocean)
			ocean++;
	}

	/* reckless travel halves the trip */
	if (!options->speed_cautious)
		total = total >> 1;

	if (out_ocean_pixels != NULL)
		*out_ocean_pixels = ocean;
	return total;
}

/*
 * lf_travel_time_calculate_cost:
 * CalculateTripCost.  The clamp of a negative inn cost is Daggerfall
 * Unity's (classic could go negative over long sea voyages).
 */
void
lf_travel_time_calculate_cost(
	gint                    minutes,
	gint                    ocean_pixels,
	const LfTravelOptions  *options,
	gint                   *out_pieces_cost,
	gint                   *out_total_cost
){
	LfTravelOptions defaults;
	gint hours;
	gint pieces;
	gint total;

	if (options == NULL) {
		lf_travel_options_init(&defaults);
		options = &defaults;
	}

	hours = (MAX(minutes, 0) + 59) / 60;
	pieces = 0;
	if (options->sleep_inn && !options->free_tavern_rooms) {
		pieces = LF_TRAVEL_INN_COST * ((hours - ocean_pixels) / 24);
		if (pieces < 0)
			pieces = 0;
		/* always at least one night at an inn */
		pieces += LF_TRAVEL_INN_COST;
	}
	total = pieces;
	if (ocean_pixels > 0 && !options->has_ship && options->travel_ship)
		total += LF_TRAVEL_SHIP_COST * (ocean_pixels / 24 + 1);

	if (out_pieces_cost != NULL)
		*out_pieces_cost = pieces;
	if (out_total_cost != NULL)
		*out_total_cost = total;
}

/* DaggerfallTravelPopUp.UpdateLabels: round a remainder up */
gint
lf_travel_time_days(gint minutes)
{
	gint days;

	if (minutes <= 0)
		return 0;
	days = minutes / LF_TRAVEL_MINUTES_PER_DAY;
	if (minutes % LF_TRAVEL_MINUTES_PER_DAY > 0)
		days++;
	return days;
}

void
lf_travel_plan_compute(
	LfMapsFile             *maps,
	gint                    from_x,
	gint                    from_y,
	gint                    to_x,
	gint                    to_y,
	const LfTravelOptions  *options,
	LfTravelPlan           *out_plan
){
	LfTravelOptions defaults;

	g_return_if_fail(out_plan != NULL);

	if (options == NULL) {
		lf_travel_options_init(&defaults);
		options = &defaults;
	}

	memset(out_plan, 0, sizeof(*out_plan));
	out_plan->from_x = from_x;
	out_plan->from_y = from_y;
	out_plan->to_x = to_x;
	out_plan->to_y = to_y;
	out_plan->options = *options;
	out_plan->minutes = lf_travel_time_calculate(maps, from_x, from_y, to_x, to_y, options,
	                                             &out_plan->ocean_pixels);
	out_plan->days = lf_travel_time_days(out_plan->minutes);
	lf_travel_time_calculate_cost(out_plan->minutes, out_plan->ocean_pixels, options,
	                              &out_plan->pieces_cost, &out_plan->total_cost);
}

/*
 * lf_travel_plan_get_point:
 * Replays the plan's line and stops before the first pixel whose
 * arrival (scaled like the total) would pass @minutes.
 */
gint
lf_travel_plan_get_point(
	const LfTravelPlan *plan,
	LfMapsFile         *maps,
	gint                minutes,
	gint               *out_x,
	gint               *out_y
){
	PathWalk walk;
	gint raw;
	gint spent;
	gint x;
	gint y;

	g_return_val_if_fail(plan != NULL, 0);

	path_init(&walk, plan->from_x, plan->from_y, plan->to_x, plan->to_y);
	x = plan->from_x;
	y = plan->from_y;
	raw = 0;
	spent = 0;

	if (minutes >= plan->minutes) {
		x = plan->to_x;
		y = plan->to_y;
		spent = plan->minutes;
	} else if (minutes > 0) {
		while (path_step(&walk)) {
			gboolean is_ocean;
			gint next;

			raw += pixel_minutes(maps, walk.x, walk.y, &plan->options, &is_ocean);
			next = plan->options.speed_cautious ? raw : raw >> 1;
			if (next > minutes)
				break;
			x = walk.x;
			y = walk.y;
			spent = next;
		}
	}

	if (out_x != NULL)
		*out_x = x;
	if (out_y != NULL)
		*out_y = y;
	return spent;
}
