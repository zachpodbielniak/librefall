/*
 * lf-roads.c - the road and track network, generated from the map's own data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The generator is ported from Daggerfall Online's roadNetwork.js
 * (MIT License, Copyright (c) 2026 Lattymoy); the painter and the
 * smoother from Basic Roads' BasicRoadsTexturing.cs (MIT License,
 * Copyright (C) 2020 Hazelnut) by way of Daggerfall Online's
 * roadPainter.js.  No path data of Basic Roads is used: every byte of
 * the network is derived from MAPS.BSA and WOODS.WLD at run time.  See
 * docs/travel/roads.org and docs/licenses.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define W        (LF_MAP_PIXEL_WIDTH)
#define H        (LF_MAP_PIXEL_HEIGHT)
#define N_PIXELS (W * H)

#define TDIM     (128)
#define TD_DIM   (129)
#define MID_LO   (63)
#define MID_HI   (64)

#define CACHE_MAGIC "LFRD"
#define SQRT2 (1.41421356237309504880)

/* the compass, clockwise from north: bit and step (map Y runs south) */
static const struct {
	guint8 bit;
	gint   dx;
	gint   dy;
} DIRS[8] = {
	{ LF_ROAD_DIR_N,   0, -1 },
	{ LF_ROAD_DIR_NE,  1, -1 },
	{ LF_ROAD_DIR_E,   1,  0 },
	{ LF_ROAD_DIR_SE,  1,  1 },
	{ LF_ROAD_DIR_S,   0,  1 },
	{ LF_ROAD_DIR_SW, -1,  1 },
	{ LF_ROAD_DIR_W,  -1,  0 },
	{ LF_ROAD_DIR_NW, -1, -1 }
};

/*
 * The dials, all in one place (roadNetwork.js ROAD_DIALS, as Daggerfall
 * Online calibrated them against a hand-drawn network): how many
 * neighbours a town joins, how far roads and tracks reach, what climbing
 * and turning cost.
 */
#define D_NEIGHBOURS       (2)
#define D_ROAD_REACH       (70.0)
#define D_TRACK_LINK       (24.0)
#define D_TRACK_NEIGHBOURS (2)
#define D_TRACK_REACH      (20)
#define D_CLIMB_COST       (80.0)
#define D_DESCENT_COST     (10.0)
#define D_HIGH_COST        (0.08)
#define D_HIGH_ABOVE       (40)
#define D_ROAD_DISCOUNT    (0.5)
#define D_MERGE_NEAR       (3.0)
#define D_JOIN_ANGLE       (3)
#define D_TURN_COST        (0.4)

G_DEFINE_ENUM_TYPE(LfRoadKind, lf_road_kind,
	G_DEFINE_ENUM_VALUE(LF_ROAD_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ROAD_KIND_ROAD, "road"),
	G_DEFINE_ENUM_VALUE(LF_ROAD_KIND_TRACK, "track"))

/* =========================================================================
 * Routes
 * ========================================================================= */

struct _LfRoadRoute {
	gint        ref_count;
	guint       n;
	gint       *xs;
	gint       *ys;
	LfRoadKind *kinds;
	gdouble     cost;
};

G_DEFINE_BOXED_TYPE(LfRoadRoute, lf_road_route, lf_road_route_ref, lf_road_route_unref)

LfRoadRoute *
lf_road_route_ref(LfRoadRoute *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_road_route_unref(LfRoadRoute *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->xs);
	g_free(self->ys);
	g_free(self->kinds);
	g_free(self);
}

LfRoadRoute *
lf_road_route_new(
	const gint       *xs,
	const gint       *ys,
	const LfRoadKind *kinds,
	guint             n
){
	LfRoadRoute *self;
	guint i;

	g_return_val_if_fail(xs != NULL && ys != NULL, NULL);

	if (n == 0)
		return NULL;
	for (i = 1; i < n; i++) {
		if (ABS(xs[i] - xs[i - 1]) > 1 || ABS(ys[i] - ys[i - 1]) > 1)
			return NULL;
	}
	self = g_new0(LfRoadRoute, 1);
	self->ref_count = 1;
	self->n = n;
	self->xs = (gint *)g_memdup2(xs, sizeof(gint) * n);
	self->ys = (gint *)g_memdup2(ys, sizeof(gint) * n);
	self->kinds = g_new0(LfRoadKind, n);
	if (kinds != NULL)
		memcpy(self->kinds, kinds, sizeof(LfRoadKind) * n);
	return self;
}

guint
lf_road_route_get_length(LfRoadRoute *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->n;
}

LfRoadKind
lf_road_route_get_point(
	LfRoadRoute *self,
	guint        index,
	gint        *out_x,
	gint        *out_y
){
	g_return_val_if_fail(self != NULL, LF_ROAD_KIND_NONE);
	g_return_val_if_fail(index < self->n, LF_ROAD_KIND_NONE);

	if (out_x != NULL)
		*out_x = self->xs[index];
	if (out_y != NULL)
		*out_y = self->ys[index];
	return self->kinds[index];
}

gdouble
lf_road_route_get_distance(LfRoadRoute *self)
{
	gdouble total;
	guint i;

	g_return_val_if_fail(self != NULL, 0.0);

	total = 0.0;
	for (i = 1; i < self->n; i++)
		total += (self->xs[i] != self->xs[i - 1] && self->ys[i] != self->ys[i - 1]) ? SQRT2 : 1.0;
	return total;
}

gdouble
lf_road_route_get_cost(LfRoadRoute *self)
{
	g_return_val_if_fail(self != NULL, 0.0);
	return self->cost;
}

gdouble
lf_road_route_get_road_share(LfRoadRoute *self)
{
	gdouble total;
	gdouble on_road;
	guint i;

	g_return_val_if_fail(self != NULL, 0.0);

	total = 0.0;
	on_road = 0.0;
	for (i = 1; i < self->n; i++) {
		gdouble step;

		step = (self->xs[i] != self->xs[i - 1] && self->ys[i] != self->ys[i - 1]) ? SQRT2 : 1.0;
		total += step;
		if (self->kinds[i] != LF_ROAD_KIND_NONE)
			on_road += step;
	}
	return total > 0.0 ? on_road / total : 0.0;
}

/* =========================================================================
 * The network object
 * ========================================================================= */

struct _LfRoadNetwork {
	GObject      parent_instance;

	guint8      *roads;     /* N_PIXELS compass bytes */
	guint8      *tracks;
	guint8      *heights;   /* the small height map it was routed over */
	guint8      *water;     /* 1 where water */
	gchar       *key;
	gboolean     from_cache;
	LfRoadStats  stats;
};

G_DEFINE_FINAL_TYPE(LfRoadNetwork, lf_road_network, G_TYPE_OBJECT)

static void
lf_road_network_finalize(GObject *object)
{
	LfRoadNetwork *self;

	self = LF_ROAD_NETWORK(object);
	g_free(self->roads);
	g_free(self->tracks);
	g_free(self->heights);
	g_free(self->water);
	g_free(self->key);
	G_OBJECT_CLASS(lf_road_network_parent_class)->finalize(object);
}

static void
lf_road_network_class_init(LfRoadNetworkClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_road_network_finalize;
}

static void
lf_road_network_init(LfRoadNetwork *self)
{
	self->roads = g_new0(guint8, N_PIXELS);
	self->tracks = g_new0(guint8, N_PIXELS);
	self->heights = g_new0(guint8, N_PIXELS);
	self->water = g_new0(guint8, N_PIXELS);
}

/* =========================================================================
 * A binary min-heap of (key, value), for both searches
 * ========================================================================= */

typedef struct {
	gfloat key;
	gint32 value;
} HeapEntry;

typedef struct {
	GArray *a;   /* HeapEntry */
} Heap;

static void
heap_push(
	Heap   *heap,
	gfloat  key,
	gint32  value
){
	HeapEntry e;
	HeapEntry *d;
	guint i;

	e.key = key;
	e.value = value;
	g_array_append_val(heap->a, e);
	d = (HeapEntry *)heap->a->data;
	i = heap->a->len - 1;
	while (i > 0) {
		guint p;
		HeapEntry t;

		p = (i - 1) / 2;
		if (d[p].key <= d[i].key)
			break;
		t = d[p];
		d[p] = d[i];
		d[i] = t;
		i = p;
	}
}

