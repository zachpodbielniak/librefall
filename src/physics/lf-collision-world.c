/*
 * lf-collision-world.c - static, terrain and dynamic collision of one space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.3 on libregnum's LrgCollisionMesh and LrgCharacterController (U2.1).
 *
 * Layout: one root LrgCollisionMesh without triangles of its own holds
 * everything as instances:
 *
 * - the space's static mesh (lf_collision_world_set_static()), at the
 *   origin, instance id 0;
 * - streamed static chunks (one per exterior map pixel), each its own
 *   mesh placed by a translation, instance id 0;
 * - one instance per scene object with collision geometry, instance id =
 *   its load id, sharing one shape mesh per distinct LfCollisionGeometry.
 *
 * Objects without collision geometry (static door triggers) only take
 * part in ray casts, through their oriented local bounds.  The terrain
 * height function is a height field: the character controller uses it
 * as a floor and ray casts march it.
 *
 * Floating origin: lf_collision_world_translate() moves the static
 * instances; objects follow their own transforms (their owner calls
 * lf_collision_world_update_object() after moving them).
 *
 * Movement lane: triangles tagged LF_COLLISION_TAG_WATER (the dungeon
 * builder's water planes) never enter a mesh.  Classic water is a level,
 * not a surface anything stands on or a ray stops at (DFU's water plane
 * has no collider), so each static chunk keeps its water as rectangles
 * (the X/Z bounds of each water triangle at its height) that
 * lf_collision_world_get_water_surface() and lf_collision_world_fill_
 * water() answer from.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* Terrain ray march: finest step and most samples per ray. */
#define TERRAIN_RAY_STEP     (0.25f)
#define TERRAIN_RAY_SAMPLES  (4096u)
/* Bisection iterations refining a terrain crossing. */
#define TERRAIN_RAY_BISECT   (24u)
/* Finite-difference offset of terrain normals. */
#define TERRAIN_NORMAL_DELTA (0.25f)
/* Probe rays start this far above the point (ground at the feet counts). */
#define PROBE_LIFT           (0.05f)
/* Non-walkable surfaces a ground probe looks through. */
#define PROBE_MAX_LAYERS     (16u)

/* A shape mesh shared by every object with the same collision geometry. */
typedef struct {
	LfCollisionGeometry *geometry;   /* owned reference, the cache key */
	LrgCollisionMesh    *mesh;       /* owned */
	guint                refs;
} ShapeEntry;

/* A water rectangle of a static chunk, chunk-local. */
typedef struct {
	gfloat x0;
	gfloat z0;
	gfloat x1;
	gfloat z1;
	gfloat y;
} WaterRect;

/* One streamed static chunk. */
typedef struct {
	LrgCollisionMesh *mesh;          /* owned */
	guint             instance;      /* handle in the root */
	gfloat            origin[3];
	GArray           *water;         /* WaterRect, owned, nullable */
} StaticChunk;

/* One scene object. */
typedef struct {
	LfSceneObject *object;           /* owned reference */
	guint64        load_id;
	ShapeEntry    *shape;            /* NULL: bounds only */
	guint          instance;         /* handle in the root when shape */
	LfTransform    transform;
	LfTransform    inverse;
	gboolean       invertible;
	gfloat         bounds_min[3];
	gfloat         bounds_max[3];
	gboolean       has_world_box;    /* world_min/max hold the bounds in world space */
	gfloat         world_min[3];
	gfloat         world_max[3];
} ObjectEntry;

struct _LfCollisionWorld {
	GObject                 parent_instance;

	LrgCollisionMesh       *root;          /* owned */
	LrgCharacterController *controller;    /* owned */

	StaticChunk            *main_static;   /* nullable */
	GHashTable             *chunks;        /* chunk id -> StaticChunk */
	guint                   next_chunk_id;

	GHashTable             *shapes;        /* LfCollisionGeometry* -> ShapeEntry */
	GPtrArray              *objects;       /* ObjectEntry, insertion order */

	LfGroundFunc            terrain;
	gpointer                terrain_data;
	GDestroyNotify          terrain_destroy;
};

G_DEFINE_FINAL_TYPE(LfCollisionWorld, lf_collision_world, G_TYPE_OBJECT)

/* --- small helpers --- */

static gboolean
vec3_finite(const gfloat *v)
{
	return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}

static void
translation_matrix(
	const gfloat *origin,
	gfloat       *m
){
	memset(m, 0, sizeof(gfloat) * 16);
	m[0] = 1.0f;
	m[5] = 1.0f;
	m[10] = 1.0f;
	m[15] = 1.0f;
	m[12] = origin[0];
	m[13] = origin[1];
	m[14] = origin[2];
}

/*
 * Inverse of an affine column-major transform through the 3x3
 * adjugate, in double precision.
 */
