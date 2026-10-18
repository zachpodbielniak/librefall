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
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SITE_SHRINE, "shrine"))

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

/*
 * shrine_index:
 * The location of a region without a temple or a graveyard that holds
 * its shrine: the first city, else the first hamlet, else the first
 * village, else the first location (file order throughout).
 */
static gint
shrine_index(
	const LfLocationSummary *summaries,
	guint                    n
){
	static const LfLocationType wanted[] = {
		LF_LOCATION_TYPE_TOWN_CITY, LF_LOCATION_TYPE_TOWN_HAMLET, LF_LOCATION_TYPE_TOWN_VILLAGE
	};
	guint w;
	guint i;

	for (w = 0; w < G_N_ELEMENTS(wanted); w++)
		for (i = 0; i < n; i++)
			if (summaries[i].location_type == wanted[w])
				return (gint)i;
	return n > 0 ? 0 : -1;
}

GPtrArray *
lf_spirit_healers_collect(
	LfMapsFile  *maps,
	GError     **error
){
	g_autoptr(GPtrArray) healers = NULL;
	guint regions;
	guint r;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	healers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_healer_free);
	regions = lf_maps_file_get_region_count(maps);
	for (r = 0; r < regions; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *summaries;
		guint before;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, error);
		if (region == NULL)
			return NULL;
		summaries = lf_region_get_locations(region, &n);
		before = healers->len;

		/* --- temples and graveyards, in file order --- */
		for (i = 0; i < n; i++) {
			if (summaries[i].location_type == LF_LOCATION_TYPE_RELIGION_TEMPLE)
				g_ptr_array_add(healers, healer_new((gint)r, (gint)i, &summaries[i],
				                                    LF_SPIRIT_SITE_TEMPLE));
			else if (summaries[i].location_type == LF_LOCATION_TYPE_GRAVEYARD)
				g_ptr_array_add(healers, healer_new((gint)r, (gint)i, &summaries[i],
				                                    LF_SPIRIT_SITE_GRAVEYARD));
		}

		/* --- a region with neither gets its shrine --- */
		if (healers->len == before && n > 0) {
			gint index;

			index = shrine_index(summaries, n);
			if (index >= 0)
				g_ptr_array_add(healers, healer_new((gint)r, index, &summaries[index],
				                                    LF_SPIRIT_SITE_SHRINE));
		}
	}
	return (GPtrArray *)g_steal_pointer(&healers);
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
	g_autofree guint *order = NULL;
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

	/* --- the straight-line nearest, the fallback and the candidates' order:
	 * insertion order by distance, ties by index (stable) --- */
	order = g_new0(guint, healers->len);
	for (i = 0; i < healers->len; i++) {
		gdouble d;

		d = pixel_distance((const LfSpiritHealer *)g_ptr_array_index(healers, i), map_x, map_y);
		for (j = i; j > 0; j--) {
			gdouble other;

			other = pixel_distance((const LfSpiritHealer *)g_ptr_array_index(healers, order[j - 1]),
			                       map_x, map_y);
			if (other <= d)
				break;
			order[j] = order[j - 1];
		}
		order[j] = i;
	}
	nearest = (const LfSpiritHealer *)g_ptr_array_index(healers, order[0]);
	nearest_distance = pixel_distance(nearest, map_x, map_y);

	/* --- with roads, the cheapest route of the nearest few --- */
	best = NULL;
	best_cost = G_MAXDOUBLE;
	candidates = MIN(healers->len, (guint)LF_SPIRIT_ROAD_CANDIDATES);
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

gint
lf_spirit_ghost_speed_attribute(gint attribute)
{
	return MIN(CLAMP(attribute, 1, 100) + LF_SPIRIT_GHOST_SPEED_BONUS, 100);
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
