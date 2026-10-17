/*
 * lf-collision-geometry.c - triangle sink filled by the scene builders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The container is complete in the M2 contract (U2.0) so every unit can
 * build collision fixtures by hand; U2.2 makes the builders fill it.
 * Vertices are stored flat (nine floats per triangle) next to one tag
 * per triangle, the layout LrgCollisionMesh consumes without copying
 * per triangle.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* triangles whose doubled area is below this are dropped as degenerate */
#define LF_COLLISION_GEOMETRY_MIN_AREA2 (1.0e-12f)

struct _LfCollisionGeometry {
	GObject  parent_instance;

	GArray  *vertices;  /* gfloat, 9 per triangle */
	GArray  *tags;      /* guint32, 1 per triangle */
};

G_DEFINE_FINAL_TYPE(LfCollisionGeometry, lf_collision_geometry, G_TYPE_OBJECT)

static void
lf_collision_geometry_finalize(GObject *object)
{
	LfCollisionGeometry *self;

	self = LF_COLLISION_GEOMETRY(object);
	g_array_unref(self->vertices);
	g_array_unref(self->tags);

	G_OBJECT_CLASS(lf_collision_geometry_parent_class)->finalize(object);
}

static void
lf_collision_geometry_class_init(LfCollisionGeometryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_collision_geometry_finalize;
}

static void
lf_collision_geometry_init(LfCollisionGeometry *self)
{
	self->vertices = g_array_new(FALSE, FALSE, sizeof(gfloat));
	self->tags = g_array_new(FALSE, FALSE, sizeof(guint32));
}

/*
 * transform_point:
 * Applies a column-major affine LfTransform (m[12..14] translation) to
 * @in, writing @out; @in and @out may alias.
 */
static void
transform_point(
	const LfTransform *transform,
	const gfloat      *in,
	gfloat            *out
){
	gfloat x;
	gfloat y;
	gfloat z;
	const gfloat *m;

	m = transform->m;
	x = in[0];
	y = in[1];
	z = in[2];
	out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
	out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
	out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
}

LfCollisionGeometry *
lf_collision_geometry_new(void)
{
	return (LfCollisionGeometry *)g_object_new(LF_TYPE_COLLISION_GEOMETRY, NULL);
}

/*
 * lf_collision_geometry_append_triangle:
 * Drops triangles with (nearly) zero area: they cannot be hit and only
 * cost BVH nodes.
 */
void
lf_collision_geometry_append_triangle(
	LfCollisionGeometry *self,
	const gfloat        *a,
	const gfloat        *b,
	const gfloat        *c,
	guint32              tag
){
	gfloat e1[3];
	gfloat e2[3];
	gfloat n[3];
	guint i;

	g_return_if_fail(LF_IS_COLLISION_GEOMETRY(self));
	g_return_if_fail(a != NULL && b != NULL && c != NULL);

	/* --- degenerate check through the cross product's length --- */
	for (i = 0; i < 3; i++) {
		e1[i] = b[i] - a[i];
		e2[i] = c[i] - a[i];
	}
	n[0] = e1[1] * e2[2] - e1[2] * e2[1];
	n[1] = e1[2] * e2[0] - e1[0] * e2[2];
	n[2] = e1[0] * e2[1] - e1[1] * e2[0];
	if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < LF_COLLISION_GEOMETRY_MIN_AREA2)
		return;

	g_array_append_vals(self->vertices, a, 3);
	g_array_append_vals(self->vertices, b, 3);
	g_array_append_vals(self->vertices, c, 3);
	g_array_append_val(self->tags, tag);
}

/*
 * lf_collision_geometry_append_mesh:
 * Mirrors lf_model_batch_add_mesh(): points are converted from
 * Daggerfall units and axes (lf_coords_df_to_engine()) and then placed
 * by the engine-space transform, so collision lines up with what is
 * drawn.
 */
