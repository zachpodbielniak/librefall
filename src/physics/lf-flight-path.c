/*
 * lf-flight-path.c - routes through free space for a flying capsule
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A* over a cubic lattice anchored at the start, every step checked by
 * sweeping the flyer's capsule through the collision world; then a
 * greedy shortcut pass.  Points are packed into 64-bit keys (21 bits a
 * signed axis), so a search spans +-1 048 575 lattice steps per axis.
 * See docs/physics/flight-path.org.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* how close a sweep must end to its target to count as clear */
#define CLEAR_TOLERANCE (0.03f)
/* the goal is joined from a lattice point this many spacings away */
#define GOAL_REACH (2.0f)
/* the heuristic's weight: a little greedy, much faster, near optimal */
#define HEURISTIC_WEIGHT (1.2f)
/* the shortcut pass looks this many waypoints ahead at most */
#define SHORTCUT_LOOKAHEAD (64)
/* a lattice coordinate's range (21 signed bits) */
#define AXIS_LIMIT (1048575)

/* one lattice point reached by the search */
typedef struct {
	gint     x;
	gint     y;
	gint     z;
	gfloat   cost;    /* flown so far */
	gfloat   score;   /* cost plus the weighted heuristic */
	gint     parent;  /* index into the nodes array, -1 for the start */
	gboolean closed;
} Node;

/* the search's state */
typedef struct {
	LfCollisionWorld *collision;
	gfloat            origin[3];
	gfloat            goal[3];
	gfloat            spacing;
	gfloat            radius;
	gfloat            height;
	GArray           *nodes;   /* Node */
	GHashTable       *index;   /* packed key -> node index + 1 */
	GArray           *heap;    /* gint node indices, min-heap on score */
} Search;

static guint64
pack_key(
	gint x,
	gint y,
	gint z
){
	return ((guint64)((guint32)x & 0x1fffffu) << 42) |
	       ((guint64)((guint32)y & 0x1fffffu) << 21) |
	        (guint64)((guint32)z & 0x1fffffu);
}

static guint
key_hash(gconstpointer key)
{
	guint64 k;

	k = *(const guint64 *)key;
	return (guint)(k ^ (k >> 29) ^ (k >> 47));
}

static gboolean
key_equal(
	gconstpointer a,
	gconstpointer b
){
	return *(const guint64 *)a == *(const guint64 *)b;
}

/* a lattice point's feet position */
static void
point_of(
	const Search *search,
	gint          x,
	gint          y,
	gint          z,
	gfloat       *out
){
	out[0] = search->origin[0] + (gfloat)x * search->spacing;
	out[1] = search->origin[1] + (gfloat)y * search->spacing;
	out[2] = search->origin[2] + (gfloat)z * search->spacing;
}

static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/*
 * free_point:
 * @point lifted clear of whatever it touches: a feet position from the
 * walk grid may sit a few centimetres in its floor, and a capsule that
 * starts inside geometry sweeps nowhere.  FALSE when no lift up to
 * LIFT_MAX frees it.
 */
static gboolean
free_point(
	LfCollisionWorld *collision,
	const gfloat     *point,
	gfloat            radius,
	gfloat            height,
	gfloat           *out
){
	static const gfloat lifts[] = { 0.0f, 0.05f, 0.1f, 0.2f, 0.35f, 0.5f, 0.75f };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(lifts); i++) {
		out[0] = point[0];
		out[1] = point[1] + lifts[i];
		out[2] = point[2];
		if (lf_collision_world_can_stand(collision, out, radius, height))
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_flight_path_is_clear(
	LfCollisionWorld *collision,
	const gfloat     *from,
	const gfloat     *to,
	gfloat            radius,
	gfloat            height
){
	LfCollisionMove move;
	gfloat motion[3];
	guint k;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), FALSE);
	g_return_val_if_fail(from != NULL && to != NULL, FALSE);

	/* no step and no snap: the capsule flies exactly along the segment
	 * unless something deflects or stops it */
	for (k = 0; k < 3; k++)
		motion[k] = to[k] - from[k];
	if (!lf_collision_world_move_capsule_snap(collision, from, radius, height, motion, 0.0f, 90.0f,
	                                          FALSE, &move))
		return FALSE;
	return distance3(move.position, to) <= CLEAR_TOLERANCE;
}

