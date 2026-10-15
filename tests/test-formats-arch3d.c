/*
 * test-formats-arch3d.c - ARCH3D model decoding tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <math.h>

/* 10 Daggerfall units in raw fixed point */
#define S (2560)

typedef struct {
	gint32 x, y, z;
} RawPoint;

typedef struct {
	guint16  texture;
	guint    count;
	guint    points[5];   /* indices into the point table */
	gint16   uv[5][2];
} RawFace;

/*
 * build_model:
 * Writes a model record: header, point list, normal list, plane list.
 * For v2.5 the stored point offset is the byte offset divided by 3.
 */
static GBytes *
build_model(
	const gchar    *version,
	const RawPoint *points,
	guint           n_points,
	const RawFace  *faces,
	guint           n_faces
){
	GByteArray *b;
	gsize point_list;
	gsize normal_list;
	gsize plane_list;
	guint i;
	guint f;

	point_list = 64;
	normal_list = point_list + n_points * 12;
	plane_list = normal_list + n_faces * 12;

	b = g_byte_array_new();
	lf_tw_fixed(b, version, 4);
	lf_tw_i32(b, (gint32)n_points);
	lf_tw_i32(b, (gint32)n_faces);
	lf_tw_u32(b, 256 * 7);                /* radius 7 */
	lf_tw_zeros(b, 8);
	lf_tw_i32(b, 0);                      /* plane data offset */
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 8);
	lf_tw_i32(b, (gint32)point_list);
	lf_tw_i32(b, (gint32)normal_list);
	lf_tw_u32(b, 0);
	lf_tw_i32(b, (gint32)plane_list);
	g_assert_cmpuint(b->len, ==, 64);

	for (i = 0; i < n_points; i++) {
		lf_tw_i32(b, points[i].x);
		lf_tw_i32(b, points[i].y);
		lf_tw_i32(b, points[i].z);
	}
	for (f = 0; f < n_faces; f++) {
		lf_tw_i32(b, 0);
		lf_tw_i32(b, -256);
		lf_tw_i32(b, 0);
	}
	for (f = 0; f < n_faces; f++) {
		lf_tw_u8(b, (guint8)faces[f].count);
		lf_tw_u8(b, 0);
		lf_tw_u16(b, faces[f].texture);
		lf_tw_u32(b, 0);
		for (i = 0; i < faces[f].count; i++) {
			guint32 offset;

			offset = faces[f].points[i] * 12;
			if (g_strcmp0(version, "v2.5") == 0)
				offset /= 3;
			lf_tw_i32(b, (gint32)offset);
			lf_tw_i16(b, faces[f].uv[i][0]);
			lf_tw_i16(b, faces[f].uv[i][1]);
		}
	}
	return g_byte_array_free_to_bytes(b);
}

static const RawPoint square_points[] = {
	{ 0, 0, 0 }, { S, 0, 0 }, { S, 0, S }, { 0, 0, S }, { S, 0, S / 2 }
};

/* texture 210:3 encoded as archive << 7 | record */
#define TEX_A ((guint16)((210 << 7) | 3))
#define TEX_B ((guint16)((19 << 7) | 1))

static const RawFace faces[] = {
	/* triangle: UVs 1 and 2 are deltas */
	{ TEX_A, 3, { 0, 1, 2 }, { { 16, 32 }, { 16, 0 }, { 0, 16 } } },
	/* square: 4th UV solved from the plane mapping */
	{ TEX_B, 4, { 0, 1, 2, 3 }, { { 0, 0 }, { 1024, 0 }, { 0, 1024 } } },
	/* pentagon with a collinear midpoint (index 4 on edge 1-2) */
	{ TEX_A, 5, { 0, 1, 4, 2, 3 }, { { 0, 0 }, { 1024, 0 }, { 0, 512 } } }
};

static gboolean
near(gfloat a, gfloat b)
{
	return fabsf(a - b) < 0.01f;
}

/*
 * assert_front_facing:
 * Every triangle of @submesh, converted to engine space, must wind
 * counter-clockwise around its stored normal (OpenGL front faces); the
 * real ARCH3D.BSA came out entirely inside out before this was checked.
 */