guint
lf_collision_geometry_append_mesh(
	LfCollisionGeometry *self,
	LfMesh              *mesh,
	const LfTransform   *transform,
	guint32              tag
){
	guint before;
	guint s;

	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(self), 0);
	g_return_val_if_fail(mesh != NULL, 0);

	/* a replacement model may collide like its original, or not at all
	 * (lf_mesh_get_collision_mesh(), docs/mods/models.org) */
	mesh = lf_mesh_get_collision_mesh(mesh);
	if (mesh == NULL)
		return 0;

	before = self->tags->len;
	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *points;
		g_autofree guint32 *indices = NULL;
		guint n_points;
		guint n_indices;
		guint i;

		points = lf_mesh_get_submesh_points(mesh, s, &n_points);
		indices = lf_mesh_triangulate_submesh(mesh, s, &n_indices);
		if (points == NULL || indices == NULL)
			continue;

		for (i = 0; i + 2 < n_indices; i += 3) {
			gfloat v[3][3];
			gfloat df[3];
			guint k;

			/* indices from the triangulation are within the submesh */
			for (k = 0; k < 3; k++) {
				const LfMeshPoint *p;

				if (indices[i + k] >= n_points)
					break;
				p = &points[indices[i + k]];
				df[0] = p->x;
				df[1] = p->y;
				df[2] = p->z;
				lf_coords_df_to_engine(df, v[k]);
				if (transform != NULL)
					transform_point(transform, v[k], v[k]);
			}
			if (k < 3)
				continue;
			lf_collision_geometry_append_triangle(self, v[0], v[1], v[2], tag);
		}
	}
	return self->tags->len - before;
}

void
lf_collision_geometry_append_geometry(
	LfCollisionGeometry *self,
	LfCollisionGeometry *other,
	const LfTransform   *transform
){
	guint t;

	g_return_if_fail(LF_IS_COLLISION_GEOMETRY(self));
	g_return_if_fail(LF_IS_COLLISION_GEOMETRY(other));
	g_return_if_fail(self != other);

	for (t = 0; t < other->tags->len; t++) {
		gfloat v[3][3];
		guint k;

		for (k = 0; k < 3; k++) {
			memcpy(v[k], &g_array_index(other->vertices, gfloat, t * 9 + k * 3),
			       sizeof(v[k]));
			if (transform != NULL)
				transform_point(transform, v[k], v[k]);
		}
		lf_collision_geometry_append_triangle(self, v[0], v[1], v[2],
		                                      g_array_index(other->tags, guint32, t));
	}
}

guint
lf_collision_geometry_get_triangle_count(LfCollisionGeometry *self)
{
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(self), 0);

	return self->tags->len;
}

const gfloat *
lf_collision_geometry_get_vertices(
	LfCollisionGeometry *self,
	guint               *n_floats
){
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(self), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	*n_floats = self->vertices->len;
	if (self->vertices->len == 0)
		return NULL;
	return (const gfloat *)self->vertices->data;
}

const guint32 *
lf_collision_geometry_get_tags(
	LfCollisionGeometry *self,
	guint               *n_tags
){
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(self), NULL);
	g_return_val_if_fail(n_tags != NULL, NULL);

	*n_tags = self->tags->len;
	if (self->tags->len == 0)
		return NULL;
	return (const guint32 *)self->tags->data;
}

gboolean
lf_collision_geometry_get_bounds(
	LfCollisionGeometry *self,
	gfloat              *min,
	gfloat              *max
){
	guint i;
	guint k;

	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(self), FALSE);
	g_return_val_if_fail(min != NULL && max != NULL, FALSE);

	for (k = 0; k < 3; k++) {
		min[k] = 0.0f;
		max[k] = 0.0f;
	}
	if (self->vertices->len == 0)
		return FALSE;

	for (k = 0; k < 3; k++) {
		min[k] = g_array_index(self->vertices, gfloat, k);
		max[k] = min[k];
	}
	for (i = 0; i < self->vertices->len; i += 3) {
		for (k = 0; k < 3; k++) {
			gfloat v;

			v = g_array_index(self->vertices, gfloat, i + k);
			if (v < min[k])
				min[k] = v;
			if (v > max[k])
				max[k] = v;
		}
	}
	return TRUE;
}

void
lf_collision_geometry_clear(LfCollisionGeometry *self)
{
	g_return_if_fail(LF_IS_COLLISION_GEOMETRY(self));

	g_array_set_size(self->vertices, 0);
	g_array_set_size(self->tags, 0);
}