gboolean
lf_physics_transform_inverse(
	const LfTransform *transform,
	LfTransform       *out
){
	const gfloat *m;
	gdouble a00, a01, a02, a10, a11, a12, a20, a21, a22;
	gdouble c00, c01, c02, c10, c11, c12, c20, c21, c22;
	gdouble det;
	gdouble inv;
	LfTransform r;
	guint i;

	g_return_val_if_fail(transform != NULL && out != NULL, FALSE);

	m = transform->m;
	for (i = 0; i < 16; i++) {
		if (!isfinite(m[i]))
			return FALSE;
	}

	/* a_rc = m[c * 4 + r] */
	a00 = m[0]; a10 = m[1]; a20 = m[2];
	a01 = m[4]; a11 = m[5]; a21 = m[6];
	a02 = m[8]; a12 = m[9]; a22 = m[10];

	c00 = a11 * a22 - a12 * a21;
	c01 = -(a10 * a22 - a12 * a20);
	c02 = a10 * a21 - a11 * a20;
	c10 = -(a01 * a22 - a02 * a21);
	c11 = a00 * a22 - a02 * a20;
	c12 = -(a00 * a21 - a01 * a20);
	c20 = a01 * a12 - a02 * a11;
	c21 = -(a00 * a12 - a02 * a10);
	c22 = a00 * a11 - a01 * a10;

	det = a00 * c00 + a01 * c01 + a02 * c02;
	if (!isfinite(det) || fabs(det) < 1e-12)
		return FALSE;
	inv = 1.0 / det;

	/* inverse_rc = cofactor_cr / det */
	memset(&r, 0, sizeof(r));
	r.m[0] = (gfloat)(c00 * inv);
	r.m[1] = (gfloat)(c01 * inv);
	r.m[2] = (gfloat)(c02 * inv);
	r.m[4] = (gfloat)(c10 * inv);
	r.m[5] = (gfloat)(c11 * inv);
	r.m[6] = (gfloat)(c12 * inv);
	r.m[8] = (gfloat)(c20 * inv);
	r.m[9] = (gfloat)(c21 * inv);
	r.m[10] = (gfloat)(c22 * inv);
	r.m[15] = 1.0f;
	r.m[12] = -(r.m[0] * m[12] + r.m[4] * m[13] + r.m[8] * m[14]);
	r.m[13] = -(r.m[1] * m[12] + r.m[5] * m[13] + r.m[9] * m[14]);
	r.m[14] = -(r.m[2] * m[12] + r.m[6] * m[13] + r.m[10] * m[14]);
	*out = r;
	return TRUE;
}

/* linear part of a transform applied to a vector */
static void
transform_vector(
	const LfTransform *t,
	const gfloat      *v,
	gfloat            *out
){
	gfloat x;
	gfloat y;
	gfloat z;

	x = t->m[0] * v[0] + t->m[4] * v[1] + t->m[8] * v[2];
	y = t->m[1] * v[0] + t->m[5] * v[1] + t->m[9] * v[2];
	z = t->m[2] * v[0] + t->m[6] * v[1] + t->m[10] * v[2];
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

/* --- entries --- */

static void
chunk_free(gpointer data)
{
	StaticChunk *chunk;

	chunk = (StaticChunk *)data;
	g_clear_object(&chunk->mesh);
	g_clear_pointer(&chunk->water, g_array_unref);
	g_free(chunk);
}

static void
shape_free(gpointer data)
{
	ShapeEntry *shape;

	shape = (ShapeEntry *)data;
	g_clear_object(&shape->mesh);
	g_clear_object(&shape->geometry);
	g_free(shape);
}

static void
object_free(gpointer data)
{
	ObjectEntry *entry;

	entry = (ObjectEntry *)data;
	g_clear_object(&entry->object);
	g_free(entry);
}

/* --- GObject --- */

static void
lf_collision_world_dispose(GObject *object)
{
	LfCollisionWorld *self;

	self = LF_COLLISION_WORLD(object);
	if (self->root != NULL)
		lf_collision_world_clear(self);
	g_clear_object(&self->controller);
	g_clear_object(&self->root);
	g_clear_pointer(&self->chunks, g_hash_table_unref);
	g_clear_pointer(&self->shapes, g_hash_table_unref);
	g_clear_pointer(&self->objects, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_collision_world_parent_class)->dispose(object);
}

static void
lf_collision_world_class_init(LfCollisionWorldClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_collision_world_dispose;
}

/* the controller samples the terrain through the world's function */
static gboolean
terrain_trampoline(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	LfCollisionWorld *self;

	self = (LfCollisionWorld *)user_data;
	if (self->terrain == NULL)
		return FALSE;
	return self->terrain(x, z, height, self->terrain_data);
}

static void
lf_collision_world_init(LfCollisionWorld *self)
{
	self->root = lrg_collision_mesh_new();
	self->controller = lrg_character_controller_new(LF_PLAYER_MOTOR_RADIUS,
	                                                LF_PLAYER_MOTOR_STANDING_HEIGHT);
	lrg_character_controller_set_world(self->controller, self->root);
	lrg_character_controller_set_height_func(self->controller, terrain_trampoline, self, NULL);
	self->chunks = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, chunk_free);
	self->shapes = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, shape_free);
	self->objects = g_ptr_array_new_with_free_func(object_free);
	self->next_chunk_id = 1;
}

LfCollisionWorld *
lf_collision_world_new(void)
{
	return (LfCollisionWorld *)g_object_new(LF_TYPE_COLLISION_WORLD, NULL);
}

/* --- static geometry --- */

/*
 * water_rect_add:
 * The X/Z bounds and height of one water triangle (a flat plane: the
 * highest vertex is the surface).  Identical rectangles (the two halves
 * of a quad) are kept once.
 */
static void
water_rect_add(
	GArray       *water,
	const gfloat *v
){
	WaterRect rect;
	guint i;

	rect.x0 = MIN(v[0], MIN(v[3], v[6]));
	rect.x1 = MAX(v[0], MAX(v[3], v[6]));
	rect.z0 = MIN(v[2], MIN(v[5], v[8]));
	rect.z1 = MAX(v[2], MAX(v[5], v[8]));
	rect.y = MAX(v[1], MAX(v[4], v[7]));
	if (rect.x1 <= rect.x0 || rect.z1 <= rect.z0)
		return;
	for (i = 0; i < water->len; i++) {
		const WaterRect *other;

		other = &g_array_index(water, WaterRect, i);
		if (other->x0 == rect.x0 && other->x1 == rect.x1 && other->z0 == rect.z0 &&
		    other->z1 == rect.z1 && other->y == rect.y)
			return;
	}
	g_array_append_val(water, rect);
}

