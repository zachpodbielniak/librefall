/*
 * lf-automap-geometry.c - the level geometry an automap reveals and draws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity) copies the
 * dungeon's models onto an "Automap" layer and reveals them one model
 * at a time (Assets/Scripts/Game/Automap.cs,
 * CreateDungeonGeometryForAutomap).  librefall's builders do not keep
 * model boundaries, so the collision sink (the drawn surfaces, already
 * in engine space) is cut into segments instead: the cell of each
 * triangle's centroid, then corner-sharing pieces inside a cell
 * (union-find over corners quantised to a centimetre).  Action models
 * and doors keep one segment each.  Ray casts use libregnum's
 * LrgCollisionMesh with the segment index as the triangle tag.
 */

#include "automap/lf-automap-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* corners closer than this (metres) are the same corner */
#define CORNER_QUANTUM (0.01f)

/* |normal.y| above this is a floor (45 degrees) */
#define FLOOR_NORMAL_Y (0.7071f)

G_DEFINE_ENUM_TYPE(LfAutomapSurface, lf_automap_surface,
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_SURFACE_FLOOR, "floor"),
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_SURFACE_WALL, "wall"),
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_SURFACE_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_SURFACE_WATER, "water"),
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_SURFACE_LADDER, "ladder"))

/* bounds of one segment */
typedef struct {
	gfloat   min[3];
	gfloat   max[3];
	gboolean empty;
} SegmentInfo;

struct _LfAutomapGeometry {
	GObject           parent_instance;

	GArray           *vertices;   /* gfloat, nine per triangle */
	GArray           *surfaces;   /* guint8 per triangle */
	GArray           *segments;   /* guint32 per triangle */
	GArray           *info;       /* SegmentInfo per segment */

	LrgCollisionMesh *mesh;       /* built lazily, NULL when stale */
};

G_DEFINE_FINAL_TYPE(LfAutomapGeometry, lf_automap_geometry, G_TYPE_OBJECT)

static void
lf_automap_geometry_finalize(GObject *object)
{
	LfAutomapGeometry *self;

	self = LF_AUTOMAP_GEOMETRY(object);
	g_array_unref(self->vertices);
	g_array_unref(self->surfaces);
	g_array_unref(self->segments);
	g_array_unref(self->info);
	g_clear_object(&self->mesh);

	G_OBJECT_CLASS(lf_automap_geometry_parent_class)->finalize(object);
}

static void
lf_automap_geometry_class_init(LfAutomapGeometryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_automap_geometry_finalize;
}

static void
lf_automap_geometry_init(LfAutomapGeometry *self)
{
	self->vertices = g_array_new(FALSE, FALSE, sizeof(gfloat));
	self->surfaces = g_array_new(FALSE, FALSE, sizeof(guint8));
	self->segments = g_array_new(FALSE, FALSE, sizeof(guint32));
	self->info = g_array_new(FALSE, FALSE, sizeof(SegmentInfo));
}

/* --- classification --- */

/*
 * lf_automap_surface_classify:
 * The geometric normal's vertical share decides; its sign is ignored
 * because classic winding (mirrored into engine space) is unreliable.
 */
LfAutomapSurface
lf_automap_surface_classify(
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	gfloat u[3];
	gfloat v[3];
	gfloat n[3];
	gfloat length;
	guint i;

	g_return_val_if_fail(a != NULL && b != NULL && c != NULL, LF_AUTOMAP_SURFACE_WALL);

	for (i = 0; i < 3; i++) {
		u[i] = b[i] - a[i];
		v[i] = c[i] - a[i];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 1e-12f))
		return LF_AUTOMAP_SURFACE_WALL;
	return fabsf(n[1]) / length >= FLOOR_NORMAL_Y ? LF_AUTOMAP_SURFACE_FLOOR
	                                              : LF_AUTOMAP_SURFACE_WALL;
}

/* --- construction --- */

LfAutomapGeometry *
lf_automap_geometry_new(void)
{
	return (LfAutomapGeometry *)g_object_new(LF_TYPE_AUTOMAP_GEOMETRY, NULL);
}

guint
lf_automap_geometry_new_segment(LfAutomapGeometry *self)
{
	SegmentInfo info;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), LF_AUTOMAP_SEGMENT_NONE);

	memset(&info, 0, sizeof(info));
	info.empty = TRUE;
	g_array_append_val(self->info, info);
	return self->info->len - 1;
}

/* grows a segment's bounds by one corner */
static void
segment_include(
	SegmentInfo  *info,
	const gfloat *p
){
	guint i;

	if (info->empty) {
		memcpy(info->min, p, sizeof(info->min));
		memcpy(info->max, p, sizeof(info->max));
		info->empty = FALSE;
		return;
	}
	for (i = 0; i < 3; i++) {
		info->min[i] = MIN(info->min[i], p[i]);
		info->max[i] = MAX(info->max[i], p[i]);
	}
}

