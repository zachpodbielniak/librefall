/*
 * lf-nav-grid.c - a layered walk grid for enemy path finding
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Baking:
 *
 *   1. every walkable triangle of the collision geometry (slope at most
 *      LF_NAV_GRID_MAX_SLOPE, water excluded) is rasterised: each cell
 *      centre inside it in the XZ plane becomes a raw sample at the
 *      triangle's height there;
 *   2. raw samples are sorted by column and height; samples of one
 *      column closer than MERGE_DISTANCE merge (shared edges, duplicate
 *      faces);
 *   3. a ray straight up keeps samples with at least
 *      LF_NAV_GRID_CLEARANCE of free height and a roof within
 *      LF_NAV_GRID_ROOF (the outer side of a ceiling faces the void);
 *   4. neighbouring samples (eight directions, diagonals only where
 *      both orthogonal links exist, so no corner is cut) whose heights
 *      differ by at most LF_NAV_GRID_CLIMB are linked unless a ray at
 *      LF_NAV_GRID_KNEE between them hits static geometry; a ray that
 *      only meets scene objects (doors) makes an object link;
 *   5. samples missing an orthogonal link are marked as wall samples
 *      (a small extra cost keeps paths off the walls), and connected
 *      regions are labelled.
 *
 * Queries: A* over the samples with generation-stamped scratch arrays
 * (no per-query clearing), an octile heuristic and a binary heap, then
 * string pulling: from each waypoint the farthest later one whose
 * straight line stays over linked ground (every half cell projects
 * onto a sample at the interpolated height) and meets no wall is taken.
 */

#include "librefall.h"
#include "entity/lf-nav-grid.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* samples of one column closer than this are one floor */
#define MERGE_DISTANCE (0.15f)

/* the clearance ray starts this far above the floor */
#define FLOOR_LIFT (0.05f)

/* extra cost of a sample beside a wall, in cells: paths keep a cell
 * away from walls where they can, so a capsule rounds corners */
#define WALL_COST (2.0f)

/* extra cost of crossing an object (door) link, in metres */
#define OBJECT_COST (1.5f)

/* a projection looks this far below the feet */
#define PROJECT_DROP (3.0f)

/* straightening looks this many waypoints ahead */
#define PULL_LOOKAHEAD (16u)

/* object links: rays continue through at most this many objects */
#define MAX_OBJECT_HITS (4u)

/* object data keys */
#define ATTACH_KEY "lf-nav-grid"
#define FAILED_KEY "lf-nav-grid-failed"