/*
 * mesh_from_geometry:
 * A mesh with a copy of the geometry's solid triangles, or NULL with
 * error; the water triangles go to @out_water (NULL when there are
 * none).
 */
static LrgCollisionMesh *
mesh_from_geometry(
	LfCollisionGeometry  *geometry,
	GArray              **out_water,
	GError              **error
){
	g_autoptr(LrgCollisionMesh) mesh = NULL;
	g_autoptr(GError) lrg_error = NULL;
	g_autoptr(GArray) solid = NULL;
	g_autoptr(GArray) solid_tags = NULL;
	g_autoptr(GArray) water = NULL;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint t;

	*out_water = NULL;
	mesh = lrg_collision_mesh_new();
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	if (vertices == NULL)
		return (LrgCollisionMesh *)g_steal_pointer(&mesh);

	/* split off the water (only when there is some: the common case copies nothing) */
	for (t = 0; tags != NULL && t < n_tags && water == NULL; t++) {
		if (tags[t] == LF_COLLISION_TAG_WATER)
			water = g_array_new(FALSE, FALSE, sizeof(WaterRect));
	}
	if (water != NULL) {
		solid = g_array_sized_new(FALSE, FALSE, sizeof(gfloat), n_floats);
		solid_tags = g_array_sized_new(FALSE, FALSE, sizeof(guint32), n_tags);
		for (t = 0; t < n_tags && (t + 1) * 9 <= n_floats; t++) {
			if (tags[t] == LF_COLLISION_TAG_WATER) {
				water_rect_add(water, vertices + t * 9);
				continue;
			}
			g_array_append_vals(solid, vertices + t * 9, 9);
			g_array_append_val(solid_tags, tags[t]);
		}
		vertices = solid->len > 0 ? (const gfloat *)solid->data : NULL;
		n_floats = solid->len;
		tags = (const guint32 *)solid_tags->data;
		*out_water = (GArray *)g_steal_pointer(&water);
		if (vertices == NULL)
			return (LrgCollisionMesh *)g_steal_pointer(&mesh);
	}

	if (!lrg_collision_mesh_set_triangles(mesh, vertices, n_floats, tags, &lrg_error)) {
		g_clear_pointer(out_water, g_array_unref);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "collision geometry rejected: %s", lrg_error->message);
		return NULL;
	}
	return (LrgCollisionMesh *)g_steal_pointer(&mesh);
}

/* Places a static mesh in the root at origin; fills chunk. */
static gboolean
chunk_place(
	LfCollisionWorld *self,
	StaticChunk      *chunk
){
	gfloat m[16];

	translation_matrix(chunk->origin, m);
	chunk->instance = lrg_collision_mesh_add_instance(self->root, chunk->mesh, m, 0);
	return chunk->instance != LRG_COLLISION_MESH_INVALID_INSTANCE;
}

static void
chunk_unplace(
	LfCollisionWorld *self,
	StaticChunk      *chunk
){
	if (chunk->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
		lrg_collision_mesh_remove_instance(self->root, chunk->instance);
	chunk->instance = LRG_COLLISION_MESH_INVALID_INSTANCE;
}

gboolean
lf_collision_world_set_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	GError              **error
){
	StaticChunk *chunk;
	LrgCollisionMesh *mesh;
	GArray *water;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(geometry == NULL || LF_IS_COLLISION_GEOMETRY(geometry), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* build first: a failure keeps the previous mesh */
	mesh = NULL;
	water = NULL;
	if (geometry != NULL) {
		mesh = mesh_from_geometry(geometry, &water, error);
		if (mesh == NULL)
			return FALSE;
	}

	if (self->main_static != NULL) {
		chunk_unplace(self, self->main_static);
		g_clear_pointer(&self->main_static, chunk_free);
	}
	if (mesh == NULL)
		return TRUE;

	chunk = g_new0(StaticChunk, 1);
	chunk->mesh = mesh;
	chunk->water = water;
	if (!chunk_place(self, chunk)) {
		chunk_free(chunk);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "could not place the static collision mesh");
		return FALSE;
	}
	self->main_static = chunk;
	return TRUE;
}

guint
lf_collision_world_add_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	const gfloat         *origin,
	GError              **error
){
	StaticChunk *chunk;
	LrgCollisionMesh *mesh;
	GArray *water;
	guint id;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(geometry), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (origin != NULL && !vec3_finite(origin)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "static chunk origin is not finite");
		return 0;
	}
	mesh = mesh_from_geometry(geometry, &water, error);
	if (mesh == NULL)
		return 0;

	chunk = g_new0(StaticChunk, 1);
	chunk->mesh = mesh;
	chunk->water = water;
	if (origin != NULL)
		memcpy(chunk->origin, origin, sizeof(chunk->origin));
	if (!chunk_place(self, chunk)) {
		chunk_free(chunk);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "could not place a static collision chunk");
		return 0;
	}

	/* ids never repeat within a world's lifetime (skip 0 on wrap) */
	id = self->next_chunk_id++;
	if (self->next_chunk_id == 0)
		self->next_chunk_id = 1;
	g_hash_table_insert(self->chunks, GUINT_TO_POINTER(id), chunk);
	return id;
}

gboolean
lf_collision_world_remove_static(
	LfCollisionWorld *self,
	guint             chunk_id
){
	StaticChunk *chunk;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);

	chunk = (StaticChunk *)g_hash_table_lookup(self->chunks, GUINT_TO_POINTER(chunk_id));
	if (chunk == NULL)
		return FALSE;
	chunk_unplace(self, chunk);
	g_hash_table_remove(self->chunks, GUINT_TO_POINTER(chunk_id));
	return TRUE;
}

