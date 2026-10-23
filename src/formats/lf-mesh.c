/*
 * lf-mesh.c - a decoded Daggerfall 3D model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "formats/lf-mesh-private.h"

#include <math.h>
#include <string.h>

typedef struct {
	guint     archive;
	guint     record;
	GArray   *points;    /* LfMeshPoint */
	GArray   *faces;     /* guint point count per face */
	GrlImage *image;     /* own texture of a replacement material, nullable */
	gchar    *material;  /* its key, nullable */
	guint8    color[4];  /* base colour, white for ARCH3D submeshes */
	gboolean  cutout;
	GrlImage *maps[LF_MESH_MAP_COUNT];  /* normal, metallic-gloss, height (G8), nullable */
	GArray   *colors;    /* guint8 x 4 per point (glTF COLOR_0, G8), nullable: white */
	gboolean  emits;     /* an own emission colour (glTF emissiveFactor, G8) */
	gfloat    emission[3];
	gboolean  fixed;     /* pack-behaviours: drawn as given, no climate swap */
} Submesh;

struct _LfMesh {
	gint             ref_count;
	guint32          object_id;
	gfloat           radius;
	gboolean         has_bounds;
	gfloat           min[3];
	gfloat           max[3];
	GArray          *submeshes;  /* Submesh */
	LfMesh          *original;   /* the ARCH3D model a replacement stands for, nullable */
	gchar           *source;     /* the replacement file, nullable */
	LfMeshCollision  collision;
	LfMeshRig       *rig;        /* the moving glTF behind a rest-pose mesh, nullable (G8) */
	LfMesh          *collider;   /* a prefab's collider shapes, nullable */
	GPtrArray       *particles;  /* LfParticleFxDef*, a prefab's particle systems, nullable */
	GArray          *doors;      /* LfMeshCustomDoor, a prefab's CustomDoors, nullable */
	GPtrArray       *spinners;   /* LfMeshSpinner*, a prefab's turning parts, nullable */
	gboolean         winter_only; /* pack-behaviours: DisableOutsideWinter */
	LfMeshCropBatch *crop_batch; /* pack-behaviours: a field of crop billboards, nullable */
};

G_DEFINE_BOXED_TYPE(LfMesh, lf_mesh, lf_mesh_ref, lf_mesh_unref)

G_DEFINE_ENUM_TYPE(LfMeshCollision, lf_mesh_collision,
	G_DEFINE_ENUM_VALUE(LF_MESH_COLLISION_MODEL, "model"),
	G_DEFINE_ENUM_VALUE(LF_MESH_COLLISION_ORIGINAL, "original"),
	G_DEFINE_ENUM_VALUE(LF_MESH_COLLISION_NONE, "none"))

static void
submesh_clear(gpointer data)
{
	Submesh *s;
	guint i;

	s = (Submesh *)data;
	g_array_unref(s->points);
	g_array_unref(s->faces);
	g_clear_pointer(&s->colors, g_array_unref);
	g_clear_object(&s->image);
	g_free(s->material);
	for (i = 0; i < LF_MESH_MAP_COUNT; i++)
		g_clear_object(&s->maps[i]);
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
	self->collision = LF_MESH_COLLISION_MODEL;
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
	g_clear_pointer(&self->original, lf_mesh_unref);
	g_clear_pointer(&self->rig, lf_mesh_rig_unref);
	g_clear_pointer(&self->collider, lf_mesh_unref);
	g_clear_pointer(&self->particles, g_ptr_array_unref);
	g_clear_pointer(&self->doors, g_array_unref);
	g_clear_pointer(&self->spinners, g_ptr_array_unref);
	g_free(self->crop_batch);
	g_free(self->source);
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
		if (existing->image == NULL && !existing->fixed &&
		    existing->archive == archive && existing->record == record)
			return i;
	}

	memset(&s, 0, sizeof(s));
	s.archive = archive;
	s.record = record;
	s.points = g_array_new(FALSE, FALSE, sizeof(LfMeshPoint));
	s.faces = g_array_new(FALSE, FALSE, sizeof(guint));
	memset(s.color, 0xff, sizeof(s.color));
	g_array_append_val(self->submeshes, s);
	return self->submeshes->len - 1;
}