/* the eight directions, counter-clockwise from +X; opposite is d + 4 */
static const gint dir_x[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
static const gint dir_z[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

typedef struct {
	gint32  cx;
	gint32  cz;
	gfloat  y;
} RawSample;

typedef struct {
	gint32  cx;
	gint32  cz;
	gfloat  y;
	guint8  links;      /* bit d: linked in direction d */
	guint8  objects;    /* bit d: that link crosses a scene object */
	guint8  wall;       /* an orthogonal link is missing */
	guint32 region;
	gint32  next[8];    /* the linked sample per direction, -1 */
} Sample;

typedef struct {
	gfloat  f;
	gint32  index;
} HeapEntry;

/*
 * Hazard:
 * What may stand in a cell besides floors: the height ranges of the
 * steep triangles (walls) and scene objects whose footprints overlap it,
 * at most HAZARD_SLOTS ranges (more are merged).  A link between two
 * cells needs a ray only when a range of either covers its knee height.
 */
#define HAZARD_SLOTS (6)

typedef struct {
	gfloat lo[HAZARD_SLOTS];
	gfloat hi[HAZARD_SLOTS];
	guint  n;
} Hazard;

/*
 * CellMap:
 * A dense index over the cells of a rectangle: one gint32 per cell, -1
 * for none (a column's first sample, or a Hazard of a pool).
 */
typedef struct {
	gint32  min_cx;
	gint32  min_cz;
	guint   width;
	guint   height;
	gint32 *index;
} CellMap;

/* hazards of a bake: the dense map and its pool of Hazard records */
typedef struct {
	CellMap  map;
	GArray  *pool;
} HazardMap;

struct _LfNavGrid {
	GObject     parent_instance;

	GArray     *samples;        /* Sample, sorted by cx, cz, y */
	CellMap     columns;        /* cell -> first sample of its column */
	GHashTable *object_links;   /* sample * 8 + d -> guint64 load id */
	HazardMap  *hazards;        /* during a bake: walls and objects */
	guint       n_links;
	guint       n_object_links;
	gdouble     bake_seconds;
	LfCollisionWorld *collision; /* weak: the world baked against */

	/* A* scratch, valid where stamp == generation */
	guint32    *stamp;
	gfloat     *cost;
	gint32     *parent;
	guint8     *closed;
	guint32     generation;
	GArray     *heap;           /* HeapEntry */
};

static void lf_nav_grid_navigator_init(LfNavigatorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfNavGrid, lf_nav_grid, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_NAVIGATOR, lf_nav_grid_navigator_init))

/* what lf_nav_grid_attach() leaves on the collision world */
typedef struct {
	LfNavGrid *grid;
	LfScene   *scene;           /* weak */
	gboolean   tied;            /* attached for a scene */
} Attachment;

static void
attachment_free(gpointer data)
{
	Attachment *attachment;

	attachment = (Attachment *)data;
	g_clear_weak_pointer(&attachment->scene);
	g_clear_object(&attachment->grid);
	g_free(attachment);
}

static void
free_scratch(LfNavGrid *self)
{
	g_clear_pointer(&self->stamp, g_free);
	g_clear_pointer(&self->cost, g_free);
	g_clear_pointer(&self->parent, g_free);
	g_clear_pointer(&self->closed, g_free);
	self->generation = 0;
}

static void
lf_nav_grid_finalize(GObject *object)
{
	LfNavGrid *self;

	self = LF_NAV_GRID(object);
	g_clear_weak_pointer(&self->collision);
	g_array_unref(self->samples);
	g_free(self->columns.index);
	g_hash_table_unref(self->object_links);
	g_array_unref(self->heap);
	free_scratch(self);
	G_OBJECT_CLASS(lf_nav_grid_parent_class)->finalize(object);
}

static void
lf_nav_grid_class_init(LfNavGridClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_nav_grid_finalize;
}

/* 64-bit keys live in the hash table as boxed values */
static guint
key_hash(gconstpointer key)
{
	return g_int64_hash(key);
}

static gboolean
key_equal(
	gconstpointer a,
	gconstpointer b
){
	return g_int64_equal(a, b);
}

static void
lf_nav_grid_init(LfNavGrid *self)
{
	self->samples = g_array_new(FALSE, FALSE, sizeof(Sample));
	self->object_links = g_hash_table_new_full(key_hash, key_equal, g_free, g_free);
	self->heap = g_array_new(FALSE, FALSE, sizeof(HeapEntry));
}

LfNavGrid *
lf_nav_grid_new(void)
{
	return (LfNavGrid *)g_object_new(LF_TYPE_NAV_GRID, NULL);
}

/* ------------------------------------------------------------------ */
/* Cells and columns                                                    */

/* the cell containing a world coordinate */
static gint32
cell_of(gfloat value)
{
	return (gint32)floorf(value / LF_NAV_GRID_CELL_SIZE);
}

/* the world coordinate of a cell centre */
static gfloat
centre_of(gint32 cell)
{
	return ((gfloat)cell + 0.5f) * LF_NAV_GRID_CELL_SIZE;
}

/* allocates @map over the cell rectangle, every entry -1 */
static void
cell_map_init(
	CellMap *map,
	gint32   min_cx,
	gint32   min_cz,
	gint32   max_cx,
	gint32   max_cz
){
	gsize n;
	gsize k;

	map->min_cx = min_cx;
	map->min_cz = min_cz;
	map->width = (guint)(max_cx - min_cx + 1);
	map->height = (guint)(max_cz - min_cz + 1);
	n = (gsize)map->width * (gsize)map->height;
	map->index = g_new(gint32, n);
	for (k = 0; k < n; k++)
		map->index[k] = -1;
}

/* the entry of a cell, NULL outside the rectangle */
static gint32 *
cell_map_at(
	const CellMap *map,
	gint32         cx,
	gint32         cz
){
	gint64 x;
	gint64 z;

	if (map->index == NULL)
		return NULL;
	x = (gint64)cx - map->min_cx;
	z = (gint64)cz - map->min_cz;
	if (x < 0 || z < 0 || x >= (gint64)map->width || z >= (gint64)map->height)
		return NULL;
	return &map->index[(gsize)z * map->width + (gsize)x];
}

/* first sample of a column and the count, FALSE for an empty column */
static gboolean
column_range(
	LfNavGrid *self,
	gint32     cx,
	gint32     cz,
	guint     *out_first,
	guint     *out_count
){
	const gint32 *entry;
	guint first;
	guint i;

	entry = cell_map_at(&self->columns, cx, cz);
	if (entry == NULL || *entry < 0)
		return FALSE;
	first = (guint)*entry;
	for (i = first; i < self->samples->len; i++) {
		const Sample *s;

		s = &g_array_index(self->samples, Sample, i);
		if (s->cx != cx || s->cz != cz)
			break;
	}
	*out_first = first;
	*out_count = i - first;
	return TRUE;
}

/* the sample of a column whose height is nearest @y within @tolerance */
static gint32
column_find(
	LfNavGrid *self,
	gint32     cx,
	gint32     cz,
	gfloat     y,
	gfloat     tolerance
){
	guint first;
	guint count;
	guint i;
	gint32 best;
	gfloat best_d;

	if (!column_range(self, cx, cz, &first, &count))
		return -1;
	best = -1;
	best_d = tolerance;
	for (i = first; i < first + count; i++) {
		gfloat d;

		d = fabsf(g_array_index(self->samples, Sample, i).y - y);
		if (d <= best_d) {
			best_d = d;
			best = (gint32)i;
		}
	}
	return best;
}

static void
sample_position(
	const Sample *s,
	gfloat       *out
){
	out[0] = centre_of(s->cx);
	out[1] = s->y;
	out[2] = centre_of(s->cz);
}

/* ------------------------------------------------------------------ */
/* Baking                                                               */

static gint
compare_raw(
	gconstpointer a,
	gconstpointer b
){
	const RawSample *l;
	const RawSample *r;

	l = (const RawSample *)a;
	r = (const RawSample *)b;
	if (l->cx != r->cx)
		return l->cx < r->cx ? -1 : 1;
	if (l->cz != r->cz)
		return l->cz < r->cz ? -1 : 1;
	if (l->y != r->y)
		return l->y < r->y ? -1 : 1;
	return 0;
}

/* adds the height range [lo, hi] to one cell's hazards */
static void
hazard_add_cell(
	HazardMap *hazards,
	gint32     cx,
	gint32     cz,
	gfloat     lo,
	gfloat     hi
){
	Hazard *hazard;
	gint32 *entry;
	guint best;
	guint k;
	gfloat gap;

	entry = cell_map_at(&hazards->map, cx, cz);
	if (entry == NULL)
		return;   /* no sample can be here */
	if (*entry < 0) {
		Hazard fresh;

		memset(&fresh, 0, sizeof(fresh));
		*entry = (gint32)hazards->pool->len;
		g_array_append_val(hazards->pool, fresh);
	}
	hazard = &g_array_index(hazards->pool, Hazard, *entry);
	/* overlapping a range: widen it */
	for (k = 0; k < hazard->n; k++) {
		if (lo <= hazard->hi[k] + 0.01f && hi >= hazard->lo[k] - 0.01f) {
			hazard->lo[k] = MIN(hazard->lo[k], lo);
			hazard->hi[k] = MAX(hazard->hi[k], hi);
			return;
		}
	}
	if (hazard->n < HAZARD_SLOTS) {
		hazard->lo[hazard->n] = lo;
		hazard->hi[hazard->n] = hi;
		hazard->n++;
		return;
	}
	/* full: merge into the nearest range (conservative) */
	best = 0;
	gap = G_MAXFLOAT;
	for (k = 0; k < hazard->n; k++) {
		gfloat d;

		d = MAX(lo - hazard->hi[k], hazard->lo[k] - hi);
		if (d < gap) {
			gap = d;
			best = k;
		}
	}
	hazard->lo[best] = MIN(hazard->lo[best], lo);
	hazard->hi[best] = MAX(hazard->hi[best], hi);
}

/* marks every cell an XZ box touches with the height range [lo, hi] */
static void
hazard_add_box(
	HazardMap *hazards,
	gfloat     min_x,
	gfloat     min_z,
	gfloat     max_x,
	gfloat     max_z,
	gfloat     lo,
	gfloat     hi
){
	gint32 cx;
	gint32 cz;
	gint32 cx0;
	gint32 cz0;
	gint32 cx1;
	gint32 cz1;

	/* a footprint on a cell border touches both cells; only the
	 * rectangle of the samples matters */
	cx0 = MAX(cell_of(min_x - 1e-3f), hazards->map.min_cx);
	cz0 = MAX(cell_of(min_z - 1e-3f), hazards->map.min_cz);
	cx1 = MIN(cell_of(max_x + 1e-3f), hazards->map.min_cx + (gint32)hazards->map.width - 1);
	cz1 = MIN(cell_of(max_z + 1e-3f), hazards->map.min_cz + (gint32)hazards->map.height - 1);
	for (cx = cx0; cx <= cx1; cx++) {
		for (cz = cz0; cz <= cz1; cz++)
			hazard_add_cell(hazards, cx, cz, lo, hi);
	}
}

/* adds a triangle's footprint and height range */
static void
hazard_add_triangle(
	HazardMap    *hazards,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	hazard_add_box(hazards, MIN(a[0], MIN(b[0], c[0])), MIN(a[2], MIN(b[2], c[2])),
	               MAX(a[0], MAX(b[0], c[0])), MAX(a[2], MAX(b[2], c[2])),
	               MIN(a[1], MIN(b[1], c[1])), MAX(a[1], MAX(b[1], c[1])));
}

/* whether a cell has a hazard range overlapping [lo, hi] */
static gboolean
hazard_overlaps(
	const HazardMap *hazards,
	gint32           cx,
	gint32           cz,
	gfloat           lo,
	gfloat           hi
){
	const Hazard *hazard;
	const gint32 *entry;
	guint k;

	entry = cell_map_at(&hazards->map, cx, cz);
	if (entry == NULL || *entry < 0)
		return FALSE;
	hazard = &g_array_index(hazards->pool, Hazard, *entry);
	for (k = 0; k < hazard->n; k++) {
		if (lo <= hazard->hi[k] + 0.05f && hi >= hazard->lo[k] - 0.05f)
			return TRUE;
	}
	return FALSE;
}

static void
hazard_map_init(
	HazardMap     *hazards,
	const CellMap *bounds
){
	cell_map_init(&hazards->map, bounds->min_cx, bounds->min_cz,
	              bounds->min_cx + (gint32)bounds->width - 1,
	              bounds->min_cz + (gint32)bounds->height - 1);
	hazards->pool = g_array_new(FALSE, FALSE, sizeof(Hazard));
}

static void
hazard_map_clear(HazardMap *hazards)
{
	g_clear_pointer(&hazards->map.index, g_free);
	g_clear_pointer(&hazards->pool, g_array_unref);
}

/* the point of segment p-q nearest (x, z), in the XZ plane */
static void
nearest_on_segment(
	const gfloat *p,
	const gfloat *q,
	gfloat        x,
	gfloat        z,
	gfloat       *out_x,
	gfloat       *out_z
){
	gfloat dx;
	gfloat dz;
	gfloat length;
	gfloat t;

	dx = q[0] - p[0];
	dz = q[2] - p[2];
	length = dx * dx + dz * dz;
	t = length > 1e-12f ? ((x - p[0]) * dx + (z - p[2]) * dz) / length : 0.0f;
	t = CLAMP(t, 0.0f, 1.0f);
	*out_x = p[0] + dx * t;
	*out_z = p[2] + dz * t;
}

/*
 * nearest_in_cell:
 * For a cell centre (x, z) outside triangle (a, b, c): the triangle's
 * point nearest it (on an edge), when that point lies inside the cell.
 */
static gboolean
nearest_in_cell(
	const gfloat *a,
	const gfloat *b,
	const gfloat *c,
	gfloat        x,
	gfloat        z,
	gfloat       *out_x,
	gfloat       *out_z
){
	const gfloat *edges[3][2];
	gfloat best;
	guint e;

	edges[0][0] = a;
	edges[0][1] = b;
	edges[1][0] = b;
	edges[1][1] = c;
	edges[2][0] = c;
	edges[2][1] = a;
	best = G_MAXFLOAT;
	*out_x = x;
	*out_z = z;
	for (e = 0; e < 3; e++) {
		gfloat px;
		gfloat pz;
		gfloat d;

		nearest_on_segment(edges[e][0], edges[e][1], x, z, &px, &pz);
		d = (px - x) * (px - x) + (pz - z) * (pz - z);
		if (d < best) {
			best = d;
			*out_x = px;
			*out_z = pz;
		}
	}
	return fabsf(*out_x - x) <= LF_NAV_GRID_CELL_SIZE * 0.5f &&
	       fabsf(*out_z - z) <= LF_NAV_GRID_CELL_SIZE * 0.5f;
}

/*
 * rasterise:
 * Appends a raw sample for every cell centre inside the walkable
 * triangle (a, b, c) in the XZ plane, at the triangle's height there.
 * Returns FALSE (and samples nothing) for a triangle too steep to walk.
 */
static gboolean
rasterise(
	GArray       *raw,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c,
	gfloat        min_up
){
	gfloat u[3];
	gfloat v[3];
	gfloat n[3];
	gfloat length;
	gfloat area;
	gfloat min_x;
	gfloat max_x;
	gfloat min_z;
	gfloat max_z;
	gint32 cx0;
	gint32 cx1;
	gint32 cz0;
	gint32 cz1;
	gint32 cx;
	gint32 cz;

	/* --- walkable? --- */
	u[0] = b[0] - a[0];
	u[1] = b[1] - a[1];
	u[2] = b[2] - a[2];
	v[0] = c[0] - a[0];
	v[1] = c[1] - a[1];
	v[2] = c[2] - a[2];
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (length < 1e-8f || fabsf(n[1]) / length < min_up)
		return FALSE;

	/* --- the cells its bounds cover --- */
	area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
	if (fabsf(area) < 1e-8f)
		return TRUE;
	min_x = MIN(a[0], MIN(b[0], c[0]));
	max_x = MAX(a[0], MAX(b[0], c[0]));
	min_z = MIN(a[2], MIN(b[2], c[2]));
	max_z = MAX(a[2], MAX(b[2], c[2]));
	cx0 = cell_of(min_x);
	cx1 = cell_of(max_x);
	cz0 = cell_of(min_z);
	cz1 = cell_of(max_z);

	for (cx = cx0; cx <= cx1; cx++) {
		for (cz = cz0; cz <= cz1; cz++) {
			RawSample sample;
			gfloat x;
			gfloat z;
			gfloat w0;
			gfloat w1;
			gfloat w2;

			/* --- barycentric weights in XZ (inclusive edges) --- */
			x = centre_of(cx);
			z = centre_of(cz);
			w0 = ((b[0] - x) * (c[2] - z) - (c[0] - x) * (b[2] - z)) / area;
			w1 = ((c[0] - x) * (a[2] - z) - (a[0] - x) * (c[2] - z)) / area;
			w2 = 1.0f - w0 - w1;
			if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) {
				gfloat px;
				gfloat pz;

				/*
				 * the centre is outside: a triangle that still covers
				 * part of the cell (a doorway's narrow floor strip,
				 * the seam between two models) samples its point
				 * nearest the centre, so thin floors join
				 */
				if (!nearest_in_cell(a, b, c, x, z, &px, &pz))
					continue;
				w0 = ((b[0] - px) * (c[2] - pz) - (c[0] - px) * (b[2] - pz)) / area;
				w1 = ((c[0] - px) * (a[2] - pz) - (a[0] - px) * (c[2] - pz)) / area;
				w2 = 1.0f - w0 - w1;
			}
			sample.cx = cx;
			sample.cz = cz;
			sample.y = w0 * a[1] + w1 * b[1] + w2 * c[1];
			g_array_append_val(raw, sample);
		}
	}
	return TRUE;
}