void
lf_collision_world_set_terrain_func(
	LfCollisionWorld *self,
	LfGroundFunc      func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	GDestroyNotify old_destroy;
	gpointer old_data;

	g_return_if_fail(LF_IS_COLLISION_WORLD(self));

	/* install first, release the old closure last (it may be the same data) */
	old_destroy = self->terrain_destroy;
	old_data = self->terrain_data;
	self->terrain = func;
	self->terrain_data = user_data;
	self->terrain_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy(old_data);
}

/* --- objects --- */

static ObjectEntry *
find_object(
	LfCollisionWorld *self,
	LfSceneObject    *object,
	guint            *out_index
){
	guint i;

	for (i = 0; i < self->objects->len; i++) {
		ObjectEntry *entry;

		entry = (ObjectEntry *)g_ptr_array_index(self->objects, i);
		if (entry->object == object) {
			if (out_index != NULL)
				*out_index = i;
			return entry;
		}
	}
	return NULL;
}

/*
 * object_world_box:
 * The local bounds through the transform (the box of the eight
 * corners, padded a hair), so a ray can skip the object without being
 * transformed into its space.  Empty bounds give no box.
 */
static void
object_world_box(ObjectEntry *entry)
{
	guint corner;
	guint k;

	entry->has_world_box = entry->bounds_min[0] <= entry->bounds_max[0] &&
	                       entry->bounds_min[1] <= entry->bounds_max[1] &&
	                       entry->bounds_min[2] <= entry->bounds_max[2];
	if (!entry->has_world_box)
		return;
	for (corner = 0; corner < 8; corner++) {
		gfloat p[3];
		gfloat w[3];

		p[0] = (corner & 1u) ? entry->bounds_max[0] : entry->bounds_min[0];
		p[1] = (corner & 2u) ? entry->bounds_max[1] : entry->bounds_min[1];
		p[2] = (corner & 4u) ? entry->bounds_max[2] : entry->bounds_min[2];
		lf_transform_apply(&entry->transform, p, w);
		for (k = 0; k < 3; k++) {
			if (corner == 0 || w[k] < entry->world_min[k])
				entry->world_min[k] = w[k];
			if (corner == 0 || w[k] > entry->world_max[k])
				entry->world_max[k] = w[k];
		}
	}
	for (k = 0; k < 3; k++) {
		gfloat pad;

		pad = 1e-4f * (1.0f + fabsf(entry->world_min[k]) + fabsf(entry->world_max[k]));
		entry->world_min[k] -= pad;
		entry->world_max[k] += pad;
	}
}

/* ray_misses_world_box: the slab test against an object's world box */
static gboolean
ray_misses_world_box(
	const ObjectEntry *entry,
	const gfloat      *origin,
	const gfloat      *dir,
	gfloat             max_t
){
	gfloat t0;
	gfloat t1;
	guint k;

	t0 = 0.0f;
	t1 = max_t;
	for (k = 0; k < 3; k++) {
		gfloat a;
		gfloat b;

		if (fabsf(dir[k]) < 1e-12f) {
			if (origin[k] < entry->world_min[k] || origin[k] > entry->world_max[k])
				return TRUE;
			continue;
		}
		a = (entry->world_min[k] - origin[k]) / dir[k];
		b = (entry->world_max[k] - origin[k]) / dir[k];
		if (a > b) {
			gfloat tmp;

			tmp = a;
			a = b;
			b = tmp;
		}
		t0 = MAX(t0, a);
		t1 = MIN(t1, b);
		if (t0 > t1)
			return TRUE;
	}
	return FALSE;
}

/* Re-reads transform and bounds and moves the instance. */
static void
object_refresh(
	LfCollisionWorld *self,
	ObjectEntry      *entry
){
	lf_scene_object_get_transform(entry->object, &entry->transform);
	entry->invertible = lf_physics_transform_inverse(&entry->transform, &entry->inverse);
	lf_scene_object_get_local_bounds(entry->object, entry->bounds_min, entry->bounds_max);
	object_world_box(entry);
	if (entry->shape != NULL && entry->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
		lrg_collision_mesh_set_instance_transform(self->root, entry->instance, entry->transform.m);
}

static ShapeEntry *
shape_acquire(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	GError              **error
){
	g_autoptr(GArray) water = NULL;
	ShapeEntry *shape;
	LrgCollisionMesh *mesh;

	shape = (ShapeEntry *)g_hash_table_lookup(self->shapes, geometry);
	if (shape != NULL) {
		shape->refs++;
		return shape;
	}

	/* moving objects carry no water: their water triangles are dropped */
	mesh = mesh_from_geometry(geometry, &water, error);
	if (mesh == NULL)
		return NULL;
	shape = g_new0(ShapeEntry, 1);
	shape->geometry = (LfCollisionGeometry *)g_object_ref(geometry);
	shape->mesh = mesh;
	shape->refs = 1;
	g_hash_table_insert(self->shapes, geometry, shape);
	return shape;
}

static void
shape_release(
	LfCollisionWorld *self,
	ShapeEntry       *shape
){
	if (shape == NULL)
		return;
	shape->refs--;
	if (shape->refs == 0)
		g_hash_table_remove(self->shapes, shape->geometry);
}

gboolean
lf_collision_world_add_object(
	LfCollisionWorld  *self,
	LfSceneObject     *object,
	GError           **error
){
	ObjectEntry *entry;
	LfCollisionGeometry *geometry;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* adding twice only refreshes */
	entry = find_object(self, object, NULL);
	if (entry != NULL) {
		object_refresh(self, entry);
		return TRUE;
	}

	entry = g_new0(ObjectEntry, 1);
	entry->object = (LfSceneObject *)g_object_ref(object);
	entry->load_id = lf_scene_object_get_load_id(object);
	entry->instance = LRG_COLLISION_MESH_INVALID_INSTANCE;
	lf_scene_object_get_transform(object, &entry->transform);
	entry->invertible = lf_physics_transform_inverse(&entry->transform, &entry->inverse);
	lf_scene_object_get_local_bounds(object, entry->bounds_min, entry->bounds_max);
	object_world_box(entry);

	geometry = lf_scene_object_get_collision(object);
	if (geometry != NULL && lf_collision_geometry_get_triangle_count(geometry) > 0) {
		if (!entry->invertible) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "scene object %" G_GUINT64_FORMAT " has a singular transform",
			            entry->load_id);
			object_free(entry);
			return FALSE;
		}
		entry->shape = shape_acquire(self, geometry, error);
		if (entry->shape == NULL) {
			object_free(entry);
			return FALSE;
		}
		entry->instance = lrg_collision_mesh_add_instance(self->root, entry->shape->mesh,
		                                                  entry->transform.m, entry->load_id);
		if (entry->instance == LRG_COLLISION_MESH_INVALID_INSTANCE) {
			shape_release(self, entry->shape);
			object_free(entry);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "scene object %" G_GUINT64_FORMAT " could not be instanced",
			            entry->load_id);
			return FALSE;
		}
	}

	g_ptr_array_add(self->objects, entry);
	return TRUE;
}

