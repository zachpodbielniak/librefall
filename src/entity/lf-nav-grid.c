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

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* samples of one column closer than this are one floor */
#define MERGE_DISTANCE (0.15f)

/* the clearance ray starts this far above the floor */
#define FLOOR_LIFT (0.05f)

/* extra cost of a sample beside a wall, in cells */
#define WALL_COST (0.35f)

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

struct _LfNavGrid {
	GObject     parent_instance;

	GArray     *samples;        /* Sample, sorted by cx, cz, y */
	GHashTable *columns;        /* packed (cx, cz) -> first sample + 1 */
	GHashTable *object_links;   /* sample * 8 + d -> guint64 load id */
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

G_DEFINE_FINAL_TYPE(LfNavGrid, lf_nav_grid, G_TYPE_OBJECT)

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
	g_hash_table_unref(self->columns);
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
	self->columns = g_hash_table_new_full(key_hash, key_equal, g_free, NULL);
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

static gint64
pack_cell(
	gint32 cx,
	gint32 cz
){
	return (gint64)(((guint64)(guint32)cx << 32) | (guint64)(guint32)cz);
}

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

/* first sample of a column and the count, FALSE for an empty column */
static gboolean
column_range(
	LfNavGrid *self,
	gint32     cx,
	gint32     cz,
	guint     *out_first,
	guint     *out_count
){
	gpointer value;
	gint64 key;
	guint first;
	guint i;

	key = pack_cell(cx, cz);
	value = g_hash_table_lookup(self->columns, &key);
	if (value == NULL)
		return FALSE;
	first = GPOINTER_TO_UINT(value) - 1;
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

/*
 * rasterise:
 * Appends a raw sample for every cell centre inside the walkable
 * triangle (a, b, c) in the XZ plane, at the triangle's height there.
 */
static void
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
		return;

	/* --- the cells its bounds cover --- */
	area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
	if (fabsf(area) < 1e-8f)
		return;
	min_x = MIN(a[0], MIN(b[0], c[0]));
	max_x = MAX(a[0], MAX(b[0], c[0]));
	min_z = MIN(a[2], MIN(b[2], c[2]));
	max_z = MAX(a[2], MAX(b[2], c[2]));
	cx0 = (gint32)ceilf(min_x / LF_NAV_GRID_CELL_SIZE - 0.5f);
	cx1 = (gint32)floorf(max_x / LF_NAV_GRID_CELL_SIZE - 0.5f);
	cz0 = (gint32)ceilf(min_z / LF_NAV_GRID_CELL_SIZE - 0.5f);
	cz1 = (gint32)floorf(max_z / LF_NAV_GRID_CELL_SIZE - 0.5f);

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
			if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f)
				continue;
			sample.cx = cx;
			sample.cz = cz;
			sample.y = w0 * a[1] + w1 * b[1] + w2 * c[1];
			g_array_append_val(raw, sample);
		}
	}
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

		if (!lf_collision_world_raycast(collision, origin, direction, length, &hit))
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

/*
 * link_samples:
 * Tries the link from sample @i in direction @d (0 .. 3; the reverse
 * link is set on the neighbour too).  Diagonals need both orthogonal
 * links of @i.
 */
