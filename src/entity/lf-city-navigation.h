/*
 * lf-city-navigation.h - the walkable grid of a town for mobile townsfolk
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.3 (m6-npcs), porting Daggerfall
 * Unity's CityNavigation (navigation grid from the RMB blocks' ground
 * tiles and automap data, flat positions, random spawn tiles, world to
 * grid conversion; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  See docs/entity/npcs.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CITY_NAVIGATION_H
#define LF_CITY_NAVIGATION_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-blocks-file.h"
#include "rules/lf-random.h"
#include "world/lf-coords.h"

G_BEGIN_DECLS

/**
 * LF_CITY_NAVIGATION_TILES_PER_BLOCK:
 *
 * Navigation cells per RMB block side (Daggerfall Unity's 64: one per
 * automap pixel, 64 Daggerfall units).
 */
#define LF_CITY_NAVIGATION_TILES_PER_BLOCK (64)

/**
 * LF_CITY_NAVIGATION_TILE_SIDE:
 *
 * The side of one navigation cell in engine units (metres): 64
 * Daggerfall units, Daggerfall Unity's CityNavigation.DaggerfallUnitsPerTile.
 */
#define LF_CITY_NAVIGATION_TILE_SIDE (64.0f * LF_WORLD_SCALE)

#define LF_TYPE_CITY_NAVIGATION (lf_city_navigation_get_type())

G_DECLARE_FINAL_TYPE(LfCityNavigation, lf_city_navigation, LF, CITY_NAVIGATION, GObject)

/**
 * LfCityNavigation:
 *
 * The navigation grid of one town: a weight per cell (0 blocked,
 * higher prefers roads: 15 roads, 12 grass, 7 other ground, 6 dirt,
 * 4 stone, 0 water), built from the location's RMB blocks: a cell is
 * walkable where the block's automap is empty.  Columns run west to
 * east from the town's south-west corner, rows north to south (row 0
 * is the town's northern edge, as in Daggerfall Unity).  Mobile
 * townsfolk spawn on random walkable cells near the player and walk
 * from cell to cell.  Positions convert between grid cells and engine
 * space through the town's origin, which follows the floating origin
 * (lf_city_navigation_translate()).
 */

/**
 * lf_city_navigation_new:
 * @location: the town
 * @blocks: BLOCKS.BSA
 * @origin: (array fixed-size=3): engine position of the town's
 *   south-west corner (block 0, 0)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the grid, or %NULL with the
 *   reader's error or %LF_ERROR_INVALID_DATA (a location without RMB
 *   blocks)
 */
LfCityNavigation *
lf_city_navigation_new(
	LfLocation    *location,
	LfBlocksFile  *blocks,
	const gfloat  *origin,
	GError       **error
);

/**
 * lf_city_navigation_get_size:
 * @self: an #LfCityNavigation
 * @width: (out) (optional): cells west to east
 * @height: (out) (optional): cells south to north
 */
void
lf_city_navigation_get_size(
	LfCityNavigation *self,
	guint            *width,
	guint            *height
);

/**
 * lf_city_navigation_get_weight:
 * @self: an #LfCityNavigation
 * @x: a cell column
 * @y: a cell row
 *
 * Returns: the cell's weight, 0 for blocked or outside the grid
 */
guint
lf_city_navigation_get_weight(
	LfCityNavigation *self,
	gint              x,
	gint              y
);

/**
 * lf_city_navigation_world_to_cell:
 * @self: an #LfCityNavigation
 * @position: (array fixed-size=3): engine position
 * @x: (out): the cell column
 * @y: (out): the cell row
 *
 * Returns: %TRUE when the position lies on the grid
 */
gboolean
lf_city_navigation_world_to_cell(
	LfCityNavigation *self,
	const gfloat     *position,
	gint             *x,
	gint             *y
);

/**
 * lf_city_navigation_cell_to_world:
 * @self: an #LfCityNavigation
 * @x: a cell column
 * @y: a cell row
 * @out: (out caller-allocates) (array fixed-size=3): the cell's centre
 *   on the ground, engine space
 */
void
lf_city_navigation_cell_to_world(
	LfCityNavigation *self,
	gint              x,
	gint              y,
	gfloat           *out
);

/**
 * lf_city_navigation_find_spawn_cell:
 * @self: an #LfCityNavigation
 * @random: the random source
 * @near: (array fixed-size=3): engine position to spawn around
 * @min_distance: least distance from @near in world units
 * @max_distance: largest distance
 * @x: (out): the cell column
 * @y: (out): the cell row
 *
 * Daggerfall Unity's GetRandomSpawnPosition around the player.
 *
 * Returns: %TRUE when a walkable cell was found
 */
gboolean
lf_city_navigation_find_spawn_cell(
	LfCityNavigation *self,
	LfRandom         *random,
	const gfloat     *near,
	gfloat            min_distance,
	gfloat            max_distance,
	gint             *x,
	gint             *y
);

/**
 * lf_city_navigation_translate:
 * @self: an #LfCityNavigation
 * @offset: (array fixed-size=3): the floating origin's shift
 */
void
lf_city_navigation_translate(
	LfCityNavigation *self,
	const gfloat     *offset
);

G_END_DECLS

#endif /* LF_CITY_NAVIGATION_H */