void
lf_collision_world_update_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
){
	ObjectEntry *entry;

	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
	g_return_if_fail(LF_IS_SCENE_OBJECT(object));

	entry = find_object(self, object, NULL);
	if (entry != NULL)
		object_refresh(self, entry);
}

gboolean
lf_collision_world_remove_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
){
	ObjectEntry *entry;
	guint index;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	entry = find_object(self, object, &index);
	if (entry == NULL)
		return FALSE;
	if (entry->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
		lrg_collision_mesh_remove_instance(self->root, entry->instance);
	shape_release(self, entry->shape);
	g_ptr_array_remove_index(self->objects, index);
	return TRUE;
}

void
lf_collision_world_clear(LfCollisionWorld *self)
{
	GHashTableIter iter;
	gpointer value;
	guint i;

	g_return_if_fail(LF_IS_COLLISION_WORLD(self));

	if (self->main_static != NULL) {
		chunk_unplace(self, self->main_static);
		g_clear_pointer(&self->main_static, chunk_free);
	}

	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		chunk_unplace(self, (StaticChunk *)value);
	g_hash_table_remove_all(self->chunks);

	for (i = 0; i < self->objects->len; i++) {
		ObjectEntry *entry;

		entry = (ObjectEntry *)g_ptr_array_index(self->objects, i);
		if (entry->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
			lrg_collision_mesh_remove_instance(self->root, entry->instance);
	}
	g_ptr_array_set_size(self->objects, 0);
	g_hash_table_remove_all(self->shapes);

	lf_collision_world_set_terrain_func(self, NULL, NULL, NULL);

	/* M12 (U12.2): the props' cover goes with the space */
	if (lf_prop_cover_peek(self) != NULL)
		lf_prop_cover_clear(lf_prop_cover_peek(self));
}

static void
chunk_shift(
	LfCollisionWorld *self,
	StaticChunk      *chunk,
	const gfloat     *offset
){
	gfloat m[16];

	chunk->origin[0] += offset[0];
	chunk->origin[1] += offset[1];
	chunk->origin[2] += offset[2];
	translation_matrix(chunk->origin, m);
	lrg_collision_mesh_set_instance_transform(self->root, chunk->instance, m);
}

void
lf_collision_world_translate(
	LfCollisionWorld *self,
	const gfloat     *offset
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
	g_return_if_fail(offset != NULL);

	if (!vec3_finite(offset))
		return;

	/* static meshes only: objects and terrain follow their own origins */
	if (self->main_static != NULL)
		chunk_shift(self, self->main_static, offset);
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		chunk_shift(self, (StaticChunk *)value, offset);

	/* M12 (U12.2): the props' cover moves with the meshes */
	if (lf_prop_cover_peek(self) != NULL)
		lf_prop_cover_translate(lf_prop_cover_peek(self), offset);
}

/* --- ray casts --- */

/* Ray against an object's oriented local bounds; TRUE with t and normal. */
static gboolean
ray_object_bounds(
	const ObjectEntry *entry,
	const gfloat      *origin,
	const gfloat      *dir,
	gfloat             max_t,
	gfloat            *out_t,
	gfloat            *out_normal
){
	gfloat lo[3];
	gfloat ld[3];
	gfloat t0;
	gfloat t1;
	gint axis_hit;
	gfloat sign_hit;
	guint k;

	if (!entry->invertible)
		return FALSE;
	if (entry->bounds_min[0] > entry->bounds_max[0] ||
	    entry->bounds_min[1] > entry->bounds_max[1] ||
	    entry->bounds_min[2] > entry->bounds_max[2])
		return FALSE;

	/* local ray; the parameter stays a world distance (dir is unit) */
	lf_transform_apply(&entry->inverse, origin, lo);
	transform_vector(&entry->inverse, dir, ld);

	t0 = 0.0f;
	t1 = max_t;
	axis_hit = -1;
	sign_hit = 0.0f;
	for (k = 0; k < 3; k++) {
		if (fabsf(ld[k]) < 1e-12f) {
			if (lo[k] < entry->bounds_min[k] || lo[k] > entry->bounds_max[k])
				return FALSE;
			continue;
		} else {
			gfloat a;
			gfloat b;
			gfloat s;

			a = (entry->bounds_min[k] - lo[k]) / ld[k];
			b = (entry->bounds_max[k] - lo[k]) / ld[k];
			s = -1.0f;
			if (a > b) {
				gfloat tmp;

				tmp = a;
				a = b;
				b = tmp;
				s = 1.0f;
			}
			if (a > t0) {
				t0 = a;
				axis_hit = (gint)k;
				sign_hit = s;
			}
			t1 = MIN(t1, b);
			if (t0 > t1)
				return FALSE;
		}
	}

	*out_t = t0;
	if (axis_hit < 0) {
		/* the origin is inside the box: face back along the ray */
		out_normal[0] = -dir[0];
		out_normal[1] = -dir[1];
		out_normal[2] = -dir[2];
	} else {
		gfloat ln[3] = { 0.0f, 0.0f, 0.0f };
		gfloat len;

		/* normals go through the inverse transpose */
		ln[axis_hit] = sign_hit;
		out_normal[0] = entry->inverse.m[0] * ln[0] + entry->inverse.m[1] * ln[1] + entry->inverse.m[2] * ln[2];
		out_normal[1] = entry->inverse.m[4] * ln[0] + entry->inverse.m[5] * ln[1] + entry->inverse.m[6] * ln[2];
		out_normal[2] = entry->inverse.m[8] * ln[0] + entry->inverse.m[9] * ln[1] + entry->inverse.m[10] * ln[2];
		len = sqrtf(out_normal[0] * out_normal[0] + out_normal[1] * out_normal[1] +
		            out_normal[2] * out_normal[2]);
		if (len > 0.0f) {
			out_normal[0] /= len;
			out_normal[1] /= len;
			out_normal[2] /= len;
		}
		if (out_normal[0] * dir[0] + out_normal[1] * dir[1] + out_normal[2] * dir[2] > 0.0f) {
			out_normal[0] = -out_normal[0];
			out_normal[1] = -out_normal[1];
			out_normal[2] = -out_normal[2];
		}
	}
	return TRUE;
}

static void
terrain_normal(
	LfCollisionWorld *self,
	gfloat            x,
	gfloat            z,
	gfloat            center,
	gfloat           *n
){
	gfloat hx;
	gfloat hz;
	gfloat len;

	hx = center;
	hz = center;
	if (!self->terrain(x + TERRAIN_NORMAL_DELTA, z, &hx, self->terrain_data) || !isfinite(hx))
		hx = center;
	if (!self->terrain(x, z + TERRAIN_NORMAL_DELTA, &hz, self->terrain_data) || !isfinite(hz))
		hz = center;
	n[0] = -(hx - center) / TERRAIN_NORMAL_DELTA;
	n[1] = 1.0f;
	n[2] = -(hz - center) / TERRAIN_NORMAL_DELTA;
	len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	n[0] /= len;
	n[1] /= len;
	n[2] /= len;
}

/* height of the terrain minus the ray point at t, or NAN without terrain */
static gfloat
terrain_gap(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *dir,
	gfloat            t
){
	gfloat h;
	gfloat x;
	gfloat z;

	x = origin[0] + dir[0] * t;
	z = origin[2] + dir[2] * t;
	h = 0.0f;
	if (!self->terrain(x, z, &h, self->terrain_data) || !isfinite(h))
		return NAN;
	return (origin[1] + dir[1] * t) - h;
}

/* Marches the terrain height field; TRUE with the crossing distance. */
static gboolean
ray_terrain(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *dir,
	gfloat            max_t,
	gfloat           *out_t
){
	gfloat step;
	gfloat prev_t;
	gfloat prev_gap;
	guint i;

	if (self->terrain == NULL)
		return FALSE;

	prev_t = 0.0f;
	prev_gap = terrain_gap(self, origin, dir, 0.0f);
	if (!isnan(prev_gap) && prev_gap < 0.0f) {
		/* starting under the ground */
		*out_t = 0.0f;
		return TRUE;
	}

	step = MAX(TERRAIN_RAY_STEP, max_t / (gfloat)TERRAIN_RAY_SAMPLES);
	for (i = 1; ; i++) {
		gfloat t;
		gfloat gap;

		t = MIN((gfloat)i * step, max_t);
		gap = terrain_gap(self, origin, dir, t);
		if (!isnan(gap) && gap <= 0.0f) {
			gfloat lo;
			gfloat hi;
			guint b;

			/* bisect between the last point above and this one */
			lo = isnan(prev_gap) ? t : prev_t;
			hi = t;
			for (b = 0; b < TERRAIN_RAY_BISECT; b++) {
				gfloat mid;
				gfloat mid_gap;

				mid = 0.5f * (lo + hi);
				mid_gap = terrain_gap(self, origin, dir, mid);
				if (!isnan(mid_gap) && mid_gap <= 0.0f)
					hi = mid;
				else
					lo = mid;
			}
			*out_t = hi;
			return TRUE;
		}
		prev_t = t;
		prev_gap = gap;
		if (t >= max_t)
			break;
	}
	return FALSE;
}

/* The shared ray cast; trigger-only objects only when with_bounds. */
static gboolean
raycast_internal(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	gboolean          with_bounds,
	LfCollisionHit   *out_hit
){
	LrgCollisionHit lhit;
	LfCollisionHit best;
	gboolean hit;
	gfloat dir[3];
	gfloat len;
	gfloat t;
	guint i;

	memset(&best, 0, sizeof(best));
	if (out_hit != NULL)
		memset(out_hit, 0, sizeof(*out_hit));
	if (!vec3_finite(origin) || !vec3_finite(direction) || !isfinite(max_distance) ||
	    max_distance <= 0.0f)
		return FALSE;
	len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	            direction[2] * direction[2]);
	if (!(len > 1e-12f))
		return FALSE;
	dir[0] = direction[0] / len;
	dir[1] = direction[1] / len;
	dir[2] = direction[2] / len;

	hit = FALSE;
	best.distance = max_distance;

	/* static meshes and solid objects */
	if (lrg_collision_mesh_raycast(self->root, origin, dir, max_distance, &lhit)) {
		hit = TRUE;
		memcpy(best.position, lhit.position, sizeof(best.position));
		memcpy(best.normal, lhit.normal, sizeof(best.normal));
		best.distance = lhit.distance;
		best.tag = lhit.tag;
		best.object_load_id = lhit.instance_id;
		best.terrain = FALSE;
	}

	/* objects without collision: their local bounds */
	if (with_bounds) {
		for (i = 0; i < self->objects->len; i++) {
			ObjectEntry *entry;
			gfloat n[3];

			entry = (ObjectEntry *)g_ptr_array_index(self->objects, i);
			if (entry->shape != NULL || !entry->has_world_box ||
			    ray_misses_world_box(entry, origin, dir, best.distance))
				continue;
			if (ray_object_bounds(entry, origin, dir, best.distance, &t, n) &&
			    (!hit || t < best.distance)) {
				hit = TRUE;
				best.distance = t;
				best.position[0] = origin[0] + dir[0] * t;
				best.position[1] = origin[1] + dir[1] * t;
				best.position[2] = origin[2] + dir[2] * t;
				memcpy(best.normal, n, sizeof(n));
				best.tag = LF_COLLISION_TAG_STATIC;
				best.object_load_id = entry->load_id;
				best.terrain = FALSE;
			}
		}
	}

	/* the terrain height field */
	if (ray_terrain(self, origin, dir, best.distance, &t) && (!hit || t < best.distance)) {
		hit = TRUE;
		best.distance = t;
		best.position[0] = origin[0] + dir[0] * t;
		best.position[2] = origin[2] + dir[2] * t;
		best.position[1] = origin[1] + dir[1] * t;
		self->terrain(best.position[0], best.position[2], &best.position[1], self->terrain_data);
		terrain_normal(self, best.position[0], best.position[2], best.position[1], best.normal);
		best.tag = LF_COLLISION_TAG_STATIC;
		best.object_load_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
		best.terrain = TRUE;
	}

	if (hit && out_hit != NULL)
		*out_hit = best;
	return hit;
}

gboolean
lf_collision_world_raycast(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	LfCollisionHit   *out_hit
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	return raycast_internal(self, origin, direction, max_distance, TRUE, out_hit);
}

gboolean
lf_collision_world_raycast_solid(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	LfCollisionHit   *out_hit
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	return raycast_internal(self, origin, direction, max_distance, FALSE, out_hit);
}

guint
lf_collision_world_count_walls(
	LfCollisionWorld *self,
	const gfloat     *from,
	const gfloat     *to,
	guint             max_walls
){
	gfloat origin[3];
	gfloat direction[3];
	gfloat remaining;
	guint walls;
	guint k;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);
	g_return_val_if_fail(from != NULL && to != NULL, 0);

	for (k = 0; k < 3; k++) {
		origin[k] = from[k];
		direction[k] = to[k] - from[k];
	}
	remaining = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	                  direction[2] * direction[2]);
	if (remaining < 1e-4f)
		return 0;
	for (k = 0; k < 3; k++)
		direction[k] /= remaining;

	walls = 0;
	while (walls < max_walls && remaining > 0.25f) {
		LfCollisionHit hit;

		if (!raycast_internal(self, origin, direction, remaining, FALSE, &hit))
			break;
		walls++;
		/* step past the surface (a bit more than a wall's thickness) */
		for (k = 0; k < 3; k++)
			origin[k] += direction[k] * (hit.distance + 0.2f);
		remaining -= hit.distance + 0.2f;
	}
	return walls;
}