/* every coordinate of the corners is finite */
static gboolean
corners_finite(
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	guint i;

	for (i = 0; i < 3; i++) {
		if (!isfinite(a[i]) || !isfinite(b[i]) || !isfinite(c[i]))
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_automap_geometry_add_triangle(
	LfAutomapGeometry *self,
	guint              segment,
	const gfloat      *a,
	const gfloat      *b,
	const gfloat      *c,
	LfAutomapSurface   surface
){
	SegmentInfo *info;
	guint32 seg;
	guint8 kind;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), FALSE);
	g_return_val_if_fail(a != NULL && b != NULL && c != NULL, FALSE);
	g_return_val_if_fail(segment < self->info->len, FALSE);

	if (!corners_finite(a, b, c)) {
		g_warning("automap: a triangle with a non-finite corner was skipped");
		return FALSE;
	}

	g_array_append_vals(self->vertices, a, 3);
	g_array_append_vals(self->vertices, b, 3);
	g_array_append_vals(self->vertices, c, 3);
	kind = (guint8)surface;
	g_array_append_val(self->surfaces, kind);
	seg = (guint32)segment;
	g_array_append_val(self->segments, seg);

	info = &g_array_index(self->info, SegmentInfo, segment);
	segment_include(info, a);
	segment_include(info, b);
	segment_include(info, c);

	/* the hierarchy is rebuilt on the next ray cast */
	g_clear_object(&self->mesh);
	return TRUE;
}

/* --- segmentation of a collision sink --- */

/* a corner quantised to CORNER_QUANTUM inside one cell */
typedef struct {
	gint32 cell[3];
	gint32 q[3];
} CornerKey;

static guint
corner_key_hash(gconstpointer data)
{
	const CornerKey *key;
	guint h;
	guint i;

	key = (const CornerKey *)data;
	h = 2166136261u;
	for (i = 0; i < 3; i++) {
		h = (h ^ (guint)key->cell[i]) * 16777619u;
		h = (h ^ (guint)key->q[i]) * 16777619u;
	}
	return h;
}

static gboolean
corner_key_equal(
	gconstpointer a,
	gconstpointer b
){
	return memcmp(a, b, sizeof(CornerKey)) == 0;
}

/* union-find root with path halving */
static guint
uf_find(
	guint *parent,
	guint  i
){
	while (parent[i] != i) {
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

/* joins two sets; the smaller index stays root (deterministic) */
static void
uf_union(
	guint *parent,
	guint  a,
	guint  b
){
	a = uf_find(parent, a);
	b = uf_find(parent, b);
	if (a == b)
		return;
	if (a < b)
		parent[b] = a;
	else
		parent[a] = b;
}

/* the cell of a triangle's centroid */
static void
triangle_cell(
	const gfloat *t,
	gfloat        cell_size,
	gint32       *cell
){
	guint i;

	for (i = 0; i < 3; i++) {
		gfloat centroid;

		centroid = (t[i] + t[3 + i] + t[6 + i]) / 3.0f;
		cell[i] = (gint32)floorf(centroid / cell_size);
	}
}

/* the surface of a collision triangle by its tag, then its shape */
static LfAutomapSurface
collision_surface(
	const gfloat *t,
	guint32       tag
){
	if (tag == LF_COLLISION_TAG_WATER)
		return LF_AUTOMAP_SURFACE_WATER;
	if (tag == LF_COLLISION_TAG_LADDER)
		return LF_AUTOMAP_SURFACE_LADDER;
	return lf_automap_surface_classify(t, t + 3, t + 6);
}

/*
 * lf_automap_geometry_add_collision:
 * Pass 1 unites triangles sharing a quantised corner inside the same
 * cell; pass 2 numbers the roots in triangle order and appends.
 */
guint
lf_automap_geometry_add_collision(
	LfAutomapGeometry   *self,
	LfCollisionGeometry *collision,
	gfloat               cell_size
){
	g_autoptr(GHashTable) corners = NULL;
	g_autofree guint *parent = NULL;
	g_autofree guint *segment_of_root = NULL;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint n;
	guint i;
	guint added;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), 0);
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(collision), 0);
	g_return_val_if_fail(cell_size > 0.0f, 0);

	vertices = lf_collision_geometry_get_vertices(collision, &n_floats);
	tags = lf_collision_geometry_get_tags(collision, &n_tags);
	n = n_floats / 9u;
	if (n == 0)
		return 0;

	/* --- pass 1: corner sharing inside a cell --- */
	parent = g_new(guint, n);
	for (i = 0; i < n; i++)
		parent[i] = i;
	corners = g_hash_table_new_full(corner_key_hash, corner_key_equal, g_free, NULL);
	for (i = 0; i < n; i++) {
		const gfloat *t;
		gint32 cell[3];
		guint c;

		t = vertices + (gsize)i * 9u;
		if (!corners_finite(t, t + 3, t + 6))
			continue;
		triangle_cell(t, cell_size, cell);
		for (c = 0; c < 3; c++) {
			CornerKey key;
			gpointer found;
			guint k;

			memcpy(key.cell, cell, sizeof(key.cell));
			for (k = 0; k < 3; k++)
				key.q[k] = (gint32)lroundf(t[c * 3 + k] / CORNER_QUANTUM);
			found = g_hash_table_lookup(corners, &key);
			if (found != NULL) {
				uf_union(parent, i, GPOINTER_TO_UINT(found) - 1u);
			} else {
				CornerKey *stored;

				stored = g_new(CornerKey, 1);
				*stored = key;
				g_hash_table_insert(corners, stored, GUINT_TO_POINTER(i + 1u));
			}
		}
	}

	/* --- pass 2: number the segments in triangle order, append --- */
	segment_of_root = g_new(guint, n);
	for (i = 0; i < n; i++)
		segment_of_root[i] = LF_AUTOMAP_SEGMENT_NONE;
	added = 0;
	for (i = 0; i < n; i++) {
		const gfloat *t;
		guint root;
		guint32 tag;

		t = vertices + (gsize)i * 9u;
		if (!corners_finite(t, t + 3, t + 6))
			continue;
		root = uf_find(parent, i);
		if (segment_of_root[root] == LF_AUTOMAP_SEGMENT_NONE) {
			segment_of_root[root] = lf_automap_geometry_new_segment(self);
			added++;
		}
		tag = (tags != NULL && i < n_tags) ? tags[i] : LF_COLLISION_TAG_STATIC;
		lf_automap_geometry_add_triangle(self, segment_of_root[root], t, t + 3, t + 6,
		                                 collision_surface(t, tag));
	}
	return added;
}

