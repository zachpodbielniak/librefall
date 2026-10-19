/*
 * lf-spirit-rules.c - the rules of the WoW style death
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6.  Spirit healer placement and choice, resurrection
 * stone choice by walking path, the ghost's grade and speed.  Pure
 * functions, hermetic to test (tests/test-spirit.c).
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the half extents a stone's feet snap to the mesh with: a little more
 * than the mesh's own 0.3 m so a stone placed beside a wall still counts */
#define SNAP_X (0.8f)
#define SNAP_Y (1.2f)
#define SNAP_Z (0.8f)

/* the search bound of a stone query (polygons), as the navigator's */
#define STONE_SEARCH (20000u)

G_DEFINE_ENUM_TYPE(LfSpiritSiteKind, lf_spirit_site_kind,
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SITE_TEMPLE, "temple"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SITE_GRAVEYARD, "graveyard"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SITE_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SITE_WAYSIDE, "wayside"))

G_DEFINE_BOXED_TYPE(LfSpiritHealer, lf_spirit_healer, lf_spirit_healer_copy, lf_spirit_healer_free)

LfSpiritHealer *
lf_spirit_healer_copy(const LfSpiritHealer *self)
{
	LfSpiritHealer *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfSpiritHealer, 1);
	*copy = *self;
	copy->name = g_strdup(self->name != NULL ? self->name : "");
	return copy;
}

void
lf_spirit_healer_free(LfSpiritHealer *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self);
}

/* a healer record for one summary */
static LfSpiritHealer *
healer_new(
	gint                     region,
	gint                     location,
	const LfLocationSummary *summary,
	LfSpiritSiteKind         kind
){
	LfSpiritHealer *healer;

	healer = g_new0(LfSpiritHealer, 1);
	healer->region = region;
	healer->location = location;
	healer->map_x = summary->map_pixel_x;
	healer->map_y = summary->map_pixel_y;
	healer->name = g_strdup(summary->name != NULL ? summary->name : "");
	healer->kind = kind;
	return healer;
}

/* the world map's size in pixels (MAPS.BSA's pixels are 0 .. 999, 0 .. 499) */
#define MAP_W (1000)
#define MAP_H (500)

/*
 * Coverage:
 * One byte per map pixel and reach: set where a healer lies within the
 * reach.  A healer marks the disc of each reach around its pixel, so
 * "is this location covered" is one lookup and the passes stay linear
 * in the number of locations.
 */
typedef struct {
	guint8 *town;    /* within LF_SPIRIT_TOWN_REACH of a healer */
	guint8 *wild;    /* within LF_SPIRIT_WILD_REACH of a healer */
} Coverage;

static void
mark_disc(
	guint8  *grid,
	gint     cx,
	gint     cy,
	gdouble  reach
){
	gint r;
	gint x;
	gint y;

	r = (gint)floor(reach);
	for (y = cy - r; y <= cy + r; y++) {
		if (y < 0 || y >= MAP_H)
			continue;
		for (x = cx - r; x <= cx + r; x++) {
			if (x < 0 || x >= MAP_W)
				continue;
			if ((gdouble)((x - cx) * (x - cx) + (y - cy) * (y - cy)) <= reach * reach)
				grid[y * MAP_W + x] = 1;
		}
	}
}

static gboolean
covered(
	const guint8 *grid,
	gint          x,
	gint          y
){
	/* a pixel off the map is never covered: such a location gets a healer */
	if (x < 0 || x >= MAP_W || y < 0 || y >= MAP_H)
		return FALSE;
	return grid[y * MAP_W + x] != 0;
}

/* adds a healer and marks its reach */
static void
place_healer(
	GPtrArray               *healers,
	Coverage                *coverage,
	gint                     region,
	gint                     location,
	const LfLocationSummary *summary,
	LfSpiritSiteKind         kind
){
	g_ptr_array_add(healers, healer_new(region, location, summary, kind));
	mark_disc(coverage->town, summary->map_pixel_x, summary->map_pixel_y, LF_SPIRIT_TOWN_REACH);
	mark_disc(coverage->wild, summary->map_pixel_x, summary->map_pixel_y, LF_SPIRIT_WILD_REACH);
}

/* a settlement: the towns the healers' second pass covers, larger first */
static gint
settlement_rank(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
		return 0;
	case LF_LOCATION_TYPE_TOWN_HAMLET:
		return 1;
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
		return 2;
	default:
		return -1;
	}
}