guint
lf_mesh_submesh_for_fixed_texture(
	LfMesh *self,
	guint   archive,
	guint   record
){
	Submesh s;
	guint i;

	g_return_val_if_fail(self != NULL, 0);
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *existing;

		existing = &g_array_index(self->submeshes, Submesh, i);
		if (existing->image == NULL && existing->fixed &&
		    existing->archive == archive && existing->record == record)
			return i;
	}
	memset(&s, 0, sizeof(s));
	s.archive = archive;
	s.record = record;
	s.fixed = TRUE;
	s.points = g_array_new(FALSE, FALSE, sizeof(LfMeshPoint));
	s.faces = g_array_new(FALSE, FALSE, sizeof(guint));
	memset(s.color, 0xff, sizeof(s.color));
	g_array_append_val(self->submeshes, s);
	return self->submeshes->len - 1;
}

gboolean
lf_mesh_get_submesh_fixed(
	LfMesh *self,
	guint   submesh
){
	g_return_val_if_fail(self != NULL, FALSE);
	if (submesh >= self->submeshes->len)
		return FALSE;
	return g_array_index(self->submeshes, Submesh, submesh).fixed;
}

guint
lf_mesh_submesh_for_image(
	LfMesh       *self,
	const gchar  *material,
	GrlImage     *image,
	const guint8 *color,
	gboolean      cutout
){
	Submesh s;
	guint i;

	/* one submesh per material key: two primitives of one glTF
	 * material share it */
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *existing;

		existing = &g_array_index(self->submeshes, Submesh, i);
		if (existing->image != NULL && g_strcmp0(existing->material, material) == 0)
			return i;
	}

	memset(&s, 0, sizeof(s));
	s.archive = LF_MESH_NO_TEXTURE;
	s.record = LF_MESH_NO_TEXTURE;
	s.points = g_array_new(FALSE, FALSE, sizeof(LfMeshPoint));
	s.faces = g_array_new(FALSE, FALSE, sizeof(guint));
	s.image = (GrlImage *)g_object_ref(image);
	s.material = g_strdup(material);
	memcpy(s.color, color, sizeof(s.color));
	s.cutout = cutout;
	g_array_append_val(self->submeshes, s);
	return self->submeshes->len - 1;
}

void
lf_mesh_set_replacement(
	LfMesh          *self,
	LfMesh          *original,
	const gchar     *source,
	LfMeshCollision  collision
){
	gfloat extent;
	guint axis;

	g_clear_pointer(&self->original, lf_mesh_unref);
	if (original != NULL)
		self->original = lf_mesh_ref(original);
	g_free(self->source);
	self->source = g_strdup(source);
	self->collision = collision;

	/* the bounding radius of the new geometry, around the origin like
	 * ARCH3D's */
	extent = 0.0f;
	for (axis = 0; axis < 3 && self->has_bounds; axis++) {
		extent += MAX(self->min[axis] * self->min[axis], self->max[axis] * self->max[axis]);
	}
	self->radius = sqrtf(extent);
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
	/* a submesh with vertex colours keeps one per point: white here */
	if (s->colors != NULL) {
		static const guint8 white[4] = { 255, 255, 255, 255 };

		for (i = 0; i < n_points; i++)
			g_array_append_vals(s->colors, white, 4);
	}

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

void
lf_mesh_add_face_colored(
	LfMesh            *self,
	guint              submesh,
	const LfMeshPoint *points,
	const guint8      *colors,
	guint              n_points
){
	Submesh *s;
	guint before;

	g_return_if_fail(submesh < self->submeshes->len);
	g_return_if_fail(n_points >= 3);
	g_return_if_fail(colors != NULL);

	s = &g_array_index(self->submeshes, Submesh, submesh);
	before = s->points->len;
	if (s->colors == NULL) {
		guint i;

		/* the points added before had no colour: white */
		s->colors = g_array_sized_new(FALSE, FALSE, 1, (before + n_points) * 4);
		for (i = 0; i < before * 4; i++) {
			guint8 full = 255;

			g_array_append_val(s->colors, full);
		}
	}
	lf_mesh_add_face(self, submesh, points, n_points);
	/* add_face appended white for these points: overwrite them */
	memcpy(&g_array_index(s->colors, guint8, before * 4), colors, (gsize)n_points * 4);
}

const guint8 *
lf_mesh_get_submesh_colors(
	LfMesh *self,
	guint   submesh
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);

	if (submesh >= self->submeshes->len)
		return NULL;
	s = &g_array_index(self->submeshes, Submesh, submesh);
	return s->colors != NULL ? (const guint8 *)s->colors->data : NULL;
}