/*
 * link_ray:
 * The ray of a link between two sample positions at knee height:
 * FALSE when static geometry is in the way.  Scene objects are passed
 * through (at most MAX_OBJECT_HITS); the first one's load id goes to
 * @out_object (LF_SCENE_OBJECT_LOAD_ID_NONE when none was met).
 */
static gboolean
link_ray(
	LfCollisionWorld *collision,
	const gfloat     *a,
	const gfloat     *b,
	guint64          *out_object
){
	gfloat origin[3];
	gfloat direction[3];
	gfloat length;
	gfloat height;
	guint i;

	*out_object = LF_SCENE_OBJECT_LOAD_ID_NONE;
	height = MAX(a[1], b[1]) + LF_NAV_GRID_KNEE;
	origin[0] = a[0];
	origin[1] = height;
	origin[2] = a[2];
	direction[0] = b[0] - a[0];
	direction[1] = 0.0f;
	direction[2] = b[2] - a[2];
	length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
	if (length < 1e-6f)
		return TRUE;
	direction[0] /= length;
	direction[2] /= length;

	for (i = 0; i < MAX_OBJECT_HITS; i++) {
		LfCollisionHit hit;

		if (!lf_collision_world_raycast_solid(collision, origin, direction, length, &hit))
			return TRUE;
		if (hit.object_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
			return FALSE;
		if (*out_object == LF_SCENE_OBJECT_LOAD_ID_NONE)
			*out_object = hit.object_load_id;
		/* continue just past the object */
		origin[0] += direction[0] * (hit.distance + 0.01f);
		origin[2] += direction[2] * (hit.distance + 0.01f);
		length -= hit.distance + 0.01f;
		if (length <= 0.0f)
			return TRUE;
	}
	return FALSE;
}

/*
 * stair_between:
 * Two samples further apart in height than LF_NAV_GRID_CLIMB are
 * linked when the ground half way between them lies between their
 * heights within a climb of each (the tread between two risers).
 */
static gboolean
stair_between(
	LfCollisionWorld *collision,
	const gfloat     *a,
	const gfloat     *b
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat low;
	gfloat high;

	low = MIN(a[1], b[1]);
	high = MAX(a[1], b[1]);
	origin[0] = (a[0] + b[0]) * 0.5f;
	origin[1] = high + LF_NAV_GRID_CLIMB;
	origin[2] = (a[2] + b[2]) * 0.5f;
	if (!lf_collision_world_raycast_solid(collision, origin, down,
	                                      high - low + LF_NAV_GRID_CLIMB + 0.1f, &hit))
		return FALSE;
	return hit.position[1] >= low - 0.05f && hit.position[1] <= high + 0.05f &&
	       hit.position[1] - low <= LF_NAV_GRID_CLIMB && high - hit.position[1] <= LF_NAV_GRID_CLIMB;
}

static void
set_object_link(
	LfNavGrid *self,
	gint32     sample,
	guint      direction,
	guint64    load_id
){
	gint64 *key;
	guint64 *value;

	key = g_new(gint64, 1);
	*key = (gint64)sample * 8 + (gint64)direction;
	value = g_new(guint64, 1);
	*value = load_id;
	g_hash_table_replace(self->object_links, key, value);
}

static guint64
get_object_link(
	LfNavGrid *self,
	gint32     sample,
	guint      direction
){
	gint64 key;
	guint64 *value;

	key = (gint64)sample * 8 + (gint64)direction;
	value = (guint64 *)g_hash_table_lookup(self->object_links, &key);
	return value != NULL ? *value : LF_SCENE_OBJECT_LOAD_ID_NONE;
}

/* one ray test of the bake, run on a worker thread */
typedef struct {
	gint32  i;          /* the sample */
	gint32  j;          /* its neighbour (links), -1 for clearance */
	guint8  d;          /* direction 0 .. 3 (links) */
	guint8  stair;      /* the neighbour is farther than a climb */
	guint8  ok;         /* result */
	guint8  done;       /* decided without a ray */
	guint64 object;     /* the scene object met (links) */
} Job;

typedef struct {
	LfNavGrid        *self;
	LfCollisionWorld *collision;
	Job              *jobs;
	guint             begin;
	guint             end;
} Work;

/*
 * run_job:
 * Clearance (j < 0): nothing solid within LF_NAV_GRID_CLEARANCE above
 * the sample (scene objects such as doors do not count).  Links: the
 * stair check when needed, then link_ray().  Only reads the grid and
 * the collision world, so jobs run in parallel.
 */
static void
run_job(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	Job              *job
){
	const Sample *s;
	gfloat a[3];
	gfloat b[3];

	s = &g_array_index(self->samples, Sample, job->i);
	sample_position(s, a);
	if (job->j < 0) {
		LfCollisionHit hit;
		gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		a[1] += FLOOR_LIFT;
		job->ok = !(lf_collision_world_raycast_solid(collision, a, up, LF_NAV_GRID_CLEARANCE, &hit) &&
		            hit.distance < LF_NAV_GRID_CLEARANCE - FLOOR_LIFT &&
		            hit.object_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE);
		return;
	}
	sample_position(&g_array_index(self->samples, Sample, job->j), b);
	if (job->stair && !stair_between(collision, a, b)) {
		job->ok = FALSE;
		return;
	}
	job->ok = link_ray(collision, a, b, &job->object);
}

static gpointer
work_thread(gpointer data)
{
	Work *work;
	guint k;

	work = (Work *)data;
	for (k = work->begin; k < work->end; k++) {
		if (!work->jobs[k].done)
			run_job(work->self, work->collision, &work->jobs[k]);
	}
	return NULL;
}

/*
 * run_jobs:
 * Runs @jobs on up to eight worker threads (the bake blocks until all
 * are done; nothing changes the collision world meanwhile), or inline
 * for small batches.  Results do not depend on the thread count.
 */
static void
run_jobs(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	GArray           *jobs
){
	Work works[8];
	GThread *threads[8];
	guint n_threads;
	guint chunk;
	guint t;

	n_threads = (guint)CLAMP(g_get_num_processors(), 1, 8);
	if (jobs->len < 4096)
		n_threads = 1;
	chunk = (jobs->len + n_threads - 1) / n_threads;
	for (t = 0; t < n_threads; t++) {
		works[t].self = self;
		works[t].collision = collision;
		works[t].jobs = (Job *)(gpointer)jobs->data;
		works[t].begin = MIN(t * chunk, jobs->len);
		works[t].end = MIN((t + 1) * chunk, jobs->len);
		threads[t] = NULL;
		if (t > 0)
			threads[t] = g_thread_new("lf-nav-bake", work_thread, &works[t]);
	}
	work_thread(&works[0]);
	for (t = 1; t < n_threads; t++)
		g_thread_join(threads[t]);
}

/*
 * link_job:
 * Queues the link test from sample @i in direction @d (0 .. 3) when a
 * neighbour lies within a climb (or a stair's height) of it.
 * Diagonals need both orthogonal links of @i.
 */
static void
link_job(
	LfNavGrid *self,
	GArray    *jobs,
	gint32     i,
	guint      d
){
	const Sample *s;
	Job job;

	s = &g_array_index(self->samples, Sample, i);
	if ((d & 1u) != 0 &&
	    ((s->links & (1u << ((d + 7u) % 8u))) == 0 || (s->links & (1u << ((d + 1u) % 8u))) == 0))
		return;
	memset(&job, 0, sizeof(job));
	job.i = i;
	job.d = (guint8)d;
	job.j = column_find(self, s->cx + dir_x[d], s->cz + dir_z[d], s->y, LF_NAV_GRID_CLIMB);
	if (job.j < 0) {
		/* a staircase whose treads are narrower than a cell */
		job.j = column_find(self, s->cx + dir_x[d], s->cz + dir_z[d], s->y, LF_NAV_GRID_STAIR);
		if (job.j < 0)
			return;
		job.stair = TRUE;
	}
	if ((d & 1u) != 0) {
		const Sample *right;
		const Sample *up;

		/*
		 * a diagonal across a square whose four sides are linked (both
		 * ways round reach the same sample) needs no ray: nothing can
		 * stand inside the square without cutting a side
		 */
		right = &g_array_index(self->samples, Sample, s->next[(d + 7u) % 8u]);
		up = &g_array_index(self->samples, Sample, s->next[(d + 1u) % 8u]);
		if (job.stair || (right->links & (1u << ((d + 1u) % 8u))) == 0 ||
		    (up->links & (1u << ((d + 7u) % 8u))) == 0 ||
		    right->next[(d + 1u) % 8u] != job.j || up->next[(d + 7u) % 8u] != job.j ||
		    (right->objects & (1u << ((d + 1u) % 8u))) != 0 ||
		    (up->objects & (1u << ((d + 7u) % 8u))) != 0 ||
		    (s->objects & ((1u << ((d + 7u) % 8u)) | (1u << ((d + 1u) % 8u)))) != 0)
			return;
		job.ok = TRUE;
		job.object = LF_SCENE_OBJECT_LOAD_ID_NONE;
		job.done = TRUE;
	} else if (!job.stair && self->hazards != NULL) {
		gfloat knee;
		const Sample *n;

		/* nothing in either cell at knee height: no ray needed */
		n = &g_array_index(self->samples, Sample, job.j);
		knee = MAX(s->y, n->y) + LF_NAV_GRID_KNEE;
		if (!hazard_overlaps(self->hazards, s->cx, s->cz, knee, knee) &&
		    !hazard_overlaps(self->hazards, n->cx, n->cz, knee, knee)) {
			job.ok = TRUE;
			job.object = LF_SCENE_OBJECT_LOAD_ID_NONE;
			job.done = TRUE;
		}
	}
	g_array_append_val(jobs, job);
}

/* stores a passed link both ways */
static void
apply_link(
	LfNavGrid *self,
	const Job *job
){
	Sample *s;
	Sample *n;
	guint back;

	if (!job->ok)
		return;
	back = ((guint)job->d + 4u) % 8u;
	s = &g_array_index(self->samples, Sample, job->i);
	n = &g_array_index(self->samples, Sample, job->j);
	s->links |= (guint8)(1u << job->d);
	n->links |= (guint8)(1u << back);
	s->next[job->d] = job->j;
	n->next[back] = job->i;
	self->n_links++;
	if (job->object != LF_SCENE_OBJECT_LOAD_ID_NONE) {
		s->objects |= (guint8)(1u << job->d);
		n->objects |= (guint8)(1u << back);
		set_object_link(self, job->i, job->d, job->object);
		set_object_link(self, job->j, back, job->object);
		self->n_object_links++;
	}
}

/* queues the links of every sample in @directions, runs and applies them */
static void
link_pass(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	guint             first,
	guint             second
){
	g_autoptr(GArray) jobs = NULL;
	guint i;

	jobs = g_array_new(FALSE, FALSE, sizeof(Job));
	for (i = 0; i < self->samples->len; i++) {
		link_job(self, jobs, (gint32)i, first);
		link_job(self, jobs, (gint32)i, second);
	}
	run_jobs(self, collision, jobs);
	for (i = 0; i < jobs->len; i++)
		apply_link(self, &g_array_index(jobs, Job, i));
}

/* labels connected regions (object links connect) with a flood fill */
static void
label_regions(LfNavGrid *self)
{
	g_autoptr(GArray) stack = NULL;
	guint32 region;
	guint i;

	for (i = 0; i < self->samples->len; i++)
		g_array_index(self->samples, Sample, i).region = 0;
	stack = g_array_new(FALSE, FALSE, sizeof(gint32));
	region = 0;
	for (i = 0; i < self->samples->len; i++) {
		gint32 seed;

		if (g_array_index(self->samples, Sample, i).region != 0)
			continue;
		region++;
		seed = (gint32)i;
		g_array_index(self->samples, Sample, i).region = region;
		g_array_append_val(stack, seed);
		while (stack->len > 0) {
			Sample *s;
			gint32 at;
			guint d;

			at = g_array_index(stack, gint32, stack->len - 1);
			g_array_set_size(stack, stack->len - 1);
			s = &g_array_index(self->samples, Sample, at);
			for (d = 0; d < 8; d++) {
				Sample *n;
				gint32 next;

				if ((s->links & (1u << d)) == 0)
					continue;
				next = s->next[d];
				n = &g_array_index(self->samples, Sample, next);
				if (n->region != 0)
					continue;
				n->region = region;
				g_array_append_val(stack, next);
				s = &g_array_index(self->samples, Sample, at);
			}
		}
	}
}

/*
 * rasterise_objects:
 * The walkable triangles of every action model of @scene with collision
 * geometry, transformed as @collision currently places it.
 */
static void
rasterise_objects(
	GArray           *raw,
	LfScene          *scene,
	LfCollisionWorld *collision,
	gfloat            min_up
){
	guint n;
	guint o;

	n = lf_scene_get_object_count(scene);
	for (o = 0; o < n; o++) {
		LfSceneObject *object;
		LfCollisionGeometry *geometry;
		LfTransform transform;
		const gfloat *vertices;
		guint n_floats;
		guint i;

		object = lf_scene_get_object(scene, o);
		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_ACTION)
			continue;
		geometry = lf_scene_object_get_collision(object);
		if (geometry == NULL ||
		    !lf_collision_world_get_object_transform(collision, lf_scene_object_get_load_id(object),
		                                              &transform))
			continue;
		vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
		for (i = 0; vertices != NULL && i + 9 <= n_floats; i += 9) {
			gfloat a[3];
			gfloat b[3];
			gfloat c[3];

			lf_transform_apply(&transform, vertices + i, a);
			lf_transform_apply(&transform, vertices + i + 3, b);
			lf_transform_apply(&transform, vertices + i + 6, c);
			rasterise(raw, a, b, c, min_up);
		}
	}
}

