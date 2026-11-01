/*
 * lf-exterior-path.c - a cheap walking planner for exteriors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moved out of the agent (U8.9) and made cheap (G7): two metre cells,
 * a straight-line fast path, a weighted heuristic and a smaller
 * rectangle.  Probes and rays are made only for the cells the search
 * touches and cached per plan.
 */

#include "librefall.h"
#include "world/lf-exterior-path.h"

#include <math.h>
#include <string.h>

/* =========================================================================
 * The planner
 *
 * Exteriors have no walk grid, and a straight walk with obstacle rays
 * stalls behind the first house of a Daggerfall town.  Outside, the
 * walker plans on a grid of EXT_CELL metre cells over the rectangle of
 * the feet and the goal (EXT_MARGIN around, at most EXT_MAX_CELLS a
 * side; a farther goal is clamped into it and the next plan goes on).
 * First the straight line is walked cell by cell (a probe and two rays
 * a step); open ground, which is most of it, never starts the search.
 * Else A* over eight neighbours with a weighted octile heuristic, a
 * cell's ground probed from its parent's height (EXT_PROBE_UP above,
 * EXT_PROBE_DROP down), an edge walkable when the height step is small
 * and two rays (knee and chest height) along it hit nothing.  Probes
 * happen only for the cells the search touches.  When the goal cell
 * cannot be reached (a door in a wall) the path ends at the reached
 * cell nearest to it, and the goal follows.
 *
 * Levels (the M22 integration, after Castle Daggerfall's raised landing
 * in m8-waypoint): every corner is on the level the walker reaches from
 * its feet.  A cell's ground is the surface within a step of the cell
 * it was reached from, not the topmost one under the probe (a landing
 * low over the ground is passed under, a ledge too tall to step is no
 * edge); and the goal, appended last, is lowered onto the level of the
 * last reached corner when it lies more than EXT_GOAL_CLIMB above it (a
 * door on a landing the walker stands under: the walker heads for the
 * spot under it, never for a point over its head).
 * ========================================================================= */

#define EXT_CELL        (LF_EXTERIOR_PATH_CELL)
#define EXT_MARGIN      (16.0f)
#define EXT_MAX_CELLS   (200)
#define EXT_MAX_EXPAND  (12000)
#define EXT_PROBE_UP    (1.6f)
#define EXT_PROBE_DROP  (5.0f)
#define EXT_MAX_STEP    (0.9f)   /* per cell: a slope of about 25 degrees */
#define EXT_RAY_KNEE    (0.55f)
#define EXT_RAY_CHEST   (1.4f)
#define EXT_BODY_RADIUS (0.35f)  /* the walker's capsule, for the side rays */
#define EXT_CLEARANCE   (0.7f)   /* a cell this near a wall costs EXT_TIGHT_COST */
#define EXT_TIGHT_COST  (3.0f)
#define EXT_HEURISTIC   (1.3f)   /* weighted A*: a little greedy, far fewer cells */
#define EXT_DOOR_SLACK  (4.0f)   /* a straight line blocked this near the goal is the goal's wall */
#define EXT_GOAL_CLIMB  (EXT_PROBE_UP) /* a goal higher than this over the last corner is on another level */

typedef struct {
	gint      width;
	gint      depth;
	gfloat    x0;              /* engine X of cell column 0's centre */
	gfloat    z0;              /* engine Z of cell row 0's centre */
	gfloat   *height;          /* ground per cell, NAN unknown */
	guint8   *state;           /* 0 unseen, 1 open, 2 closed, 3 no ground */
	guint8   *edge_known;      /* per cell, a bit per direction (dx/dz order) */
	guint8   *edge_ok;
	guint8   *tight;           /* 0 unknown, 1 open, 2 near a wall */
	gfloat   *cost;            /* g */
	gint32   *parent;
	gint32   *heap;            /* open cells, by f */
	gint      heap_len;
	gfloat   *f;
	LfExteriorPathStats stats;
} ExtPlan;

