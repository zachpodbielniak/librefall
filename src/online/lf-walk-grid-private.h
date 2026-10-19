/*
 * lf-walk-grid-private.h - the coarse walk grid of a server-run exterior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps pass G1.  A whole map pixel (819.2 units a side, a town of
 * hundreds of buildings) is far too large for the 0.2 m walk mesh of
 * LrgNavLevel, so an exterior room carries a grid instead: square cells
 * of LF_WALK_GRID_CELL units in the pixel's fixed frame, each open,
 * blocked (a wall of a building, a town wall, a fence) or water.  The
 * session source rasterizes it from the pixel scene's collision walls and
 * the terrain's water tiles (lf_walk_grid_mark_triangle()); the realm's foes
 * and bots walk it with a bounded A* (lf_walk_grid_find_path()), so they
 * go round buildings and through a town's gates.  Private: not installed.
 */

#ifndef LF_WALK_GRID_PRIVATE_H
#define LF_WALK_GRID_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/* the side of a cell, engine units (two metres: a town gate is wider) */
#define LF_WALK_GRID_CELL (2.0)

/* the most cells one search expands (a whole city pixel crossed: about 86000 on Daggerfall) */
#define LF_WALK_GRID_MAX_EXPANDED (120000u)

/* what a cell is */
#define LF_WALK_GRID_OPEN    (0u)
#define LF_WALK_GRID_BLOCKED (1u)
#define LF_WALK_GRID_WATER   (2u)

typedef struct _LfWalkGrid LfWalkGrid;

/* a grid of @size x @size cells of @cell units copied from @cells (row j
 * at Z = -(j + 0.5) * cell, column i at X = (i + 0.5) * cell); NULL when
 * the sizes do not fit */
LfWalkGrid *
lf_walk_grid_new(
	guint         size,
	gdouble       cell,
	const guint8 *cells,
	gsize         n_cells
);

void
lf_walk_grid_free(LfWalkGrid *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWalkGrid, lf_walk_grid_free)

guint
lf_walk_grid_get_size(const LfWalkGrid *self);

/* the cell under (@x, @z) of the frame; LF_WALK_GRID_BLOCKED outside the grid */
guint
lf_walk_grid_get(
	const LfWalkGrid *self,
	gdouble           x,
	gdouble           z
);

/* whether the straight walk from @a to @b (X and Z) crosses only open cells */
gboolean
lf_walk_grid_line_clear(
	const LfWalkGrid *self,
	const gdouble    *a,
	const gdouble    *b
);

/* a walk from @from to @to round blocked cells and water (8 neighbours,
 * no corner cut), smoothed to the turns: X, 0, Z triples from @from to
 * @to (g_free()); NULL when there is no way within @max_expanded cells.
 * @out_expanded (optional) counts the cells the search expanded */
gfloat *
lf_walk_grid_find_path(
	const LfWalkGrid *self,
	const gdouble    *from,
	const gdouble    *to,
	guint             max_expanded,
	guint            *n_points,
	guint            *out_expanded
);

/* marks the cells under the triangle @tri (nine floats, frame space) */
void
lf_walk_grid_mark_triangle(
	guint8       *cells,
	guint         size,
	gdouble       cell,
	const gfloat *tri,
	guint8        value
);

G_END_DECLS

#endif /* LF_WALK_GRID_PRIVATE_H */