/*
 * lf_nav_grid_bake:
 * The five steps of the file comment.  The ray tests of steps 3 and 4
 * run as job batches on worker threads.  A failure restores the old
 * grid.
 */
gboolean
lf_nav_grid_bake(
	LfNavGrid            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	GError              **error
){
	g_autoptr(GArray) raw = NULL;
	g_autoptr(GArray) jobs = NULL;
	g_autoptr(GArray) steep = NULL;
	HazardMap walls;
	HazardMap overhead;
	CellMap bounds;
	gint32 max_cx;
	gint32 max_cz;
	GArray *candidates;
	GArray *kept;
	GArray *old_samples;
	CellMap old_columns;
	GHashTable *old_objects;
	const gfloat *vertices;
	const guint32 *tags;
	gint64 started;
	gfloat min_up;
	guint n_floats;
	guint n_tags;
	guint i;
	guint d;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), FALSE);
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(geometry), FALSE);
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), FALSE);
	g_return_val_if_fail(scene == NULL || LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	started = g_get_monotonic_time();
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	if (vertices == NULL || n_floats < 9) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: the space has no collision triangles");
		return FALSE;
	}

	/* --- 1. raw samples of every walkable triangle --- */
	raw = g_array_new(FALSE, FALSE, sizeof(RawSample));
	steep = g_array_new(FALSE, FALSE, sizeof(guint));
	min_up = cosf(LF_NAV_GRID_MAX_SLOPE * (gfloat)G_PI / 180.0f);
	for (i = 0; i + 9 <= n_floats; i += 9) {
		guint triangle;

		triangle = i / 9;
		if (tags != NULL && triangle < n_tags && tags[triangle] == LF_COLLISION_TAG_WATER)
			continue;
		if (!rasterise(raw, vertices + i, vertices + i + 3, vertices + i + 6, min_up))
			g_array_append_val(steep, i);
	}
	/*
	 * M7 acceptance: the walkable faces of the scene's action models
	 * (platforms, lifts, bridges, the Mantellan Crux's walkways) where
	 * they stand now, as the collision world holds them.  Doors and
	 * containers are no floors.  A space whose models move is baked
	 * again with lf_nav_grid_forget_for_world().
	 */
	if (scene != NULL)
		rasterise_objects(raw, scene, collision, min_up);
	if (raw->len == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: no walkable floor");
		return FALSE;
	}
	g_array_sort(raw, compare_raw);

	/* --- the rectangle of the samples, and its hazard maps --- */
	bounds.min_cx = G_MAXINT32;
	bounds.min_cz = G_MAXINT32;
	max_cx = G_MININT32;
	max_cz = G_MININT32;
	for (i = 0; i < raw->len; i++) {
		const RawSample *r;

		r = &g_array_index(raw, RawSample, i);
		bounds.min_cx = MIN(bounds.min_cx, r->cx - 1);
		bounds.min_cz = MIN(bounds.min_cz, r->cz - 1);
		max_cx = MAX(max_cx, r->cx + 1);
		max_cz = MAX(max_cz, r->cz + 1);
	}
	bounds.width = (guint)(max_cx - bounds.min_cx + 1);
	bounds.height = (guint)(max_cz - bounds.min_cz + 1);
	bounds.index = NULL;

	/*
	 * walls: steep triangles and (with the scene) its objects; overhead:
	 * every triangle, for the head room test
	 */
	hazard_map_init(&walls, &bounds);
	hazard_map_init(&overhead, &bounds);
	for (i = 0; i < steep->len; i++) {
		const gfloat *t;

		t = vertices + g_array_index(steep, guint, i);
		hazard_add_triangle(&walls, t, t + 3, t + 6);
	}
	for (i = 0; i + 9 <= n_floats; i += 9)
		hazard_add_triangle(&overhead, vertices + i, vertices + i + 3, vertices + i + 6);
	if (scene != NULL) {
		for (i = 0; i < lf_scene_get_object_count(scene); i++) {
			gfloat lo[3];
			gfloat hi[3];

			lf_scene_object_get_world_bounds(lf_scene_get_object(scene, i), lo, hi);
			hazard_add_box(&walls, lo[0], lo[2], hi[0], hi[2], lo[1], hi[1]);
		}
	}

	/* --- 2. merge: the highest raw sample of a cluster stands for it --- */
	candidates = g_array_new(FALSE, FALSE, sizeof(Sample));
	for (i = 0; i < raw->len; i++) {
		const RawSample *r;
		gfloat top;
		Sample sample;
		guint k;

		r = &g_array_index(raw, RawSample, i);
		top = r->y;
		while (i + 1 < raw->len) {
			const RawSample *next;

			next = &g_array_index(raw, RawSample, i + 1);
			if (next->cx != r->cx || next->cz != r->cz || next->y - top > MERGE_DISTANCE)
				break;
			top = next->y;
			i++;
		}
		memset(&sample, 0, sizeof(sample));
		sample.cx = r->cx;
		sample.cz = r->cz;
		sample.y = top;
		for (k = 0; k < 8; k++)
			sample.next[k] = -1;
		g_array_append_val(candidates, sample);
	}

	/* the grid's containers are replaced from here on; keep the old ones */
	old_samples = self->samples;
	old_columns = self->columns;
	old_objects = self->object_links;
	self->samples = candidates;

	/*
	 * --- 3. head room: a ray (on the workers) only where some triangle
	 * reaches into the head room band of the cell ---
	 */
	jobs = g_array_new(FALSE, FALSE, sizeof(Job));
	g_array_set_size(jobs, candidates->len);
	for (i = 0; i < candidates->len; i++) {
		const Sample *sample;
		Job *job;

		sample = &g_array_index(candidates, Sample, i);
		job = &g_array_index(jobs, Job, i);
		memset(job, 0, sizeof(*job));
		job->i = (gint32)i;
		job->j = -1;
		if (!hazard_overlaps(&overhead, sample->cx, sample->cz, sample->y + FLOOR_LIFT,
		                     sample->y + LF_NAV_GRID_CLEARANCE - FLOOR_LIFT)) {
			job->ok = TRUE;
			job->done = TRUE;
		}
	}
	run_jobs(self, collision, jobs);
	kept = g_array_new(FALSE, FALSE, sizeof(Sample));
	for (i = 0; i < candidates->len; i++) {
		if (g_array_index(jobs, Job, i).ok)
			g_array_append_val(kept, g_array_index(candidates, Sample, i));
	}
	g_array_unref(candidates);
	self->samples = kept;
	hazard_map_clear(&overhead);
	if (kept->len == 0) {
		g_array_unref(kept);
		self->samples = old_samples;
		hazard_map_clear(&walls);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: no walkable floor with head room");
		return FALSE;
	}

	/* --- the column index (samples stay sorted by cx, cz, y) --- */
	cell_map_init(&self->columns, bounds.min_cx, bounds.min_cz, max_cx, max_cz);
	for (i = 0; i < kept->len; i++) {
		const Sample *sample;
		gint32 *entry;

		sample = &g_array_index(kept, Sample, i);
		entry = cell_map_at(&self->columns, sample->cx, sample->cz);
		if (*entry < 0)
			*entry = (gint32)i;
	}
	self->object_links = g_hash_table_new_full(key_hash, key_equal, g_free, g_free);
	self->n_links = 0;
	self->n_object_links = 0;

	/*
	 * --- 4. links: orthogonal first, then diagonals (which need them);
	 * without the scene its objects are unknown and every link is
	 * tested ---
	 */
	self->hazards = scene != NULL ? &walls : NULL;
	link_pass(self, collision, 0, 2);
	link_pass(self, collision, 1, 3);
	self->hazards = NULL;
	hazard_map_clear(&walls);

	/* --- 5. wall samples and regions --- */
	for (i = 0; i < self->samples->len; i++) {
		Sample *sample;

		sample = &g_array_index(self->samples, Sample, i);
		sample->wall = 0;
		for (d = 0; d < 8; d += 2) {
			if ((sample->links & (1u << d)) == 0)
				sample->wall = 1;
		}
	}
	label_regions(self);
	g_array_unref(old_samples);
	g_free(old_columns.index);
	g_hash_table_unref(old_objects);
	free_scratch(self);
	g_set_weak_pointer(&self->collision, collision);
	self->bake_seconds = (gdouble)(g_get_monotonic_time() - started) / (gdouble)G_USEC_PER_SEC;
	return TRUE;
}