static void
ext_heap_push(
	ExtPlan *p,
	gint32   cell
){
	gint i;

	i = p->heap_len++;
	p->heap[i] = cell;
	while (i > 0) {
		gint up = (i - 1) / 2;
		gint32 t;

		if (p->f[p->heap[up]] <= p->f[p->heap[i]])
			break;
		t = p->heap[up];
		p->heap[up] = p->heap[i];
		p->heap[i] = t;
		i = up;
	}
}

static gint32
ext_heap_pop(ExtPlan *p)
{
	gint32 top;
	gint i;

	top = p->heap[0];
	p->heap[0] = p->heap[--p->heap_len];
	i = 0;
	for (;;) {
		gint l = i * 2 + 1;
		gint r = l + 1;
		gint m = i;
		gint32 t;

		if (l < p->heap_len && p->f[p->heap[l]] < p->f[p->heap[m]])
			m = l;
		if (r < p->heap_len && p->f[p->heap[r]] < p->f[p->heap[m]])
			m = r;
		if (m == i)
			break;
		t = p->heap[m];
		p->heap[m] = p->heap[i];
		p->heap[i] = t;
		i = m;
	}
	return top;
}

/* the ground of @cell probed from @from_height; FALSE: none (water, a cliff) */
static gboolean
ext_ground(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            cell,
	gfloat            from_height
){
	gfloat probe[3];
	gfloat height;

	if (!isnan(p->height[cell]))
		return TRUE;
	if (p->state[cell] == 3)
		return FALSE;
	probe[0] = p->x0 + (gfloat)(cell % p->width) * EXT_CELL;
	probe[1] = from_height + EXT_PROBE_UP;
	probe[2] = p->z0 + (gfloat)(cell / p->width) * EXT_CELL;
	p->stats.probes++;
	if (!lf_collision_world_probe_ground(collision, probe, EXT_PROBE_UP + EXT_PROBE_DROP, &height)) {
		p->state[cell] = 3;
		return FALSE;
	}
	/* a surface over a step above the cell this one is reached from (a
	 * landing low over the ground, a sill) is not where the walker
	 * comes: probe again from just above a step, for the ground under it */
	if (height > from_height + EXT_MAX_STEP) {
		gfloat lower;

		probe[1] = from_height + EXT_MAX_STEP;
		p->stats.probes++;
		if (lf_collision_world_probe_ground(collision, probe, EXT_MAX_STEP + EXT_PROBE_DROP, &lower))
			height = lower;
	}
	p->height[cell] = height;
	return TRUE;
}

/*
 * ext_goal_level:
 * The goal as the last corner: lowered onto @level when it lies more
 * than EXT_GOAL_CLIMB above it (another level, over the walker's head).
 */
static void
ext_goal_level(
	gfloat *goal,
	gfloat  level
){
	if (goal[1] > level + EXT_GOAL_CLIMB)
		goal[1] = level;
}

