/*
 * lf-arch3d-file.c - ARCH3D.BSA 3D model archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/Arch3dFile.cs and
 * FaceUVTool.cs.  Copyright (C) 2009-2023 Daggerfall Workshop, MIT.
 *
 * Record layout (all offsets relative to the record):
 *   0   char[4] version "v2.5" | "v2.6" | "v2.7"
 *   4   i32 point count, i32 plane count, u32 radius, 8 bytes zero
 *   24  i32 plane data offset, i32 object data offset, i32 object count,
 *       u32 unknown, 8 bytes zero
 *   48  i32 point list offset, i32 normal list offset, u32 unknown,
 *       i32 plane list offset
 * Plane list: per plane u8 point count, u8 unknown, u16 texture
 *   (archive << 7 | record), u32 unknown, then per point i32 point
 *   offset, i16 u, i16 v.  Normal list: 3 x i32 per plane.  Points:
 *   3 x i32 each; v2.5 point offsets are indices scaled by 3.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"
#include "formats/lf-mesh-private.h"
#include "formats/lf-arch3d-patch-private.h"

#include <math.h>
#include <string.h>

#define ARCH3D_HEADER_SIZE      (64)
#define ARCH3D_PLANE_HEADER     (8)
#define ARCH3D_POINT_REF        (8)
#define ARCH3D_POINT_DIVISOR    (256.0f)
#define ARCH3D_TEXTURE_DIVISOR  (16.0f)
#define ARCH3D_UNPACK_MAX_ID    (905)
#define ARCH3D_CORNER_EPSILON   (0.001)

typedef enum {
	VERSION_25,
	VERSION_26,
	VERSION_27
} MeshVersion;

/* a point as stored, before scaling */
typedef struct {
	gint32 x, y, z;
	gint32 nx, ny, nz;
	gint32 u, v;
} PurePoint;

struct _LfArch3dFile {
	GObject     parent_instance;

	LfBsaFile  *bsa;
};

G_DEFINE_FINAL_TYPE(LfArch3dFile, lf_arch3d_file, G_TYPE_OBJECT)

static void
lf_arch3d_file_finalize(GObject *object)
{
	g_clear_object(&LF_ARCH3D_FILE(object)->bsa);
	G_OBJECT_CLASS(lf_arch3d_file_parent_class)->finalize(object);
}

static void
lf_arch3d_file_class_init(LfArch3dFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_arch3d_file_finalize;
}

static void
lf_arch3d_file_init(LfArch3dFile *self)
{
	self->bsa = NULL;
}

/* --- geometry helpers (FaceUVTool) --- */

typedef struct {
	gdouble x, y, z;
} Vec3;

static Vec3
vec3(gdouble x, gdouble y, gdouble z)
{
	Vec3 v;

	v.x = x;
	v.y = y;
	v.z = z;
	return v;
}