/* --- the open list: a binary min-heap of node indices on score --- */

static gfloat
heap_score(
	const Search *search,
	guint         slot
){
	return g_array_index(search->nodes, Node, g_array_index(search->heap, gint, slot)).score;
}

static void
heap_swap(
	Search *search,
	guint   a,
	guint   b
){
	gint t;

	t = g_array_index(search->heap, gint, a);
	g_array_index(search->heap, gint, a) = g_array_index(search->heap, gint, b);
	g_array_index(search->heap, gint, b) = t;
}

static void
heap_push(
	Search *search,
	gint    node
){
	guint slot;

	g_array_append_val(search->heap, node);
	slot = search->heap->len - 1;
	while (slot > 0 && heap_score(search, (slot - 1) / 2) > heap_score(search, slot)) {
		heap_swap(search, slot, (slot - 1) / 2);
		slot = (slot - 1) / 2;
	}
}

static gint
heap_pop(Search *search)
{
	gint top;
	guint slot;

	top = g_array_index(search->heap, gint, 0);
	g_array_index(search->heap, gint, 0) =
		g_array_index(search->heap, gint, search->heap->len - 1);
	g_array_set_size(search->heap, search->heap->len - 1);
	slot = 0;
	for (;;) {
		guint left;
		guint right;
		guint best;

		left = slot * 2 + 1;
		right = left + 1;
		best = slot;
		if (left < search->heap->len && heap_score(search, left) < heap_score(search, best))
			best = left;
		if (right < search->heap->len && heap_score(search, right) < heap_score(search, best))
			best = right;
		if (best == slot)
			break;
		heap_swap(search, slot, best);
		slot = best;
	}
	return top;
}

/*
 * reach:
 * Records @to as reached from @from at @cost when that is cheaper than
 * before; stale heap entries are skipped when popped (closed nodes).
 */
static void
reach(
	Search *search,
	gint    from,
	gint    x,
	gint    y,
	gint    z,
	gfloat  cost
){
	guint64 key;
	gpointer found;
	gfloat at[3];
	Node node;
	gint index;

	key = pack_key(x, y, z);
	found = g_hash_table_lookup(search->index, &key);
	point_of(search, x, y, z, at);
	if (found != NULL) {
		Node *old;

		index = GPOINTER_TO_INT(found) - 1;
		old = &g_array_index(search->nodes, Node, index);
		if (old->closed || old->cost <= cost)
			return;
		old->cost = cost;
		old->score = cost + HEURISTIC_WEIGHT * distance3(at, search->goal);
		old->parent = from;
		heap_push(search, index);
		return;
	}
	node.x = x;
	node.y = y;
	node.z = z;
	node.cost = cost;
	node.score = cost + HEURISTIC_WEIGHT * distance3(at, search->goal);
	node.parent = from;
	node.closed = FALSE;
	g_array_append_val(search->nodes, node);
	index = (gint)search->nodes->len - 1;
	{
		guint64 *stored;

		stored = g_new(guint64, 1);
		*stored = key;
		g_hash_table_insert(search->index, stored, GINT_TO_POINTER(index + 1));
	}
	heap_push(search, index);
}

/*
 * shortcut:
 * Greedy string pulling: from each kept waypoint, the furthest of the
 * next SHORTCUT_LOOKAHEAD waypoints a straight clear sweep reaches.
 */
static GArray *
shortcut(
	const Search *search,
	GArray       *points
){
	GArray *kept;
	guint at;

	kept = g_array_new(FALSE, FALSE, sizeof(gfloat));
	at = 0;
	g_array_append_vals(kept, &g_array_index(points, gfloat, 0), 3);
	while (at + 1 < points->len / 3) {
		guint last;
		guint next;

		last = MIN(points->len / 3 - 1, at + SHORTCUT_LOOKAHEAD);
		next = at + 1;
		while (last > at + 1) {
			if (lf_flight_path_is_clear(search->collision, &g_array_index(points, gfloat, at * 3),
			                            &g_array_index(points, gfloat, last * 3), search->radius,
			                            search->height)) {
				next = last;
				break;
			}
			last--;
		}
		g_array_append_vals(kept, &g_array_index(points, gfloat, next * 3), 3);
		at = next;
	}
	return kept;
}