/* the edge between two probed cells: a small step and nothing in the way */
static gboolean
ext_edge_clear(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            a,
	gint32            b
){
	static const gfloat heights[] = { EXT_RAY_KNEE, EXT_RAY_CHEST };
	gfloat from[3];
	gfloat to[3];
	gfloat direction[3];
	gfloat length;
	guint i;

	if (fabsf(p->height[a] - p->height[b]) > EXT_MAX_STEP * (a % p->width != b % p->width && a / p->width != b / p->width ? 1.4142f : 1.0f))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		from[0] = p->x0 + (gfloat)(a % p->width) * EXT_CELL;
		from[1] = p->height[a] + heights[i];
		from[2] = p->z0 + (gfloat)(a / p->width) * EXT_CELL;
		to[0] = p->x0 + (gfloat)(b % p->width) * EXT_CELL;
		to[1] = p->height[b] + heights[i];
		to[2] = p->z0 + (gfloat)(b / p->width) * EXT_CELL;
		direction[0] = to[0] - from[0];
		direction[1] = to[1] - from[1];
		direction[2] = to[2] - from[2];
		length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
		if (length <= 0.0f)
			continue;
		direction[0] /= length;
		direction[1] /= length;
		direction[2] /= length;
		/* a little past the cell: the capsule's radius */
		p->stats.rays++;
		if (lf_collision_world_raycast(collision, from, direction, length + 0.3f, NULL))
			return FALSE;
		/* at the knee two more, a capsule's radius to each side: a slit
		 * between two walls is no way through for a body */
		if (i == 0) {
			gfloat side[3];
			gfloat flat;
			guint s;

			flat = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
			if (flat > 0.0f) {
				for (s = 0; s < 2; s++) {
					gfloat sign;

					sign = s == 0 ? EXT_BODY_RADIUS : -EXT_BODY_RADIUS;
					side[0] = from[0] - direction[2] / flat * sign;
					side[1] = from[1];
					side[2] = from[2] + direction[0] / flat * sign;
					p->stats.rays++;
					if (lf_collision_world_raycast(collision, side, direction, length + 0.3f, NULL))
						return FALSE;
				}
			}
		}
	}
	return TRUE;
}

/* the eight directions (dx/dz below) and their opposites */
static const gint ext_dx[] = { 1, -1, 0, 0, 1, 1, -1, -1 };
static const gint ext_dz[] = { 0, 0, 1, -1, 1, -1, 1, -1 };
static const gint ext_opposite[] = { 1, 0, 3, 2, 7, 6, 5, 4 };

/* ext_edge_clear() of @a towards direction @k (to @b), cached both ways */
static gboolean
ext_edge(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            a,
	gint32            b,
	gint              k
){
	gboolean ok;

	if ((p->edge_known[a] & (1u << k)) != 0)
		return (p->edge_ok[a] & (1u << k)) != 0;
	ok = ext_edge_clear(p, collision, a, b);
	p->edge_known[a] |= (guint8)(1u << k);
	p->edge_known[b] |= (guint8)(1u << ext_opposite[k]);
	if (ok) {
		p->edge_ok[a] |= (guint8)(1u << k);
		p->edge_ok[b] |= (guint8)(1u << ext_opposite[k]);
	}
	return ok;
}

/* a probed cell with a wall within EXT_CLEARANCE (four diagonal knee rays) */
static gboolean
ext_tight(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            cell
){
	static const gfloat dirs[4][2] = { { 0.7071f, 0.7071f }, { 0.7071f, -0.7071f },
	                                   { -0.7071f, 0.7071f }, { -0.7071f, -0.7071f } };
	gfloat origin[3];
	gfloat direction[3];
	guint i;

	if (p->tight[cell] != 0)
		return p->tight[cell] == 2;
	origin[0] = p->x0 + (gfloat)(cell % p->width) * EXT_CELL;
	origin[1] = p->height[cell] + EXT_RAY_KNEE;
	origin[2] = p->z0 + (gfloat)(cell / p->width) * EXT_CELL;
	p->tight[cell] = 1;
	for (i = 0; i < G_N_ELEMENTS(dirs); i++) {
		direction[0] = dirs[i][0];
		direction[1] = 0.0f;
		direction[2] = dirs[i][1];
		p->stats.rays++;
		if (lf_collision_world_raycast(collision, origin, direction, EXT_CLEARANCE, NULL)) {
			p->tight[cell] = 2;
			break;
		}
	}
	return p->tight[cell] == 2;
}

static void
ext_plan_free(ExtPlan *p)
{
	g_free(p->height);
	g_free(p->state);
	g_free(p->edge_known);
	g_free(p->edge_ok);
	g_free(p->tight);
	g_free(p->cost);
	g_free(p->parent);
	g_free(p->heap);
	g_free(p->f);
}

/*
 * ext_straight:
 * Walks the line from @feet to @target one cell at a time: the ground
 * under each sample (probed from the one before), a small height step,
 * two rays between samples and, at the knee, one a capsule's radius to
 * each side.  Returns how far along the line (metres) it
 * stayed clear; the whole length when the line is open.  @last_height
 * is the ground of the last clear sample (the level the line ends on).
 */