guint
lf_nav_grid_get_sample_count(LfNavGrid *self)
{
	g_return_val_if_fail(LF_IS_NAV_GRID(self), 0);

	return self->samples->len;
}

guint
lf_nav_grid_get_link_count(LfNavGrid *self)
{
	g_return_val_if_fail(LF_IS_NAV_GRID(self), 0);

	return self->n_links;
}

guint
lf_nav_grid_get_door_link_count(LfNavGrid *self)
{
	g_return_val_if_fail(LF_IS_NAV_GRID(self), 0);

	return self->n_object_links;
}

gdouble
lf_nav_grid_get_bake_seconds(LfNavGrid *self)
{
	g_return_val_if_fail(LF_IS_NAV_GRID(self), 0.0);

	return self->bake_seconds;
}

/* ------------------------------------------------------------------ */
/* Queries                                                              */

/*
 * reachable_sample:
 * Whether a sample at @p can be walked to from @position: no static
 * wall on a ray at knee height between them (a sample inside a solid
 * wall's footprint, next to an enemy pressed against it, is not).
 * Without the collision world every sample is reachable.
 */
static gboolean
reachable_sample(
	LfNavGrid    *self,
	const gfloat *position,
	const gfloat *p
){
	gfloat from[3];
	gfloat to[3];
	guint64 object;

	if (self->collision == NULL)
		return TRUE;
	from[0] = position[0];
	from[1] = p[1];
	from[2] = position[2];
	to[0] = p[0];
	to[1] = p[1];
	to[2] = p[2];
	return link_ray(self->collision, from, to, &object);
}