static Vec3
vec3_sub(Vec3 a, Vec3 b)
{
	return vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static Vec3
vec3_scale(Vec3 a, gdouble s)
{
	return vec3(a.x * s, a.y * s, a.z * s);
}

static gdouble
vec3_dot(Vec3 a, Vec3 b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static gboolean
vec3_normalize(Vec3 *a)
{
	gdouble len;

	len = sqrt(vec3_dot(*a, *a));
	if (len == 0.0)
		return FALSE;
	*a = vec3_scale(*a, 1.0 / len);
	return TRUE;
}

static Vec3
point_vec(const PurePoint *p)
{
	return vec3((gdouble)p->x, (gdouble)p->y, (gdouble)p->z);
}

/*
 * uv_unpack:
 * The first three UVs of faces in models with id < 905 are stored with
 * a wrap that must be removed (DFU UVunpack).
 */
static gint32
uv_unpack(gint32 u)
{
	gint32 next_mult;
	gint32 prev_mult;
	gint32 mult;

	if (u > -14336 && u < 14336 && u != -7168)
		return u;

	next_mult = u - 1;
	next_mult = next_mult >> 13;
	++next_mult;
	next_mult = (gint32)((guint32)next_mult << 13);
	prev_mult = next_mult - 8192;
	mult = (u - prev_mult < next_mult - u) ? prev_mult : next_mult;
	return u - mult;
}

/*
 * corner_points:
 * Drops collinear points from a face (DFU GetCornerPoints).  Fills
 * @corners with indices into @points and returns how many there are.
 */
static guint
corner_points(
	const PurePoint *points,
	guint            count,
	guint           *corners
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < count; i++) {
		Vec3 v0;
		Vec3 v1;
		Vec3 v2;
		Vec3 l0;
		Vec3 l1;
		guint corner;
		gdouble cosine;

		if (i + 2 < count) {
			v0 = point_vec(&points[i]);
			v1 = point_vec(&points[i + 1]);
			v2 = point_vec(&points[i + 2]);
			corner = i + 1;
		} else if (i + 1 < count) {
			v0 = point_vec(&points[i]);
			v1 = point_vec(&points[i + 1]);
			v2 = point_vec(&points[0]);
			corner = i + 1;
		} else {
			v0 = point_vec(&points[i]);
			v1 = point_vec(&points[0]);
			v2 = point_vec(&points[1]);
			corner = 0;
		}

		l0 = vec3_sub(v1, v0);
		l1 = vec3_sub(v2, v0);

		/* zero-length edges are not corners (DFU yields NaN there) */
		if (!vec3_normalize(&l0) || !vec3_normalize(&l1))
			continue;

		cosine = CLAMP(vec3_dot(l0, l1), -1.0, 1.0);
		if (acos(cosine) > ARCH3D_CORNER_EPSILON)
			corners[n++] = corner;
	}
	return n;
}

/*
 * face_uvs:
 * Daggerfall stores UVs for only the first three points of a face (the
 * first absolute, the next two as deltas).  The rest come from solving
 * U = A*x + B*y + D in the face's own 2D basis (DFU FaceUVTool).
 * Returns FALSE for a degenerate face, in which case UVs stay as stored.
 */
static gboolean
face_uvs(
	PurePoint *points,
	guint      count
){
	Vec3 p0;
	Vec3 p1;
	Vec3 p2;
	Vec3 a;
	Vec3 b;
	gfloat X[3];
	gfloat Y[3];
	gfloat U[3];
	gfloat V[3];
	gfloat det;
	gfloat xi[3];
	gfloat yi[3];
	gfloat zi[3];
	gfloat ua, ub, ud, va, vb, vd;
	gint32 u0, v0;
	guint i;

	p0 = point_vec(&points[0]);
	p1 = point_vec(&points[1]);
	p2 = point_vec(&points[2]);

	/* orthonormal basis of the face plane */
	a = vec3_sub(p1, p0);
	b = vec3_sub(p2, p0);
	if (vec3_dot(a, a) == 0.0)
		return FALSE;
	b = vec3_sub(b, vec3_scale(a, vec3_dot(b, a) / vec3_dot(a, a)));
	if (!vec3_normalize(&a) || !vec3_normalize(&b))
		return FALSE;

	/* DFU truncates the projected coordinates to integers */
	X[0] = (gfloat)(gint32)vec3_dot(p0, a);
	Y[0] = (gfloat)(gint32)vec3_dot(p0, b);
	X[1] = (gfloat)(gint32)vec3_dot(p1, a);
	Y[1] = (gfloat)(gint32)vec3_dot(p1, b);
	X[2] = (gfloat)(gint32)vec3_dot(p2, a);
	Y[2] = (gfloat)(gint32)vec3_dot(p2, b);

	U[0] = (gfloat)points[0].u;
	U[1] = (gfloat)points[1].u + U[0];
	U[2] = (gfloat)points[2].u + U[1];
	V[0] = (gfloat)points[0].v;
	V[1] = (gfloat)points[1].v + V[0];
	V[2] = (gfloat)points[2].v + V[1];

	det = X[0] * Y[1] + Y[0] * X[2] + X[1] * Y[2] -
	      Y[1] * X[2] - Y[0] * X[1] - X[0] * Y[2];
	if (det == 0.0f)
		return FALSE;

	xi[0] = (Y[1] - Y[2]) / det;
	xi[1] = (-X[1] + X[2]) / det;
	xi[2] = (X[1] * Y[2] - X[2] * Y[1]) / det;
	yi[0] = (-Y[0] + Y[2]) / det;
	yi[1] = (X[0] - X[2]) / det;
	yi[2] = (-X[0] * Y[2] + X[2] * Y[0]) / det;
	zi[0] = (Y[0] - Y[1]) / det;
	zi[1] = (-X[0] + X[1]) / det;
	zi[2] = (X[0] * Y[1] - X[1] * Y[0]) / det;

	ua = U[0] * xi[0] + U[1] * yi[0] + U[2] * zi[0];
	ub = U[0] * xi[1] + U[1] * yi[1] + U[2] * zi[1];
	ud = U[0] * xi[2] + U[1] * yi[2] + U[2] * zi[2];
	va = V[0] * xi[0] + V[1] * yi[0] + V[2] * zi[0];
	vb = V[0] * xi[1] + V[1] * yi[1] + V[2] * zi[1];
	vd = V[0] * xi[2] + V[1] * yi[2] + V[2] * zi[2];

	/* the first three keep their stored values, accumulated */
	u0 = points[0].u;
	v0 = points[0].v;
	points[1].u += u0;
	points[1].v += v0;
	points[2].u += points[1].u;
	points[2].v += points[1].v;

	for (i = 3; i < count; i++) {
		Vec3 pn;
		gint32 px;
		gint32 py;

		pn = point_vec(&points[i]);
		px = (gint32)vec3_dot(pn, a);
		py = (gint32)vec3_dot(pn, b);
		points[i].u = (gint32)((gfloat)px * ua + (gfloat)py * ub + ud);
		points[i].v = (gint32)((gfloat)px * va + (gfloat)py * vb + vd);
	}
	return TRUE;
}

static LfMeshPoint
scale_point(const PurePoint *p)
{
	LfMeshPoint out;

	out.x = (gfloat)p->x / ARCH3D_POINT_DIVISOR;
	out.y = (gfloat)p->y / ARCH3D_POINT_DIVISOR;
	out.z = (gfloat)p->z / ARCH3D_POINT_DIVISOR;
	out.nx = (gfloat)p->nx / ARCH3D_POINT_DIVISOR;
	out.ny = (gfloat)p->ny / ARCH3D_POINT_DIVISOR;
	out.nz = (gfloat)p->nz / ARCH3D_POINT_DIVISOR;
	out.u = (gfloat)p->u / ARCH3D_TEXTURE_DIVISOR;
	out.v = (gfloat)p->v / ARCH3D_TEXTURE_DIVISOR;
	return out;
}

/* --- record decoding --- */

static gboolean
bad(
	guint32       object_id,
	const gchar  *why,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "ARCH3D model %u: %s", object_id, why);
	return FALSE;
}