gfloat *
lf_flight_path_find(
	LfCollisionWorld  *collision,
	const gfloat      *start,
	const gfloat      *goal,
	gfloat             radius,
	gfloat             height,
	gfloat             spacing,
	guint              max_search,
	guint             *out_n_floats,
	GError           **error
){
	g_autoptr(GArray) route = NULL;
	g_autoptr(GArray) kept = NULL;
	Search search;
	gfloat from[3];
	gfloat to[3];
	gboolean start_free;
	Node first;
	guint expanded;
	gint found;
	gint reach_steps;
	guint k;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);
	g_return_val_if_fail(start != NULL && goal != NULL && out_n_floats != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	*out_n_floats = 0;
	if (spacing == 0.0f)
		spacing = LF_FLIGHT_PATH_DEFAULT_SPACING;
	if (max_search == 0)
		max_search = LF_FLIGHT_PATH_DEFAULT_SEARCH;
	if (!isfinite(radius) || !isfinite(height) || !isfinite(spacing) || radius <= 0.0f ||
	    height < 2.0f * radius || spacing < 0.1f) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "flight path: bad capsule (radius %g, height %g) or spacing %g",
		            (gdouble)radius, (gdouble)height, (gdouble)spacing);
		return NULL;
	}
	for (k = 0; k < 3; k++) {
		if (!isfinite(start[k]) || !isfinite(goal[k]) ||
		    fabsf(goal[k] - start[k]) / spacing >= (gfloat)AXIS_LIMIT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "flight path: the start and goal must be finite and within the lattice");
			return NULL;
		}
	}

	/* --- the flyer's free start and goal: lifted out of their floors --- */
	start_free = free_point(collision, start, radius, height, from);
	if (!start_free || !free_point(collision, goal, radius, height, to)) {
		const gfloat *stuck;

		stuck = start_free ? goal : start;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "flight path: no room for the flyer at the %s %.1f,%.1f,%.1f",
		            start_free ? "goal" : "start", (gdouble)stuck[0], (gdouble)stuck[1],
		            (gdouble)stuck[2]);
		return NULL;
	}

	/* --- straight there: no search --- */
	route = g_array_new(FALSE, FALSE, sizeof(gfloat));
	if (lf_flight_path_is_clear(collision, from, to, radius, height)) {
		g_array_append_vals(route, start, 3);
		if (from[1] != start[1])
			g_array_append_vals(route, from, 3);
		if (to[1] != goal[1])
			g_array_append_vals(route, to, 3);
		g_array_append_vals(route, goal, 3);
		*out_n_floats = route->len;
		return (gfloat *)g_array_free(g_steal_pointer(&route), FALSE);
	}

	/* --- A* over the lattice --- */
	memset(&search, 0, sizeof(search));
	search.collision = collision;
	memcpy(search.origin, from, sizeof(search.origin));
	memcpy(search.goal, to, sizeof(search.goal));
	search.spacing = spacing;
	search.radius = radius;
	search.height = height;
	search.nodes = g_array_new(FALSE, FALSE, sizeof(Node));
	search.index = g_hash_table_new_full(key_hash, key_equal, g_free, NULL);
	search.heap = g_array_new(FALSE, FALSE, sizeof(gint));
	memset(&first, 0, sizeof(first));
	first.score = distance3(from, to);
	first.parent = -1;
	g_array_append_val(search.nodes, first);
	{
		guint64 *stored;

		stored = g_new(guint64, 1);
		*stored = pack_key(0, 0, 0);
		g_hash_table_insert(search.index, stored, GINT_TO_POINTER(1));
	}
	k = 0;
	g_array_append_val(search.heap, k);

	reach_steps = (gint)ceilf(GOAL_REACH);
	found = -1;
	expanded = 0;
	while (search.heap->len > 0 && expanded < max_search) {
		Node current;
		gfloat here[3];
		gint index;
		gint dx;
		gint dy;
		gint dz;

		index = heap_pop(&search);
		current = g_array_index(search.nodes, Node, index);
		if (current.closed)
			continue;
		g_array_index(search.nodes, Node, index).closed = TRUE;
		expanded++;
		point_of(&search, current.x, current.y, current.z, here);

		/* the goal within reach of a clear sweep ends the search */
		if (distance3(here, to) <= (gfloat)reach_steps * spacing * 1.75f &&
		    lf_flight_path_is_clear(collision, here, to, radius, height)) {
			found = index;
			break;
		}

		/* the 26 neighbours, each a clear sweep away */
		for (dx = -1; dx <= 1; dx++) {
			for (dy = -1; dy <= 1; dy++) {
				for (dz = -1; dz <= 1; dz++) {
					guint64 key;
					gpointer known;
					gfloat there[3];
					gfloat step;

					if (dx == 0 && dy == 0 && dz == 0)
						continue;
					if (abs(current.x + dx) >= AXIS_LIMIT || abs(current.y + dy) >= AXIS_LIMIT ||
					    abs(current.z + dz) >= AXIS_LIMIT)
						continue;
					key = pack_key(current.x + dx, current.y + dy, current.z + dz);
					known = g_hash_table_lookup(search.index, &key);
					if (known != NULL &&
					    g_array_index(search.nodes, Node, GPOINTER_TO_INT(known) - 1).closed)
						continue;
					point_of(&search, current.x + dx, current.y + dy, current.z + dz, there);
					step = distance3(here, there);
					if (known != NULL &&
					    g_array_index(search.nodes, Node, GPOINTER_TO_INT(known) - 1).cost <=
					    current.cost + step)
						continue;
					if (!lf_flight_path_is_clear(collision, here, there, radius, height))
						continue;
					reach(&search, index, current.x + dx, current.y + dy, current.z + dz,
					      current.cost + step);
				}
			}
		}
	}

	if (found < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "flight path: no route from %.1f,%.1f,%.1f to %.1f,%.1f,%.1f (%s after %u points)",
		            (gdouble)start[0], (gdouble)start[1], (gdouble)start[2], (gdouble)goal[0],
		            (gdouble)goal[1], (gdouble)goal[2],
		            expanded >= max_search ? "search limit reached" : "the space is closed",
		            expanded);
		g_array_unref(search.nodes);
		g_hash_table_unref(search.index);
		g_array_unref(search.heap);
		return NULL;
	}

	/* --- walk the parents back, then shorten --- */
	{
		gint at;

		guint n;
		guint i;

		/* the free goal first, the free start last; then reversed
		 * point by point (the lattice's point 0 is the free start) */
		g_array_append_vals(route, to, 3);
		for (at = found; at >= 0; at = g_array_index(search.nodes, Node, at).parent) {
			const Node *node;
			gfloat point[3];

			node = &g_array_index(search.nodes, Node, at);
			point_of(&search, node->x, node->y, node->z, point);
			g_array_append_vals(route, point, 3);
		}
		n = route->len / 3;
		for (i = 0; i < n / 2; i++) {
			gfloat *a;
			gfloat *b;
			gfloat t[3];

			a = &g_array_index(route, gfloat, i * 3);
			b = &g_array_index(route, gfloat, (n - 1 - i) * 3);
			memcpy(t, a, sizeof(t));
			memcpy(a, b, sizeof(t));
			memcpy(b, t, sizeof(t));
		}
	}
	kept = shortcut(&search, route);
	/* the real start and goal around the free ones (the lifts) */
	if (from[1] != start[1])
		g_array_prepend_vals(kept, start, 3);
	else
		memcpy(&g_array_index(kept, gfloat, 0), start, 3 * sizeof(gfloat));
	if (to[1] != goal[1])
		g_array_append_vals(kept, goal, 3);
	else
		memcpy(&g_array_index(kept, gfloat, kept->len - 3), goal, 3 * sizeof(gfloat));
	g_array_unref(search.nodes);
	g_hash_table_unref(search.index);
	g_array_unref(search.heap);
	*out_n_floats = kept->len;
	return (gfloat *)g_array_free(g_steal_pointer(&kept), FALSE);
}

