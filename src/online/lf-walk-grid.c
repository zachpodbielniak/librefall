/*
 * lf-walk-grid.c - the coarse walk grid of a server-run exterior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps pass G1.  See lf-walk-grid-private.h.  The search is A* over
 * the cells of a window round the walk (the bounding box of its ends and
 * WINDOW_MARGIN cells round it; the whole grid when that finds nothing),
 * eight neighbours, a diagonal only between two open sides, the octile
 * distance as the estimate; the cells found are pulled straight to the
 * turns (each point the farthest the line from the last one reaches).
 */

#include "librefall.h"
#include "online/lf-walk-grid-private.h"

#include <math.h>
#include <string.h>

/* cells round the ends a first search looks in */
#define WINDOW_MARGIN (48)

/* how far round a blocked end an open cell is looked for */
#define END_RADIUS (3)

struct _LfWalkGrid {
	guint    size;
	gdouble  cell;
	guint8  *cells;
};

LfWalkGrid *
lf_walk_grid_new(
	guint         size,
	gdouble       cell,
	const guint8 *cells,
	gsize         n_cells
){
	LfWalkGrid *self;

	if (size < 2 || size > 4096 || !(cell > 0.0) || cells == NULL || n_cells != (gsize)size * size)
		return NULL;
	self = g_new0(LfWalkGrid, 1);
	self->size = size;
	self->cell = cell;
	self->cells = (guint8 *)g_memdup2(cells, n_cells);
	return self;
}

void
lf_walk_grid_free(LfWalkGrid *self)
{
	if (self == NULL)
		return;
	g_free(self->cells);
	g_free(self);
}

guint
lf_walk_grid_get_size(const LfWalkGrid *self)
{
	return self->size;
}

/* the cell of (x, z): FALSE outside the grid */
static gboolean
cell_of(
	const LfWalkGrid *self,
	gdouble           x,
	gdouble           z,
	gint             *i,
	gint             *j
){
	gdouble fi;
	gdouble fj;

	/* the pixel runs east (+X) and north (-Z) from its frame */
	fi = floor(x / self->cell);
	fj = floor(-z / self->cell);
	if (fi < 0.0 || fj < 0.0 || fi >= (gdouble)self->size || fj >= (gdouble)self->size)
		return FALSE;
	*i = (gint)fi;
	*j = (gint)fj;
	return TRUE;
}

guint
lf_walk_grid_get(
	const LfWalkGrid *self,
	gdouble           x,
	gdouble           z
){
	gint i;
	gint j;

	if (!cell_of(self, x, z, &i, &j))
		return LF_WALK_GRID_BLOCKED;
	return self->cells[(gsize)j * self->size + (gsize)i];
}

gboolean
lf_walk_grid_line_clear(
	const LfWalkGrid *self,
	const gdouble    *a,
	const gdouble    *b
){
	gdouble length;
	guint steps;
	guint k;

	/* samples a quarter cell apart: no cell the line crosses is skipped by much */
	length = hypot(b[0] - a[0], b[2] - a[2]);
	steps = (guint)ceil(length / (self->cell * 0.25)) + 1u;
	for (k = 0; k <= steps; k++) {
		gdouble t;

		t = (gdouble)k / (gdouble)steps;
		if (lf_walk_grid_get(self, a[0] + (b[0] - a[0]) * t, a[2] + (b[2] - a[2]) * t) != LF_WALK_GRID_OPEN)
			return FALSE;
	}
	return TRUE;
}

/* the open cell nearest (i, j) within END_RADIUS, FALSE when none */
static gboolean
nearest_open(
	const LfWalkGrid *self,
	gint             *i,
	gint             *j
){
	gint best;
	gint bi;
	gint bj;
	gint di;
	gint dj;

	if (self->cells[(gsize)*j * self->size + (gsize)*i] == LF_WALK_GRID_OPEN)
		return TRUE;
	best = G_MAXINT;
	bi = -1;
	bj = -1;
	for (dj = -END_RADIUS; dj <= END_RADIUS; dj++) {
		for (di = -END_RADIUS; di <= END_RADIUS; di++) {
			gint ni;
			gint nj;

			ni = *i + di;
			nj = *j + dj;
			if (ni < 0 || nj < 0 || ni >= (gint)self->size || nj >= (gint)self->size ||
			    self->cells[(gsize)nj * self->size + (gsize)ni] != LF_WALK_GRID_OPEN ||
			    di * di + dj * dj >= best)
				continue;
			best = di * di + dj * dj;
			bi = ni;
			bj = nj;
		}
	}
	if (bi < 0)
		return FALSE;
	*i = bi;
	*j = bj;
	return TRUE;
}

/* --- a binary heap of (estimate, window index) --- */

typedef struct {
	gfloat f;
	guint  at;
} HeapEntry;