/* --- capsule --- */

gboolean
lf_collision_world_move_capsule_snap(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	const gfloat     *motion,
	gfloat            step_height,
	gfloat            max_slope_degrees,
	gboolean          snap,
	LfCollisionMove  *out_move
){
	LrgCharacterMove move;
	gboolean ran;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(feet != NULL && motion != NULL && out_move != NULL, FALSE);

	/* one controller serves every capsule: configure it per call */
	lrg_character_controller_set_radius(self->controller, radius);
	lrg_character_controller_set_height(self->controller, height);
	lrg_character_controller_set_step_height(self->controller, step_height);
	lrg_character_controller_set_max_slope(self->controller, max_slope_degrees);

	ran = lrg_character_controller_move(self->controller, feet, motion, snap, &move);

	memcpy(out_move->position, move.position, sizeof(out_move->position));
	memcpy(out_move->ground_normal, move.ground_normal, sizeof(out_move->ground_normal));
	out_move->grounded = move.grounded;
	out_move->ground_load_id = move.ground_instance_id;
	out_move->hit_wall = move.hit_wall;
	out_move->hit_ceiling = move.hit_ceiling;
	out_move->stepped = move.stepped;
	return ran;
}

gboolean
lf_collision_world_move_capsule(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	const gfloat     *motion,
	gfloat            step_height,
	gfloat            max_slope_degrees,
	LfCollisionMove  *out_move
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(feet != NULL && motion != NULL && out_move != NULL, FALSE);

	/* walking (no upward motion) keeps contact with the ground */
	return lf_collision_world_move_capsule_snap(self, feet, radius, height, motion, step_height,
	                                            max_slope_degrees, motion[1] <= 0.0f, out_move);
}