static gint32
heap_pop(Heap *heap)
{
	HeapEntry *d;
	gint32 top;
	guint n;
	guint i;

	d = (HeapEntry *)heap->a->data;
	top = d[0].value;
	n = heap->a->len - 1;
	d[0] = d[n];
	g_array_set_size(heap->a, n);
	d = (HeapEntry *)heap->a->data;
	i = 0;
	for (;;) {
		guint l;
		guint r;
		guint m;
		HeapEntry t;

		l = 2 * i + 1;
		r = l + 1;
		m = i;
		if (l < n && d[l].key < d[m].key)
			m = l;
		if (r < n && d[r].key < d[m].key)
			m = r;
		if (m == i)
			break;
		t = d[m];
		d[m] = d[i];
		d[i] = t;
		i = m;
	}
	return top;
}

/* =========================================================================
 * The generator (roadNetwork.js)
 * ========================================================================= */

static gboolean
is_road_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET;
}

static gboolean
is_track_type(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
	case LF_LOCATION_TYPE_TAVERN:
	case LF_LOCATION_TYPE_RELIGION_TEMPLE:
	case LF_LOCATION_TYPE_HOME_WEALTHY:
	case LF_LOCATION_TYPE_RELIGION_CULT:
	case LF_LOCATION_TYPE_COVEN:
		return TRUE;
	default:
		return FALSE;
	}
}

static gboolean
in_map(
	gint x,
	gint y
){
	return x >= 0 && x < W && y >= 0 && y < H;
}

static gdouble
node_dist(
	const LfRoadNode *a,
	const LfRoadNode *b
){
	return hypot((gdouble)(a->x - b->x), (gdouble)(a->y - b->y));
}

/*
 * wide_enough:
 * ROADS 17/18: a new bit may join a mask without a hairpin or a right
 * angle - a bit already there is fine (riding the road); otherwise every
 * existing bit must sit @join_angle compass points away.
 */
static gboolean
wide_enough(
	guint8 have,
	gint   k,
	gint   join_angle
){
	gint j;

	if (have == 0 || (have & DIRS[k].bit) != 0)
		return TRUE;
	for (j = 0; j < 8; j++) {
		gint dd;

		if ((have & DIRS[j].bit) == 0)
			continue;
		dd = ABS(j - k);
		if (MIN(dd, 8 - dd) < join_angle)
			return FALSE;
	}
	return TRUE;
}

/* every land pixel's 4-connected component; water is 0 */
static gint32 *
land_components(const guint8 *water)
{
	gint32 *comp;
	gint32 *stack;
	gint32 next;
	gint start;

	comp = g_new0(gint32, N_PIXELS);
	stack = g_new(gint32, N_PIXELS);
	next = 0;
	for (start = 0; start < N_PIXELS; start++) {
		gint sp;

		if (comp[start] != 0 || water[start] != 0)
			continue;
		next++;
		sp = 0;
		stack[sp++] = start;
		comp[start] = next;
		while (sp > 0) {
			gint i;
			gint x;
			gint y;
			gint k;
			static const gint d4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

			i = stack[--sp];
			x = i % W;
			y = i / W;
			for (k = 0; k < 4; k++) {
				gint nx;
				gint ny;
				gint j;

				nx = x + d4[k][0];
				ny = y + d4[k][1];
				if (!in_map(nx, ny))
					continue;
				j = ny * W + nx;
				if (comp[j] != 0 || water[j] != 0)
					continue;
				comp[j] = next;
				stack[sp++] = j;
			}
		}
	}
	g_free(stack);
	return comp;
}

/* what one route search may and may not do */
typedef struct {
	const guint8 *heights;
	const guint8 *water;
	guint8       *existing;     /* the mask routes merge into */
	const guint8 *stop_on;      /* nullable: end on any set pixel */
	gboolean      stop_if_link; /* the track link's extra stop test */
	gint          link_ax;
	gint          link_ay;
	gint          link_bx;
	gint          link_by;
	const guint8 *blocked;      /* nullable: passable only as the goal */
	gdouble       merge_near;
	const guint8 *towns;        /* nullable: the join-angle rule's towns */
	gint          join_angle;
} RouteOpts;

/* the points of a path, x and y interleaved */
typedef GArray Path;

static gboolean
blocked_at(
	const RouteOpts *o,
	gint             x,
	gint             y
){
	gint i;

	i = y * W + x;
	return (o->blocked != NULL && o->blocked[i] != 0) || o->water[i] != 0;
}

/*
 * route_in_box:
 * roadNetwork.js routeInBox: A* where the state is the cell and the
 * heading, so every turn pays D_TURN_COST squared per 45 degrees and
 * routes lay straight stretches; climb and height cost, water refused,
 * existing paths at a discount so routes converge.
 */