static gfloat
ext_straight(
	LfCollisionWorld    *collision,
	const gfloat        *feet,
	const gfloat        *target,
	LfExteriorPathStats *stats,
	gfloat              *last_height
){
	static const gfloat heights[] = { EXT_RAY_KNEE, EXT_RAY_CHEST };
	gfloat dx;
	gfloat dz;
	gfloat length;
	gfloat height;
	gfloat last[3];
	guint steps;
	guint i;

	*last_height = feet[1];
	dx = target[0] - feet[0];
	dz = target[2] - feet[2];
	length = hypotf(dx, dz);
	if (length <= 0.0f)
		return 0.0f;
	steps = (guint)ceilf(length / EXT_CELL);
	last[0] = feet[0];
	last[1] = feet[1];
	last[2] = feet[2];
	for (i = 1; i <= steps; i++) {
		gfloat t;
		gfloat probe[3];
		gfloat here[3];
		guint k;

		t = MIN(1.0f, (gfloat)i * EXT_CELL / length);
		probe[0] = feet[0] + dx * t;
		probe[1] = last[1] + EXT_PROBE_UP;
		probe[2] = feet[2] + dz * t;
		stats->probes++;
		if (!lf_collision_world_probe_ground(collision, probe, EXT_PROBE_UP + EXT_PROBE_DROP, &height) ||
		    fabsf(height - last[1]) > EXT_MAX_STEP)
			return (gfloat)(i - 1) * EXT_CELL;
		here[0] = probe[0];
		here[1] = height;
		here[2] = probe[2];
		for (k = 0; k < G_N_ELEMENTS(heights); k++) {
			gfloat from[3];
			gfloat direction[3];
			gfloat span;

			from[0] = last[0];
			from[1] = last[1] + heights[k];
			from[2] = last[2];
			direction[0] = here[0] - last[0];
			direction[1] = height + heights[k] - from[1];
			direction[2] = here[2] - last[2];
			span = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
			if (span <= 0.0f)
				continue;
			direction[0] /= span;
			direction[1] /= span;
			direction[2] /= span;
			stats->rays++;
			if (lf_collision_world_raycast(collision, from, direction, span + 0.3f, NULL))
				return (gfloat)(i - 1) * EXT_CELL;
			/* at the knee the capsule's two sides too, as ext_edge_clear(): a slit
			 * between two walls passes the centre ray but no body */
			if (k == 0) {
				gfloat flat;
				guint side;

				flat = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
				for (side = 0; flat > 0.0f && side < 2; side++) {
					gfloat sign;
					gfloat beside[3];

					sign = side == 0 ? EXT_BODY_RADIUS : -EXT_BODY_RADIUS;
					beside[0] = from[0] - direction[2] / flat * sign;
					beside[1] = from[1];
					beside[2] = from[2] + direction[0] / flat * sign;
					stats->rays++;
					if (lf_collision_world_raycast(collision, beside, direction, span + 0.3f, NULL))
						return (gfloat)(i - 1) * EXT_CELL;
				}
			}
		}
		memcpy(last, here, sizeof(last));
		*last_height = height;
	}
	return length;
}

/*
 * ext_simplify:
 * Drops the corners that lie in a straight run (the same flat heading on
 * both sides): a grid path has a corner per cell, a waypoint wants only
 * the turns.
 */