static void
assert_front_facing(
	LfMesh *mesh,
	guint   submesh
){
	const LfMeshPoint *pts;
	g_autofree guint32 *indices = NULL;
	guint n_points;
	guint n;
	guint t;

	pts = lf_mesh_get_submesh_points(mesh, submesh, &n_points);
	indices = lf_mesh_triangulate_submesh(mesh, submesh, &n);
	for (t = 0; t + 2 < n; t += 3) {
		gfloat p[3][3];
		gfloat df[3];
		gfloat normal[3];
		gfloat e1[3];
		gfloat e2[3];
		gfloat dot;
		guint k;

		for (k = 0; k < 3; k++) {
			df[0] = pts[indices[t + k]].x;
			df[1] = pts[indices[t + k]].y;
			df[2] = pts[indices[t + k]].z;
			lf_coords_df_to_engine(df, p[k]);
		}
		df[0] = pts[indices[t]].nx;
		df[1] = pts[indices[t]].ny;
		df[2] = pts[indices[t]].nz;
		lf_coords_df_normal_to_engine(df, normal);

		for (k = 0; k < 3; k++) {
			e1[k] = p[1][k] - p[0][k];
			e2[k] = p[2][k] - p[0][k];
		}
		dot = (e1[1] * e2[2] - e1[2] * e2[1]) * normal[0] +
		      (e1[2] * e2[0] - e1[0] * e2[2]) * normal[1] +
		      (e1[0] * e2[1] - e1[1] * e2[0]) * normal[2];
		g_assert_cmpfloat(dot, >, 0.0f);
	}
}

static void
check_model(LfMesh *mesh)
{
	const LfMeshPoint *pts;
	const guint *face_sizes;
	guint n;
	guint archive;
	guint record;
	g_autofree guint32 *indices = NULL;
	gfloat min[3];
	gfloat max[3];

	g_assert_cmpfloat(lf_mesh_get_radius(mesh), ==, 7.0f);
	g_assert_cmpuint(lf_mesh_get_submesh_count(mesh), ==, 2);
	g_assert_true(lf_mesh_get_submesh_texture(mesh, 0, &archive, &record));
	g_assert_cmpuint(archive, ==, 210);
	g_assert_cmpuint(record, ==, 3);
	g_assert_true(lf_mesh_get_submesh_texture(mesh, 1, &archive, &record));
	g_assert_cmpuint(archive, ==, 19);

	/* submesh 0: the triangle then the pentagon reduced to 4 corners */
	face_sizes = lf_mesh_get_submesh_faces(mesh, 0, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpuint(face_sizes[0], ==, 3);
	g_assert_cmpuint(face_sizes[1], ==, 4);

	pts = lf_mesh_get_submesh_points(mesh, 0, &n);
	g_assert_cmpuint(n, ==, 7);
	/* triangle UVs accumulate: (16,32) (32,32) (32,48), / 16 */
	g_assert_true(near(pts[0].u, 1.0f) && near(pts[0].v, 2.0f));
	g_assert_true(near(pts[1].u, 2.0f) && near(pts[1].v, 2.0f));
	g_assert_true(near(pts[2].u, 2.0f) && near(pts[2].v, 3.0f));
	g_assert_true(near(pts[1].x, 10.0f));
	g_assert_true(near(pts[0].ny, -1.0f));

	/* no collinear midpoint survives in the pentagon */
	{
		guint i;

		for (i = 3; i < 7; i++)
			g_assert_false(near(pts[i].x, 10.0f) && near(pts[i].z, 5.0f));
	}

	/* submesh 1: the square.  DFU's corner pass starts at point 1, so
	 * the face is emitted as P1 P2 P3 P0; P3's UV is solved from the
	 * plane mapping as (0, 1024) / 16 */
	pts = lf_mesh_get_submesh_points(mesh, 1, &n);
	g_assert_cmpuint(n, ==, 4);
	g_assert_true(near(pts[0].x, 10.0f) && near(pts[0].z, 0.0f));
	g_assert_true(near(pts[0].u, 64.0f) && near(pts[0].v, 0.0f));
	g_assert_true(near(pts[1].u, 64.0f) && near(pts[1].v, 64.0f));
	g_assert_true(near(pts[2].x, 0.0f) && near(pts[2].z, 10.0f));
	g_assert_true(near(pts[2].u, 0.0f) && near(pts[2].v, 64.0f));
	g_assert_true(near(pts[3].u, 0.0f) && near(pts[3].v, 0.0f));

	/* fan triangulation, counter-clockwise in engine space */
	indices = lf_mesh_triangulate_submesh(mesh, 1, &n);
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpuint(indices[0], ==, 0);
	g_assert_cmpuint(indices[1], ==, 1);
	g_assert_cmpuint(indices[2], ==, 2);
	g_assert_cmpuint(indices[5], ==, 3);
	assert_front_facing(mesh, 0);
	assert_front_facing(mesh, 1);
	g_assert_cmpuint(lf_mesh_get_triangle_count(mesh), ==, 1 + 2 + 2);

	lf_mesh_get_bounds(mesh, min, max);
	g_assert_true(near(min[0], 0.0f) && near(max[0], 10.0f) && near(max[2], 10.0f));
}

static void
test_decode_v27(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;

	/* id >= 905 so UVs are not unpacked */
	bytes = build_model("v2.7", square_points, 5, faces, 3);
	mesh = lf_arch3d_decode_mesh(bytes, 5000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_object_id(mesh), ==, 5000);
	check_model(mesh);
}

static void
test_decode_v25_offsets(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;

	bytes = build_model("v2.5", square_points, 5, faces, 3);
	mesh = lf_arch3d_decode_mesh(bytes, 5000, &error);
	g_assert_no_error(error);
	check_model(mesh);
}

static void
test_uv_unpack(void)
{
	RawFace wrapped;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMesh) low = NULL;
	g_autoptr(LfMesh) high = NULL;
	const LfMeshPoint *pts;
	guint n;

	/* 16384 + 16 wraps to 16 for model ids below 905 */
	wrapped = faces[0];
	wrapped.uv[0][0] = 16384 + 16;
	bytes = build_model("v2.7", square_points, 5, &wrapped, 1);

	low = lf_arch3d_decode_mesh(bytes, 100, NULL);
	high = lf_arch3d_decode_mesh(bytes, 1000, NULL);
	pts = lf_mesh_get_submesh_points(low, 0, &n);
	g_assert_true(near(pts[0].u, 1.0f));
	pts = lf_mesh_get_submesh_points(high, 0, &n);
	g_assert_true(near(pts[0].u, (16384.0f + 16.0f) / 16.0f));
}