/*
 * lf_automap_geometry_add_scene_objects:
 * Model-space collision placed with the start transform (what the
 * player first sees: closed doors, platforms at rest).
 */
guint
lf_automap_geometry_add_scene_objects(
	LfAutomapGeometry *self,
	LfScene           *scene
){
	guint count;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), 0);
	g_return_val_if_fail(LF_IS_SCENE(scene), 0);

	added = 0;
	count = lf_scene_get_object_count(scene);
	for (i = 0; i < count; i++) {
		LfSceneObject *object;
		LfCollisionGeometry *collision;
		LfSceneObjectKind kind;
		LfTransform transform;
		const gfloat *vertices;
		guint n_floats;
		guint segment;
		guint t;

		object = lf_scene_get_object(scene, i);
		if (object == NULL)
			continue;
		kind = lf_scene_object_get_kind(object);
		if (kind != LF_SCENE_OBJECT_KIND_ACTION && kind != LF_SCENE_OBJECT_KIND_DOOR)
			continue;
		collision = lf_scene_object_get_collision(object);
		if (collision == NULL || lf_collision_geometry_get_triangle_count(collision) == 0)
			continue;

		lf_scene_object_get_start_transform(object, &transform);
		vertices = lf_collision_geometry_get_vertices(collision, &n_floats);
		segment = lf_automap_geometry_new_segment(self);
		for (t = 0; t + 9u <= n_floats; t += 9u) {
			gfloat world[9];
			LfAutomapSurface surface;

			lf_transform_apply(&transform, vertices + t, world);
			lf_transform_apply(&transform, vertices + t + 3, world + 3);
			lf_transform_apply(&transform, vertices + t + 6, world + 6);
			surface = kind == LF_SCENE_OBJECT_KIND_DOOR
			          ? LF_AUTOMAP_SURFACE_DOOR
			          : lf_automap_surface_classify(world, world + 3, world + 6);
			lf_automap_geometry_add_triangle(self, segment, world, world + 3, world + 6,
			                                 surface);
		}
		added++;
	}
	return added;
}

LfAutomapGeometry *
lf_automap_geometry_new_from_scene(LfScene *scene)
{
	LfAutomapGeometry *self;
	LfCollisionGeometry *collision;

	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);

	self = lf_automap_geometry_new();
	collision = lf_scene_get_collision_geometry(scene);
	if (collision != NULL)
		lf_automap_geometry_add_collision(self, collision, LF_AUTOMAP_CELL_SIZE);
	lf_automap_geometry_add_scene_objects(self, scene);
	return self;
}

/* --- queries --- */

guint
lf_automap_geometry_get_triangle_count(LfAutomapGeometry *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), 0);

	return self->segments->len;
}