/*
 * project_index:
 * The sample under @position: its own cell first, then the cells
 * within two rings; the floor no higher than the climb above the feet
 * and no lower than PROJECT_DROP below, reachable from @position, the
 * nearest in 3D.
 */
static gint32
project_index(
	LfNavGrid    *self,
	const gfloat *position
){
	gint32 cx;
	gint32 cz;
	gint32 best;
	gfloat best_d;
	gint ring;

	if (self->samples->len == 0)
		return -1;
	cx = cell_of(position[0]);
	cz = cell_of(position[2]);
	best = -1;
	best_d = G_MAXFLOAT;
	for (ring = 0; ring <= 2 && best < 0; ring++) {
		gint dx;
		gint dz;

		for (dx = -ring; dx <= ring; dx++) {
			for (dz = -ring; dz <= ring; dz++) {
				guint first;
				guint count;
				guint i;

				if (MAX(ABS(dx), ABS(dz)) != ring)
					continue;
				if (!column_range(self, cx + dx, cz + dz, &first, &count))
					continue;
				for (i = first; i < first + count; i++) {
					const Sample *s;
					gfloat p[3];
					gfloat d;

					s = &g_array_index(self->samples, Sample, i);
					if (s->y > position[1] + LF_NAV_GRID_CLIMB ||
					    s->y < position[1] - PROJECT_DROP)
						continue;
					sample_position(s, p);
					d = (p[0] - position[0]) * (p[0] - position[0]) +
					    (p[1] - position[1]) * (p[1] - position[1]) +
					    (p[2] - position[2]) * (p[2] - position[2]);
					if (d < best_d && reachable_sample(self, position, p)) {
						best_d = d;
						best = (gint32)i;
					}
				}
			}
		}
	}
	return best;
}

gboolean
lf_nav_grid_project(
	LfNavGrid    *self,
	const gfloat *position,
	gfloat       *out
){
	gint32 index;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	index = project_index(self, position);
	if (index < 0)
		return FALSE;
	if (out != NULL)
		sample_position(&g_array_index(self->samples, Sample, index), out);
	return TRUE;
}

/*
 * lf_nav_grid_project_near:
 * project_index()'s rule over rings out to @radius, keeping only
 * samples of @from's region; the nearest (flat) wins.
 */
gboolean
lf_nav_grid_project_near(
	LfNavGrid    *self,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
){
	gint32 cx;
	gint32 cz;
	gint32 from_index;
	gint32 best;
	gfloat best_d;
	gint rings;
	gint ring;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (self->samples->len == 0 || !(radius >= 0.0f))
		return FALSE;
	from_index = from != NULL ? project_index(self, from) : -1;
	if (from != NULL && from_index < 0)
		return FALSE;
	cx = cell_of(position[0]);
	cz = cell_of(position[2]);
	rings = (gint)ceilf(radius / LF_NAV_GRID_CELL_SIZE);
	best = -1;
	best_d = G_MAXFLOAT;
	for (ring = 0; ring <= rings; ring++) {
		gint dx;
		gint dz;

		/* a ring's samples are all farther than the best of the ring inside */
		if (best >= 0 && (gfloat)(ring - 1) * LF_NAV_GRID_CELL_SIZE > sqrtf(best_d))
			break;
		for (dx = -ring; dx <= ring; dx++) {
			for (dz = -ring; dz <= ring; dz++) {
				guint first;
				guint count;
				guint i;

				if (MAX(ABS(dx), ABS(dz)) != ring)
					continue;
				if (!column_range(self, cx + dx, cz + dz, &first, &count))
					continue;
				for (i = first; i < first + count; i++) {
					const Sample *s;
					gfloat p[3];
					gfloat d;

					s = &g_array_index(self->samples, Sample, i);
					if (s->y > position[1] + LF_NAV_GRID_CLIMB || s->y < position[1] - PROJECT_DROP)
						continue;
					if (from_index >= 0 &&
					    s->region != g_array_index(self->samples, Sample, from_index).region)
						continue;
					sample_position(s, p);
					d = (p[0] - position[0]) * (p[0] - position[0]) +
					    (p[2] - position[2]) * (p[2] - position[2]);
					if (d <= radius * radius && d < best_d) {
						best = (gint32)i;
						best_d = d;
					}
				}
			}
		}
	}
	if (best < 0)
		return FALSE;
	if (out != NULL)
		sample_position(&g_array_index(self->samples, Sample, best), out);
	return TRUE;
}

guint
lf_nav_grid_get_region(
	LfNavGrid    *self,
	const gfloat *position
){
	gint32 index;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	index = project_index(self, position);
	if (index < 0)
		return 0;
	return (guint)g_array_index(self->samples, Sample, index).region;
}

gboolean
lf_nav_grid_is_connected(
	LfNavGrid    *self,
	const gfloat *a,
	const gfloat *b
){
	gint32 i;
	gint32 j;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), FALSE);
	g_return_val_if_fail(a != NULL && b != NULL, FALSE);

	i = project_index(self, a);
	j = project_index(self, b);
	return i >= 0 && j >= 0 &&
	       g_array_index(self->samples, Sample, i).region ==
	       g_array_index(self->samples, Sample, j).region;
}

/* --- binary heap of (f, index), smallest f first --- */

static void
heap_push(
	GArray *heap,
	gfloat  f,
	gint32  index
){
	HeapEntry entry;
	guint at;

	entry.f = f;
	entry.index = index;
	g_array_append_val(heap, entry);
	at = heap->len - 1;
	while (at > 0) {
		guint up;
		HeapEntry swap;

		up = (at - 1) / 2;
		if (g_array_index(heap, HeapEntry, up).f <= g_array_index(heap, HeapEntry, at).f)
			break;
		swap = g_array_index(heap, HeapEntry, up);
		g_array_index(heap, HeapEntry, up) = g_array_index(heap, HeapEntry, at);
		g_array_index(heap, HeapEntry, at) = swap;
		at = up;
	}
}

static HeapEntry
heap_pop(GArray *heap)
{
	HeapEntry top;
	guint at;

	top = g_array_index(heap, HeapEntry, 0);
	g_array_index(heap, HeapEntry, 0) = g_array_index(heap, HeapEntry, heap->len - 1);
	g_array_set_size(heap, heap->len - 1);
	at = 0;
	for (;;) {
		guint left;
		guint right;
		guint smallest;
		HeapEntry swap;

		left = at * 2 + 1;
		right = left + 1;
		smallest = at;
		if (left < heap->len &&
		    g_array_index(heap, HeapEntry, left).f < g_array_index(heap, HeapEntry, smallest).f)
			smallest = left;
		if (right < heap->len &&
		    g_array_index(heap, HeapEntry, right).f < g_array_index(heap, HeapEntry, smallest).f)
			smallest = right;
		if (smallest == at)
			break;
		swap = g_array_index(heap, HeapEntry, smallest);
		g_array_index(heap, HeapEntry, smallest) = g_array_index(heap, HeapEntry, at);
		g_array_index(heap, HeapEntry, at) = swap;
		at = smallest;
	}
	return top;
}