gboolean
lf_collision_world_can_stand(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height
){
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(feet != NULL, FALSE);

	lrg_character_controller_set_radius(self->controller, radius);
	return lrg_character_controller_can_stand(self->controller, feet, height);
}

gboolean
lf_collision_world_probe_ground(
	LfCollisionWorld *self,
	const gfloat     *position,
	gfloat            max_drop,
	gfloat           *out_height
){
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat remaining;
	gboolean found;
	gfloat best;
	gfloat th;
	guint layer;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (out_height != NULL)
		*out_height = 0.0f;
	if (!vec3_finite(position) || !isfinite(max_drop) || max_drop < 0.0f)
		return FALSE;

	found = FALSE;
	best = 0.0f;

	/* the first walkable mesh surface, looking through steep ones */
	memcpy(origin, position, sizeof(origin));
	origin[1] += PROBE_LIFT;
	/* a hair longer so ground exactly max_drop below still counts */
	remaining = max_drop + PROBE_LIFT + 1e-3f;
	for (layer = 0; layer < PROBE_MAX_LAYERS && remaining > 0.0f; layer++) {
		LrgCollisionHit hit;

		if (!lrg_collision_mesh_raycast(self->root, origin, down, remaining, &hit))
			break;
		if (hit.normal[1] >= LF_COLLISION_WORLD_MIN_GROUND_Y) {
			found = TRUE;
			best = hit.position[1];
			break;
		}
		/* continue just below the steep surface */
		origin[1] = hit.position[1] - 1e-3f;
		remaining -= hit.distance + 1e-3f;
	}

	/* the terrain counts when it is higher than the mesh ground */
	th = 0.0f;
	if (self->terrain != NULL && self->terrain(position[0], position[2], &th, self->terrain_data) &&
	    isfinite(th) && th <= position[1] + PROBE_LIFT && position[1] - th <= max_drop &&
	    (!found || th > best)) {
		found = TRUE;
		best = th;
	}

	if (found && out_height != NULL)
		*out_height = best;
	return found;
}