static Path *
route_in_box(
	gint             fx,
	gint             fy,
	gint             tx,
	gint             ty,
	const RouteOpts *o,
	gint             margin
){
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint bw;
	gint bh;
	gint cells;
	gfloat *g;
	gint32 *came;
	guint8 *closed;
	Heap open;
	gint sc;
	gint goal;
	gint end;
	gint k;
	Path *path;

	x0 = MAX(0, MIN(fx, tx) - margin);
	x1 = MIN(W - 1, MAX(fx, tx) + margin);
	y0 = MAX(0, MIN(fy, ty) - margin);
	y1 = MIN(H - 1, MAX(fy, ty) + margin);
	bw = x1 - x0 + 1;
	bh = y1 - y0 + 1;
	cells = bw * bh;

	g = g_new(gfloat, (gsize)cells * 8);
	came = g_new(gint32, (gsize)cells * 8);
	closed = g_new0(guint8, (gsize)cells * 8);
	for (k = 0; k < cells * 8; k++) {
		g[k] = G_MAXFLOAT;
		came[k] = -1;
	}
	open.a = g_array_new(FALSE, FALSE, sizeof(HeapEntry));

#define IDX(x, y) (((y) - y0) * bw + ((x) - x0))
	/* AUDIT ROADS F3: the heuristic is scaled by the discount to stay
	 * admissible, or A* skips the merges it exists to find */
#define HEUR(x, y) ((gfloat)(hypot((gdouble)((x) - tx), (gdouble)((y) - ty)) * D_ROAD_DISCOUNT))
	sc = IDX(fx, fy);
	for (k = 0; k < 8; k++) {
		g[sc * 8 + k] = 0.0f;
		heap_push(&open, HEUR(fx, fy), sc * 8 + k);
	}
	goal = IDX(tx, ty);
	end = -1;
	while (open.a->len > 0) {
		gint cur;
		gint cell;
		gint heading;
		gint cx;
		gint cy;
		gint hc;
		gboolean at_start;

		cur = heap_pop(&open);
		if (closed[cur])
			continue;
		closed[cur] = 1;
		cell = cur / 8;
		heading = cur % 8;
		cx = x0 + cell % bw;
		cy = y0 + cell / bw;
		if (cell == goal) {
			end = cur;
			break;
		}
		if (o->stop_on != NULL && cell != sc && o->stop_on[cy * W + cx] != 0) {
			gboolean stop;

			stop = TRUE;
			if (o->stop_if_link) {
				/* a link commits to B's side, and joins only where wide */
				stop = hypot((gdouble)(cx - o->link_bx), (gdouble)(cy - o->link_by)) <
				       hypot((gdouble)(cx - o->link_ax), (gdouble)(cy - o->link_ay)) &&
				       wide_enough(o->existing[cy * W + cx], (heading + 4) % 8, D_JOIN_ANGLE);
			}
			if (stop) {
				end = cur;
				break;
			}
		}
		/* ROADS 17: a town is entered once - an existing road this
		 * close to the destination is shared instead of doubled */
		if (o->merge_near > 0.0 && cell != sc && o->existing[cy * W + cx] != 0 &&
		    hypot((gdouble)(cx - tx), (gdouble)(cy - ty)) <= o->merge_near) {
			end = cur;
			break;
		}
		hc = o->heights[cy * W + cx];
		at_start = cell == sc;
		for (k = 0; k < 8; k++) {
			gint nx;
			gint ny;
			gint ni;
			gint hn;
			gint rise;
			gdouble cost;
			gfloat ng;

			nx = cx + DIRS[k].dx;
			ny = cy + DIRS[k].dy;
			if (nx < x0 || nx > x1 || ny < y0 || ny > y1)
				continue;
			ni = IDX(nx, ny) * 8 + k;
			if (closed[ni] || o->water[ny * W + nx] != 0)
				continue;
			/* ROADS 17/18: the through-road rule at every town touched */
			if (o->join_angle > 0 && o->towns != NULL) {
				if (o->towns[ny * W + nx] &&
				    !wide_enough(o->existing[ny * W + nx], (k + 4) % 8, o->join_angle))
					continue;
				if (o->towns[cy * W + cx] &&
				    !wide_enough(o->existing[cy * W + cx], k, o->join_angle))
					continue;
			}
			/* ROADS 6: an occupied pixel is passable only as the goal */
			if (o->blocked != NULL && o->blocked[ny * W + nx] != 0 && IDX(nx, ny) != goal)
				continue;
			/* ROADS 6: no corner cutting between towns or water */
			if (DIRS[k].dx != 0 && DIRS[k].dy != 0 &&
			    (blocked_at(o, cx + DIRS[k].dx, cy) || blocked_at(o, cx, cy + DIRS[k].dy)))
				continue;
			hn = o->heights[ny * W + nx];
			rise = hn - hc;
			cost = (DIRS[k].dx != 0 && DIRS[k].dy != 0) ? SQRT2 : 1.0;
			cost *= 1.0 + (rise > 0 ? (gdouble)rise * D_CLIMB_COST : (gdouble)(-rise) * D_DESCENT_COST) * 0.01;
			if (hn > D_HIGH_ABOVE)
				cost *= 1.0 + (gdouble)(hn - D_HIGH_ABOVE) * D_HIGH_COST;
			if (o->existing[ny * W + nx] != 0)
				cost *= D_ROAD_DISCOUNT;
			/* ROADS 14: a road turns one compass point at a time */
			if (!at_start) {
				gint t;

				t = MIN((heading - k + 8) % 8, (k - heading + 8) % 8);
				cost += (gdouble)(t * t) * D_TURN_COST;
			}
			ng = g[cur] + (gfloat)cost;
			if (ng < g[ni]) {
				g[ni] = ng;
				came[ni] = cur;
				heap_push(&open, ng + HEUR(nx, ny), ni);
			}
		}
	}
#undef HEUR

	path = NULL;
	if (end >= 0) {
		GArray *rev;
		gint c;
		gint i;

		rev = g_array_new(FALSE, FALSE, sizeof(gint));
		for (c = end; c >= 0; c = came[c]) {
			gint cell;
			gint px;
			gint py;

			cell = c / 8;
			px = x0 + cell % bw;
			py = y0 + cell / bw;
			if (rev->len >= 2 && g_array_index(rev, gint, rev->len - 2) == px &&
			    g_array_index(rev, gint, rev->len - 1) == py)
				continue;
			g_array_append_val(rev, px);
			g_array_append_val(rev, py);
		}
		path = g_array_sized_new(FALSE, FALSE, sizeof(gint), rev->len);
		for (i = (gint)rev->len - 2; i >= 0; i -= 2) {
			g_array_append_val(path, g_array_index(rev, gint, i));
			g_array_append_val(path, g_array_index(rev, gint, i + 1));
		}
		g_array_unref(rev);
	}
#undef IDX
	g_array_unref(open.a);
	g_free(g);
	g_free(came);
	g_free(closed);
	return path;
}

/* roadNetwork.js route: the box grows on failure, then the rules relax */
static Path *
route(
	gint             fx,
	gint             fy,
	gint             tx,
	gint             ty,
	const RouteOpts *o
){
	static const gint margins[3] = { 12, 40, 120 };
	RouteOpts relaxed;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(margins); i++) {
		Path *p;

		p = route_in_box(fx, fy, tx, ty, o, margins[i]);
		if (p != NULL)
			return p;
	}
	/* ROADS 17: a town that can be neither entered nor joined still
	 * needs its road - the through rule gives way */
	if (o->merge_near > 0.0 || o->join_angle > 0) {
		relaxed = *o;
		relaxed.merge_near = 0.0;
		relaxed.join_angle = 0;
		return route(fx, fy, tx, ty, &relaxed);
	}
	return NULL;
}

/* each end of a step gets the bit towards the other */
static void
stamp(
	guint8 *mask,
	Path   *path
){
	guint i;

	for (i = 0; i + 3 < path->len; i += 2) {
		gint ax;
		gint ay;
		gint bx;
		gint by;
		gint k;

		ax = g_array_index(path, gint, i);
		ay = g_array_index(path, gint, i + 1);
		bx = g_array_index(path, gint, i + 2);
		by = g_array_index(path, gint, i + 3);
		for (k = 0; k < 8; k++) {
			if (DIRS[k].dx == bx - ax && DIRS[k].dy == by - ay)
				break;
		}
		g_assert(k < 8);
		mask[ay * W + ax] |= DIRS[k].bit;
		mask[by * W + bx] |= DIRS[(k + 4) % 8].bit;
	}
}

/* the nearest set pixel of @mask within @reach of (x, y) */
static gboolean
nearest_set(
	const guint8 *mask,
	gint          x,
	gint          y,
	gint          reach,
	gint         *out_x,
	gint         *out_y
){
	gdouble best;
	gboolean found;
	gint yy;

	best = G_MAXDOUBLE;
	found = FALSE;
	for (yy = MAX(0, y - reach); yy <= MIN(H - 1, y + reach); yy++) {
		gint xx;

		for (xx = MAX(0, x - reach); xx <= MIN(W - 1, x + reach); xx++) {
			gdouble dd;

			if (mask[yy * W + xx] == 0)
				continue;
			dd = hypot((gdouble)(xx - x), (gdouble)(yy - y));
			if (dd <= (gdouble)reach && dd < best) {
				best = dd;
				*out_x = xx;
				*out_y = yy;
				found = TRUE;
			}
		}
	}
	return found;
}

/* a candidate edge: distance, then the two node indices (ties by index) */
typedef struct {
	gdouble d;
	guint   i;
	guint   j;
} Edge;

static gint
edge_compare(
	gconstpointer a,
	gconstpointer b
){
	const Edge *ea;
	const Edge *eb;

	ea = (const Edge *)a;
	eb = (const Edge *)b;
	if (ea->d != eb->d)
		return ea->d < eb->d ? -1 : 1;
	if (ea->i != eb->i)
		return ea->i < eb->i ? -1 : 1;
	if (ea->j != eb->j)
		return ea->j < eb->j ? -1 : 1;
	return 0;
}

static guint
uf_find(
	guint *parent,
	guint  x
){
	while (parent[x] != x) {
		parent[x] = parent[parent[x]];
		x = parent[x];
	}
	return x;
}

/* the k nearest of @nodes to node @i within @reach, appended as edges */
static void
nearest_edges(
	const LfRoadNode *nodes,
	guint             n,
	guint             i,
	gdouble           reach,
	guint             count,
	GArray           *out
){
	g_autoptr(GArray) near = NULL;
	guint j;

	near = g_array_new(FALSE, FALSE, sizeof(Edge));
	for (j = 0; j < n; j++) {
		Edge e;

		if (j == i)
			continue;
		e.d = node_dist(&nodes[i], &nodes[j]);
		if (e.d > reach)
			continue;
		/* ties go to the lower index, as a stable sort keeps them */
		e.i = j;
		e.j = j;
		g_array_append_val(near, e);
	}
	g_array_sort(near, edge_compare);
	for (j = 0; j < MIN(count, near->len); j++) {
		Edge e;
		guint other;

		other = g_array_index(near, Edge, j).i;
		e.d = g_array_index(near, Edge, j).d;
		e.i = MIN(i, other);
		e.j = MAX(i, other);
		g_array_append_val(out, e);
	}
}

