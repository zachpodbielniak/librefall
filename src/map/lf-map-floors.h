/*
 * lf-map-floors.h - the 2D floor plans of a dungeon or interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_FLOORS_H
#define LF_MAP_FLOORS_H

#include <glib-object.h>

#include "lf-types.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-geometry.h"

G_BEGIN_DECLS

/**
 * LF_MAP_FLOOR_CELL_SIZE:
 *
 * The default side of a floor plan cell, metres.
 */
#define LF_MAP_FLOOR_CELL_SIZE (1.0f)

/**
 * LF_MAP_FLOOR_MIN_GAP:
 *
 * The least height between two storeys, metres: about the player's
 * height plus the headroom a room needs (a ledge nobody can stand
 * under is no storey).
 */
#define LF_MAP_FLOOR_MIN_GAP (2.0f)

/**
 * LF_MAP_FLOOR_LEVEL_DEGREES:
 *
 * How far off flat a face may lean and still vote for a storey's
 * height (a Daggerfall floor is laid flat; this is slack for a model
 * placed off square, well clear of any ramp).
 */
#define LF_MAP_FLOOR_LEVEL_DEGREES (20.0f)

/**
 * LF_MAP_FLOOR_HEADROOM:
 *
 * Clear space above a level face, metres, that makes it a floor rather
 * than a ceiling.
 */
#define LF_MAP_FLOOR_HEADROOM (1.6f)

/**
 * LF_MAP_FLOOR_MAX_CELLS:
 *
 * The most cells a floor plan grid holds (wider plans use larger cells).
 */
#define LF_MAP_FLOOR_MAX_CELLS (1024u * 1024u)

/**
 * LfMapFloorCell:
 * @LF_MAP_FLOOR_CELL_EMPTY: nothing to walk on
 * @LF_MAP_FLOOR_CELL_FLOOR: floor (or a ramp that joins this storey)
 * @LF_MAP_FLOOR_CELL_DOOR: a door stands on the cell
 * @LF_MAP_FLOOR_CELL_WATER: water
 *
 * What one cell of a storey's plan shows.
 */
typedef enum {
	LF_MAP_FLOOR_CELL_EMPTY,
	LF_MAP_FLOOR_CELL_FLOOR,
	LF_MAP_FLOOR_CELL_DOOR,
	LF_MAP_FLOOR_CELL_WATER
} LfMapFloorCell;

GType lf_map_floor_cell_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_FLOOR_CELL (lf_map_floor_cell_get_type())

/**
 * LfMapFloor:
 * @height: the storey's floor height, engine Y (the area-weighted mean of
 *   its level faces)
 * @area: the level floor area that voted for it, square metres
 * @faces: the faces drawn on it (level faces and the ramps that join it)
 * @cells: the cells it covers
 * @min_x: west edge of what it covers, engine X
 * @min_z: north edge, engine Z
 * @max_x: east edge
 * @max_z: south edge
 *
 * One storey of a floor plan.  A plain value type.
 */
typedef struct {
	gfloat height;
	gfloat area;
	guint  faces;
	guint  cells;
	gfloat min_x;
	gfloat min_z;
	gfloat max_x;
	gfloat max_z;
} LfMapFloor;

#define LF_TYPE_MAP_FLOOR_PLAN (lf_map_floor_plan_get_type())

G_DECLARE_FINAL_TYPE(LfMapFloorPlan, lf_map_floor_plan, LF, MAP_FLOOR_PLAN, GObject)

/**
 * LfMapFloorPlan:
 *
 * The storeys of a dungeon or interior read from its automap geometry,
 * which has no floor field to read: Daggerfall lays every dungeon block
 * at height zero and the rooms sit at whatever heights their models
 * have.  A storey is defined by its flat floor; a ramp merely belongs to
 * the storeys it joins:
 *
 * - every level face (leaning no more than %LF_MAP_FLOOR_LEVEL_DEGREES)
 *   with headroom above it (no face within %LF_MAP_FLOOR_HEADROOM
 *   straight up, or open space below it too; classic winding cannot
 *   tell floors from ceilings) is a floor face and votes;
 * - sorted by height, a gap of more than %LF_MAP_FLOOR_MIN_GAP between
 *   voters starts a new storey, and a storey's height is the
 *   area-weighted mean of its voters, so one great hall decides a
 *   floor's level and a stray step does not move it;
 * - every walkable face (level, or a ramp up to the player motor's
 *   slope limit) is drawn on the storeys its height range touches, the
 *   nearest one otherwise; door and water faces mark their cells;
 * - each storey's faces are rasterised into a grid of cells over the XZ
 *   plane, and the plan's outline is the boundary of the covered cells.
 *
 * With an #LfAutomap whose current geometry is this one, only revealed
 * segments are drawn.  Headless and GPU-free.
 */