LfMesh *
lf_arch3d_decode_mesh(
	GBytes   *bytes,
	guint32   object_id,
	GError  **error
){
	g_autoptr(LfMesh) mesh = NULL;
	LfBinReader r;
	LfBinReader planes;
	LfBinReader normals;
	LfBinReader pts;
	const guint8 *data;
	gsize length;
	g_autofree gchar *version_text = NULL;
	MeshVersion version;
	gint32 plane_count;
	guint32 radius;
	gint32 point_list;
	gint32 normal_list;
	gint32 plane_list;
	gint32 plane;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	/* header */
	version_text = lf_bin_reader_fixed_string(&r, 4);
	(void)lf_bin_reader_i32(&r);               /* point count */
	plane_count = lf_bin_reader_i32(&r);
	radius = lf_bin_reader_u32(&r);
	lf_bin_reader_skip(&r, 8);
	(void)lf_bin_reader_i32(&r);               /* plane data offset */
	(void)lf_bin_reader_i32(&r);               /* object data offset */
	(void)lf_bin_reader_i32(&r);               /* object data count */
	lf_bin_reader_skip(&r, 4 + 8);
	point_list = lf_bin_reader_i32(&r);
	normal_list = lf_bin_reader_i32(&r);
	lf_bin_reader_skip(&r, 4);
	plane_list = lf_bin_reader_i32(&r);
	if (!lf_bin_reader_ok(&r)) {
		bad(object_id, "header truncated", error);
		return NULL;
	}

	if (strcmp(version_text, "v2.7") == 0)
		version = VERSION_27;
	else if (strcmp(version_text, "v2.6") == 0)
		version = VERSION_26;
	else if (strcmp(version_text, "v2.5") == 0)
		version = VERSION_25;
	else {
		bad(object_id, "unknown mesh version", error);
		return NULL;
	}

	if (plane_count < 0 || point_list < 0 || normal_list < 0 || plane_list < 0) {
		bad(object_id, "negative count or offset", error);
		return NULL;
	}

	mesh = lf_mesh_new(object_id, (gfloat)radius / ARCH3D_POINT_DIVISOR);

	lf_bin_reader_init(&planes, data, length);
	lf_bin_reader_seek(&planes, (gsize)plane_list);
	lf_bin_reader_init(&normals, data, length);
	lf_bin_reader_seek(&normals, (gsize)normal_list);
	lf_bin_reader_init(&pts, data, length);

	for (plane = 0; plane < plane_count; plane++) {
		guint8 count;
		guint16 texture;
		gint32 nx, ny, nz;
		PurePoint pure[256];
		LfMeshPoint out[256];
		guint corners[256];
		guint n_out;
		guint submesh;
		guint i;

		count = lf_bin_reader_u8(&planes);
		(void)lf_bin_reader_u8(&planes);
		texture = lf_bin_reader_u16(&planes);
		(void)lf_bin_reader_u32(&planes);
		nx = lf_bin_reader_i32(&normals);
		ny = lf_bin_reader_i32(&normals);
		nz = lf_bin_reader_i32(&normals);

		for (i = 0; i < count; i++) {
			gint32 offset;
			gint32 u;
			gint32 v;
			gsize position;

			offset = lf_bin_reader_i32(&planes);
			u = lf_bin_reader_i16(&planes);
			v = lf_bin_reader_i16(&planes);
			if (i < 3 && object_id < ARCH3D_UNPACK_MAX_ID) {
				u = uv_unpack(u);
				v = uv_unpack(v);
			}

			if (offset < 0) {
				bad(object_id, "negative point offset", error);
				return NULL;
			}
			position = (gsize)point_list +
			           (version == VERSION_25 ? (gsize)offset * 3 : (gsize)offset);
			lf_bin_reader_seek(&pts, position);

			pure[i].x = lf_bin_reader_i32(&pts);
			pure[i].y = lf_bin_reader_i32(&pts);
			pure[i].z = lf_bin_reader_i32(&pts);
			pure[i].nx = nx;
			pure[i].ny = ny;
			pure[i].nz = nz;
			pure[i].u = u;
			pure[i].v = v;
		}

		if (!lf_bin_reader_ok(&planes) || !lf_bin_reader_ok(&normals) ||
		    !lf_bin_reader_ok(&pts)) {
			bad(object_id, "plane, normal or point data out of range", error);
			return NULL;
		}

		/* faces with fewer than three points carry no geometry */
		if (count < 3)
			continue;

		submesh = lf_mesh_submesh_for_texture(mesh, texture >> 7, texture & 0x7f);

		if (count == 3) {
			/* triangles: UVs 1 and 2 are deltas */
			pure[1].u += pure[0].u;
			pure[1].v += pure[0].v;
			pure[2].u += pure[1].u;
			pure[2].v += pure[1].v;
			for (i = 0; i < 3; i++)
				out[i] = scale_point(&pure[i]);
			n_out = 3;
		} else {
			guint n_corners;

			/* corners are chosen from the stored positions before
			 * UVs are rewritten, as in DFU */
			n_corners = corner_points(pure, count, corners);
			face_uvs(pure, count);

			if (n_corners < 3) {
				/* degenerate outline: keep every point */
				for (i = 0; i < count; i++)
					out[i] = scale_point(&pure[i]);
				n_out = count;
			} else {
				for (i = 0; i < n_corners; i++)
					out[i] = scale_point(&pure[corners[i]]);
				n_out = n_corners;
			}
		}

		lf_mesh_add_face(mesh, submesh, out, n_out);
	}

	return (LfMesh *)g_steal_pointer(&mesh);
}

