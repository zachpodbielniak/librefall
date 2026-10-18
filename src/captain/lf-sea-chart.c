/*
 * lf-sea-chart.c - sea charts: areas and the features of their waters
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Charts").  Our own hash over
 * the map pixel (no seed: the world's features are the same in every
 * game), the seabed's depth to tell shallows, deep water and land.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the world's salt: features do not follow the session's seed */
#define CHART_SALT   (0x5ea0c4a2u)
/* one pixel in this many of each kind (of those deep or shallow enough) */
#define HOLE_ODDS    (150u)
#define WRECK_ODDS   (40u)
#define REEF_ODDS    (30u)

G_DEFINE_ENUM_TYPE(LfSeaFeatureKind, lf_sea_feature_kind,
	G_DEFINE_ENUM_VALUE(LF_SEA_FEATURE_LANE, "lane"),
	G_DEFINE_ENUM_VALUE(LF_SEA_FEATURE_REEF, "reef"),
	G_DEFINE_ENUM_VALUE(LF_SEA_FEATURE_WRECK, "wreck"),
	G_DEFINE_ENUM_VALUE(LF_SEA_FEATURE_HOLE, "hole"))

G_DEFINE_BOXED_TYPE(LfSeaFeature, lf_sea_feature, lf_sea_feature_ref, lf_sea_feature_unref)

LfSeaFeature *
lf_sea_feature_new(
	LfSeaFeatureKind  kind,
	const gchar      *id,
	const gchar      *name
){
	LfSeaFeature *self;

	g_return_val_if_fail(id != NULL, NULL);

	self = g_new0(LfSeaFeature, 1);
	self->ref_count = 1;
	self->kind = kind;
	self->id = g_strdup(id);
	self->name = g_strdup(name != NULL ? name : id);
	self->area = -1;
	self->region = -1;
	self->location = -1;
	return self;
}

LfSeaFeature *
lf_sea_feature_ref(LfSeaFeature *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_sea_feature_unref(LfSeaFeature *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->name);
	g_free(self);
}

gint
lf_sea_chart_area_for_pixel(
	gint map_x,
	gint map_y
){
	if (map_x < 0 || map_y < 0 || map_x >= LF_MAP_PIXEL_WIDTH || map_y >= LF_MAP_PIXEL_HEIGHT)
		return -1;
	return (map_y / LF_SEA_CHART_AREA_SIZE) * LF_SEA_CHART_AREAS_X + map_x / LF_SEA_CHART_AREA_SIZE;
}