/**
 * lf_map_floor_plan_new:
 * @geometry: the automap geometry
 * @automap: (nullable): only its revealed segments count (when its
 *   current geometry is @geometry); %NULL for every segment
 * @cell_size: cell side in metres (> 0; non-finite or non-positive
 *   gives %LF_MAP_FLOOR_CELL_SIZE; grown until the grid fits
 *   %LF_MAP_FLOOR_MAX_CELLS)
 *
 * Returns: (transfer full): the plan (with no storey for empty geometry)
 */
LfMapFloorPlan *
lf_map_floor_plan_new(
	LfAutomapGeometry *geometry,
	LfAutomap         *automap,
	gfloat             cell_size
);

/**
 * lf_map_floor_plan_get_floor_count:
 * @self: an #LfMapFloorPlan
 *
 * Returns: the storeys, lowest first
 */
guint
lf_map_floor_plan_get_floor_count(LfMapFloorPlan *self);

/**
 * lf_map_floor_plan_get_floor:
 * @self: an #LfMapFloorPlan
 * @index: a storey, 0 the lowest
 * @out_floor: (out caller-allocates): the storey
 *
 * Returns: %FALSE for an index out of range
 */
gboolean
lf_map_floor_plan_get_floor(
	LfMapFloorPlan *self,
	guint           index,
	LfMapFloor     *out_floor
);

/**
 * lf_map_floor_plan_floor_for_height:
 * @self: an #LfMapFloorPlan
 * @y: an engine height (the player's feet)
 *
 * The storey a body standing at @y is on: the highest storey at or
 * below @y + 0.5 m, else the lowest.
 *
 * Returns: the storey, -1 without storeys
 */
gint
lf_map_floor_plan_floor_for_height(
	LfMapFloorPlan *self,
	gfloat          y
);

/**
 * lf_map_floor_plan_get_grid:
 * @self: an #LfMapFloorPlan
 * @out_origin_x: (out) (optional): engine X of the grid's west edge
 * @out_origin_z: (out) (optional): engine Z of its north edge
 * @out_columns: (out) (optional): cells west to east
 * @out_rows: (out) (optional): cells north to south
 * @out_cell_size: (out) (optional): the cell side, metres
 *
 * The grid every storey's cells share.
 */
void
lf_map_floor_plan_get_grid(
	LfMapFloorPlan *self,
	gfloat         *out_origin_x,
	gfloat         *out_origin_z,
	guint          *out_columns,
	guint          *out_rows,
	gfloat         *out_cell_size
);

/**
 * lf_map_floor_plan_get_cell:
 * @self: an #LfMapFloorPlan
 * @floor: a storey
 * @x: engine X
 * @z: engine Z
 *
 * Returns: the cell under (@x, @z) on that storey
 */
LfMapFloorCell
lf_map_floor_plan_get_cell(
	LfMapFloorPlan *self,
	guint           floor,
	gfloat          x,
	gfloat          z
);

/**
 * lf_map_floor_plan_get_cells:
 * @self: an #LfMapFloorPlan
 * @floor: a storey
 * @n_cells: (out): columns x rows, 0 for a storey out of range
 *
 * Returns: (transfer none) (array length=n_cells) (nullable): the
 *   storey's #LfMapFloorCell values, row-major from the north-west
 */
const guint8 *
lf_map_floor_plan_get_cells(
	LfMapFloorPlan *self,
	guint           floor,
	guint          *n_cells
);

/**
 * lf_map_floor_plan_get_outline:
 * @self: an #LfMapFloorPlan
 * @floor: a storey
 * @n_floats: (out): four per segment
 *
 * The storey's walls: the edges between covered and empty cells, with
 * collinear runs joined, as engine X / Z pairs (x0, z0, x1, z1).
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the
 *   segments
 */
const gfloat *
lf_map_floor_plan_get_outline(
	LfMapFloorPlan *self,
	guint           floor,
	guint          *n_floats
);

/**
 * lf_map_floor_plan_get_bounds:
 * @self: an #LfMapFloorPlan
 * @out_bounds: (out caller-allocates) (array fixed-size=4): west X,
 *   north Z, east X, south Z of everything drawn
 *
 * Returns: %FALSE without storeys
 */
gboolean
lf_map_floor_plan_get_bounds(
	LfMapFloorPlan *self,
	gfloat         *out_bounds
);

/**
 * lf_map_floor_plan_get_source_faces:
 * @self: an #LfMapFloorPlan
 *
 * Returns: the faces of the geometry that were looked at (revealed ones
 *   with an automap); a plan is stale when this changes
 */
guint
lf_map_floor_plan_get_source_faces(LfMapFloorPlan *self);

G_END_DECLS

#endif /* LF_MAP_FLOORS_H */