/* --- archive --- */

LfArch3dFile *
lf_arch3d_file_new_from_bytes(
	GBytes    *bytes,
	gboolean   apply_patches,
	GError   **error
){
	g_autoptr(LfArch3dFile) self = NULL;
	g_autoptr(GBytes) source = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	if (apply_patches) {
		gsize length;
		guint8 *copy;
		guint i;
		guint applied;

		copy = (guint8 *)g_bytes_unref_to_data(g_bytes_ref(bytes), &length);
		applied = 0;
		for (i = 0; i < lf_arch3d_patch_count; i++) {
			const LfArch3dPatch *p;

			p = &lf_arch3d_patches[i];
			if ((gsize)p->offset + p->count > length)
				continue;
			memcpy(copy + p->offset, p->data, p->count);
			applied++;
		}
		g_debug("ARCH3D: applied %u of %u model patches", applied, lf_arch3d_patch_count);
		source = g_bytes_new_take(copy, length);
	} else {
		source = g_bytes_ref(bytes);
	}

	self = (LfArch3dFile *)g_object_new(LF_TYPE_ARCH3D_FILE, NULL);
	self->bsa = lf_bsa_file_new_from_bytes(source, "ARCH3D.BSA", error);
	if (self->bsa == NULL)
		return NULL;

	if (lf_bsa_file_get_directory_type(self->bsa) != LF_BSA_DIRECTORY_NUMBER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "ARCH3D.BSA must use a number directory");
		return NULL;
	}

	return (LfArch3dFile *)g_steal_pointer(&self);
}