static void
miss(LfRoadStats *stats)
{
	stats->unrouted++;
}

/*
 * generate:
 * roadNetwork.js buildRoadNetwork over @self's heights and water: the
 * road graph, the routes shortest first, the track web, the spurs.
 */
static void
generate(
	LfRoadNetwork    *self,
	const LfRoadNode *all,
	guint             n_all
){
	g_autoptr(GArray) road_nodes = NULL;
	g_autoptr(GArray) track_nodes = NULL;
	g_autoptr(GArray) edges = NULL;
	g_autoptr(GArray) links = NULL;
	g_autoptr(GHashTable) seen = NULL;
	g_autofree guint8 *occupied = NULL;
	g_autofree guint8 *towns = NULL;
	g_autofree guint8 *paths = NULL;
	g_autofree guint8 *track_blocked = NULL;
	g_autofree guint8 *track_towns = NULL;
	g_autofree gint32 *component = NULL;
	g_autofree guint *parent = NULL;
	const LfRoadNode *rn;
	const LfRoadNode *tn;
	RouteOpts o;
	guint nr;
	guint nt;
	guint i;
	guint j;

	road_nodes = g_array_new(FALSE, FALSE, sizeof(LfRoadNode));
	track_nodes = g_array_new(FALSE, FALSE, sizeof(LfRoadNode));
	occupied = g_new0(guint8, N_PIXELS);
	towns = g_new0(guint8, N_PIXELS);
	for (i = 0; i < n_all; i++) {
		if (!in_map(all[i].x, all[i].y))
			continue;
		if (is_road_type(all[i].type))
			g_array_append_val(road_nodes, all[i]);
		else
			occupied[all[i].y * W + all[i].x] = 1;   /* ROADS 6/18: only towns are waypoints */
		if (is_track_type(all[i].type))
			g_array_append_val(track_nodes, all[i]);
	}
	rn = (const LfRoadNode *)road_nodes->data;
	tn = (const LfRoadNode *)track_nodes->data;
	nr = road_nodes->len;
	nt = track_nodes->len;
	for (i = 0; i < nr; i++)
		towns[rn[i].y * W + rn[i].x] = 1;
	component = land_components(self->water);
	self->stats.road_nodes = nr;
	self->stats.track_nodes = nt;

	/* --- the road graph: k nearest within reach, then a spanning tree --- */
	edges = g_array_new(FALSE, FALSE, sizeof(Edge));
	for (i = 0; i < nr; i++)
		nearest_edges(rn, nr, i, D_ROAD_REACH, D_NEIGHBOURS, edges);
	{
		g_autoptr(GArray) all_pairs = NULL;

		all_pairs = g_array_new(FALSE, FALSE, sizeof(Edge));
		for (i = 0; i < nr; i++) {
			for (j = i + 1; j < nr; j++) {
				Edge e;

				e.d = node_dist(&rn[i], &rn[j]);
				e.i = i;
				e.j = j;
				g_array_append_val(all_pairs, e);
			}
		}
		g_array_sort(all_pairs, edge_compare);
		parent = g_new(guint, MAX(nr, 1));
		for (i = 0; i < nr; i++)
			parent[i] = i;
		for (i = 0; i < all_pairs->len; i++) {
			const Edge *e;
			guint a;
			guint b;

			e = &g_array_index(all_pairs, Edge, i);
			a = uf_find(parent, e->i);
			b = uf_find(parent, e->j);
			if (a != b) {
				parent[a] = b;
				g_array_append_val(edges, *e);
			}
		}
	}
	/* deduplicate, then route shortest first so later routes merge */
	g_array_sort(edges, edge_compare);
	memset(&o, 0, sizeof(o));
	o.heights = self->heights;
	o.water = self->water;
	o.existing = self->roads;
	o.blocked = occupied;
	o.merge_near = D_MERGE_NEAR;
	o.towns = towns;
	o.join_angle = D_JOIN_ANGLE;
	for (i = 0; i < edges->len; i++) {
		const Edge *e;
		Path *p;

		e = &g_array_index(edges, Edge, i);
		if (i > 0 && g_array_index(edges, Edge, i - 1).i == e->i &&
		    g_array_index(edges, Edge, i - 1).j == e->j)
			continue;
		self->stats.road_edges++;
		if (component[rn[e->i].y * W + rn[e->i].x] != component[rn[e->j].y * W + rn[e->j].x] ||
		    component[rn[e->i].y * W + rn[e->i].x] == 0) {
			miss(&self->stats);
			continue;
		}
		p = route(rn[e->i].x, rn[e->i].y, rn[e->j].x, rn[e->j].y, &o);
		if (p == NULL) {
			miss(&self->stats);
			continue;
		}
		stamp(self->roads, p);
		g_array_unref(p);
	}

	/* --- tracks: a web between track settlements, then spurs --- */
	paths = (guint8 *)g_memdup2(self->roads, N_PIXELS);
	track_blocked = (guint8 *)g_memdup2(occupied, N_PIXELS);
	track_towns = g_new0(guint8, N_PIXELS);
	for (i = 0; i < nt; i++) {
		track_blocked[tn[i].y * W + tn[i].x] = 0;
		track_towns[tn[i].y * W + tn[i].x] = 1;
	}
	links = g_array_new(FALSE, FALSE, sizeof(Edge));
	for (i = 0; i < nt; i++)
		nearest_edges(tn, nt, i, D_TRACK_LINK, D_TRACK_NEIGHBOURS, links);
	g_array_sort(links, edge_compare);
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	{
		g_autoptr(GArray) keys = NULL;

		keys = g_array_sized_new(FALSE, FALSE, sizeof(gint64), links->len);
		g_array_set_size(keys, links->len);
		for (i = 0; i < links->len; i++) {
			const Edge *e;
			gint64 *key;
			Path *p;

			e = &g_array_index(links, Edge, i);
			key = &g_array_index(keys, gint64, i);
			*key = (gint64)e->i * (gint64)nt + (gint64)e->j;
			if (g_hash_table_contains(seen, key))
				continue;
			g_hash_table_add(seen, key);
			memset(&o, 0, sizeof(o));
			o.heights = self->heights;
			o.water = self->water;
			o.existing = paths;
			o.stop_on = paths;
			o.stop_if_link = TRUE;
			o.link_ax = tn[e->i].x;
			o.link_ay = tn[e->i].y;
			o.link_bx = tn[e->j].x;
			o.link_by = tn[e->j].y;
			o.blocked = track_blocked;
			o.towns = track_towns;
			o.join_angle = D_JOIN_ANGLE;
			p = route(tn[e->i].x, tn[e->i].y, tn[e->j].x, tn[e->j].y, &o);
			if (p != NULL) {
				stamp(self->tracks, p);
				stamp(paths, p);
				self->stats.track_links++;
				g_array_unref(p);
			}
		}
	}
	for (i = 0; i < nt; i++) {
		gint bx;
		gint by;
		Path *p;

		if (!nearest_set(paths, tn[i].x, tn[i].y, D_TRACK_REACH, &bx, &by))
			continue;
		if (paths[tn[i].y * W + tn[i].x] != 0)
			continue;   /* ROADS 21: already on the web */
		memset(&o, 0, sizeof(o));
		o.heights = self->heights;
		o.water = self->water;
		o.existing = paths;
		o.stop_on = paths;
		o.blocked = track_blocked;
		o.towns = track_towns;
		o.join_angle = D_JOIN_ANGLE;
		p = route(tn[i].x, tn[i].y, bx, by, &o);
		if (p == NULL) {
			miss(&self->stats);
			continue;
		}
		stamp(self->tracks, p);
		stamp(paths, p);
		self->stats.track_spurs++;
		g_array_unref(p);
	}
}

static void
count_pixels(LfRoadNetwork *self)
{
	gint i;

	self->stats.road_pixels = 0;
	self->stats.track_pixels = 0;
	for (i = 0; i < N_PIXELS; i++) {
		if (self->roads[i] != 0)
			self->stats.road_pixels++;
		else if (self->tracks[i] != 0)
			self->stats.track_pixels++;
	}
}