static void
test_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize size;
	gsize cut;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bad_version = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	GByteArray *copy;

	good = build_model("v2.7", square_points, 5, faces, 3);
	size = g_bytes_get_size(good);

	/* any truncation fails cleanly */
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfMesh) m = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		m = lf_arch3d_decode_mesh(part, 5000, &local);
		g_assert_null(m);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	copy = g_byte_array_new();
	g_byte_array_append(copy, g_bytes_get_data(good, NULL), (guint)size);
	copy->data[1] = '9';
	bad_version = g_byte_array_free_to_bytes(copy);
	mesh = lf_arch3d_decode_mesh(bad_version, 5000, &error);
	g_assert_null(mesh);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_archive_and_patches(void)
{
	g_autoptr(GBytes) model = NULL;
	g_autoptr(GBytes) archive = NULL;
	g_autoptr(LfArch3dFile) arch = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	guint32 ids[2];
	GBytes *records[2];
	guint index;

	model = build_model("v2.7", square_points, 5, faces, 3);
	ids[0] = 456;
	ids[1] = 5000;
	records[0] = model;
	records[1] = model;
	archive = lf_tw_bsa_numbers(2, ids, records);

	/* the small synthetic archive is below every patch offset, so
	 * patching must be a no-op rather than an out-of-bounds write */
	arch = lf_arch3d_file_new_from_bytes(archive, TRUE, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_arch3d_file_get_count(arch), ==, 2);
	g_assert_cmpuint(lf_arch3d_file_get_object_id(arch, 1), ==, 5000);
	g_assert_true(lf_arch3d_file_find(arch, 456, &index));
	g_assert_cmpuint(index, ==, 0);

	mesh = lf_arch3d_file_get_mesh_by_id(arch, 5000, &error);
	g_assert_no_error(error);
	check_model(mesh);

	g_assert_null(lf_arch3d_file_get_mesh_by_id(arch, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/arch3d/decode-v27", test_decode_v27);
	g_test_add_func("/formats/arch3d/decode-v25-offsets", test_decode_v25_offsets);
	g_test_add_func("/formats/arch3d/uv-unpack", test_uv_unpack);
	g_test_add_func("/formats/arch3d/malformed", test_malformed);
	g_test_add_func("/formats/arch3d/archive-and-patches", test_archive_and_patches);

	return g_test_run();
}
