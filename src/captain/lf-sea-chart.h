/*
 * lf-sea-chart.h - sea charts: the reefs, wrecks, lanes and ocean holes
 * of the Iliac Bay's waters
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Charts"; docs/sea/ocean.org,
 * "Ocean holes").  The world map is cut into areas of 32 x 32 map
 * pixels; a chart covers one area.  The sea's features are part of the
 * world, the same in every game: a hash of each sea pixel decides
 * whether it holds a reef (shallow water), a wreck or, rarely, an ocean
 * hole (deep water: a shaft down to a drowned dungeon).  The lanes
 * between an area's harbours are added by #LfCaptain, which knows the
 * harbours.  Pure functions of the seabed; no game data is stored.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEA_CHART_H
#define LF_SEA_CHART_H

#include <glib-object.h>
#include "lf-types.h"
#include "sea/lf-seabed.h"

G_BEGIN_DECLS

/**
 * LF_SEA_CHART_AREA_SIZE:
 *
 * Map pixels on a side of a chart's area.
 */
#define LF_SEA_CHART_AREA_SIZE (32)

/**
 * LF_SEA_CHART_AREAS_X:
 *
 * Areas across the world map.
 */
#define LF_SEA_CHART_AREAS_X (32)

/**
 * LF_SEA_CHART_AREAS_Y:
 *
 * Areas down the world map.
 */
#define LF_SEA_CHART_AREAS_Y (16)

/**
 * LF_SEA_CHART_AREA_COUNT:
 *
 * The number of areas (charts).
 */
#define LF_SEA_CHART_AREA_COUNT (LF_SEA_CHART_AREAS_X * LF_SEA_CHART_AREAS_Y)

/**
 * LF_SEA_CHART_HOLE_DEPTH:
 *
 * Metres of water an ocean hole lies in, at least.
 */
#define LF_SEA_CHART_HOLE_DEPTH (20.0)

/**
 * LfSeaFeatureKind:
 * @LF_SEA_FEATURE_LANE: a sea lane between two harbours
 * @LF_SEA_FEATURE_REEF: a reef in shallow water (keep off)
 * @LF_SEA_FEATURE_WRECK: a wreck on the seabed (a chart and some gold
 *   lie in it)
 * @LF_SEA_FEATURE_HOLE: an ocean hole down to a drowned dungeon
 *
 * What a chart shows.  Nicks "lane", "reef", "wreck", "hole".
 */
typedef enum {
	LF_SEA_FEATURE_LANE,
	LF_SEA_FEATURE_REEF,
	LF_SEA_FEATURE_WRECK,
	LF_SEA_FEATURE_HOLE
} LfSeaFeatureKind;

GType lf_sea_feature_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_FEATURE_KIND (lf_sea_feature_kind_get_type())

#define LF_TYPE_SEA_FEATURE (lf_sea_feature_get_type())

/**
 * LfSeaFeature:
 * @kind: what it is
 * @id: stable: "reef:X,Y", "wreck:X,Y", "hole:X,Y" (its map pixel),
 *   "lane:A>B" (the harbours' ids)
 * @name: its name on the chart (our own words)
 * @area: the chart's area
 * @map_x: its map pixel X (a lane's start)
 * @map_y: its map pixel Y
 * @world_x: Daggerfall world X of the spot (a lane's start)
 * @world_z: Daggerfall world Z
 * @end_x: a lane's end, world X (the spot again for the others)
 * @end_z: a lane's end, world Z
 * @depth: metres of water at the spot
 * @region: a hole's dungeon: its region, -1 before #LfCaptain resolves it
 * @location: a hole's dungeon: the location's index in @region, -1 none
 *
 * One feature of a chart.  Reference counted.
 */
typedef struct {
	LfSeaFeatureKind kind;
	gchar           *id;
	gchar           *name;
	gint             area;
	gint             map_x;
	gint             map_y;
	gdouble          world_x;
	gdouble          world_z;
	gdouble          end_x;
	gdouble          end_z;
	gdouble          depth;
	gint             region;
	gint             location;

	/*< private >*/
	gint             ref_count;
} LfSeaFeature;

GType
lf_sea_feature_get_type(void) G_GNUC_CONST;

/**
 * lf_sea_feature_new:
 * @kind: what it is
 * @id: its id
 * @name: its name
 *
 * Returns: (transfer full): a feature at the world's origin
 */
LfSeaFeature *
lf_sea_feature_new(
	LfSeaFeatureKind  kind,
	const gchar      *id,
	const gchar      *name
);

/**
 * lf_sea_feature_ref:
 * @self: a feature
 *
 * Returns: (transfer full): @self
 */
LfSeaFeature *
lf_sea_feature_ref(LfSeaFeature *self);

/**
 * lf_sea_feature_unref:
 * @self: (transfer full): a feature
 */
void
lf_sea_feature_unref(LfSeaFeature *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSeaFeature, lf_sea_feature_unref)

/**
 * lf_sea_chart_area_for_pixel:
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * Returns: the area of the pixel, -1 off the map
 */
gint
lf_sea_chart_area_for_pixel(
	gint map_x,
	gint map_y
);

/**
 * lf_sea_chart_area_for_world:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: the area of the point, -1 off the map
 */
gint
lf_sea_chart_area_for_world(
	gdouble world_x,
	gdouble world_z
);

/**
 * lf_sea_chart_area_get_bounds:
 * @area: an area
 * @x0: (out): its first map pixel column
 * @y0: (out): its first map pixel row
 * @x1: (out): one past its last column (clipped to the map)
 * @y1: (out): one past its last row
 *
 * Returns: %FALSE for an area out of range
 */
gboolean
lf_sea_chart_area_get_bounds(
	gint  area,
	gint *x0,
	gint *y0,
	gint *x1,
	gint *y1
);

/**
 * lf_sea_chart_area_get_name:
 * @area: an area
 *
 * Returns: (transfer full): the chart's name ("Sea chart F11": a column
 *   letter and a row number), %NULL out of range
 */
gchar *
lf_sea_chart_area_get_name(gint area);

/**
 * lf_sea_chart_feature_at_pixel:
 * @seabed: the seabed
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * The reef, wreck or ocean hole of a sea pixel, if it has one (at most
 * one each; a hash of the pixel decides, a hole only in
 * %LF_SEA_CHART_HOLE_DEPTH of water or more, a reef only in shallow
 * water).
 *
 * Returns: (transfer full) (nullable): the feature
 */
LfSeaFeature *
lf_sea_chart_feature_at_pixel(
	LfSeabed *seabed,
	gint      map_x,
	gint      map_y
);

/**
 * lf_sea_chart_scan_area:
 * @seabed: the seabed
 * @area: an area
 *
 * Every reef, wreck and hole of the area, west to east, north to south.
 *
 * Returns: (transfer full) (element-type LfSeaFeature): the features
 *   (empty out of range)
 */
GPtrArray *
lf_sea_chart_scan_area(
	LfSeabed *seabed,
	gint      area
);

G_END_DECLS

#endif /* LF_SEA_CHART_H */