/* octile distance in metres plus the height difference */
static gfloat
heuristic(
	const Sample *a,
	const Sample *b
){
	gfloat dx;
	gfloat dz;

	dx = (gfloat)ABS(a->cx - b->cx);
	dz = (gfloat)ABS(a->cz - b->cz);
	return (MAX(dx, dz) + (G_SQRT2 - 1.0f) * MIN(dx, dz)) * LF_NAV_GRID_CELL_SIZE +
	       fabsf(a->y - b->y);
}

/* makes the scratch arrays fit and starts a new generation */
static void
begin_search(LfNavGrid *self)
{
	if (self->stamp == NULL) {
		self->stamp = g_new0(guint32, self->samples->len);
		self->cost = g_new(gfloat, self->samples->len);
		self->parent = g_new(gint32, self->samples->len);
		self->closed = g_new(guint8, self->samples->len);
		self->generation = 0;
	}
	self->generation++;
	if (self->generation == 0) {
		/* wrapped: forget every stamp */
		memset(self->stamp, 0, sizeof(guint32) * self->samples->len);
		self->generation = 1;
	}
	g_array_set_size(self->heap, 0);
}

/* touches a sample in this generation */
static void
visit(
	LfNavGrid *self,
	gint32     index
){
	if (self->stamp[index] != self->generation) {
		self->stamp[index] = self->generation;
		self->cost[index] = G_MAXFLOAT;
		self->parent[index] = -1;
		self->closed[index] = 0;
	}
}

/*
 * segment_walkable:
 * Straightening: the straight line from @a to @b stays over samples
 * at the interpolated height (every half cell) and no ray at knee
 * height between them meets anything.
 */
static gboolean
segment_walkable(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	const gfloat     *a,
	const gfloat     *b
){
	gfloat length;
	guint steps;
	guint k;

	length = sqrtf((b[0] - a[0]) * (b[0] - a[0]) + (b[2] - a[2]) * (b[2] - a[2]));
	steps = (guint)ceilf(length / (LF_NAV_GRID_CELL_SIZE * 0.5f));
	for (k = 1; k < steps; k++) {
		gfloat t;
		gfloat x;
		gfloat y;
		gfloat z;

		t = (gfloat)k / (gfloat)steps;
		x = a[0] + (b[0] - a[0]) * t;
		y = a[1] + (b[1] - a[1]) * t;
		z = a[2] + (b[2] - a[2]) * t;
		if (column_find(self, cell_of(x), cell_of(z), y, LF_NAV_GRID_CLIMB * 0.5f) < 0)
			return FALSE;
	}
	if (collision != NULL && length > 1e-4f) {
		gfloat side[2];
		gint k2;

		/* the centre line and both flanks of an enemy's capsule */
		side[0] = -(b[2] - a[2]) / length * LF_NAV_GRID_AGENT_RADIUS;
		side[1] = (b[0] - a[0]) / length * LF_NAV_GRID_AGENT_RADIUS;
		for (k2 = -1; k2 <= 1; k2++) {
			gfloat from[3];
			gfloat to[3];
			guint64 object;

			from[0] = a[0] + side[0] * (gfloat)k2;
			from[1] = a[1];
			from[2] = a[2] + side[1] * (gfloat)k2;
			to[0] = b[0] + side[0] * (gfloat)k2;
			to[1] = b[1];
			to[2] = b[2] + side[1] * (gfloat)k2;
			if (!link_ray(collision, from, to, &object) || object != LF_SCENE_OBJECT_LOAD_ID_NONE)
				return FALSE;
		}
	}
	return TRUE;
}

gfloat *
lf_nav_grid_find_path(
	LfNavGrid        *self,
	const gfloat     *start,
	const gfloat     *goal,
	guint             max_search,
	LfNavObjectFunc   object_func,
	gpointer          user_data,
	guint            *out_expanded,
	guint            *n_floats,
	GError          **error
){
	g_autoptr(GArray) chain = NULL;
	g_autoptr(GArray) points = NULL;
	g_autoptr(GArray) result = NULL;
	gint32 from;
	gint32 to;
	gint32 at;
	guint expanded;
	gboolean found;
	guint i;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), NULL);
	g_return_val_if_fail(start != NULL && goal != NULL, NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	*n_floats = 0;
	if (out_expanded != NULL)
		*out_expanded = 0;
	if (max_search == 0)
		max_search = LF_NAV_GRID_DEFAULT_SEARCH;

	/* --- the two ends --- */
	from = project_index(self, start);
	to = project_index(self, goal);
	if (from < 0 || to < 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: no walkable floor under an end of the path");
		return NULL;
	}
	if (g_array_index(self->samples, Sample, from).region !=
	    g_array_index(self->samples, Sample, to).region) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: the ends are not connected");
		return NULL;
	}

	/* --- A* --- */
	begin_search(self);
	visit(self, from);
	self->cost[from] = 0.0f;
	heap_push(self->heap, heuristic(&g_array_index(self->samples, Sample, from),
	                                &g_array_index(self->samples, Sample, to)), from);
	expanded = 0;
	found = FALSE;
	while (self->heap->len > 0) {
		const Sample *s;
		HeapEntry top;
		guint d;

		top = heap_pop(self->heap);
		if (self->closed[top.index])
			continue;   /* a stale heap entry */
		self->closed[top.index] = 1;
		if (top.index == to) {
			found = TRUE;
			break;
		}
		if (++expanded > max_search)
			break;
		s = &g_array_index(self->samples, Sample, top.index);
		for (d = 0; d < 8; d++) {
			const Sample *n;
			gint32 next;
			gfloat step;

			if ((s->links & (1u << d)) == 0)
				continue;
			next = s->next[d];
			step = ((d & 1u) != 0 ? G_SQRT2 : 1.0f) * LF_NAV_GRID_CELL_SIZE;
			if ((s->objects & (1u << d)) != 0) {
				if (object_func == NULL ||
				    !object_func(get_object_link(self, top.index, d), user_data))
					continue;
				step += OBJECT_COST;
			}
			visit(self, next);
			if (self->closed[next])
				continue;
			n = &g_array_index(self->samples, Sample, next);
			step += fabsf(n->y - s->y);
			if (n->wall)
				step += WALL_COST * LF_NAV_GRID_CELL_SIZE;
			if (self->cost[top.index] + step < self->cost[next]) {
				self->cost[next] = self->cost[top.index] + step;
				self->parent[next] = top.index;
				heap_push(self->heap, self->cost[next] +
				          heuristic(n, &g_array_index(self->samples, Sample, to)), next);
			}
			s = &g_array_index(self->samples, Sample, top.index);
		}
	}
	if (out_expanded != NULL)
		*out_expanded = expanded;
	if (!found) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "navigation: no path (%u samples searched)", expanded);
		return NULL;
	}

	/* --- the chain of samples, start to goal --- */
	chain = g_array_new(FALSE, FALSE, sizeof(gint32));
	for (at = to; at >= 0; at = self->parent[at]) {
		g_array_prepend_val(chain, at);
		if (at == from)
			break;
	}
	points = g_array_new(FALSE, FALSE, sizeof(gfloat) * 3);
	{
		gfloat p[3];

		p[0] = start[0];
		p[1] = g_array_index(self->samples, Sample, from).y;
		p[2] = start[2];
		g_array_append_vals(points, p, 1);
	}
	for (i = 1; i < chain->len; i++) {
		gfloat p[3];

		sample_position(&g_array_index(self->samples, Sample, g_array_index(chain, gint32, i)), p);
		g_array_append_vals(points, p, 1);
	}

	/*
	 * --- straightening: from each kept point jump to the farthest
	 * point (within the look-ahead) reachable in a straight line over
	 * ground and through no wall of the collision world baked against
	 * (without it, gone since, only neighbours are joined).  Object
	 * links are kept as corners: a straight line never crosses a door.
	 */
	result = g_array_new(FALSE, FALSE, sizeof(gfloat));
	i = 0;
	while (i + 1 < points->len) {
		const gfloat *a;
		guint best;
		guint j;

		a = (const gfloat *)(points->data + (gsize)i * sizeof(gfloat) * 3);
		best = i + 1;
		for (j = MIN(i + PULL_LOOKAHEAD, points->len - 1); j > i + 1; j--) {
			const gfloat *b;
			guint k;
			gboolean crosses_object;

			/* never straighten across an object link */
			crosses_object = FALSE;
			for (k = i + 1; k <= j && k < chain->len; k++) {
				const Sample *s;
				guint d;

				s = &g_array_index(self->samples, Sample, g_array_index(chain, gint32, k - 1));
				for (d = 0; d < 8; d++) {
					if ((s->objects & (1u << d)) != 0 &&
					    s->next[d] == g_array_index(chain, gint32, k))
						crosses_object = TRUE;
				}
			}
			if (crosses_object)
				continue;
			b = (const gfloat *)(points->data + (gsize)j * sizeof(gfloat) * 3);
			if (self->collision != NULL && segment_walkable(self, self->collision, a, b)) {
				best = j;
				break;
			}
		}
		g_array_append_vals(result, points->data + (gsize)best * sizeof(gfloat) * 3, 3);
		i = best;
	}
	if (result->len == 0) {
		/* start and goal share the sample */
		gfloat p[3];

		sample_position(&g_array_index(self->samples, Sample, to), p);
		g_array_append_vals(result, p, 3);
	}
	*n_floats = result->len;
	return (gfloat *)g_array_free(g_steal_pointer(&result), FALSE);
}