static void
ext_simplify(GArray *corners)
{
	gfloat *v;
	guint n;
	guint i;
	guint out;

	v = (gfloat *)(gpointer)corners->data;
	n = corners->len / 3;
	if (n < 3)
		return;
	out = 1;
	for (i = 1; i + 1 < n; i++) {
		gfloat ax = v[(out - 1) * 3] - v[i * 3];
		gfloat az = v[(out - 1) * 3 + 2] - v[i * 3 + 2];
		gfloat bx = v[(i + 1) * 3] - v[i * 3];
		gfloat bz = v[(i + 1) * 3 + 2] - v[i * 3 + 2];
		gfloat cross = ax * bz - az * bx;
		gfloat dot = ax * bx + az * bz;

		/* a straight run: the neighbours lie on opposite sides in a line */
		if (fabsf(cross) < 0.01f * sqrtf((ax * ax + az * az) * (bx * bx + bz * bz)) && dot < 0.0f)
			continue;
		memcpy(&v[out * 3], &v[i * 3], sizeof(gfloat) * 3);
		out++;
	}
	memcpy(&v[out * 3], &v[(n - 1) * 3], sizeof(gfloat) * 3);
	out++;
	g_array_set_size(corners, out * 3);
}

/* the planner with a rectangle @margin metres round the feet and the goal */
static gfloat *
plan_grid(
	LfCollisionWorld    *collision,
	const gfloat        *feet,
	const gfloat        *goal,
	guint               *n_floats,
	LfExteriorPathStats *out_stats,
	gfloat               margin
){
	ExtPlan p;
	LfExteriorPathStats none;
	gfloat reach;
	gfloat line_height;
	gfloat target[3];
	gfloat min_x;
	gfloat min_z;
	gfloat span;
	gint32 start;
	gint32 end;
	gint32 best;
	gfloat best_h;
	gint32 cell;
	gint n;
	gint expanded;
	GArray *corners;
	gint32 i;

	*n_floats = 0;
	if (out_stats == NULL)
		out_stats = &none;
	memset(out_stats, 0, sizeof(*out_stats));
	memcpy(target, goal, sizeof(target));

	/* --- the rectangle: feet and goal, the goal clamped into the cap --- */
	span = (gfloat)(EXT_MAX_CELLS - 1) * EXT_CELL - 2.0f * margin;
	if (fabsf(target[0] - feet[0]) > span || fabsf(target[2] - feet[2]) > span) {
		gfloat scale;

		scale = span / MAX(fabsf(target[0] - feet[0]), fabsf(target[2] - feet[2]));
		target[0] = feet[0] + (target[0] - feet[0]) * scale;
		target[2] = feet[2] + (target[2] - feet[2]) * scale;
	}

	/* --- the straight line first: open ground never starts a search --- */
	reach = ext_straight(collision, feet, target, out_stats, &line_height);
	if (reach >= hypotf(target[0] - feet[0], target[2] - feet[2]) - EXT_DOOR_SLACK &&
	    (reach > 0.0f || hypotf(target[0] - feet[0], target[2] - feet[2]) <= EXT_DOOR_SLACK)) {
		gfloat *line;

		line = g_new(gfloat, 6);
		memcpy(line, feet, sizeof(gfloat) * 3);
		/* the goal on the level the line ends on (a door on a landing over it) */
		ext_goal_level(target, line_height);
		memcpy(&line[3], target, sizeof(gfloat) * 3);
		out_stats->straight = TRUE;
		*n_floats = 6;
		return line;
	}

	min_x = MIN(feet[0], target[0]) - margin;
	min_z = MIN(feet[2], target[2]) - margin;
	/* M24: the grid aligned on the feet, so the start cell's centre is
	 * where the walker stands: a cell centre up to a metre off could lie
	 * in the wall beside the feet (a door's alcove in Daggerfall), every
	 * edge from it then hit that wall and the search ended at once */
	min_x = feet[0] - ceilf((feet[0] - min_x) / EXT_CELL) * EXT_CELL;
	min_z = feet[2] - ceilf((feet[2] - min_z) / EXT_CELL) * EXT_CELL;
	memset(&p, 0, sizeof(p));
	p.stats = *out_stats;
	p.width = (gint)ceilf((MAX(feet[0], target[0]) + margin - min_x) / EXT_CELL) + 1;
	p.depth = (gint)ceilf((MAX(feet[2], target[2]) + margin - min_z) / EXT_CELL) + 1;
	p.width = MIN(p.width, EXT_MAX_CELLS);
	p.depth = MIN(p.depth, EXT_MAX_CELLS);
	p.x0 = min_x;
	p.z0 = min_z;
	n = p.width * p.depth;
	p.height = g_new(gfloat, n);
	for (i = 0; i < n; i++)
		p.height[i] = NAN;
	p.state = g_new0(guint8, n);
	p.edge_known = g_new0(guint8, n);
	p.edge_ok = g_new0(guint8, n);
	p.tight = g_new0(guint8, n);
	p.cost = g_new0(gfloat, n);
	p.parent = g_new(gint32, n);
	p.heap = g_new(gint32, n);
	p.f = g_new0(gfloat, n);

	start = (gint32)lroundf((feet[2] - p.z0) / EXT_CELL) * p.width + (gint32)lroundf((feet[0] - p.x0) / EXT_CELL);
	end = (gint32)lroundf((target[2] - p.z0) / EXT_CELL) * p.width + (gint32)lroundf((target[0] - p.x0) / EXT_CELL);
	if (start < 0 || start >= n || end < 0 || end >= n || !ext_ground(&p, collision, start, feet[1])) {
		*out_stats = p.stats;
		ext_plan_free(&p);
		return NULL;
	}

	/* --- A*: octile distance, the reached cell nearest the goal kept --- */
	p.parent[start] = -1;
	p.cost[start] = 0.0f;
	p.f[start] = 0.0f;
	p.state[start] = 1;
	ext_heap_push(&p, start);
	best = start;
	best_h = G_MAXFLOAT;
	expanded = 0;
	while (p.heap_len > 0 && expanded < EXT_MAX_EXPAND) {
		gint cx;
		gint cz;
		gint k;
		gfloat h;

		cell = ext_heap_pop(&p);
		if (p.state[cell] == 2)
			continue;
		p.state[cell] = 2;
		expanded++;
		cx = cell % p.width;
		cz = cell / p.width;
		h = hypotf((gfloat)(cx - end % p.width), (gfloat)(cz - end / p.width));
		if (h < best_h) {
			best_h = h;
			best = cell;
		}
		if (cell == end)
			break;
		for (k = 0; k < 8; k++) {
			gint nx = cx + ext_dx[k];
			gint nz = cz + ext_dz[k];
			gint32 next;
			gfloat g;
			gfloat ex;
			gfloat ez;

			if (nx < 0 || nz < 0 || nx >= p.width || nz >= p.depth)
				continue;
			next = nz * p.width + nx;
			if (p.state[next] == 2 || p.state[next] == 3)
				continue;
			/* diagonals only past two free sides (no cutting corners) */
			if (k >= 4) {
				gint32 side_a = cz * p.width + nx;
				gint32 side_b = nz * p.width + cx;

				/* the orthogonal directions of dx and dz: 0/1 and 2/3 */
				if (!ext_ground(&p, collision, side_a, p.height[cell]) ||
				    !ext_ground(&p, collision, side_b, p.height[cell]) ||
				    !ext_edge(&p, collision, cell, side_a, ext_dx[k] > 0 ? 0 : 1) ||
				    !ext_edge(&p, collision, cell, side_b, ext_dz[k] > 0 ? 2 : 3))
					continue;
			}
			if (!ext_ground(&p, collision, next, p.height[cell]) || !ext_edge(&p, collision, cell, next, k))
				continue;
			g = p.cost[cell] + (k >= 4 ? 1.4142f : 1.0f) * EXT_CELL *
			    (ext_tight(&p, collision, next) ? EXT_TIGHT_COST : 1.0f);
			if (p.state[next] == 1 && g >= p.cost[next])
				continue;
			ex = (gfloat)abs(nx - end % p.width);
			ez = (gfloat)abs(nz - end / p.width);
			p.cost[next] = g;
			p.parent[next] = cell;
			p.f[next] = g + EXT_HEURISTIC * (MAX(ex, ez) + 0.4142f * MIN(ex, ez)) * EXT_CELL;
			p.state[next] = 1;
			ext_heap_push(&p, next);
		}
	}

	/* --- the corners back from the best cell, then the goal itself --- */
	corners = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (cell = best; cell >= 0; cell = p.parent[cell]) {
		gfloat point[3];

		point[0] = p.x0 + (gfloat)(cell % p.width) * EXT_CELL;
		point[1] = p.height[cell];
		point[2] = p.z0 + (gfloat)(cell / p.width) * EXT_CELL;
		g_array_prepend_vals(corners, point, 3);
		if (cell == start)
			break;
	}
	/* the goal on the best cell's level (a door on a landing over it) */
	ext_goal_level(target, p.height[best]);
	g_array_append_vals(corners, target, 3);
	ext_simplify(corners);
	p.stats.expanded = (guint)expanded;
	p.stats.short_by = best_h * EXT_CELL;
	*out_stats = p.stats;
	g_debug("exterior path: %dx%d cells, %d expanded, %u probes, %u rays, %u corners, %.1f m short of the goal",
	        p.width, p.depth, expanded, p.stats.probes, p.stats.rays, corners->len / 3, (gdouble)(best_h * EXT_CELL));
	ext_plan_free(&p);
	*n_floats = corners->len;
	return (gfloat *)(gpointer)g_array_free(corners, FALSE);
}