/* the map pixel of a world point (Z counts north, rows south) */
static void
world_to_pixel(
	gdouble  world_x,
	gdouble  world_z,
	gint    *map_x,
	gint    *map_y
){
	*map_x = (gint)floor(world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	*map_y = LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
}

gint
lf_sea_chart_area_for_world(
	gdouble world_x,
	gdouble world_z
){
	gint x;
	gint y;

	if (!isfinite(world_x) || !isfinite(world_z))
		return -1;
	world_to_pixel(world_x, world_z, &x, &y);
	return lf_sea_chart_area_for_pixel(x, y);
}

gboolean
lf_sea_chart_area_get_bounds(
	gint  area,
	gint *x0,
	gint *y0,
	gint *x1,
	gint *y1
){
	gint ax;
	gint ay;

	if (area < 0 || area >= LF_SEA_CHART_AREA_COUNT)
		return FALSE;
	ax = area % LF_SEA_CHART_AREAS_X;
	ay = area / LF_SEA_CHART_AREAS_X;
	if (x0 != NULL)
		*x0 = ax * LF_SEA_CHART_AREA_SIZE;
	if (y0 != NULL)
		*y0 = ay * LF_SEA_CHART_AREA_SIZE;
	if (x1 != NULL)
		*x1 = MIN((ax + 1) * LF_SEA_CHART_AREA_SIZE, LF_MAP_PIXEL_WIDTH);
	if (y1 != NULL)
		*y1 = MIN((ay + 1) * LF_SEA_CHART_AREA_SIZE, LF_MAP_PIXEL_HEIGHT);
	return TRUE;
}

gchar *
lf_sea_chart_area_get_name(gint area)
{
	gint column;

	if (area < 0 || area >= LF_SEA_CHART_AREA_COUNT)
		return NULL;
	/* columns A .. Z, then AA .. AF; rows from 1 */
	column = area % LF_SEA_CHART_AREAS_X;
	if (column < 26)
		return g_strdup_printf("Sea chart %c%d", 'A' + column, area / LF_SEA_CHART_AREAS_X + 1);
	return g_strdup_printf("Sea chart A%c%d", 'A' + (column - 26), area / LF_SEA_CHART_AREAS_X + 1);
}

/* the pixel's dice: a 32-bit avalanche of its coordinates and a salt */
static guint32
pixel_hash(
	gint    map_x,
	gint    map_y,
	guint32 salt
){
	guint32 h;

	h = (guint32)map_x * 0x9e3779b1u ^ (guint32)map_y * 0x85ebca77u ^ salt;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

LfSeaFeature *
lf_sea_chart_feature_at_pixel(
	LfSeabed *seabed,
	gint      map_x,
	gint      map_y
){
	static const gchar * const wreck_names[] = {
		"the wreck of a cog", "a sunken caravel", "a merchantman's bones", "a lost galley", "a broken hulk"
	};
	g_autofree gchar *id = NULL;
	LfSeaFeatureKind kind;
	LfSeaFeature *feature;
	const gchar *name;
	guint32 h;
	guint roll;
	gdouble u;
	gdouble v;
	gdouble depth;

	g_return_val_if_fail(LF_IS_SEABED(seabed), NULL);

	if (lf_sea_chart_area_for_pixel(map_x, map_y) < 0)
		return NULL;
	/* the dice first: most pixels hold nothing, and the seabed's
	 * heights are dear to sample */
	roll = pixel_hash(map_x, map_y, CHART_SALT ^ 0x1234u) % 600u;
	if (!(roll < 600u / HOLE_ODDS || (roll >= 100u && roll < 100u + 600u / WRECK_ODDS) ||
	      (roll >= 200u && roll < 200u + 600u / REEF_ODDS)))
		return NULL;
	if (!lf_seabed_is_sea_pixel(seabed, map_x, map_y))
		return NULL;
	h = pixel_hash(map_x, map_y, CHART_SALT);
	/* the spot inside the pixel, away from its edges */
	u = 0.2 + 0.6 * (gdouble)((h >> 8) & 0xffu) / 255.0;
	v = 0.2 + 0.6 * (gdouble)((h >> 16) & 0xffu) / 255.0;
	depth = lf_seabed_get_depth_at_pixel(seabed, map_x, map_y, u, v);

	/* --- the kind: a hole is rare and deep, a reef shallow --- */
	if (roll < 600u / HOLE_ODDS && depth >= LF_SEA_CHART_HOLE_DEPTH) {
		kind = LF_SEA_FEATURE_HOLE;
		name = "an ocean hole";
	} else if (roll >= 100u && roll < 100u + 600u / WRECK_ODDS && depth >= 4.0) {
		kind = LF_SEA_FEATURE_WRECK;
		name = wreck_names[(h >> 4) % G_N_ELEMENTS(wreck_names)];
	} else if (roll >= 200u && roll < 200u + 600u / REEF_ODDS && depth > 0.5 && depth < 12.0) {
		kind = LF_SEA_FEATURE_REEF;
		name = "a reef";
	} else {
		return NULL;
	}

	id = g_strdup_printf("%s:%d,%d", lf_enum_to_nick(LF_TYPE_SEA_FEATURE_KIND, kind), map_x, map_y);
	feature = lf_sea_feature_new(kind, id, name);
	feature->area = lf_sea_chart_area_for_pixel(map_x, map_y);
	feature->map_x = map_x;
	feature->map_y = map_y;
	/* u runs west to east, v south to north (the seabed's frame) */
	feature->world_x = ((gdouble)map_x + u) * (gdouble)LF_WORLD_MAP_TERRAIN_DIM;
	feature->world_z = ((gdouble)(LF_MAP_PIXEL_HEIGHT - 1 - map_y) + v) * (gdouble)LF_WORLD_MAP_TERRAIN_DIM;
	feature->end_x = feature->world_x;
	feature->end_z = feature->world_z;
	feature->depth = depth;
	return feature;
}

GPtrArray *
lf_sea_chart_scan_area(
	LfSeabed *seabed,
	gint      area
){
	GPtrArray *features;
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_SEABED(seabed), NULL);

	features = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_feature_unref);
	if (!lf_sea_chart_area_get_bounds(area, &x0, &y0, &x1, &y1))
		return features;
	for (y = y0; y < y1; y++) {
		for (x = x0; x < x1; x++) {
			LfSeaFeature *feature;

			feature = lf_sea_chart_feature_at_pixel(seabed, x, y);
			if (feature != NULL)
				g_ptr_array_add(features, feature);
		}
	}
	return features;
}