GPtrArray *
lf_spirit_healers_place(
	const LfLocationSummary *locations,
	const gint              *regions,
	guint                    n
){
	g_autoptr(GPtrArray) healers = NULL;
	g_autofree guint8 *town = NULL;
	g_autofree guint8 *wild = NULL;
	g_autofree gint *local = NULL;
	Coverage coverage;
	guint base;
	guint i;
	gint rank;

	g_return_val_if_fail(n == 0 || (locations != NULL && regions != NULL), NULL);

	healers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_healer_free);
	town = g_new0(guint8, MAP_W * MAP_H);
	wild = g_new0(guint8, MAP_W * MAP_H);
	coverage.town = town;
	coverage.wild = wild;

	/* --- each location's index in its region (the array is grouped by region) --- */
	local = g_new0(gint, MAX(n, 1u));
	base = 0;
	for (i = 0; i < n; i++) {
		if (i > 0 && regions[i] != regions[i - 1])
			base = i;
		local[i] = (gint)(i - base);
	}

	/* --- 1. temples and graveyards, in file order --- */
	for (i = 0; i < n; i++) {
		if (locations[i].location_type == LF_LOCATION_TYPE_RELIGION_TEMPLE)
			place_healer(healers, &coverage, regions[i], local[i], &locations[i], LF_SPIRIT_SITE_TEMPLE);
		else if (locations[i].location_type == LF_LOCATION_TYPE_GRAVEYARD)
			place_healer(healers, &coverage, regions[i], local[i], &locations[i], LF_SPIRIT_SITE_GRAVEYARD);
	}

	/* --- 2. settlements out of reach: cities, then hamlets, then villages --- */
	for (rank = 0; rank < 3; rank++)
		for (i = 0; i < n; i++)
			if (settlement_rank(locations[i].location_type) == rank &&
			    !covered(town, locations[i].map_pixel_x, locations[i].map_pixel_y))
				place_healer(healers, &coverage, regions[i], local[i], &locations[i], LF_SPIRIT_SITE_TOWN);

	/* --- 3. every other place out of reach: a wayside healer --- */
	for (i = 0; i < n; i++)
		if (!covered(wild, locations[i].map_pixel_x, locations[i].map_pixel_y))
			place_healer(healers, &coverage, regions[i], local[i], &locations[i], LF_SPIRIT_SITE_WAYSIDE);
	return (GPtrArray *)g_steal_pointer(&healers);
}

GPtrArray *
lf_spirit_healers_collect(
	LfMapsFile  *maps,
	GError     **error
){
	g_autoptr(GPtrArray) kept = NULL;
	g_autoptr(GArray) locations = NULL;
	g_autoptr(GArray) regions = NULL;
	guint n_regions;
	guint r;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* --- every region's summaries, in file order (the regions stay
	 * referenced while the names are borrowed) --- */
	n_regions = lf_maps_file_get_region_count(maps);
	kept = g_ptr_array_new_with_free_func((GDestroyNotify)lf_region_unref);
	locations = g_array_new(FALSE, FALSE, sizeof(LfLocationSummary));
	regions = g_array_new(FALSE, FALSE, sizeof(gint));
	for (r = 0; r < n_regions; r++) {
		const LfLocationSummary *summaries;
		LfRegion *region;
		guint n;
		guint i;
		gint index;

		region = lf_maps_file_get_region(maps, r, error);
		if (region == NULL)
			return NULL;
		g_ptr_array_add(kept, region);
		summaries = lf_region_get_locations(region, &n);
		index = (gint)r;
		g_array_append_vals(locations, summaries, n);
		for (i = 0; i < n; i++)
			g_array_append_val(regions, index);
	}
	return lf_spirit_healers_place((const LfLocationSummary *)(gpointer)locations->data,
	                               (const gint *)(gpointer)regions->data, locations->len);
}

/* the straight-line map pixel distance */
static gdouble
pixel_distance(
	const LfSpiritHealer *healer,
	gint                  map_x,
	gint                  map_y
){
	return hypot((gdouble)(healer->map_x - map_x), (gdouble)(healer->map_y - map_y));
}