/* a wall longer than the narrow rectangle traps the search: it goes round once more in a wide one */
#define EXT_WIDE_MARGIN (64.0f)
#define EXT_SHORT_RETRY (6.0f)

gfloat *
lf_exterior_path_plan(
	LfCollisionWorld    *collision,
	const gfloat        *feet,
	const gfloat        *goal,
	guint               *n_floats,
	LfExteriorPathStats *out_stats
){
	LfExteriorPathStats stats;
	gfloat *path;

	path = plan_grid(collision, feet, goal, n_floats, &stats, EXT_MARGIN);
	if (path != NULL && !stats.straight && stats.short_by > EXT_SHORT_RETRY) {
		LfExteriorPathStats wide;
		gfloat *better;
		guint n_better;

		better = plan_grid(collision, feet, goal, &n_better, &wide, EXT_WIDE_MARGIN);
		wide.probes += stats.probes;
		wide.rays += stats.rays;
		wide.expanded += stats.expanded;
		if (better != NULL && wide.short_by < stats.short_by) {
			g_free(path);
			path = better;
			*n_floats = n_better;
			stats = wide;
		} else {
			g_free(better);
		}
	}
	if (out_stats != NULL)
		*out_stats = stats;
	return path;
}

/* the nearest corner from @reached on, then the first not within the radius */
guint
lf_exterior_path_next_corner(
	const gfloat *path,
	guint         n_floats,
	const gfloat *feet,
	gfloat        reached_radius,
	guint        *reached
){
	guint i;
	guint nearest;
	gfloat nearest_distance;

	g_return_val_if_fail(path != NULL, 0);
	g_return_val_if_fail(feet != NULL, 0);
	g_return_val_if_fail(reached != NULL, 0);
	g_return_val_if_fail(n_floats >= 3, 0);

	/* --- the corner nearest the walker --- */
	nearest = 0;
	nearest_distance = G_MAXFLOAT;
	for (i = 0; i + 2 < n_floats; i += 3) {
		gfloat d;

		d = hypotf(path[i] - feet[0], path[i + 2] - feet[2]);
		if (d < nearest_distance) {
			nearest_distance = d;
			nearest = i;
		}
	}

	/* --- a corner passed stays passed: never go back before @reached --- */
	nearest = MAX(nearest, MIN(*reached, n_floats - 3));
	for (i = nearest; i + 2 < n_floats; i += 3) {
		if (hypotf(path[i] - feet[0], path[i + 2] - feet[2]) > reached_radius ||
		    i + 3 >= n_floats) {
			*reached = i;
			return i;
		}
	}
	*reached = n_floats - 3;
	return n_floats - 3;
}