/* --- statistics and object lookup --- */

guint
lf_collision_world_get_triangle_count(LfCollisionWorld *self)
{
	GHashTableIter iter;
	gpointer value;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);

	count = 0;
	if (self->main_static != NULL)
		count += lrg_collision_mesh_get_triangle_count(self->main_static->mesh);
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		count += lrg_collision_mesh_get_triangle_count(((StaticChunk *)value)->mesh);
	for (i = 0; i < self->objects->len; i++) {
		ObjectEntry *entry;

		entry = (ObjectEntry *)g_ptr_array_index(self->objects, i);
		if (entry->shape != NULL)
			count += lrg_collision_mesh_get_triangle_count(entry->shape->mesh);
	}
	return count;
}

guint
lf_collision_world_get_object_count(LfCollisionWorld *self)
{
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);

	return self->objects->len;
}

gboolean
lf_collision_world_get_object_transform(
	LfCollisionWorld *self,
	guint64           load_id,
	LfTransform      *out
){
	guint i;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return FALSE;
	for (i = 0; i < self->objects->len; i++) {
		ObjectEntry *entry;

		entry = (ObjectEntry *)g_ptr_array_index(self->objects, i);
		if (entry->load_id == load_id) {
			*out = entry->transform;
			return TRUE;
		}
	}
	return FALSE;
}

/* --- movement lane: water --- */

/* the highest surface of @chunk's water over @position's X/Z */
static gboolean
chunk_water_surface(
	const StaticChunk *chunk,
	const gfloat      *position,
	gfloat            *surface
){
	gboolean found;
	gfloat x;
	gfloat z;
	guint i;

	found = FALSE;
	if (chunk == NULL || chunk->water == NULL)
		return FALSE;
	x = position[0] - chunk->origin[0];
	z = position[2] - chunk->origin[2];
	for (i = 0; i < chunk->water->len; i++) {
		const WaterRect *rect;
		gfloat y;

		rect = &g_array_index(chunk->water, WaterRect, i);
		if (x < rect->x0 || x > rect->x1 || z < rect->z0 || z > rect->z1)
			continue;
		y = rect->y + chunk->origin[1];
		if (!found || y > *surface)
			*surface = y;
		found = TRUE;
	}
	return found;
}

gboolean
lf_collision_world_get_water_surface(
	LfCollisionWorld *self,
	const gfloat     *position,
	gfloat           *out_surface
){
	GHashTableIter iter;
	gpointer value;
	gboolean found;
	gfloat best;
	gfloat surface;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (!vec3_finite(position))
		return FALSE;
	found = chunk_water_surface(self->main_static, position, &best);
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (chunk_water_surface((const StaticChunk *)value, position, &surface) &&
		    (!found || surface > best)) {
			best = surface;
			found = TRUE;
		}
	}
	if (found && out_surface != NULL)
		*out_surface = best;
	return found;
}

static void
chunk_fill_water(
	const StaticChunk *chunk,
	LfWater           *water
){
	guint i;

	if (chunk == NULL || chunk->water == NULL)
		return;
	for (i = 0; i < chunk->water->len; i++) {
		const WaterRect *rect;
		gfloat y;

		rect = &g_array_index(chunk->water, WaterRect, i);
		y = rect->y + chunk->origin[1];
		/* the classic level back from the height (lf_water_level_to_engine()) */
		lf_water_add_region(water, rect->x0 + chunk->origin[0], rect->z0 + chunk->origin[2],
		                    rect->x1 + chunk->origin[0], rect->z1 + chunk->origin[2], y,
		                    (gint)lroundf(-y / LF_WORLD_SCALE));
	}
}

void
lf_collision_world_fill_water(
	LfCollisionWorld *self,
	LfWater          *water
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_COLLISION_WORLD(self));
	g_return_if_fail(LF_IS_WATER(water));

	lf_water_clear(water);
	chunk_fill_water(self->main_static, water);
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		chunk_fill_water((const StaticChunk *)value, water);
}

guint
lf_collision_world_get_water_count(LfCollisionWorld *self)
{
	GHashTableIter iter;
	gpointer value;
	guint n;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(self), 0);

	n = self->main_static != NULL && self->main_static->water != NULL ? self->main_static->water->len : 0;
	g_hash_table_iter_init(&iter, self->chunks);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		const StaticChunk *chunk;

		chunk = (const StaticChunk *)value;
		n += chunk->water != NULL ? chunk->water->len : 0;
	}
	return n;
}
