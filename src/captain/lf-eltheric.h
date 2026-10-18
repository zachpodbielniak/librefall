/*
 * lf-eltheric.h - the Eltheric Ocean past the map's edge: open water,
 * its own weather and rare small islands with a camp or a ruin
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/ocean.org).  Daggerfall's world map ends in
 * the sea to the west; past it lies the Eltheric Ocean, which the
 * original never lets anyone sail.  With sea.open-ocean a ship sails on
 * past the last map pixel into a bounded band of open ocean,
 * %LF_ELTHERIC_REACH map pixels wide on every side of the map: deep
 * water, weather of its own by the day, and rare small islands, each a
 * low hill of sand and grass with a castaways' camp or an old ruin.
 * Everything is a pure function of the point and the day (no seed: the
 * ocean is the world's).  Sailing back over the edge is the map again.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ELTHERIC_H
#define LF_ELTHERIC_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-weather.h"

G_BEGIN_DECLS

/**
 * LF_ELTHERIC_REACH:
 *
 * Map pixels of open ocean beyond each edge of the map (the bound).
 */
#define LF_ELTHERIC_REACH (24)

/**
 * LF_ELTHERIC_CELL:
 *
 * Map pixels on a side of an island's cell (at most one island each).
 */
#define LF_ELTHERIC_CELL (2)

/**
 * LF_ELTHERIC_DEPTH:
 *
 * Metres of water of the open ocean away from the islands.
 */
#define LF_ELTHERIC_DEPTH (160.0)

/**
 * LF_ELTHERIC_WEATHER_CELL:
 *
 * Map pixels on a side of a weather cell (one weather each day).
 */
#define LF_ELTHERIC_WEATHER_CELL (16)

/**
 * LfSeaIslandKind:
 * @LF_SEA_ISLAND_CAMP: a castaways' camp: a tent, a fire pit, a cache
 * @LF_SEA_ISLAND_RUIN: a ruin: broken columns round an old chest
 *
 * What stands on an island.  Nicks "camp", "ruin".
 */
typedef enum {
	LF_SEA_ISLAND_CAMP,
	LF_SEA_ISLAND_RUIN
} LfSeaIslandKind;

GType lf_sea_island_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_ISLAND_KIND (lf_sea_island_kind_get_type())

#define LF_TYPE_SEA_ISLAND (lf_sea_island_get_type())

/**
 * LfSeaIsland:
 * @id: stable: "isle:CX,CY" (its cell)
 * @name: its name (our own words)
 * @cell_x: its cell column (negative west of the map)
 * @cell_y: its cell row, counting north like world Z
 * @seed: its own dice (the cache's gold, the shapes)
 * @world_x: Daggerfall world X of its middle
 * @world_z: Daggerfall world Z
 * @radius: metres from the middle to the waterline
 * @height: metres of its top above the sea
 * @kind: what stands on it
 *
 * One island.  Reference counted.
 */
typedef struct {
	gchar           *id;
	gchar           *name;
	gint             cell_x;
	gint             cell_y;
	guint32          seed;
	gdouble          world_x;
	gdouble          world_z;
	gdouble          radius;
	gdouble          height;
	LfSeaIslandKind  kind;

	/*< private >*/
	gint             ref_count;
} LfSeaIsland;

GType
lf_sea_island_get_type(void) G_GNUC_CONST;

/**
 * lf_sea_island_ref:
 * @self: an island
 *
 * Returns: (transfer full): @self
 */
LfSeaIsland *
lf_sea_island_ref(LfSeaIsland *self);

/**
 * lf_sea_island_unref:
 * @self: (transfer full): an island
 */
void
lf_sea_island_unref(LfSeaIsland *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSeaIsland, lf_sea_island_unref)

/**
 * lf_sea_island_get_height_at:
 * @self: an island
 * @metres: metres from its middle
 *
 * Returns: its ground at that distance in metres above the sea (a low
 *   dome), negative out in the water (its shelf falling away to the
 *   ocean's depth)
 */
gdouble
lf_sea_island_get_height_at(
	const LfSeaIsland *self,
	gdouble            metres
);

/**
 * lf_eltheric_is_off_map:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: %TRUE past the edge of the world map
 */
gboolean
lf_eltheric_is_off_map(
	gdouble world_x,
	gdouble world_z
);

/**
 * lf_eltheric_contains:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: %TRUE off the map and within %LF_ELTHERIC_REACH of it
 */
gboolean
lf_eltheric_contains(
	gdouble world_x,
	gdouble world_z
);

/**
 * lf_eltheric_clamp:
 * @world_x: (inout): Daggerfall world X
 * @world_z: (inout): Daggerfall world Z
 *
 * Holds a point inside the ocean's bound.
 *
 * Returns: %TRUE when the point was beyond it and moved back
 */
gboolean
lf_eltheric_clamp(
	gdouble *world_x,
	gdouble *world_z
);

/**
 * lf_eltheric_get_cell:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @cell_x: (out): the island cell's column
 * @cell_y: (out): its row (counting north)
 */
void
lf_eltheric_get_cell(
	gdouble  world_x,
	gdouble  world_z,
	gint    *cell_x,
	gint    *cell_y
);

/**
 * lf_eltheric_get_island:
 * @cell_x: a cell's column
 * @cell_y: a cell's row
 *
 * The island of a cell: only cells wholly off the map and inside the
 * bound have one, one in five of them.
 *
 * Returns: (transfer full) (nullable): the island, the same every call
 */
LfSeaIsland *
lf_eltheric_get_island(
	gint cell_x,
	gint cell_y
);

/**
 * lf_eltheric_get_islands_near:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @metres: how far to look
 *
 * Returns: (transfer full) (element-type LfSeaIsland): the islands whose
 *   middle lies within @metres, nearest first
 */
GPtrArray *
lf_eltheric_get_islands_near(
	gdouble world_x,
	gdouble world_z,
	gdouble metres
);

/**
 * lf_eltheric_get_depth:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: metres of water at the point (%LF_ELTHERIC_DEPTH away from
 *   the islands); on an island's dry land minus its height above the
 *   sea
 */
gdouble
lf_eltheric_get_depth(
	gdouble world_x,
	gdouble world_z
);

/**
 * lf_eltheric_get_weather:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @day: the absolute day
 *
 * Returns: the weather of the point's weather cell that day (no snow;
 *   the open ocean is stormier than the bay)
 */
LfWeatherType
lf_eltheric_get_weather(
	gdouble world_x,
	gdouble world_z,
	guint64 day
);

G_END_DECLS

#endif /* LF_ELTHERIC_H */