LfArch3dFile *
lf_arch3d_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	/* read (not map): the archive is patched in memory */
	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_arch3d_file_new_from_bytes(bytes, TRUE, error);
}

guint
lf_arch3d_file_get_count(LfArch3dFile *self)
{
	g_return_val_if_fail(LF_IS_ARCH3D_FILE(self), 0);
	return lf_bsa_file_get_count(self->bsa);
}

guint32
lf_arch3d_file_get_object_id(
	LfArch3dFile *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_ARCH3D_FILE(self), 0);
	return lf_bsa_file_get_record_id(self->bsa, index);
}

gboolean
lf_arch3d_file_find(
	LfArch3dFile *self,
	guint32       object_id,
	guint        *out_index
){
	g_return_val_if_fail(LF_IS_ARCH3D_FILE(self), FALSE);
	return lf_bsa_file_find_by_id(self->bsa, object_id, out_index);
}

LfMesh *
lf_arch3d_file_get_mesh(
	LfArch3dFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;

	g_return_val_if_fail(LF_IS_ARCH3D_FILE(self), NULL);

	record = lf_bsa_file_get_record(self->bsa, index);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "ARCH3D.BSA has no record %u", index);
		return NULL;
	}
	return lf_arch3d_decode_mesh(record, lf_bsa_file_get_record_id(self->bsa, index), error);
}

LfMesh *
lf_arch3d_file_get_mesh_by_id(
	LfArch3dFile  *self,
	guint32        object_id,
	GError       **error
){
	guint index;

	g_return_val_if_fail(LF_IS_ARCH3D_FILE(self), NULL);

	if (!lf_bsa_file_find_by_id(self->bsa, object_id, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "ARCH3D.BSA has no model %u", object_id);
		return NULL;
	}
	return lf_arch3d_file_get_mesh(self, index, error);
}