static void
heap_push(
	GArray *heap,
	gfloat  f,
	guint   at
){
	HeapEntry e;
	guint k;

	e.f = f;
	e.at = at;
	g_array_append_val(heap, e);
	k = heap->len - 1;
	while (k > 0) {
		guint parent;
		HeapEntry t;

		parent = (k - 1) / 2;
		if (g_array_index(heap, HeapEntry, parent).f <= g_array_index(heap, HeapEntry, k).f)
			break;
		t = g_array_index(heap, HeapEntry, parent);
		g_array_index(heap, HeapEntry, parent) = g_array_index(heap, HeapEntry, k);
		g_array_index(heap, HeapEntry, k) = t;
		k = parent;
	}
}

static HeapEntry
heap_pop(GArray *heap)
{
	HeapEntry top;
	guint k;

	top = g_array_index(heap, HeapEntry, 0);
	g_array_index(heap, HeapEntry, 0) = g_array_index(heap, HeapEntry, heap->len - 1);
	g_array_set_size(heap, heap->len - 1);
	k = 0;
	for (;;) {
		guint l;
		guint r;
		guint m;
		HeapEntry t;

		l = 2 * k + 1;
		r = l + 1;
		m = k;
		if (l < heap->len && g_array_index(heap, HeapEntry, l).f < g_array_index(heap, HeapEntry, m).f)
			m = l;
		if (r < heap->len && g_array_index(heap, HeapEntry, r).f < g_array_index(heap, HeapEntry, m).f)
			m = r;
		if (m == k)
			break;
		t = g_array_index(heap, HeapEntry, m);
		g_array_index(heap, HeapEntry, m) = g_array_index(heap, HeapEntry, k);
		g_array_index(heap, HeapEntry, k) = t;
		k = m;
	}
	return top;
}

static gfloat
octile(
	gint di,
	gint dj
){
	gint a;
	gint b;

	a = ABS(di);
	b = ABS(dj);
	return (gfloat)(MAX(a, b) - MIN(a, b)) + 1.41421356f * (gfloat)MIN(a, b);
}

/*
 * search:
 * A* over the window [i0, i1] x [j0, j1]; the cells of the way from
 * (si, sj) to (gi, gj) into @out (grid indices, start first).
 */