/* the cache key: a SHA-256 of the version, the settlements and the map */
static gchar *
input_key(
	const LfRoadNode *nodes,
	guint             n_nodes,
	const guint8     *heights,
	const guint8     *water
){
	g_autoptr(GChecksum) sum = NULL;
	guint32 v;
	guint i;

	sum = g_checksum_new(G_CHECKSUM_SHA256);
	v = GUINT32_TO_LE((guint32)LF_ROADS_CACHE_VERSION);
	g_checksum_update(sum, (const guchar *)&v, sizeof(v));
	v = GUINT32_TO_LE((guint32)n_nodes);
	g_checksum_update(sum, (const guchar *)&v, sizeof(v));
	for (i = 0; i < n_nodes; i++) {
		gint32 rec[3];

		rec[0] = (gint32)GINT32_TO_LE(nodes[i].x);
		rec[1] = (gint32)GINT32_TO_LE(nodes[i].y);
		rec[2] = (gint32)GINT32_TO_LE((gint32)nodes[i].type);
		g_checksum_update(sum, (const guchar *)rec, sizeof(rec));
	}
	g_checksum_update(sum, heights, N_PIXELS);
	g_checksum_update(sum, water, N_PIXELS);
	return g_strdup(g_checksum_get_string(sum));
}

/* a network over these inputs with nothing generated yet */
static LfRoadNetwork *
network_new(
	const LfRoadNode *nodes,
	guint             n_nodes,
	const guint8     *heights,
	const guint8     *water
){
	LfRoadNetwork *self;
	gint i;

	self = (LfRoadNetwork *)g_object_new(LF_TYPE_ROAD_NETWORK, NULL);
	memcpy(self->heights, heights, N_PIXELS);
	for (i = 0; i < N_PIXELS; i++)
		self->water[i] = water != NULL ? (water[i] != 0) : (heights[i] <= LF_ROADS_WATER_HEIGHT);
	self->key = input_key(nodes, n_nodes, self->heights, self->water);
	return self;
}

LfRoadNetwork *
lf_road_network_build(
	const LfRoadNode  *nodes,
	guint              n_nodes,
	const guint8      *heights,
	const guint8      *water,
	GError           **error
){
	LfRoadNetwork *self;

	g_return_val_if_fail(nodes != NULL || n_nodes == 0, NULL);

	if (heights == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "roads: no height map");
		return NULL;
	}
	self = network_new(nodes, n_nodes, heights, water);
	generate(self, nodes, n_nodes);
	count_pixels(self);
	return self;
}

/* every location of every region as a node, and the small height map */
static gboolean
collect_inputs(
	LfMapsFile   *maps,
	LfWoodsFile  *woods,
	GArray      **out_nodes,
	guint8      **out_heights,
	GError      **error
){
	g_autoptr(GArray) nodes = NULL;
	g_autofree guint8 *heights = NULL;
	guint r;
	gint x;
	gint y;

	nodes = g_array_new(FALSE, FALSE, sizeof(LfRoadNode));
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, error);
		if (region == NULL)
			return FALSE;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			LfRoadNode node;

			node.x = list[i].map_pixel_x;
			node.y = list[i].map_pixel_y;
			node.type = list[i].location_type;
			g_array_append_val(nodes, node);
		}
	}
	heights = g_new(guint8, N_PIXELS);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++)
			heights[y * W + x] = lf_woods_file_get_height_value(woods, x, y);
	}
	*out_nodes = (GArray *)g_steal_pointer(&nodes);
	*out_heights = (guint8 *)g_steal_pointer(&heights);
	return TRUE;
}

LfRoadNetwork *
lf_road_network_new_from_data(
	LfMapsFile   *maps,
	LfWoodsFile  *woods,
	GError      **error
){
	g_autoptr(GArray) nodes = NULL;
	g_autofree guint8 *heights = NULL;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);

	if (!collect_inputs(maps, woods, &nodes, &heights, error))
		return NULL;
	return lf_road_network_build((const LfRoadNode *)nodes->data, nodes->len, heights, NULL, error);
}

/* the cache file: magic, version, key, stats, roads, tracks */
#define CACHE_HEADER (4 + 4 + 64 + 8 * 4)

static gboolean
read_cache(
	LfRoadNetwork *self,
	const gchar   *path
){
	g_autofree gchar *data = NULL;
	gsize len;
	guint32 version;
	guint32 stats[8];
	guint i;

	if (!g_file_get_contents(path, &data, &len, NULL))
		return FALSE;
	if (len != CACHE_HEADER + 2 * (gsize)N_PIXELS || memcmp(data, CACHE_MAGIC, 4) != 0)
		return FALSE;
	memcpy(&version, data + 4, 4);
	if (GUINT32_FROM_LE(version) != LF_ROADS_CACHE_VERSION ||
	    memcmp(data + 8, self->key, 64) != 0)
		return FALSE;
	memcpy(stats, data + 72, sizeof(stats));
	for (i = 0; i < 8; i++)
		stats[i] = GUINT32_FROM_LE(stats[i]);
	self->stats.road_nodes = stats[0];
	self->stats.track_nodes = stats[1];
	self->stats.road_edges = stats[2];
	self->stats.track_links = stats[3];
	self->stats.track_spurs = stats[4];
	self->stats.unrouted = stats[5];
	memcpy(self->roads, data + CACHE_HEADER, N_PIXELS);
	memcpy(self->tracks, data + CACHE_HEADER + N_PIXELS, N_PIXELS);
	count_pixels(self);
	return TRUE;
}

static void
write_cache(
	LfRoadNetwork *self,
	const gchar   *dir,
	const gchar   *path
){
	g_autofree gchar *data = NULL;
	g_autoptr(GError) error = NULL;
	guint32 version;
	guint32 stats[8];
	guint i;

	data = g_malloc0(CACHE_HEADER + 2 * (gsize)N_PIXELS);
	memcpy(data, CACHE_MAGIC, 4);
	version = GUINT32_TO_LE((guint32)LF_ROADS_CACHE_VERSION);
	memcpy(data + 4, &version, 4);
	memcpy(data + 8, self->key, 64);
	stats[0] = self->stats.road_nodes;
	stats[1] = self->stats.track_nodes;
	stats[2] = self->stats.road_edges;
	stats[3] = self->stats.track_links;
	stats[4] = self->stats.track_spurs;
	stats[5] = self->stats.unrouted;
	stats[6] = self->stats.road_pixels;
	stats[7] = self->stats.track_pixels;
	for (i = 0; i < 8; i++)
		stats[i] = GUINT32_TO_LE(stats[i]);
	memcpy(data + 72, stats, sizeof(stats));
	memcpy(data + CACHE_HEADER, self->roads, N_PIXELS);
	memcpy(data + CACHE_HEADER + N_PIXELS, self->tracks, N_PIXELS);
	if (g_mkdir_with_parents(dir, 0755) != 0 ||
	    !g_file_set_contents(path, data, CACHE_HEADER + 2 * (gssize)N_PIXELS, &error))
		g_message("roads: cannot write the cache %s: %s", path,
		          error != NULL ? error->message : g_strerror(errno));
}

LfRoadNetwork *
lf_road_network_load_cached(
	LfMapsFile   *maps,
	LfWoodsFile  *woods,
	const gchar  *cache_dir,
	GError      **error
){
	g_autoptr(GArray) nodes = NULL;
	g_autofree guint8 *heights = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfRoadNetwork) self = NULL;
	gint64 started;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);

	if (!collect_inputs(maps, woods, &nodes, &heights, error))
		return NULL;
	self = network_new((const LfRoadNode *)nodes->data, nodes->len, heights, NULL);
	dir = cache_dir != NULL ? g_strdup(cache_dir)
	                        : g_build_filename(g_get_user_cache_dir(), "librefall", NULL);
	name = g_strdup_printf("roads-%s.bin", self->key);
	path = g_build_filename(dir, name, NULL);
	if (read_cache(self, path)) {
		self->from_cache = TRUE;
		return (LfRoadNetwork *)g_steal_pointer(&self);
	}
	started = g_get_monotonic_time();
	generate(self, (const LfRoadNode *)nodes->data, nodes->len);
	count_pixels(self);
	g_message("roads: built %u road and %u track pixels (%u unrouted) in %.2f s",
	          self->stats.road_pixels, self->stats.track_pixels, self->stats.unrouted,
	          (gdouble)(g_get_monotonic_time() - started) / 1e6);
	write_cache(self, dir, path);
	return (LfRoadNetwork *)g_steal_pointer(&self);
}