gint
lf_flight_path_reach(
	LfCollisionWorld  *collision,
	const gfloat      *start,
	const gfloat      *goals,
	guint              n_goals_floats,
	gfloat             radius,
	gfloat             height,
	gfloat             spacing,
	guint              max_search,
	gboolean          *out_reached,
	GError           **error
){
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GArray) queue = NULL;
	g_autofree gfloat *free_goals = NULL;
	gfloat from[3];
	guint n_goals;
	guint left;
	guint visited;
	guint head;
	guint i;
	gint reached;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), -1);
	g_return_val_if_fail(start != NULL && (goals != NULL || n_goals_floats == 0), -1);
	g_return_val_if_fail(out_reached != NULL || n_goals_floats == 0, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	if (spacing == 0.0f)
		spacing = LF_FLIGHT_PATH_DEFAULT_SPACING;
	if (max_search == 0)
		max_search = LF_FLIGHT_PATH_DEFAULT_SEARCH;
	if (n_goals_floats % 3 != 0 || !isfinite(radius) || !isfinite(height) || !isfinite(spacing) ||
	    radius <= 0.0f || height < 2.0f * radius || spacing < 0.1f || !isfinite(start[0]) ||
	    !isfinite(start[1]) || !isfinite(start[2])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "flight reach: bad goals (%u floats), capsule (radius %g, height %g) or spacing %g",
		            n_goals_floats, (gdouble)radius, (gdouble)height, (gdouble)spacing);
		return -1;
	}
	n_goals = n_goals_floats / 3;
	for (i = 0; i < n_goals; i++)
		out_reached[i] = FALSE;
	if (n_goals == 0 || !free_point(collision, start, radius, height, from))
		return 0;

	/* --- the goals the flyer can be at: lifted out of their floors; a
	 * goal with no room is never reached --- */
	free_goals = g_new0(gfloat, n_goals_floats);
	left = 0;
	for (i = 0; i < n_goals; i++) {
		if (!isfinite(goals[i * 3]) || !isfinite(goals[i * 3 + 1]) || !isfinite(goals[i * 3 + 2]) ||
		    !free_point(collision, goals + i * 3, radius, height, free_goals + i * 3)) {
			out_reached[i] = -1;
			continue;
		}
		left++;
	}

	/* --- breadth-first flood over the lattice anchored at the start;
	 * each visited point tries the goals still open within reach --- */
	seen = g_hash_table_new_full(key_hash, key_equal, g_free, NULL);
	queue = g_array_new(FALSE, FALSE, sizeof(gint));
	{
		guint64 *stored;
		gint zero[3] = { 0, 0, 0 };

		stored = g_new(guint64, 1);
		*stored = pack_key(0, 0, 0);
		g_hash_table_add(seen, stored);
		g_array_append_vals(queue, zero, 3);
	}
	reached = 0;
	visited = 0;
	head = 0;
	while (head < queue->len && left > 0 && visited < max_search) {
		gint p[3];
		gfloat here[3];
		gint dx;
		gint dy;
		gint dz;

		memcpy(p, &g_array_index(queue, gint, head), sizeof(p));
		head += 3;
		visited++;
		for (i = 0; i < 3; i++)
			here[i] = from[i] + (gfloat)p[i] * spacing;

		for (i = 0; i < n_goals; i++) {
			if (out_reached[i] != FALSE)
				continue;
			if (distance3(here, free_goals + i * 3) <= GOAL_REACH * spacing * 1.75f &&
			    lf_flight_path_is_clear(collision, here, free_goals + i * 3, radius, height)) {
				out_reached[i] = TRUE;
				reached++;
				left--;
			}
		}

		for (dx = -1; dx <= 1; dx++) {
			for (dy = -1; dy <= 1; dy++) {
				for (dz = -1; dz <= 1; dz++) {
					guint64 key;
					gfloat there[3];
					gint next[3];

					if (dx == 0 && dy == 0 && dz == 0)
						continue;
					next[0] = p[0] + dx;
					next[1] = p[1] + dy;
					next[2] = p[2] + dz;
					if (abs(next[0]) >= AXIS_LIMIT || abs(next[1]) >= AXIS_LIMIT ||
					    abs(next[2]) >= AXIS_LIMIT)
						continue;
					key = pack_key(next[0], next[1], next[2]);
					if (g_hash_table_contains(seen, &key))
						continue;
					for (i = 0; i < 3; i++)
						there[i] = from[i] + (gfloat)next[i] * spacing;
					if (!lf_flight_path_is_clear(collision, here, there, radius, height))
						continue;
					{
						guint64 *stored;

						stored = g_new(guint64, 1);
						*stored = key;
						g_hash_table_add(seen, stored);
					}
					g_array_append_vals(queue, next, 3);
				}
			}
		}
	}

	/* goals without room were marked -1 to skip them; report FALSE */
	for (i = 0; i < n_goals; i++)
		if (out_reached[i] != TRUE)
			out_reached[i] = FALSE;
	return reached;
}