guint
lf_automap_geometry_get_segment_count(LfAutomapGeometry *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), 0);

	return self->info->len;
}

gboolean
lf_automap_geometry_get_triangle(
	LfAutomapGeometry *self,
	guint              index,
	gfloat            *out_corners,
	LfAutomapSurface  *out_surface,
	guint             *out_segment
){
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), FALSE);

	if (index >= self->segments->len)
		return FALSE;
	if (out_corners != NULL)
		memcpy(out_corners, &g_array_index(self->vertices, gfloat, (gsize)index * 9u),
		       9u * sizeof(gfloat));
	if (out_surface != NULL)
		*out_surface = (LfAutomapSurface)g_array_index(self->surfaces, guint8, index);
	if (out_segment != NULL)
		*out_segment = g_array_index(self->segments, guint32, index);
	return TRUE;
}

const gfloat *
lf_automap_geometry_get_vertices(
	LfAutomapGeometry *self,
	guint             *n_floats
){
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	*n_floats = self->vertices->len;
	return (const gfloat *)self->vertices->data;
}

const guint32 *
lf_automap_geometry_get_segments(
	LfAutomapGeometry *self,
	guint             *n_segments
){
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), NULL);
	g_return_val_if_fail(n_segments != NULL, NULL);

	*n_segments = self->segments->len;
	return (const guint32 *)self->segments->data;
}

const guint8 *
lf_automap_geometry_get_surfaces(
	LfAutomapGeometry *self,
	guint             *n_surfaces
){
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), NULL);
	g_return_val_if_fail(n_surfaces != NULL, NULL);

	*n_surfaces = self->surfaces->len;
	return (const guint8 *)self->surfaces->data;
}

gboolean
lf_automap_geometry_get_segment_bounds(
	LfAutomapGeometry *self,
	guint              segment,
	gfloat            *min,
	gfloat            *max
){
	const SegmentInfo *info;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), FALSE);
	g_return_val_if_fail(min != NULL && max != NULL, FALSE);

	if (segment >= self->info->len)
		return FALSE;
	info = &g_array_index(self->info, SegmentInfo, segment);
	if (info->empty)
		return FALSE;
	memcpy(min, info->min, sizeof(info->min));
	memcpy(max, info->max, sizeof(info->max));
	return TRUE;
}

gboolean
lf_automap_geometry_get_bounds(
	LfAutomapGeometry *self,
	gfloat            *min,
	gfloat            *max
){
	gboolean any;
	guint s;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), FALSE);
	g_return_val_if_fail(min != NULL && max != NULL, FALSE);

	any = FALSE;
	for (s = 0; s < self->info->len; s++) {
		const SegmentInfo *info;

		info = &g_array_index(self->info, SegmentInfo, s);
		if (info->empty)
			continue;
		if (!any) {
			memcpy(min, info->min, sizeof(info->min));
			memcpy(max, info->max, sizeof(info->max));
			any = TRUE;
			continue;
		}
		for (i = 0; i < 3; i++) {
			min[i] = MIN(min[i], info->min[i]);
			max[i] = MAX(max[i], info->max[i]);
		}
	}
	return any;
}

/* builds the hierarchy when the triangles changed; FALSE when empty */
static gboolean
ensure_mesh(LfAutomapGeometry *self)
{
	g_autoptr(GError) error = NULL;

	if (self->mesh != NULL)
		return TRUE;
	if (self->segments->len == 0)
		return FALSE;
	self->mesh = lrg_collision_mesh_new();
	if (!lrg_collision_mesh_set_triangles(self->mesh, (const gfloat *)self->vertices->data,
	                                      self->vertices->len,
	                                      (const guint32 *)self->segments->data, &error)) {
		/* add_triangle refuses non-finite corners, so this is a bug */
		g_warning("automap: building the ray hierarchy failed: %s", error->message);
		g_clear_object(&self->mesh);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_automap_geometry_raycast(
	LfAutomapGeometry *self,
	const gfloat      *origin,
	const gfloat      *direction,
	gfloat             max_distance,
	guint             *out_segment,
	gfloat            *out_distance
){
	LrgCollisionHit hit;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	if (out_segment != NULL)
		*out_segment = LF_AUTOMAP_SEGMENT_NONE;
	if (out_distance != NULL)
		*out_distance = 0.0f;
	if (!(max_distance > 0.0f) || !ensure_mesh(self))
		return FALSE;
	if (!lrg_collision_mesh_raycast(self->mesh, origin, direction, max_distance, &hit))
		return FALSE;
	if (out_segment != NULL)
		*out_segment = (guint)hit.tag;
	if (out_distance != NULL)
		*out_distance = hit.distance;
	return TRUE;
}