const LfSpiritHealer *
lf_spirit_healer_choose(
	GPtrArray     *healers,
	LfRoadNetwork *roads,
	gint           map_x,
	gint           map_y,
	gdouble       *out_distance,
	gboolean      *out_by_road
){
	const LfSpiritHealer *best;
	const LfSpiritHealer *nearest;
	g_autofree gdouble *distance = NULL;
	guint order[LF_SPIRIT_ROAD_CANDIDATES];
	gdouble best_cost;
	gdouble nearest_distance;
	guint candidates;
	guint i;
	guint j;

	if (out_distance != NULL)
		*out_distance = 0.0;
	if (out_by_road != NULL)
		*out_by_road = FALSE;
	if (healers == NULL || healers->len == 0)
		return NULL;

	/* --- the straight-line nearest few: the fallback and the candidates,
	 * in order of distance, ties by index (a partial insertion into a
	 * short list: the world has thousands of healers) --- */
	distance = g_new(gdouble, healers->len);
	memset(order, 0, sizeof(order));
	candidates = 0;
	for (i = 0; i < healers->len; i++) {
		distance[i] = pixel_distance((const LfSpiritHealer *)g_ptr_array_index(healers, i), map_x, map_y);
		if (candidates == LF_SPIRIT_ROAD_CANDIDATES && distance[i] >= distance[order[candidates - 1]])
			continue;
		j = candidates < LF_SPIRIT_ROAD_CANDIDATES ? candidates++ : candidates - 1;
		for (; j > 0 && distance[order[j - 1]] > distance[i]; j--)
			order[j] = order[j - 1];
		order[j] = i;
	}
	nearest = (const LfSpiritHealer *)g_ptr_array_index(healers, order[0]);
	nearest_distance = distance[order[0]];

	/* --- with roads, the cheapest route of the nearest few --- */
	best = NULL;
	best_cost = G_MAXDOUBLE;
	for (i = 0; roads != NULL && i < candidates; i++) {
		g_autoptr(LfRoadRoute) route = NULL;
		const LfSpiritHealer *healer;

		healer = (const LfSpiritHealer *)g_ptr_array_index(healers, order[i]);
		route = lf_road_network_find_route(roads, map_x, map_y, healer->map_x, healer->map_y, NULL);
		if (route == NULL)
			continue;
		if (lf_road_route_get_cost(route) < best_cost) {
			best_cost = lf_road_route_get_cost(route);
			best = healer;
		}
	}
	if (best != NULL) {
		if (out_distance != NULL)
			*out_distance = best_cost;
		if (out_by_road != NULL)
			*out_by_road = TRUE;
		return best;
	}
	if (out_distance != NULL)
		*out_distance = nearest_distance;
	return nearest;
}

gdouble
lf_spirit_path_points_length(
	const gfloat *points,
	guint         n_floats
){
	gdouble length;
	guint i;

	length = 0.0;
	if (points == NULL)
		return 0.0;
	for (i = 3; i + 2 < n_floats; i += 3) {
		gdouble dx;
		gdouble dy;
		gdouble dz;

		dx = (gdouble)points[i] - (gdouble)points[i - 3];
		dy = (gdouble)points[i + 1] - (gdouble)points[i - 2];
		dz = (gdouble)points[i + 2] - (gdouble)points[i - 1];
		length += sqrt(dx * dx + dy * dy + dz * dz);
	}
	return length;
}

gdouble
lf_spirit_poly_mesh_path_length(
	LrgNavPolyMesh *mesh,
	const gfloat   *from,
	const gfloat   *to
){
	static const gfloat extents[3] = { SNAP_X, SNAP_Y, SNAP_Z };
	g_autoptr(GError) error = NULL;
	gfloat *points;
	gdouble length;
	guint n;

	g_return_val_if_fail(mesh != NULL && from != NULL && to != NULL, -1.0);

	n = 0;
	points = lrg_nav_poly_mesh_find_path(mesh, from, to, extents, STONE_SEARCH, NULL, NULL, NULL,
	                                     &n, &error);
	if (points == NULL)
		return -1.0;
	length = lf_spirit_path_points_length(points, n);
	g_free(points);
	return length;
}