void
lf_mesh_set_submesh_emission(
	LfMesh       *self,
	guint         submesh,
	const gfloat *rgb
){
	Submesh *s;

	g_return_if_fail(self != NULL);
	g_return_if_fail(submesh < self->submeshes->len);

	s = &g_array_index(self->submeshes, Submesh, submesh);
	s->emits = rgb != NULL && (rgb[0] > 0.0f || rgb[1] > 0.0f || rgb[2] > 0.0f);
	if (s->emits)
		memcpy(s->emission, rgb, sizeof(s->emission));
	else
		memset(s->emission, 0, sizeof(s->emission));
}

gboolean
lf_mesh_get_submesh_emission(
	LfMesh *self,
	guint   submesh,
	gfloat *out_rgb
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, FALSE);

	if (submesh >= self->submeshes->len)
		return FALSE;
	s = &g_array_index(self->submeshes, Submesh, submesh);
	if (s->emits && out_rgb != NULL)
		memcpy(out_rgb, s->emission, sizeof(s->emission));
	return s->emits;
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

GrlImage *
lf_mesh_get_submesh_image(
	LfMesh       *self,
	guint         submesh,
	const gchar **material,
	gboolean     *cutout
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, submesh);
	if (material != NULL)
		*material = s != NULL ? s->material : NULL;
	if (cutout != NULL)
		*cutout = s != NULL && s->cutout;
	return s != NULL ? s->image : NULL;
}

gboolean
lf_mesh_get_submesh_color(
	LfMesh *self,
	guint   submesh,
	guint8 *rgba
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(rgba != NULL, FALSE);

	s = submesh_at(self, submesh);
	if (s == NULL) {
		memset(rgba, 0xff, 4);
		return FALSE;
	}
	memcpy(rgba, s->color, sizeof(s->color));
	return TRUE;
}

gboolean
lf_mesh_is_replacement(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->source != NULL;
}

const gchar *
lf_mesh_get_source(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->source;
}

LfMesh *
lf_mesh_get_original(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->original != NULL ? self->original : self;
}

LfMeshCollision
lf_mesh_get_collision(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, LF_MESH_COLLISION_MODEL);
	return self->collision;
}

LfMesh *
lf_mesh_get_collision_mesh(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	switch (self->collision) {
	case LF_MESH_COLLISION_NONE:
		return NULL;
	case LF_MESH_COLLISION_ORIGINAL:
		return self->original;
	case LF_MESH_COLLISION_MODEL:
	default:
		/* a Daggerfall Unity prefab collides with its colliders */
		return self->collider != NULL ? self->collider : self;
	}
}

void
lf_mesh_set_collider(
	LfMesh *self,
	LfMesh *collider
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(collider != self);

	g_clear_pointer(&self->collider, lf_mesh_unref);
	if (collider != NULL)
		self->collider = lf_mesh_ref(collider);
}

/* --- gaps G8: material maps and the rig of a moving glTF --- */

void
lf_mesh_set_submesh_map(
	LfMesh   *self,
	guint     submesh,
	guint     kind,
	GrlImage *image
){
	Submesh *s;

	g_return_if_fail(self != NULL);
	g_return_if_fail(kind < LF_MESH_MAP_COUNT);
	g_return_if_fail(submesh < self->submeshes->len);

	s = &g_array_index(self->submeshes, Submesh, submesh);
	g_clear_object(&s->maps[kind]);
	if (image != NULL)
		s->maps[kind] = (GrlImage *)g_object_ref(image);
}