static void
link_samples(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	gint32            i,
	guint             d
){
	Sample *s;
	Sample *n;
	gfloat a[3];
	gfloat b[3];
	guint64 object;
	gint32 j;
	guint back;

	s = &g_array_index(self->samples, Sample, i);
	if ((d & 1u) != 0) {
		guint left;
		guint right;

		left = (d + 7u) % 8u;
		right = (d + 1u) % 8u;
		if ((s->links & (1u << left)) == 0 || (s->links & (1u << right)) == 0)
			return;
	}
	j = column_find(self, s->cx + dir_x[d], s->cz + dir_z[d], s->y, LF_NAV_GRID_CLIMB);
	if (j < 0)
		return;
	sample_position(s, a);
	sample_position(&g_array_index(self->samples, Sample, j), b);
	if (!link_ray(collision, a, b, &object))
		return;

	/* --- both ways --- */
	back = (d + 4u) % 8u;
	s = &g_array_index(self->samples, Sample, i);
	n = &g_array_index(self->samples, Sample, j);
	s->links |= (guint8)(1u << d);
	n->links |= (guint8)(1u << back);
	s->next[d] = j;
	n->next[back] = i;
	self->n_links++;
	if (object != LF_SCENE_OBJECT_LOAD_ID_NONE) {
		s->objects |= (guint8)(1u << d);
		n->objects |= (guint8)(1u << back);
		set_object_link(self, i, d, object);
		set_object_link(self, j, back, object);
		self->n_object_links++;
	}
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
 * lf_nav_grid_bake:
 * The five steps of the file comment.  Everything is built into fresh
 * containers and swapped in at the end, so a failure keeps the old
 * grid.
 */
gboolean
lf_nav_grid_bake(
	LfNavGrid            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	GError              **error
){
	g_autoptr(GArray) raw = NULL;
	g_autoptr(GArray) samples = NULL;
	g_autoptr(GHashTable) columns = NULL;
	g_autoptr(GHashTable) object_links = NULL;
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
	min_up = cosf(LF_NAV_GRID_MAX_SLOPE * (gfloat)G_PI / 180.0f);
	for (i = 0; i + 9 <= n_floats; i += 9) {
		guint triangle;

		triangle = i / 9;
		if (tags != NULL && triangle < n_tags && tags[triangle] == LF_COLLISION_TAG_WATER)
			continue;
		rasterise(raw, vertices + i, vertices + i + 3, vertices + i + 6, min_up);
	}
	g_array_sort(raw, compare_raw);

	/* --- 2. merge, 3. clearance and roof --- */
	samples = g_array_new(FALSE, FALSE, sizeof(Sample));
	for (i = 0; i < raw->len; i++) {
		const RawSample *r;
		LfCollisionHit hit;
		gfloat origin[3];
		gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat top;
		Sample s;
		guint k;

		r = &g_array_index(raw, RawSample, i);
		/* the highest raw sample of a cluster stands for it */
		top = r->y;
		while (i + 1 < raw->len) {
			const RawSample *next;

			next = &g_array_index(raw, RawSample, i + 1);
			if (next->cx != r->cx || next->cz != r->cz || next->y - top > MERGE_DISTANCE)
				break;
			top = next->y;
			i++;
		}
		origin[0] = centre_of(r->cx);
		origin[1] = top + FLOOR_LIFT;
		origin[2] = centre_of(r->cz);
		if (!lf_collision_world_raycast(collision, origin, up, LF_NAV_GRID_ROOF, &hit))
			continue;
		if (hit.distance < LF_NAV_GRID_CLEARANCE - FLOOR_LIFT &&
		    hit.object_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
			continue;
		memset(&s, 0, sizeof(s));
		s.cx = r->cx;
		s.cz = r->cz;
		s.y = top;
		for (k = 0; k < 8; k++)
			s.next[k] = -1;
		g_array_append_val(samples, s);
	}
	if (samples->len == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation: no walkable floor with head room");
		return FALSE;
	}

	/* --- the column index (samples stay sorted by cx, cz, y) --- */
	columns = g_hash_table_new_full(key_hash, key_equal, g_free, NULL);
	for (i = 0; i < samples->len; i++) {
		const Sample *s;
		gint64 *key;

		s = &g_array_index(samples, Sample, i);
		if (i > 0 && g_array_index(samples, Sample, i - 1).cx == s->cx &&
		    g_array_index(samples, Sample, i - 1).cz == s->cz)
			continue;
		key = g_new(gint64, 1);
		*key = pack_cell(s->cx, s->cz);
		g_hash_table_insert(columns, key, GUINT_TO_POINTER(i + 1));
	}
	object_links = g_hash_table_new_full(key_hash, key_equal, g_free, g_free);

	/* the links below work on the grid's own containers; nothing can
	 * fail from here on */
	{
		GArray *old_samples;
		GHashTable *old_columns;
		GHashTable *old_objects;

		old_samples = self->samples;
		old_columns = self->columns;
		old_objects = self->object_links;
		self->samples = g_steal_pointer(&samples);
		self->columns = g_steal_pointer(&columns);
		self->object_links = g_steal_pointer(&object_links);
		self->n_links = 0;
		self->n_object_links = 0;

		/* --- 4. links: orthogonal first, then diagonals --- */
		for (i = 0; i < self->samples->len; i++) {
			link_samples(self, collision, (gint32)i, 0);
			link_samples(self, collision, (gint32)i, 2);
		}
		for (i = 0; i < self->samples->len; i++) {
			link_samples(self, collision, (gint32)i, 1);
			link_samples(self, collision, (gint32)i, 3);
		}

		/* --- 5. wall samples and regions --- */
		for (i = 0; i < self->samples->len; i++) {
			Sample *s;

			s = &g_array_index(self->samples, Sample, i);
			s->wall = 0;
			for (d = 0; d < 8; d += 2) {
				if ((s->links & (1u << d)) == 0)
					s->wall = 1;
			}
		}
		label_regions(self);

		g_array_unref(old_samples);
		g_hash_table_unref(old_columns);
		g_hash_table_unref(old_objects);
	}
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
	if (collision != NULL) {
		guint64 object;

		if (!link_ray(collision, a, b, &object) || object != LF_SCENE_OBJECT_LOAD_ID_NONE)
			return FALSE;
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
	if (geometry == NULL || !lf_nav_grid_bake(grid, geometry, collision, error)) {
		g_object_set_data(G_OBJECT(scene), FAILED_KEY, GINT_TO_POINTER(1));
		return NULL;
	}
	g_debug("navigation: baked %u samples, %u links (%u through doors) in %.3f s",
	        lf_nav_grid_get_sample_count(grid), lf_nav_grid_get_link_count(grid),
	        lf_nav_grid_get_door_link_count(grid), lf_nav_grid_get_bake_seconds(grid));
	lf_nav_grid_attach(grid, collision, scene);
	return grid;
}