const gchar *
lf_road_network_get_key(LfRoadNetwork *self)
{
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), NULL);
	return self->key;
}

gboolean
lf_road_network_get_from_cache(LfRoadNetwork *self)
{
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), FALSE);
	return self->from_cache;
}

void
lf_road_network_get_stats(
	LfRoadNetwork *self,
	LfRoadStats   *out_stats
){
	g_return_if_fail(LF_IS_ROAD_NETWORK(self));
	g_return_if_fail(out_stats != NULL);
	*out_stats = self->stats;
}

guint8
lf_road_network_get_mask(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	LfRoadKind     kind
){
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), 0);

	if (!in_map(map_x, map_y))
		return 0;
	if (kind == LF_ROAD_KIND_ROAD)
		return self->roads[map_y * W + map_x];
	if (kind == LF_ROAD_KIND_TRACK)
		return self->tracks[map_y * W + map_x];
	return 0;
}

LfRoadKind
lf_road_network_get_kind(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y
){
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), LF_ROAD_KIND_NONE);

	if (!in_map(map_x, map_y))
		return LF_ROAD_KIND_NONE;
	if (self->roads[map_y * W + map_x] != 0)
		return LF_ROAD_KIND_ROAD;
	if (self->tracks[map_y * W + map_x] != 0)
		return LF_ROAD_KIND_TRACK;
	return LF_ROAD_KIND_NONE;
}

gboolean
lf_road_network_is_water(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y
){
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), TRUE);
	return !in_map(map_x, map_y) || self->water[map_y * W + map_x] != 0;
}

gboolean
lf_road_network_find_nearest(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	gint           radius,
	LfRoadKind     kind,
	gint          *out_x,
	gint          *out_y
){
	gdouble best;
	gboolean found;
	gint y;
	gint bx;
	gint by;

	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), FALSE);

	best = G_MAXDOUBLE;
	found = FALSE;
	bx = 0;
	by = 0;
	for (y = MAX(0, map_y - radius); y <= MIN(H - 1, map_y + radius); y++) {
		gint x;

		for (x = MAX(0, map_x - radius); x <= MIN(W - 1, map_x + radius); x++) {
			gint i;
			gdouble dd;

			i = y * W + x;
			if (self->roads[i] == 0 && (kind != LF_ROAD_KIND_TRACK || self->tracks[i] == 0))
				continue;
			dd = hypot((gdouble)(x - map_x), (gdouble)(y - map_y));
			if (dd <= (gdouble)radius && dd < best) {
				best = dd;
				bx = x;
				by = y;
				found = TRUE;
			}
		}
	}
	if (found) {
		if (out_x != NULL)
			*out_x = bx;
		if (out_y != NULL)
			*out_y = by;
	}
	return found;
}

/* the cost of one travel step from (x, y) in direction k */
static gdouble
step_cost(
	LfRoadNetwork *self,
	gint           x,
	gint           y,
	gint           k,
	LfRoadKind    *out_kind
){
	gint i;
	gint ni;
	gdouble base;
	gdouble length;

	i = y * W + x;
	ni = (y + DIRS[k].dy) * W + (x + DIRS[k].dx);
	length = (DIRS[k].dx != 0 && DIRS[k].dy != 0) ? SQRT2 : 1.0;
	if ((self->roads[i] & DIRS[k].bit) != 0) {
		*out_kind = LF_ROAD_KIND_ROAD;
		base = 1.0;
	} else if ((self->tracks[i] & DIRS[k].bit) != 0) {
		*out_kind = LF_ROAD_KIND_TRACK;
		base = 1.25;
	} else if (self->roads[ni] != 0 || self->tracks[ni] != 0) {
		*out_kind = LF_ROAD_KIND_NONE;
		base = 2.0;
	} else {
		*out_kind = LF_ROAD_KIND_NONE;
		base = 3.0 * (1.0 + 0.02 * (gdouble)ABS((gint)self->heights[ni] - (gint)self->heights[i]));
	}
	return base * length;
}

static LfRoadRoute *
travel_route_in_box(
	LfRoadNetwork *self,
	gint           fx,
	gint           fy,
	gint           tx,
	gint           ty,
	gint           margin
){
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint bw;
	gint bh;
	gint cells;
	gfloat *g;
	gint32 *came;
	guint8 *kinds;
	guint8 *closed;
	Heap open;
	gint start;
	gint goal;
	gboolean found;
	LfRoadRoute *result;
	gint c;

	x0 = MAX(0, MIN(fx, tx) - margin);
	x1 = MIN(W - 1, MAX(fx, tx) + margin);
	y0 = MAX(0, MIN(fy, ty) - margin);
	y1 = MIN(H - 1, MAX(fy, ty) + margin);
	bw = x1 - x0 + 1;
	bh = y1 - y0 + 1;
	cells = bw * bh;
	g = g_new(gfloat, cells);
	came = g_new(gint32, cells);
	kinds = g_new0(guint8, cells);
	closed = g_new0(guint8, cells);
	for (c = 0; c < cells; c++) {
		g[c] = G_MAXFLOAT;
		came[c] = -1;
	}
	open.a = g_array_new(FALSE, FALSE, sizeof(HeapEntry));

#define TIDX(x, y) (((y) - y0) * bw + ((x) - x0))
	start = TIDX(fx, fy);
	goal = TIDX(tx, ty);
	g[start] = 0.0f;
	heap_push(&open, 0.0f, start);
	found = FALSE;
	while (open.a->len > 0) {
		gint cur;
		gint cx;
		gint cy;
		gint k;

		cur = heap_pop(&open);
		if (closed[cur])
			continue;
		closed[cur] = 1;
		if (cur == goal) {
			found = TRUE;
			break;
		}
		cx = x0 + cur % bw;
		cy = y0 + cur / bw;
		for (k = 0; k < 8; k++) {
			gint nx;
			gint ny;
			gint ni;
			LfRoadKind kind;
			gfloat ng;
			gdouble dx;
			gdouble dy;
			gdouble h;

			nx = cx + DIRS[k].dx;
			ny = cy + DIRS[k].dy;
			if (nx < x0 || nx > x1 || ny < y0 || ny > y1)
				continue;
			ni = TIDX(nx, ny);
			if (closed[ni])
				continue;
			/* water is never crossed; the two ends may lie on it */
			if (self->water[ny * W + nx] != 0 && ni != goal)
				continue;
			ng = g[cur] + (gfloat)step_cost(self, cx, cy, k, &kind);
			if (ng >= g[ni])
				continue;
			g[ni] = ng;
			came[ni] = cur;
			kinds[ni] = (guint8)kind;
			/* octile distance at the cheapest step: admissible */
			dx = fabs((gdouble)(nx - tx));
			dy = fabs((gdouble)(ny - ty));
			h = MAX(dx, dy) + (SQRT2 - 1.0) * MIN(dx, dy);
			heap_push(&open, ng + (gfloat)h, ni);
		}
	}

	result = NULL;
	if (found) {
		GArray *cellsv;
		guint n;
		guint i;

		cellsv = g_array_new(FALSE, FALSE, sizeof(gint));
		for (c = goal; c >= 0; c = came[c])
			g_array_append_val(cellsv, c);
		n = cellsv->len;
		result = g_new0(LfRoadRoute, 1);
		result->ref_count = 1;
		result->n = n;
		result->xs = g_new(gint, n);
		result->ys = g_new(gint, n);
		result->kinds = g_new0(LfRoadKind, n);
		result->cost = (gdouble)g[goal];
		for (i = 0; i < n; i++) {
			gint cell;

			cell = g_array_index(cellsv, gint, n - 1 - i);
			result->xs[i] = x0 + cell % bw;
			result->ys[i] = y0 + cell / bw;
			result->kinds[i] = i == 0 ? lf_road_network_get_kind(self, result->xs[0], result->ys[0])
			                          : (LfRoadKind)kinds[cell];
		}
		g_array_unref(cellsv);
	}
#undef TIDX
	g_array_unref(open.a);
	g_free(g);
	g_free(came);
	g_free(kinds);
	g_free(closed);
	return result;
}