GrlImage *
lf_mesh_get_submesh_map(
	LfMesh *self,
	guint   submesh,
	guint   kind
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(kind < LF_MESH_MAP_COUNT, NULL);

	if (submesh >= self->submeshes->len)
		return NULL;
	return g_array_index(self->submeshes, Submesh, submesh).maps[kind];
}

void
lf_mesh_set_rig(
	LfMesh    *self,
	LfMeshRig *rig
){
	g_return_if_fail(self != NULL);

	g_clear_pointer(&self->rig, lf_mesh_rig_unref);
	self->rig = rig;
}

LfMeshRig *
lf_mesh_get_rig(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return self->rig;
}

void
lf_mesh_set_particles(
	LfMesh    *self,
	GPtrArray *defs
){
	g_return_if_fail(self != NULL);

	if (defs != NULL)
		g_ptr_array_ref(defs);
	g_clear_pointer(&self->particles, g_ptr_array_unref);
	self->particles = defs;
}

GPtrArray *
lf_mesh_get_particles(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return self->particles;
}

void
lf_mesh_set_custom_doors(
	LfMesh *self,
	GArray *doors
){
	g_return_if_fail(self != NULL);

	if (doors != NULL)
		g_array_ref(doors);
	g_clear_pointer(&self->doors, g_array_unref);
	self->doors = doors;
}

GArray *
lf_mesh_get_custom_doors(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return self->doors;
}

/* --- pack-finish: the turning parts of a mod prefab --- */

LfMeshSpinner *
lf_mesh_spinner_new(
	LfMesh      *mesh,
	const gchar *name
){
	LfMeshSpinner *s;

	g_return_val_if_fail(mesh != NULL, NULL);

	s = g_new0(LfMeshSpinner, 1);
	s->ref_count = 1;
	s->mesh = lf_mesh_ref(mesh);
	s->axis[1] = 1.0f;
	s->clock = LF_MESH_SPINNER_ALWAYS;
	s->sound_clip = -1;
	s->name = g_strdup(name != NULL ? name : "");
	return s;
}

LfMeshSpinner *
lf_mesh_spinner_ref(LfMeshSpinner *spinner)
{
	g_return_val_if_fail(spinner != NULL, NULL);
	g_atomic_int_inc(&spinner->ref_count);
	return spinner;
}

void
lf_mesh_spinner_unref(LfMeshSpinner *spinner)
{
	if (spinner == NULL || !g_atomic_int_dec_and_test(&spinner->ref_count))
		return;
	lf_mesh_unref(spinner->mesh);
	g_free(spinner->name);
	g_free(spinner);
}

/* a working day that wraps past midnight (start after end) turns outside [end, start) */
gboolean
lf_mesh_spinner_turns_at(
	const LfMeshSpinner *spinner,
	gint                 hour
){
	g_return_val_if_fail(spinner != NULL, FALSE);

	if (spinner->clock == LF_MESH_SPINNER_ALWAYS)
		return TRUE;
	if (spinner->work_start <= spinner->work_end)
		return hour >= spinner->work_start && hour < spinner->work_end;
	return hour >= spinner->work_start || hour < spinner->work_end;
}

void
lf_mesh_set_spinners(
	LfMesh    *self,
	GPtrArray *spinners
){
	g_return_if_fail(self != NULL);

	if (spinners != NULL)
		g_ptr_array_ref(spinners);
	g_clear_pointer(&self->spinners, g_ptr_array_unref);
	self->spinners = spinners;
}

GPtrArray *
lf_mesh_get_spinners(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return self->spinners;
}

void
lf_mesh_set_winter_only(
	LfMesh   *self,
	gboolean  winter_only
){
	g_return_if_fail(self != NULL);
	self->winter_only = winter_only ? TRUE : FALSE;
}

gboolean
lf_mesh_get_winter_only(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->winter_only;
}

void
lf_mesh_set_crop_batch(
	LfMesh                *self,
	const LfMeshCropBatch *batch
){
	g_return_if_fail(self != NULL);
	g_clear_pointer(&self->crop_batch, g_free);
	if (batch != NULL)
		self->crop_batch = (LfMeshCropBatch *)g_memdup2(batch, sizeof(*batch));
}

const LfMeshCropBatch *
lf_mesh_get_crop_batch(LfMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->crop_batch;
}