gdouble
lf_spirit_navigator_path_length(
	LfNavigator  *navigator,
	const gfloat *from,
	const gfloat *to
){
	g_autoptr(GError) error = NULL;
	gfloat *points;
	gdouble length;
	gdouble dx;
	gdouble dy;
	gdouble dz;
	guint n;

	g_return_val_if_fail(LF_IS_NAVIGATOR(navigator), -1.0);
	g_return_val_if_fail(from != NULL && to != NULL, -1.0);

	n = 0;
	points = lf_navigator_find_path(navigator, from, to, STONE_SEARCH, NULL, NULL, NULL, &n, &error);
	if (points == NULL)
		return -1.0;
	/* the waypoints start after the start: add the first leg */
	length = lf_spirit_path_points_length(points, n);
	if (n >= 3) {
		dx = (gdouble)points[0] - (gdouble)from[0];
		dy = (gdouble)points[1] - (gdouble)from[1];
		dz = (gdouble)points[2] - (gdouble)from[2];
		length += sqrt(dx * dx + dy * dy + dz * dz);
	}
	g_free(points);
	return length;
}

gint
lf_spirit_stone_choose(
	LfSpiritPathFunc  func,
	gpointer          user_data,
	const gfloat     *from,
	const gfloat     *stones,
	guint             n_stones,
	gdouble          *out_length
){
	gdouble best_length;
	gdouble straight_best;
	gint best;
	gint straight;
	guint i;

	g_return_val_if_fail(from != NULL, -1);

	if (out_length != NULL)
		*out_length = -1.0;
	if (stones == NULL || n_stones == 0)
		return -1;

	/* --- the shortest walk, never the straight line --- */
	best = -1;
	best_length = G_MAXDOUBLE;
	straight = 0;
	straight_best = G_MAXDOUBLE;
	for (i = 0; i < n_stones; i++) {
		gdouble length;
		gdouble dx;
		gdouble dy;
		gdouble dz;

		dx = (gdouble)stones[i * 3] - (gdouble)from[0];
		dy = (gdouble)stones[i * 3 + 1] - (gdouble)from[1];
		dz = (gdouble)stones[i * 3 + 2] - (gdouble)from[2];
		if (sqrt(dx * dx + dy * dy + dz * dz) < straight_best) {
			straight_best = sqrt(dx * dx + dy * dy + dz * dz);
			straight = (gint)i;
		}
		length = func != NULL ? func(from, &stones[i * 3], user_data) : -1.0;
		if (length >= 0.0 && length < best_length) {
			best_length = length;
			best = (gint)i;
		}
	}
	if (best >= 0) {
		if (out_length != NULL)
			*out_length = best_length;
		return best;
	}

	/* --- nothing reachable by path: the documented fallback --- */
	return straight;
}

gdouble
lf_spirit_ghost_speed(gdouble speed)
{
	if (!isfinite(speed) || speed < 0.0)
		return 0.0;
	return speed * LF_SPIRIT_GHOST_SPEED_MULTIPLIER;
}

void
lf_spirit_apply_ghost_look(LfColourGrade *look)
{
	g_return_if_fail(look != NULL);

	/* grey with a cold breath, a stop darker and a touch flatter */
	look->saturation *= 0.08;
	look->exposure -= 0.3;
	look->contrast *= 0.9;
	look->warmth = CLAMP(look->warmth - 0.35, -1.0, 1.0);
	look->gamma *= 1.1;
}

void
lf_spirit_ghostly_pixels(
	guint8  *rgba,
	gsize    n_bytes,
	gdouble  amount
){
	gsize i;

	g_return_if_fail(rgba != NULL || n_bytes == 0);

	amount = isfinite(amount) ? CLAMP(amount, 0.0, 1.0) : 0.0;
	for (i = 0; i + 3 < n_bytes; i += 4) {
		gdouble light;
		gdouble spirit[3];
		guint c;

		if (rgba[i + 3] == 0)
			continue;
		/* the lightness, lifted: a dark robe still shines */
		light = (0.299 * rgba[i] + 0.587 * rgba[i + 1] + 0.114 * rgba[i + 2]) / 255.0;
		light = sqrt(CLAMP(light, 0.0, 1.0));
		spirit[0] = 150.0 + 95.0 * light;
		spirit[1] = 190.0 + 60.0 * light;
		spirit[2] = 255.0;
		for (c = 0; c < 3; c++)
			rgba[i + c] = (guint8)floor((gdouble)rgba[i + c] + (spirit[c] - (gdouble)rgba[i + c]) * amount + 0.5);
	}
}