LfRoadRoute *
lf_road_network_find_route(
	LfRoadNetwork  *self,
	gint            from_x,
	gint            from_y,
	gint            to_x,
	gint            to_y,
	GError        **error
){
	static const gint margins[3] = { 24, 96, W };
	guint i;

	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), NULL);

	if (!in_map(from_x, from_y) || !in_map(to_x, to_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "roads: map pixel %d,%d or %d,%d is off the map", from_x, from_y, to_x, to_y);
		return NULL;
	}
	for (i = 0; i < G_N_ELEMENTS(margins); i++) {
		LfRoadRoute *r;

		r = travel_route_in_box(self, from_x, from_y, to_x, to_y, margins[i]);
		if (r != NULL)
			return r;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "roads: water separates %d,%d from %d,%d", from_x, from_y, to_x, to_y);
	return NULL;
}

GBytes *
lf_road_network_save_masks(LfRoadNetwork *self)
{
	guint8 *data;

	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), NULL);

	data = g_malloc(2 * (gsize)N_PIXELS);
	memcpy(data, self->roads, N_PIXELS);
	memcpy(data + N_PIXELS, self->tracks, N_PIXELS);
	return g_bytes_new_take(data, 2 * (gsize)N_PIXELS);
}

/* =========================================================================
 * The painter (BasicRoadsTexturing.PaintPath, roads and tracks)
 * ========================================================================= */

#define NC (99)   /* NO_CHANGE */

enum {
	CARD_INN,
	CARD_OUT,
	DIAG_INN,
	DIAG_OUT,
	DIAG_GAP,
	ICORNER,
	N_SLOTS
};

/* per slot: the tile for water, dirt, grass, stone; -1 is a null slot */
typedef gint TileTable[N_SLOTS][4];

static const TileTable ROAD_TILES = {
	{ 46, 46, 46, 46 },
	{ -1, -1, -1, -1 },
	{ 46, 46, 46, 46 },
	{ 47, 47, 55, 55 },
	{ -1, -1, -1, -1 },
	{ -1, -1, -1, -1 }
};

static const TileTable TRACK_TILES = {
	{ 0, NC, 11, 26 },
	{ -1, -1, -1, -1 },
	{ 0, NC, 51, 52 },
	{ 0, NC, 12, 27 },
	{ -1, -1, -1, -1 },
	{ 0, NC, 10, 25 }
};

typedef struct {
	guint8          *tilemap;
	gint             i;
	gint             x;
	gint             y;
	gint             ground;
	gboolean         has_rect;
	gfloat           rx0;
	gfloat           rx1;
	gfloat           ry0;
	gfloat           ry1;
} PaintCtx;

static gboolean
has_slot(
	const TileTable *t,
	gint             slot
){
	return (*t)[slot][0] >= 0;
}

/* PaintPathTile: the slot's tile for this ground, rotated and flipped */
static gboolean
tile(
	PaintCtx        *c,
	const TileTable *t,
	gint             slot,
	gboolean         rotate,
	gboolean         flip,
	gboolean         overwrite
){
	gint v;

	if (!has_slot(t, slot))
		return FALSE;
	if (!overwrite && c->tilemap[c->i] != 0)
		return FALSE;
	v = (*t)[slot][c->ground];
	if (v == NC)
		return FALSE;
	/* RotateFlipTile adds the bits before the zero check */
	if (rotate)
		v += LF_TERRAIN_TILE_ROTATE_BIT;
	if (flip)
		v += LF_TERRAIN_TILE_FLIP_BIT;
	c->tilemap[c->i] = (guint8)(v == 0 ? 0xff : v);
	return TRUE;
}

/* PaintPath, the mod's conditions in its order */
static gboolean
paint_path(
	PaintCtx        *c,
	const TileTable *t,
	gint             m,
	gint             corners,
	gboolean         is_road
){
	gint x;
	gint y;
	gint xm;
	gboolean has;

	x = c->x;
	y = c->y;
	if (m == 0 && corners == 0)
		return FALSE;
	has = FALSE;
	/* N-S: cardinal inner, then the cap */
	if ((((m & LF_ROAD_DIR_N) && (x == MID_LO || x == MID_HI) && y > MID_LO) ||
	     ((m & LF_ROAD_DIR_S) && (x == MID_LO || x == MID_HI) && y < MID_HI)) && has_slot(t, CARD_INN))
		has = tile(c, t, CARD_INN, FALSE, x == MID_HI, TRUE) || has;
	if ((((m & LF_ROAD_DIR_N) && (x == MID_LO || x == MID_HI) && y == MID_LO) ||
	     ((m & LF_ROAD_DIR_S) && (x == MID_LO || x == MID_HI) && y == MID_HI)) && has_slot(t, DIAG_OUT))
		has = tile(c, t, DIAG_OUT, x == y, x == MID_HI, FALSE) || has;
	/* E-W */
	if ((((m & LF_ROAD_DIR_E) && (y == MID_LO || y == MID_HI) && x > MID_LO) ||
	     ((m & LF_ROAD_DIR_W) && (y == MID_LO || y == MID_HI) && x < MID_HI)) && has_slot(t, CARD_INN))
		has = tile(c, t, CARD_INN, TRUE, y == MID_HI, TRUE) || has;
	if ((((m & LF_ROAD_DIR_E) && (y == MID_LO || y == MID_HI) && x == MID_LO) ||
	     ((m & LF_ROAD_DIR_W) && (y == MID_LO || y == MID_HI) && x == MID_HI)) && has_slot(t, DIAG_OUT))
		has = tile(c, t, DIAG_OUT, x == y, x == MID_HI, FALSE) || has;
	/* NE-SW */
	if ((((m & LF_ROAD_DIR_NE) && x == y && x > MID_LO) ||
	     ((m & LF_ROAD_DIR_SW) && x == y && x < MID_HI)) && has_slot(t, DIAG_INN))
		has = tile(c, t, DIAG_INN, FALSE, FALSE, TRUE) || has;
	if ((((m & LF_ROAD_DIR_NE) && ((x == y + 1 && x > MID_LO) || (x + 1 == y && y > MID_LO))) ||
	     ((m & LF_ROAD_DIR_SW) && ((x == y + 1 && x <= MID_HI) || (x + 1 == y && y <= MID_HI)))) &&
	    has_slot(t, DIAG_OUT) && !has)
		has = tile(c, t, DIAG_OUT, FALSE, x == y + 1, TRUE) || has;
	/* NW-SE, mirrored in x */
	xm = TDIM - 1 - x;
	if ((((m & LF_ROAD_DIR_NW) && xm == y && x < MID_HI) ||
	     ((m & LF_ROAD_DIR_SE) && xm == y && x > MID_LO)) && has_slot(t, DIAG_INN))
		has = tile(c, t, DIAG_INN, TRUE, FALSE, TRUE) || has;
	if ((((m & LF_ROAD_DIR_NW) && ((xm == y + 1 && x < MID_HI) || (xm + 1 == y && y > MID_LO))) ||
	     ((m & LF_ROAD_DIR_SE) && ((xm == y + 1 && x >= MID_LO) || (xm + 1 == y && y <= MID_HI)))) &&
	    has_slot(t, DIAG_OUT) && !has)
		has = tile(c, t, DIAG_OUT, TRUE, xm != y + 1, TRUE) || has;
	/* cardinal outer, only where nothing else painted */
	if (has_slot(t, CARD_OUT) && !has) {
		if (((m & LF_ROAD_DIR_N) && (x == MID_LO - 1 || x == MID_HI + 1) && y > MID_LO) ||
		    ((m & LF_ROAD_DIR_S) && (x == MID_LO - 1 || x == MID_HI + 1) && y < MID_HI))
			has = tile(c, t, CARD_OUT, FALSE, x == MID_HI + 1, FALSE) || has;
		if (((m & LF_ROAD_DIR_E) && (y == MID_LO - 1 || y == MID_HI + 1) && x > MID_LO) ||
		    ((m & LF_ROAD_DIR_W) && (y == MID_LO - 1 || y == MID_HI + 1) && x < MID_HI))
			has = tile(c, t, CARD_OUT, TRUE, y == MID_HI + 1, TRUE) || has;
	}
	/* diagonal gaps, only where nothing else painted */
	if (has_slot(t, DIAG_GAP) && !has) {
		if (((m & LF_ROAD_DIR_NE) && ((x - 1 == y + 1 && x > MID_LO) || (x + 1 == y - 1 && y > MID_LO))) ||
		    ((m & LF_ROAD_DIR_SW) && ((x - 1 == y + 1 && x <= MID_HI) || (x + 1 == y - 1 && y <= MID_HI))))
			has = tile(c, t, DIAG_GAP, FALSE, x - 1 == y + 1, TRUE) || has;
		if (((m & LF_ROAD_DIR_NW) && ((xm - 1 == y + 1 && x < MID_HI) || (xm + 1 == y - 1 && y > MID_LO))) ||
		    ((m & LF_ROAD_DIR_SE) && ((xm - 1 == y + 1 && x >= MID_LO) || (xm + 1 == y - 1 && y <= MID_HI))))
			has = tile(c, t, DIAG_GAP, TRUE, xm - 1 != y + 1, TRUE) || has;
	}
	/* inside 90 degree corners: overwrite the elbow */
	if (has_slot(t, ICORNER)) {
		gint o;

		o = has_slot(t, CARD_OUT) ? 1 : 0;
		if ((m & LF_ROAD_DIR_N) && (m & LF_ROAD_DIR_W) && x == MID_LO - o && y == MID_HI + o)
			(void)tile(c, t, ICORNER, FALSE, FALSE, TRUE);
		if ((m & LF_ROAD_DIR_N) && (m & LF_ROAD_DIR_E) && x == MID_HI + o && y == MID_HI + o)
			(void)tile(c, t, ICORNER, TRUE, TRUE, TRUE);
		if ((m & LF_ROAD_DIR_S) && (m & LF_ROAD_DIR_W) && x == MID_LO - o && y == MID_LO - o)
			(void)tile(c, t, ICORNER, TRUE, FALSE, TRUE);
		if ((m & LF_ROAD_DIR_S) && (m & LF_ROAD_DIR_E) && x == MID_HI + o && y == MID_LO - o)
			(void)tile(c, t, ICORNER, FALSE, TRUE, TRUE);
	}
	/* "paint roads around locations": a road paves the rect's padding */
	if (m != 0 && c->has_rect && is_road && (gfloat)x > c->rx0 && (gfloat)x < c->rx1 &&
	    (gfloat)y > c->ry0 && (gfloat)y < c->ry1) {
		c->tilemap[c->i] = 46;
		return TRUE;
	}
	/* map pixel corners: a neighbour's diagonal brushes this corner */
	if (corners != 0 && has_slot(t, DIAG_OUT)) {
		if ((corners & LF_ROAD_DIR_NW) && x == TDIM - 1 && y == TDIM - 1)
			has = tile(c, t, DIAG_OUT, TRUE, FALSE, TRUE) || has;
		if ((corners & LF_ROAD_DIR_SW) && x == TDIM - 1 && y == 0)
			has = tile(c, t, DIAG_OUT, FALSE, FALSE, TRUE) || has;
		if ((corners & LF_ROAD_DIR_SE) && x == 0 && y == 0)
			has = tile(c, t, DIAG_OUT, TRUE, TRUE, TRUE) || has;
		if ((corners & LF_ROAD_DIR_NE) && x == 0 && y == TDIM - 1)
			has = tile(c, t, DIAG_OUT, FALSE, TRUE, TRUE) || has;
	}
	return has;
}