/*
 * lf_nav_grid_block:
 * The direction of the eight nearest the way to @toward; the link and
 * its reverse go (an object link's record stays, unused).
 */
gboolean
lf_nav_grid_block(
	LfNavGrid    *self,
	const gfloat *from,
	const gfloat *toward
){
	Sample *s;
	Sample *n;
	gfloat angle;
	gint32 index;
	guint d;
	guint back;

	g_return_val_if_fail(LF_IS_NAV_GRID(self), FALSE);
	g_return_val_if_fail(from != NULL && toward != NULL, FALSE);

	index = project_index(self, from);
	if (index < 0 || (fabsf(toward[0] - from[0]) < 1e-4f && fabsf(toward[2] - from[2]) < 1e-4f))
		return FALSE;
	/* directions are counter-clockwise from +X in steps of 45 degrees */
	angle = atan2f(toward[2] - from[2], toward[0] - from[0]);
	if (angle < 0.0f)
		angle += 2.0f * (gfloat)G_PI;
	d = (guint)floorf(angle / ((gfloat)G_PI / 4.0f) + 0.5f) % 8u;
	s = &g_array_index(self->samples, Sample, index);
	if ((s->links & (1u << d)) == 0)
		return FALSE;
	back = (d + 4u) % 8u;
	n = &g_array_index(self->samples, Sample, s->next[d]);
	n->links &= (guint8)~(1u << back);
	n->objects &= (guint8)~(1u << back);
	n->next[back] = -1;
	n->wall = 1;
	s->links &= (guint8)~(1u << d);
	s->objects &= (guint8)~(1u << d);
	s->next[d] = -1;
	s->wall = 1;
	if (self->n_links > 0)
		self->n_links--;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Attaching to a collision world                                       */

void
lf_nav_grid_attach(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	LfScene          *scene
){
	Attachment *attachment;

	g_return_if_fail(LF_IS_NAV_GRID(self));
	g_return_if_fail(LF_IS_COLLISION_WORLD(collision));
	g_return_if_fail(scene == NULL || LF_IS_SCENE(scene));

	attachment = g_new0(Attachment, 1);
	attachment->grid = (LfNavGrid *)g_object_ref(self);
	attachment->tied = scene != NULL;
	if (scene != NULL)
		g_set_weak_pointer(&attachment->scene, scene);
	g_object_set_data_full(G_OBJECT(collision), ATTACH_KEY, attachment, attachment_free);
}

LfNavGrid *
lf_nav_grid_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
){
	Attachment *attachment;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	attachment = (Attachment *)g_object_get_data(G_OBJECT(collision), ATTACH_KEY);
	if (attachment == NULL)
		return NULL;
	if (attachment->tied && scene != NULL && attachment->scene != scene)
		return NULL;
	return attachment->grid;
}

/*
 * lf_nav_grid_ensure_for_world:
 * Dungeons and interiors only; the bake runs once per scene (a
 * failure is remembered on the scene).
 */
LfNavGrid *
lf_nav_grid_ensure_for_world(
	LfWorld  *world,
	GError  **error
){
	g_autoptr(LfNavGrid) grid = NULL;
	LfCollisionWorld *collision;
	LfCollisionGeometry *geometry;
	LfNavGrid *found;
	LfScene *scene;
	LfSpace space;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	space = lf_world_get_space(world);
	if (space != LF_SPACE_DUNGEON && space != LF_SPACE_INTERIOR)
		return NULL;
	scene = lf_world_get_scene(world);
	collision = lf_world_get_collision(world);
	if (scene == NULL || collision == NULL)
		return NULL;
	found = lf_nav_grid_lookup(collision, scene);
	if (found != NULL)
		return found;
	if (g_object_get_data(G_OBJECT(scene), FAILED_KEY) != NULL)
		return NULL;

	geometry = lf_scene_get_collision_geometry(scene);
	grid = lf_nav_grid_new();
	if (geometry == NULL || !lf_nav_grid_bake(grid, geometry, collision, scene, error)) {
		g_object_set_data(G_OBJECT(scene), FAILED_KEY, GINT_TO_POINTER(1));
		return NULL;
	}
	g_debug("navigation: baked %u samples, %u links (%u through doors) in %.3f s",
	        lf_nav_grid_get_sample_count(grid), lf_nav_grid_get_link_count(grid),
	        lf_nav_grid_get_door_link_count(grid), lf_nav_grid_get_bake_seconds(grid));
	lf_nav_grid_attach(grid, collision, scene);
	return grid;
}

/*
 * lf_nav_grid_forget_for_world:
 * Removes the collision world's attachment and a remembered failure.
 */
void
lf_nav_grid_forget_for_world(LfWorld *world)
{
	LfCollisionWorld *collision;
	LfScene *scene;

	g_return_if_fail(LF_IS_WORLD(world));

	collision = lf_world_get_collision(world);
	scene = lf_world_get_scene(world);
	if (collision != NULL)
		g_object_set_data(G_OBJECT(collision), ATTACH_KEY, NULL);
	if (scene != NULL)
		g_object_set_data(G_OBJECT(scene), FAILED_KEY, NULL);
}

/* ------------------------------------------------------------------ */
/* LfNavigator (M12)                                                    */

static LfNavigatorKind
grid_get_kind(LfNavigator *self)
{
	(void)self;
	return LF_NAVIGATOR_KIND_GRID;
}

static guint
grid_get_node_count(LfNavigator *self)
{
	return lf_nav_grid_get_sample_count(LF_NAV_GRID(self));
}

static gdouble
grid_get_bake_seconds(LfNavigator *self)
{
	return lf_nav_grid_get_bake_seconds(LF_NAV_GRID(self));
}

static gboolean
grid_project(
	LfNavigator  *self,
	const gfloat *position,
	gfloat       *out
){
	return lf_nav_grid_project(LF_NAV_GRID(self), position, out);
}

static gboolean
grid_project_near(
	LfNavigator  *self,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
){
	return lf_nav_grid_project_near(LF_NAV_GRID(self), position, from, radius, out);
}

static guint
grid_get_region(
	LfNavigator  *self,
	const gfloat *position
){
	return lf_nav_grid_get_region(LF_NAV_GRID(self), position);
}

static gfloat *
grid_find_path(
	LfNavigator      *self,
	const gfloat     *start,
	const gfloat     *goal,
	guint             max_search,
	LfNavObjectFunc   object_func,
	gpointer          user_data,
	guint            *out_expanded,
	guint            *n_floats,
	GError          **error
){
	return lf_nav_grid_find_path(LF_NAV_GRID(self), start, goal, max_search, object_func, user_data,
	                             out_expanded, n_floats, error);
}

static gboolean
grid_block(
	LfNavigator  *self,
	const gfloat *from,
	const gfloat *toward
){
	return lf_nav_grid_block(LF_NAV_GRID(self), from, toward);
}

static void
lf_nav_grid_navigator_init(LfNavigatorInterface *iface)
{
	iface->get_kind = grid_get_kind;
	iface->get_node_count = grid_get_node_count;
	iface->get_bake_seconds = grid_get_bake_seconds;
	iface->project = grid_project;
	iface->project_near = grid_project_near;
	iface->get_region = grid_get_region;
	iface->find_path = grid_find_path;
	iface->block = grid_block;
}
