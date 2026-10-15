/*
 * lf-mesh.c - a decoded Daggerfall 3D model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "formats/lf-mesh-private.h"

typedef struct {
	guint   archive;
	guint   record;
	GArray *points;   /* LfMeshPoint */
	GArray *faces;    /* guint point count per face */
} Submesh;

struct _LfMesh {
	gint      ref_count;
	guint32   object_id;
	gfloat    radius;
	gboolean  has_bounds;
	gfloat    min[3];
	gfloat    max[3];
	GArray   *submeshes;  /* Submesh */
};

G_DEFINE_BOXED_TYPE(LfMesh, lf_mesh, lf_mesh_ref, lf_mesh_unref)

static void
submesh_clear(gpointer data)
{
	Submesh *s;

	s = (Submesh *)data;
	g_array_unref(s->points);
	g_array_unref(s->faces);
}

LfMesh *
lf_mesh_new(
	guint32 object_id,
	gfloat  radius
){
	LfMesh *self;

	self = g_new0(LfMesh, 1);
	self->ref_count = 1;
	self->object_id = object_id;
	self->radius = radius;
	self->submeshes = g_array_new(FALSE, TRUE, sizeof(Submesh));
	g_array_set_clear_func(self->submeshes, submesh_clear);
	return self;
}

LfMesh *
lf_mesh_ref(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mesh_unref(LfMesh *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_array_unref(self->submeshes);
	g_free(self);
}

guint
lf_mesh_submesh_for_texture(
	LfMesh *self,
	guint   archive,
	guint   record
){
	Submesh s;
	guint i;

	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *existing;

		existing = &g_array_index(self->submeshes, Submesh, i);
		if (existing->archive == archive && existing->record == record)
			return i;
	}

	s.archive = archive;
	s.record = record;
	s.points = g_array_new(FALSE, FALSE, sizeof(LfMeshPoint));
	s.faces = g_array_new(FALSE, FALSE, sizeof(guint));
	g_array_append_val(self->submeshes, s);
	return self->submeshes->len - 1;
}

void
lf_mesh_add_face(
	LfMesh            *self,
	guint              submesh,
	const LfMeshPoint *points,
	guint              n_points
){
	Submesh *s;
	guint i;

	g_return_if_fail(submesh < self->submeshes->len);
	g_return_if_fail(n_points >= 3);

	s = &g_array_index(self->submeshes, Submesh, submesh);
	g_array_append_vals(s->points, points, n_points);
	g_array_append_val(s->faces, n_points);

	for (i = 0; i < n_points; i++) {
		const gfloat p[3] = { points[i].x, points[i].y, points[i].z };
		guint axis;

		for (axis = 0; axis < 3; axis++) {
			if (!self->has_bounds || p[axis] < self->min[axis])
				self->min[axis] = p[axis];
			if (!self->has_bounds || p[axis] > self->max[axis])
				self->max[axis] = p[axis];
		}
		self->has_bounds = TRUE;
	}
}

guint32
lf_mesh_get_object_id(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->object_id;
}

gfloat
lf_mesh_get_radius(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->radius;
}

void
lf_mesh_get_bounds(
	LfMesh *self,
	gfloat *min,
	gfloat *max
){
	guint axis;

	g_return_if_fail(self != NULL);

	for (axis = 0; axis < 3; axis++) {
		if (min != NULL)
			min[axis] = self->has_bounds ? self->min[axis] : 0.0f;
		if (max != NULL)
			max[axis] = self->has_bounds ? self->max[axis] : 0.0f;
	}
}

guint
lf_mesh_get_submesh_count(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->submeshes->len;
}

static Submesh *
submesh_at(
	LfMesh *self,
	guint   index
){
	if (index >= self->submeshes->len)
		return NULL;
	return &g_array_index(self->submeshes, Submesh, index);
}

gboolean
lf_mesh_get_submesh_texture(
	LfMesh *self,
	guint   submesh,
	guint  *archive,
	guint  *record
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, FALSE);
	s = submesh_at(self, submesh);
	if (s == NULL)
		return FALSE;
	if (archive != NULL)
		*archive = s->archive;
	if (record != NULL)
		*record = s->record;
	return TRUE;
}

const LfMeshPoint *
lf_mesh_get_submesh_points(
	LfMesh *self,
	guint   submesh,
	guint  *n_points
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_points != NULL, NULL);

	s = submesh_at(self, submesh);
	if (s == NULL) {
		*n_points = 0;
		return NULL;
	}
	*n_points = s->points->len;
	return (const LfMeshPoint *)s->points->data;
}

const guint *
lf_mesh_get_submesh_faces(
	LfMesh *self,
	guint   submesh,
	guint  *n_faces
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_faces != NULL, NULL);

	s = submesh_at(self, submesh);
	if (s == NULL) {
		*n_faces = 0;
		return NULL;
	}
	*n_faces = s->faces->len;
	return (const guint *)s->faces->data;
}

guint32 *
lf_mesh_triangulate_submesh(
	LfMesh *self,
	guint   submesh,
	guint  *n_indices
){
	Submesh *s;
	GArray *indices;
	guint32 base;
	guint f;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_indices != NULL, NULL);

	*n_indices = 0;
	s = submesh_at(self, submesh);
	if (s == NULL)
		return NULL;

	indices = g_array_new(FALSE, FALSE, sizeof(guint32));
	base = 0;
	for (f = 0; f < s->faces->len; f++) {
		guint count;
		guint t;

		count = g_array_index(s->faces, guint, f);

		/*
		 * Fan from the face's first point, counter-clockwise around the
		 * stored face normal.  DFU emits the opposite order because
		 * its Daggerfall-to-Unity conversion mirrors an axis and Unity
		 * treats clockwise as front; lf_coords_df_to_engine() is a
		 * pure rotation and OpenGL treats counter-clockwise as front,
		 * so DFU's order would draw every model inside out.
		 */
		for (t = 0; t + 2 < count; t++) {
			guint32 tri[3];

			tri[0] = base;
			tri[1] = base + t + 1;
			tri[2] = base + t + 2;
			g_array_append_vals(indices, tri, 3);
		}
		base += count;
	}

	*n_indices = indices->len;
	return (guint32 *)g_array_free(indices, FALSE);
}

guint
lf_mesh_get_triangle_count(LfMesh *self)
{
	guint total;
	guint i;

	g_return_val_if_fail(self != NULL, 0);

	total = 0;
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *s;
		guint f;

		s = &g_array_index(self->submeshes, Submesh, i);
		for (f = 0; f < s->faces->len; f++)
			total += g_array_index(s->faces, guint, f) - 2;
	}
	return total;
}