/* the corner byte: the east neighbour's SW|NW and the west's NE|SE */
static gint
path_corners(
	const guint8 *mask,
	gint          x,
	gint          y
){
	gint east;
	gint west;

	east = x + 1 < W ? mask[y * W + x + 1] : 0;
	west = x > 0 ? mask[y * W + x - 1] : 0;
	return (east & 0x5) | (west & 0x50);
}

guint
lf_road_network_paint(
	LfRoadNetwork *self,
	gint           map_x,
	gint           map_y,
	const guint8  *tile_data,
	guint8        *tilemap,
	gboolean       has_rect,
	gfloat         rect_x_min,
	gfloat         rect_x_max,
	gfloat         rect_y_min,
	gfloat         rect_y_max
){
	PaintCtx c;
	gint road;
	gint track;
	gint road_corners;
	gint track_corners;
	guint painted;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_ROAD_NETWORK(self), 0);
	g_return_val_if_fail(tile_data != NULL && tilemap != NULL, 0);

	if (!in_map(map_x, map_y))
		return 0;
	road = self->roads[map_y * W + map_x];
	track = self->tracks[map_y * W + map_x];
	road_corners = path_corners(self->roads, map_x, map_y);
	track_corners = path_corners(self->tracks, map_x, map_y);
	if (road == 0 && track == 0 && road_corners == 0 && track_corners == 0)
		return 0;

	memset(&c, 0, sizeof(c));
	c.tilemap = tilemap;
	c.has_rect = has_rect;
	c.rx0 = rect_x_min;
	c.rx1 = rect_x_max;
	c.ry0 = rect_y_min;
	c.ry1 = rect_y_max;
	painted = 0;
	for (y = 0; y < TDIM; y++) {
		for (x = 0; x < TDIM; x++) {
			gint ground;

			/* a tile no painter reaches: off the centre cross, the two
			 * diagonals and the location rect */
			if (!(x >= MID_LO - 1 && x <= MID_HI + 1) && !(y >= MID_LO - 1 && y <= MID_HI + 1) &&
			    ABS(x - y) > 2 && ABS(TDIM - 1 - x - y) > 2 &&
			    !(has_rect && (gfloat)x > rect_x_min && (gfloat)x < rect_x_max &&
			      (gfloat)y > rect_y_min && (gfloat)y < rect_y_max))
				continue;
			c.i = y * TDIM + x;
			if (tilemap[c.i] != 0)
				continue;   /* a location's own tile, or already painted */
			ground = tile_data[y * TD_DIM + x];
			if (ground > LF_TERRAIN_TILE_STONE)
				ground = LF_TERRAIN_TILE_GRASS;
			c.x = x;
			c.y = y;
			c.ground = ground;
			if (paint_path(&c, &ROAD_TILES, road, road_corners, TRUE)) {
				painted++;
				continue;
			}
			if (paint_path(&c, &TRACK_TILES, track, track_corners, FALSE))
				painted++;
		}
	}
	return painted;
}

guint
lf_road_network_smooth(
	gfloat       *heights,
	const guint8 *tilemap,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
){
	guint n;
	gint x;
	gint y;

	g_return_val_if_fail(heights != NULL && tilemap != NULL, 0);

	n = 0;
	for (y = 1; y < TD_DIM - 2; y++) {
		for (x = 1; x < TD_DIM - 2; x++) {
			gint corner[4];
			gint k;

			/* Rect.Contains: min inclusive, max exclusive */
			if (has_rect && (gfloat)x >= rect_x_min && (gfloat)x < rect_x_max &&
			    (gfloat)y >= rect_y_min && (gfloat)y < rect_y_max)
				continue;
			if ((tilemap[y * TDIM + x] & LF_TERRAIN_TILE_RECORD_MASK) != 46)
				continue;
			corner[0] = y * TD_DIM + x;
			corner[1] = corner[0] + 1;
			corner[2] = corner[0] + TD_DIM;
			corner[3] = corner[0] + TD_DIM + 1;
			for (k = 0; k < 4; k++) {
				gint i;

				i = corner[k];
				heights[i] = (heights[i] + heights[i + TD_DIM] + heights[i + 1] +
				              heights[i - TD_DIM] + heights[i - 1]) / 5.0f;
				n++;
			}
		}
	}
	return n;
}