static gboolean
search(
	const LfWalkGrid *self,
	gint              i0,
	gint              j0,
	gint              i1,
	gint              j1,
	gint              si,
	gint              sj,
	gint              gi,
	gint              gj,
	guint             max_expanded,
	GArray           *out,
	guint            *expanded
){
	static const gint di[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static const gint dj[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	g_autoptr(GArray) heap = NULL;
	g_autofree gfloat *g = NULL;
	g_autofree gint32 *parent = NULL;
	g_autofree guint8 *closed = NULL;
	guint w;
	guint h;
	guint start;
	guint goal;
	guint k;

	w = (guint)(i1 - i0 + 1);
	h = (guint)(j1 - j0 + 1);
	g = g_new(gfloat, (gsize)w * h);
	parent = g_new(gint32, (gsize)w * h);
	closed = g_new0(guint8, (gsize)w * h);
	for (k = 0; k < w * h; k++) {
		g[k] = G_MAXFLOAT;
		parent[k] = -1;
	}
	start = (guint)(sj - j0) * w + (guint)(si - i0);
	goal = (guint)(gj - j0) * w + (guint)(gi - i0);
	heap = g_array_new(FALSE, FALSE, sizeof(HeapEntry));
	g[start] = 0.0f;
	heap_push(heap, octile(gi - si, gj - sj), start);
	while (heap->len > 0) {
		HeapEntry e;
		gint ci;
		gint cj;
		guint d;

		e = heap_pop(heap);
		if (closed[e.at])
			continue;
		closed[e.at] = 1;
		(*expanded)++;
		if (e.at == goal)
			break;
		if (*expanded >= max_expanded)
			return FALSE;
		ci = (gint)(e.at % w) + i0;
		cj = (gint)(e.at / w) + j0;
		for (d = 0; d < 8; d++) {
			gint ni;
			gint nj;
			guint at;
			gfloat cost;

			ni = ci + di[d];
			nj = cj + dj[d];
			if (ni < i0 || nj < j0 || ni > i1 || nj > j1 ||
			    self->cells[(gsize)nj * self->size + (gsize)ni] != LF_WALK_GRID_OPEN)
				continue;
			/* a diagonal only between two open sides: never through a wall's corner */
			if (d >= 4 && (self->cells[(gsize)cj * self->size + (gsize)ni] != LF_WALK_GRID_OPEN ||
			               self->cells[(gsize)nj * self->size + (gsize)ci] != LF_WALK_GRID_OPEN))
				continue;
			at = (guint)(nj - j0) * w + (guint)(ni - i0);
			if (closed[at])
				continue;
			cost = g[e.at] + (d >= 4 ? 1.41421356f : 1.0f);
			if (cost >= g[at])
				continue;
			g[at] = cost;
			parent[at] = (gint32)e.at;
			heap_push(heap, cost + octile(gi - ni, gj - nj), at);
		}
	}
	if (!closed[goal])
		return FALSE;
	/* the way back from the goal, reversed */
	g_array_set_size(out, 0);
	for (k = goal; ; k = (guint)parent[k]) {
		guint cell;

		cell = ((guint)((gint)(k / w) + j0)) * self->size + (guint)((gint)(k % w) + i0);
		g_array_prepend_val(out, cell);
		if (k == start)
			break;
	}
	return TRUE;
}

gfloat *
lf_walk_grid_find_path(
	const LfWalkGrid *self,
	const gdouble    *from,
	const gdouble    *to,
	guint             max_expanded,
	guint            *n_points,
	guint            *out_expanded
){
	g_autoptr(GArray) cells = NULL;
	g_autoptr(GArray) points = NULL;
	guint expanded;
	gint si;
	gint sj;
	gint gi;
	gint gj;
	gboolean found;
	gdouble here[3];
	guint k;

	g_return_val_if_fail(self != NULL && from != NULL && to != NULL && n_points != NULL, NULL);

	*n_points = 0;
	expanded = 0;
	if (out_expanded != NULL)
		*out_expanded = 0;
	if (!cell_of(self, from[0], from[2], &si, &sj) || !cell_of(self, to[0], to[2], &gi, &gj) ||
	    !nearest_open(self, &si, &sj) || !nearest_open(self, &gi, &gj))
		return NULL;
	cells = g_array_new(FALSE, FALSE, sizeof(guint));
	/* a window round the walk first, the whole grid when that has no way */
	found = search(self, MAX(MIN(si, gi) - WINDOW_MARGIN, 0), MAX(MIN(sj, gj) - WINDOW_MARGIN, 0),
	               MIN(MAX(si, gi) + WINDOW_MARGIN, (gint)self->size - 1),
	               MIN(MAX(sj, gj) + WINDOW_MARGIN, (gint)self->size - 1), si, sj, gi, gj, max_expanded, cells,
	               &expanded);
	if (!found && expanded < max_expanded)
		found = search(self, 0, 0, (gint)self->size - 1, (gint)self->size - 1, si, sj, gi, gj, max_expanded,
		               cells, &expanded);
	if (out_expanded != NULL)
		*out_expanded = expanded;
	if (!found)
		return NULL;

	/* pulled straight: from each point the farthest cell the line reaches */
	points = g_array_new(FALSE, FALSE, sizeof(gfloat));
	memcpy(here, from, sizeof(here));
	{
		gfloat start[3];

		start[0] = (gfloat)from[0];
		start[1] = 0.0f;
		start[2] = (gfloat)from[2];
		g_array_append_vals(points, start, 3);
	}
	k = 0;
	while (k + 1 < cells->len) {
		guint reach;
		gfloat at[3];

		reach = k + 1;
		while (reach + 1 < cells->len) {
			gdouble next[3];
			guint cell;

			cell = g_array_index(cells, guint, reach + 1);
			next[0] = ((gdouble)(cell % self->size) + 0.5) * self->cell;
			next[1] = 0.0;
			next[2] = -((gdouble)(cell / self->size) + 0.5) * self->cell;
			if (!lf_walk_grid_line_clear(self, here, next))
				break;
			reach++;
		}
		at[0] = (gfloat)(((gdouble)(g_array_index(cells, guint, reach) % self->size) + 0.5) * self->cell);
		at[1] = 0.0f;
		at[2] = (gfloat)(-((gdouble)(g_array_index(cells, guint, reach) / self->size) + 0.5) * self->cell);
		g_array_append_vals(points, at, 3);
		here[0] = (gdouble)at[0];
		here[2] = (gdouble)at[2];
		k = reach;
	}
	/* the goal itself when the last cell sees it */
	if (lf_walk_grid_line_clear(self, here, to)) {
		gfloat end[3];

		end[0] = (gfloat)to[0];
		end[1] = 0.0f;
		end[2] = (gfloat)to[2];
		g_array_append_vals(points, end, 3);
	}
	*n_points = points->len / 3;
	return (gfloat *)g_array_free(g_steal_pointer(&points), FALSE);
}

void
lf_walk_grid_mark_triangle(
	guint8       *cells,
	guint         size,
	gdouble       cell,
	const gfloat *tri,
	guint8        value
){
	gdouble longest;
	guint steps;
	guint a;
	guint b;

	/* samples half a cell apart over the triangle's surface */
	longest = MAX(MAX(hypot(tri[3] - tri[0], tri[5] - tri[2]), hypot(tri[6] - tri[0], tri[8] - tri[2])),
	              hypot(tri[6] - tri[3], tri[8] - tri[5]));
	steps = (guint)ceil(longest / (cell * 0.5)) + 1u;
	for (a = 0; a <= steps; a++) {
		for (b = 0; a + b <= steps; b++) {
			gdouble u;
			gdouble v;
			gdouble x;
			gdouble z;
			gdouble fi;
			gdouble fj;

			u = (gdouble)a / (gdouble)steps;
			v = (gdouble)b / (gdouble)steps;
			x = tri[0] + (tri[3] - tri[0]) * u + (tri[6] - tri[0]) * v;
			z = tri[2] + (tri[5] - tri[2]) * u + (tri[8] - tri[2]) * v;
			fi = floor(x / cell);
			fj = floor(-z / cell);
			if (fi < 0.0 || fj < 0.0 || fi >= (gdouble)size || fj >= (gdouble)size)
				continue;
			cells[(gsize)fj * size + (gsize)fi] = value;
		}
	}
}
