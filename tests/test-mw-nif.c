/*
 * test-mw-nif.c - Morrowind NIF meshes, their conversion to renderable
 * submeshes and libregnum static batches, skinning, KF animations, and
 * malformed input (M9 U9.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The files come from tests/fixtures/lf-test-mw.c; the values asserted
 * are the ones documented there.  The fuzz tests flip bytes of valid
 * files with a fixed seed: every result must be a clean success or a
 * GError, never a crash (the sanitizer build runs the same binary).
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-mw.h"

#define EPS (1e-4)

static LfMwNif *
parse(GBytes *bytes)
{
	g_autoptr(GError) error = NULL;
	LfMwNif *nif;

	nif = lf_mw_nif_new_from_bytes(bytes, "test.nif", &error);
	g_assert_no_error(error);
	g_assert_nonnull(nif);
	return nif;
}

static void
assert_vec3(
	const gfloat *v,
	gdouble       x,
	gdouble       y,
	gdouble       z
){
	g_assert_cmpfloat_with_epsilon(v[0], x, EPS);
	g_assert_cmpfloat_with_epsilon(v[1], y, EPS);
	g_assert_cmpfloat_with_epsilon(v[2], z, EPS);
}

/* --- the reader --- */

static void
test_nif_blocks(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_quad();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_auto(GStrv) textures = NULL;
	g_autofree gchar *dump = NULL;
	const gint32 *children;
	guint n;

	g_assert_cmpuint(lf_mw_nif_get_block_count(nif), ==, 13);
	g_assert_cmpuint(lf_mw_nif_get_root_count(nif), ==, 1);
	g_assert_cmpint(lf_mw_nif_get_root(nif, 0), ==, 0);
	g_assert_cmpint(lf_mw_nif_get_root(nif, 1), ==, -1);
	g_assert_cmpstr(lf_mw_nif_get_block_type_name(nif, 0), ==, "NiNode");
	g_assert_cmpstr(lf_mw_nif_get_block_name(nif, 0), ==, "Scene Root");
	g_assert_cmpstr(lf_mw_nif_get_block_type_name(nif, 7), ==, "NiTriStripsData");
	g_assert_null(lf_mw_nif_get_block_type_name(nif, 13));
	g_assert_cmpstr(lf_mw_nif_get_name(nif), ==, "test.nif");
	g_assert_cmpuint(lf_mw_nif_count_type(nif, "NiTriShape"), ==, 3);
	g_assert_cmpuint(lf_mw_nif_count_type(nif, "NiCamera"), ==, 0);

	children = lf_mw_nif_get_children(nif, 0, &n);
	g_assert_cmpuint(n, ==, 4);
	g_assert_cmpint(children[1], ==, 6);
	g_assert_null(lf_mw_nif_get_children(nif, 1, &n));
	g_assert_cmpuint(n, ==, 0);

	textures = lf_mw_nif_get_texture_names(nif);
	g_assert_cmpuint(g_strv_length(textures), ==, 1);
	g_assert_cmpstr(textures[0], ==, "tx_test.tga");

	dump = lf_mw_nif_dump(nif);
	g_assert_nonnull(strstr(dump, "[0] NiNode \"Scene Root\" at (10.00 0.00 0.00)"));
	g_assert_nonnull(strstr(dump, "NiTriStrips \"Strip\""));
	g_assert_nonnull(strstr(dump, "4 vertices, 2 triangles, 1 UV sets, normals, colours"));
	g_assert_nonnull(strstr(dump, "tx_test.tga"));
	g_assert_nonnull(strstr(dump, "hidden"));
	g_assert_nonnull(strstr(dump, "threshold 128"));
}

/* --- the mesh --- */

static void
test_mesh_quad(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_quad();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	LfMwMaterial m;
	const gfloat *p;
	const gfloat *nrm;
	const gfloat *uv;
	const guint8 *col;
	const guint32 *idx;
	gfloat min[3];
	gfloat max[3];
	guint hidden;
	guint collision;
	guint particles;
	guint n;

	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_mesh_get_submesh_count(mesh), ==, 2);
	g_assert_cmpuint(lf_mw_mesh_get_vertex_count(mesh), ==, 8);
	g_assert_cmpuint(lf_mw_mesh_get_triangle_count(mesh), ==, 4);
	lf_mw_mesh_get_skipped_counts(mesh, &hidden, &collision, &particles);
	g_assert_cmpuint(hidden, ==, 1);
	g_assert_cmpuint(collision, ==, 1);
	g_assert_cmpuint(particles, ==, 0);

	/* the root's 90 degree turn about Z and its offset of 10 along X */
	g_assert_cmpstr(lf_mw_mesh_get_submesh_name(mesh, 0), ==, "Quad");
	p = lf_mw_mesh_get_submesh_positions(mesh, 0, &n);
	g_assert_cmpuint(n, ==, 4);
	assert_vec3(p + 0, 10, 0, 0);
	assert_vec3(p + 3, 10, 1, 0);
	assert_vec3(p + 6, 9, 1, 0);
	assert_vec3(p + 9, 9, 0, 0);
	nrm = lf_mw_mesh_get_submesh_normals(mesh, 0);
	assert_vec3(nrm + 6, 0, 0, 1);
	uv = lf_mw_mesh_get_submesh_uvs(mesh, 0);
	g_assert_cmpfloat_with_epsilon(uv[4], 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(uv[7], 1.0, EPS);
	col = lf_mw_mesh_get_submesh_colors(mesh, 0);
	g_assert_cmpuint(col[0], ==, 255);
	g_assert_cmpuint(col[5], ==, 255);
	g_assert_cmpuint(col[15], ==, 128);
	idx = lf_mw_mesh_get_submesh_indices(mesh, 0, &n);
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpuint(idx[5], ==, 3);
	g_assert_false(lf_mw_mesh_is_submesh_skinned(mesh, 0));
	g_assert_null(lf_mw_mesh_get_submesh_weights(mesh, 0, NULL));
	g_assert_cmpint(lf_mw_mesh_get_submesh_node(mesh, 0), ==, 0);

	/* the material every property of the root and the shape gives */
	g_assert_cmpstr(lf_mw_mesh_get_submesh_texture(mesh, 0), ==, "tx_test.tga");
	g_assert_true(lf_mw_mesh_get_submesh_material(mesh, 0, &m));
	g_assert_cmpfloat_with_epsilon(m.diffuse[1], 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(m.diffuse[2], 0.25, EPS);
	g_assert_cmpfloat_with_epsilon(m.diffuse[3], 0.75, EPS);
	g_assert_cmpfloat_with_epsilon(m.ambient[0], 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(m.glossiness, 10.0, EPS);
	g_assert_true(m.alpha_blend);
	g_assert_cmpuint(m.src_blend, ==, 6);
	g_assert_cmpuint(m.dst_blend, ==, 7);
	g_assert_true(m.alpha_test);
	g_assert_cmpuint(m.alpha_test_function, ==, 6);
	g_assert_cmpuint(m.alpha_threshold, ==, 128);
	g_assert_true(m.vertex_colors);
	g_assert_true(m.depth_test);
	g_assert_true(m.depth_write);
	g_assert_false(m.wireframe);
	g_assert_cmpuint(m.clamp_mode, ==, 3);
	g_assert_cmpuint(m.filter_mode, ==, 2);

	/* the strip: triangles from the strip, its own z-buffer property */
	g_assert_cmpstr(lf_mw_mesh_get_submesh_name(mesh, 1), ==, "Strip");
	idx = lf_mw_mesh_get_submesh_indices(mesh, 1, &n);
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpuint(idx[0], ==, 0);
	g_assert_cmpuint(idx[1], ==, 1);
	g_assert_cmpuint(idx[2], ==, 3);
	g_assert_cmpuint(idx[3], ==, 1);
	g_assert_cmpuint(idx[4], ==, 2);
	g_assert_cmpuint(idx[5], ==, 3);
	g_assert_null(lf_mw_mesh_get_submesh_uvs(mesh, 1));
	g_assert_null(lf_mw_mesh_get_submesh_normals(mesh, 1));
	g_assert_null(lf_mw_mesh_get_submesh_colors(mesh, 1));
	lf_mw_mesh_get_submesh_material(mesh, 1, &m);
	g_assert_true(m.depth_test);
	g_assert_false(m.depth_write);
	g_assert_false(m.vertex_colors);
	g_assert_cmpstr(lf_mw_mesh_get_submesh_texture(mesh, 1), ==, "tx_test.tga");
	g_assert_false(lf_mw_mesh_get_submesh_material(mesh, 2, &m));
	g_assert_null(lf_mw_mesh_get_submesh_name(mesh, 2));

	g_assert_true(lf_mw_mesh_get_bounds(mesh, min, max));
	assert_vec3(min, 9, 0, 0);
	assert_vec3(max, 10, 1, 0);

	/* the skeleton: the root and the collision node */
	g_assert_cmpuint(lf_mw_mesh_get_node_count(mesh), ==, 2);
	g_assert_cmpint(lf_mw_mesh_find_node(mesh, "SCENE ROOT"), ==, 0);
	g_assert_cmpint(lf_mw_mesh_find_node(mesh, "nothing"), ==, -1);
	g_assert_cmpint(lf_mw_mesh_get_node_parent(mesh, 1), ==, 0);
	g_assert_cmpint(lf_mw_mesh_get_node_parent(mesh, 0), ==, -1);
	g_assert_cmpfloat_with_epsilon(lf_mw_mesh_get_node_world(mesh, 0)[12], 10.0, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_mesh_get_node_local(mesh, 0)[1], 1.0, EPS);
	g_assert_null(lf_mw_mesh_get_node_world(mesh, 5));
	g_assert_true(lf_mw_mesh_ref(mesh) == mesh);
	lf_mw_mesh_unref(mesh);
}

static void
test_mesh_batch(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_quad();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(LrgStaticBatch) batch = NULL;
	g_autoptr(GError) error = NULL;
	GrlMatrix engine;
	const gfloat *pos;
	guint n_floats;
	guint c;
	gboolean seen5;
	gboolean seen6;

	lf_mw_mesh_get_engine_transform(&engine);
	g_assert_cmpfloat_with_epsilon(engine.m0, 1.0 / LF_MW_UNITS_PER_METRE, 1e-7);
	g_assert_cmpfloat_with_epsilon(engine.m9, 1.0 / LF_MW_UNITS_PER_METRE, 1e-7);
	g_assert_cmpfloat_with_epsilon(engine.m6, -1.0 / LF_MW_UNITS_PER_METRE, 1e-7);
	g_assert_cmpfloat_with_epsilon(engine.m5, 0.0, 1e-7);

	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	g_assert_no_error(error);
	batch = lrg_static_batch_new();
	g_assert_true(lf_mw_mesh_add_to_batch(mesh, batch, NULL, 5, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_static_batch_get_vertex_count(batch), ==, 8);
	g_assert_cmpuint(lrg_static_batch_get_triangle_count(batch), ==, 4);
	seen5 = seen6 = FALSE;
	for (c = 0; c < lrg_static_batch_get_chunk_count(batch); c++) {
		guint material = lrg_static_batch_get_chunk_material(batch, c);

		g_assert_cmpuint(lrg_static_batch_get_chunk_layer(batch, c), ==, 2);
		seen5 = seen5 || material == 5;
		seen6 = seen6 || material == 6;
		if (material != 5)
			continue;
		/* Z-up units to Y-up metres: (10, 1, 0) -> (10, 0, -1) / U */
		pos = lrg_static_batch_get_chunk_positions(batch, c, &n_floats);
		g_assert_cmpuint(n_floats, ==, 12);
		g_assert_cmpfloat_with_epsilon(pos[3], 10.0 / LF_MW_UNITS_PER_METRE, 1e-5);
		g_assert_cmpfloat_with_epsilon(pos[4], 0.0, 1e-5);
		g_assert_cmpfloat_with_epsilon(pos[5], -1.0 / LF_MW_UNITS_PER_METRE, 1e-5);
	}
	g_assert_true(seen5);
	g_assert_true(seen6);

	/* an explicit transform, and a layer the batch refuses */
	{
		g_autoptr(LrgStaticBatch) other = lrg_static_batch_new();
		GrlMatrix identity;

		memset(&identity, 0, sizeof identity);
		identity.m0 = identity.m5 = identity.m10 = identity.m15 = 1.0f;
		g_assert_true(lf_mw_mesh_add_to_batch(mesh, other, &identity, 0, 0, &error));
		g_assert_false(lf_mw_mesh_add_to_batch(mesh, other, &identity, 0, 99, &error));
		g_assert_nonnull(error);
	}
}

static void
test_mesh_obj(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_quad();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, NULL);
	g_autofree gchar *dir = g_dir_make_tmp("lf-mw-obj-XXXXXX", NULL);
	g_autofree gchar *obj = g_build_filename(dir, "quad.obj", NULL);
	g_autofree gchar *mtl = g_build_filename(dir, "quad.mtl", NULL);
	g_autofree gchar *obj_text = NULL;
	g_autofree gchar *mtl_text = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_mw_mesh_write_obj(mesh, obj, "quad.mtl", &error));
	g_assert_no_error(error);
	g_assert_true(g_file_get_contents(obj, &obj_text, NULL, NULL));
	g_assert_true(g_file_get_contents(mtl, &mtl_text, NULL, NULL));
	g_assert_nonnull(strstr(obj_text, "mtllib quad.mtl"));
	g_assert_nonnull(strstr(obj_text, "g Quad\nusemtl m0\n"));
	g_assert_nonnull(strstr(obj_text, "v 10.00000 1.00000 0.00000"));
	g_assert_nonnull(strstr(obj_text, "vt 1.00000 0.00000"));
	g_assert_nonnull(strstr(obj_text, "f 1/1/1 2/2/2 3/3/3"));
	g_assert_nonnull(strstr(obj_text, "f 5 6 8"));
	g_assert_nonnull(strstr(mtl_text, "newmtl m1"));
	g_assert_nonnull(strstr(mtl_text, "map_Kd tx_test.png"));
	g_assert_nonnull(strstr(mtl_text, "d 0.7500"));

	g_assert_false(lf_mw_mesh_write_obj(mesh, "/nonexistent/dir/x.obj", NULL, &error));
	g_assert_nonnull(error);
	g_unlink(obj);
	g_unlink(mtl);
	g_rmdir(dir);
}

static void
test_mesh_skinned(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_skinned();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	const gint *bones;
	const gfloat *weights;
	const guint8 *idx;
	const gfloat *p;
	const gfloat *inv;
	guint n_bones;
	guint n;
	guint b;

	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_mesh_get_submesh_count(mesh), ==, 1);
	g_assert_true(lf_mw_mesh_is_submesh_skinned(mesh, 0));
	g_assert_cmpuint(lf_mw_mesh_get_node_count(mesh), ==, 3);

	bones = lf_mw_mesh_get_submesh_bones(mesh, 0, &n_bones);
	g_assert_cmpuint(n_bones, ==, 2);
	g_assert_cmpstr(lf_mw_mesh_get_node_name(mesh, (guint)bones[0]), ==, "Bone A");
	g_assert_cmpstr(lf_mw_mesh_get_node_name(mesh, (guint)bones[1]), ==, "Bone B");

	weights = lf_mw_mesh_get_submesh_weights(mesh, 0, &idx);
	g_assert_nonnull(weights);
	/* vertex 0: all on bone A; vertex 1: half and half; vertex 2: B */
	for (b = 0; b < 4; b++) {
		if (weights[b] > 0.0f)
			g_assert_cmpuint(idx[b], ==, 0);
	}
	g_assert_cmpfloat_with_epsilon(weights[0] + weights[1] + weights[2] + weights[3], 1.0, EPS);
	{
		gfloat a = 0.0f;
		gfloat bb = 0.0f;

		for (b = 0; b < 4; b++) {
			if (idx[4 + b] == 0)
				a += weights[4 + b];
			else
				bb += weights[4 + b];
		}
		g_assert_cmpfloat_with_epsilon(a, 0.5, EPS);
		g_assert_cmpfloat_with_epsilon(bb, 0.5, EPS);
	}

	/* inverse binds are the skin offsets; the stored pose is the bind
	 * pose, so the posed positions equal the skin-space ones */
	inv = lf_mw_mesh_get_submesh_inverse_bind(mesh, 0, 0);
	g_assert_cmpfloat_with_epsilon(inv[14], -10.0, EPS);
	inv = lf_mw_mesh_get_submesh_inverse_bind(mesh, 0, 1);
	g_assert_cmpfloat_with_epsilon(inv[14], -20.0, EPS);
	g_assert_null(lf_mw_mesh_get_submesh_inverse_bind(mesh, 0, 2));
	p = lf_mw_mesh_get_submesh_positions(mesh, 0, &n);
	g_assert_cmpuint(n, ==, 3);
	assert_vec3(p + 0, 0, 0, 10);
	assert_vec3(p + 3, 0, 0, 15);
	assert_vec3(p + 6, 0, 0, 20);
	p = lf_mw_mesh_get_submesh_skin_positions(mesh, 0);
	assert_vec3(p + 3, 0, 0, 15);
	g_assert_null(lf_mw_mesh_get_submesh_skin_normals(mesh, 0));

	/* world(bone) * inverse_bind(bone) is the identity in the bind pose */
	for (b = 0; b < n_bones; b++) {
		const gfloat *w = lf_mw_mesh_get_node_world(mesh, (guint)bones[b]);
		const gfloat *ib = lf_mw_mesh_get_submesh_inverse_bind(mesh, 0, b);

		g_assert_cmpfloat_with_epsilon(w[14] + ib[14], 0.0, EPS);
	}
}

/* --- animation --- */

static void
test_animation_kf(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_kf();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwAnimation) anim = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) groups = NULL;
	gfloat t[3];
	gfloat q[4];
	gfloat s;
	gfloat start;
	gfloat stop;
	guint rot;
	guint trans;
	guint scale;
	LfMwChannels channels;

	anim = lf_mw_animation_new_from_nif(nif, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mw_animation_is_sequence(anim));
	g_assert_cmpfloat_with_epsilon(lf_mw_animation_get_start_time(anim), 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_animation_get_stop_time(anim), 4.0, EPS);
	g_assert_cmpuint(lf_mw_animation_get_track_count(anim), ==, 2);
	g_assert_cmpstr(lf_mw_animation_get_track_name(anim, 0), ==, "Bone A");
	g_assert_cmpint(lf_mw_animation_find_track(anim, "bone b"), ==, 1);
	g_assert_cmpint(lf_mw_animation_find_track(anim, "bone c"), ==, -1);

	/* text keys and groups */
	g_assert_cmpuint(lf_mw_animation_get_text_key_count(anim), ==, 3);
	g_assert_cmpstr(lf_mw_animation_get_text_key(anim, 0, &start), ==, "Idle: Start");
	g_assert_null(lf_mw_animation_get_text_key(anim, 3, NULL));
	groups = lf_mw_animation_get_group_names(anim);
	g_assert_cmpuint(g_strv_length(groups), ==, 2);
	g_assert_cmpstr(groups[0], ==, "idle");
	g_assert_cmpstr(groups[1], ==, "walk");
	g_assert_true(lf_mw_animation_find_group(anim, "Idle", &start, &stop));
	g_assert_cmpfloat_with_epsilon(start, 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(stop, 2.0, EPS);
	g_assert_true(lf_mw_animation_find_group(anim, "WALK", &start, &stop));
	g_assert_cmpfloat_with_epsilon(start, 2.0, EPS);
	g_assert_cmpfloat_with_epsilon(stop, 4.0, EPS);
	g_assert_false(lf_mw_animation_find_group(anim, "run", NULL, NULL));

	/* bone A: linear translation, slerped rotation, linear scale */
	channels = lf_mw_animation_get_track_keys(anim, 0, &rot, &trans, &scale);
	g_assert_cmpuint(channels, ==, LF_MW_CHANNEL_TRANSLATION | LF_MW_CHANNEL_ROTATION | LF_MW_CHANNEL_SCALE);
	g_assert_cmpuint(rot, ==, 2);
	g_assert_cmpuint(trans, ==, 2);
	g_assert_cmpuint(scale, ==, 2);
	g_assert_cmpint(lf_mw_animation_get_track_rotation_type(anim, 0), ==, LF_MW_KEY_TYPE_LINEAR);
	channels = lf_mw_animation_sample(anim, 0, 1.0f, t, q, &s);
	g_assert_cmpuint(channels, ==, LF_MW_CHANNEL_TRANSLATION | LF_MW_CHANNEL_ROTATION | LF_MW_CHANNEL_SCALE);
	assert_vec3(t, 5, 0, 0);
	g_assert_cmpfloat_with_epsilon(q[0], cos(G_PI / 8.0), EPS);
	g_assert_cmpfloat_with_epsilon(q[3], sin(G_PI / 8.0), EPS);
	g_assert_cmpfloat_with_epsilon(s, 1.5, EPS);
	/* before the first and after the last key */
	lf_mw_animation_sample(anim, 0, -1.0f, t, q, &s);
	assert_vec3(t, 0, 0, 0);
	g_assert_cmpfloat_with_epsilon(q[0], 1.0, EPS);
	lf_mw_animation_sample(anim, 0, 10.0f, t, NULL, &s);
	assert_vec3(t, 10, 0, 0);
	g_assert_cmpfloat_with_epsilon(s, 2.0, EPS);

	/* bone B: Hermite with flat tangents (smoothstep), constant scale */
	channels = lf_mw_animation_sample(anim, 1, 2.0f, t, q, &s);
	g_assert_cmpuint(channels, ==, LF_MW_CHANNEL_TRANSLATION | LF_MW_CHANNEL_SCALE);
	assert_vec3(t, 0, 0, 4);
	g_assert_cmpfloat_with_epsilon(s, 1.0, EPS);
	lf_mw_animation_sample(anim, 1, 1.0f, t, NULL, NULL);
	g_assert_cmpfloat_with_epsilon(t[2], 8.0 * (3.0 * 0.0625 - 2.0 * 0.015625), EPS);
	lf_mw_animation_sample(anim, 1, 3.5f, NULL, NULL, &s);
	g_assert_cmpfloat_with_epsilon(s, 3.0, EPS);
	g_assert_cmpint(lf_mw_animation_get_track_rotation_type(anim, 1), ==, LF_MW_KEY_TYPE_NONE);
	g_assert_cmpuint(lf_mw_animation_sample(anim, 7, 0.0f, t, q, &s), ==, LF_MW_CHANNEL_NONE);
	g_assert_true(lf_mw_animation_ref(anim) == anim);
	lf_mw_animation_unref(anim);
}

/* a node "Door" whose keyframe controller rotates it (a NIF, not a KF) */
static GBytes *
door_nif(void)
{
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *w = lf_test_mw_nif_new();
	GByteArray *b = lf_test_mw_nif_buffer(w);

	lf_test_mw_nif_block(w, "NiNode");
	lf_test_mw_nif_av(b, "Door", -1, 1, 0, NULL, NULL, 1.0f, 0, NULL);
	lf_test_mw_nif_refs(b, 0, NULL);
	lf_tw_u32(b, 0);
	lf_test_mw_nif_block(w, "NiKeyframeController");
	lf_test_mw_nif_time_controller(b, -1, 0, 0.5f, 1.5f, 0);
	lf_tw_i32(b, 2);
	/* XYZ rotation: Z goes 0 -> pi/2 linearly over 0 .. 1 s */
	lf_test_mw_nif_block(w, "NiKeyframeData");
	lf_tw_u32(b, 1);
	lf_tw_u32(b, LF_MW_KEY_TYPE_XYZ_ROTATION);
	lf_tw_f32(b, 0.0f);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, LF_MW_KEY_TYPE_LINEAR);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, (gfloat)(G_PI / 2.0));
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	return lf_test_mw_nif_finish(w, 1, roots);
}

static void
test_animation_nodes(void)
{
	g_autoptr(GBytes) bytes = door_nif();
	g_autoptr(LfMwNif) nif = parse(bytes);
	g_autoptr(LfMwAnimation) anim = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) quad_bytes = lf_test_mw_nif_quad();
	g_autoptr(LfMwNif) quad = parse(quad_bytes);
	g_autoptr(LfMwAnimation) still = NULL;
	gfloat q[4];
	guint rot;

	anim = lf_mw_animation_new_from_nif(nif, &error);
	g_assert_no_error(error);
	g_assert_false(lf_mw_animation_is_sequence(anim));
	g_assert_cmpuint(lf_mw_animation_get_track_count(anim), ==, 1);
	g_assert_cmpstr(lf_mw_animation_get_track_name(anim, 0), ==, "Door");
	g_assert_cmpfloat_with_epsilon(lf_mw_animation_get_start_time(anim), 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_animation_get_stop_time(anim), 1.5, EPS);
	g_assert_cmpint(lf_mw_animation_get_track_rotation_type(anim, 0), ==, LF_MW_KEY_TYPE_XYZ_ROTATION);
	lf_mw_animation_get_track_keys(anim, 0, &rot, NULL, NULL);
	g_assert_cmpuint(rot, ==, 2);
	g_assert_cmpuint(lf_mw_animation_sample(anim, 0, 0.5f, NULL, q, NULL), ==, LF_MW_CHANNEL_ROTATION);
	/* 45 degrees about Z */
	g_assert_cmpfloat_with_epsilon(q[0], cos(G_PI / 8.0), EPS);
	g_assert_cmpfloat_with_epsilon(q[1], 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(q[2], 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(q[3], sin(G_PI / 8.0), EPS);

	still = lf_mw_animation_new_from_nif(quad, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_animation_get_track_count(still), ==, 0);
	g_assert_cmpuint(lf_mw_animation_get_text_key_count(still), ==, 0);
}

/* --- malformed input --- */

/* the first occurrence of @needle in @data (binary safe), or NULL */
static guint8 *
find_bytes(
	guint8      *data,
	gsize        size,
	const gchar *needle
){
	gsize n = strlen(needle);
	gsize i;

	for (i = 0; i + n <= size; i++) {
		if (memcmp(data + i, needle, n) == 0)
			return data + i;
	}
	return NULL;
}

static void
assert_fails(
	GBytes *bytes,
	gint    code
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwNif) nif = lf_mw_nif_new_from_bytes(bytes, "bad.nif", &error);

	g_assert_null(nif);
	g_assert_error(error, LF_ERROR, code);
}

static void
test_nif_truncated(void)
{
	GBytes *(*makers[3])(void) = { lf_test_mw_nif_quad, lf_test_mw_nif_skinned, lf_test_mw_kf };
	guint m;

	for (m = 0; m < 3; m++) {
		g_autoptr(GBytes) bytes = makers[m]();
		gsize size = g_bytes_get_size(bytes);
		gsize cut;

		for (cut = 0; cut < size; cut++) {
			g_autoptr(GBytes) part = g_bytes_new_from_bytes(bytes, 0, cut);
			g_autoptr(GError) error = NULL;
			g_autoptr(LfMwNif) nif = lf_mw_nif_new_from_bytes(part, "cut.nif", &error);

			g_assert_null(nif);
			g_assert_nonnull(error);
			g_assert_true(error->domain == LF_ERROR);
		}
	}
}

static void
test_nif_fuzz(void)
{
	GBytes *(*makers[3])(void) = { lf_test_mw_nif_quad, lf_test_mw_nif_skinned, lf_test_mw_kf };
	g_autoptr(GRand) rand = g_rand_new_with_seed(9404);
	guint parsed;
	guint i;

	parsed = 0;
	for (i = 0; i < 3000; i++) {
		g_autoptr(GBytes) good = makers[i % 3]();
		gsize size = g_bytes_get_size(good);
		guint8 *copy = g_memdup2(g_bytes_get_data(good, NULL), size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfMwNif) nif = NULL;
		g_autoptr(GError) error = NULL;
		guint flips = (guint)g_rand_int_range(rand, 1, 5);
		guint f;

		for (f = 0; f < flips; f++) {
			gsize at = (gsize)g_rand_int_range(rand, 0, (gint32)size);

			copy[at] = (guint8)g_rand_int_range(rand, 0, 256);
		}
		bad = g_bytes_new_take(copy, size);
		nif = lf_mw_nif_new_from_bytes(bad, "fuzz.nif", &error);
		if (nif == NULL) {
			g_assert_nonnull(error);
			continue;
		}
		parsed++;
		/* whatever parsed must build or fail cleanly too */
		{
			g_autoptr(GError) mesh_error = NULL;
			g_autoptr(GError) anim_error = NULL;
			g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, &mesh_error);
			g_autoptr(LfMwAnimation) anim = lf_mw_animation_new_from_nif(nif, &anim_error);
			g_autofree gchar *dump = lf_mw_nif_dump(nif);

			g_assert_true((mesh != NULL) != (mesh_error != NULL));
			g_assert_true((anim != NULL) != (anim_error != NULL));
			if (anim != NULL && lf_mw_animation_get_track_count(anim) > 0) {
				gfloat t[3];
				gfloat q[4];
				gfloat s;

				lf_mw_animation_sample(anim, 0, 1.0f, t, q, &s);
			}
			g_assert_nonnull(dump);
		}
	}
	/* most single-byte changes hit floats and still parse */
	g_assert_cmpuint(parsed, >, 100);
}

/* one root NiNode (block 0) with the given child, plus block 1 */
static GBytes *
two_blocks(
	gint32       child_of_0,
	const gchar *second_type,
	gint32       child_of_1
){
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *w = lf_test_mw_nif_new();
	GByteArray *b = lf_test_mw_nif_buffer(w);

	lf_test_mw_nif_block(w, "NiNode");
	lf_test_mw_nif_av(b, "A", -1, -1, 0, NULL, NULL, 1.0f, 0, NULL);
	lf_test_mw_nif_refs(b, 1, &child_of_0);
	lf_tw_u32(b, 0);
	lf_test_mw_nif_block(w, second_type);
	lf_test_mw_nif_av(b, "B", -1, -1, 0, NULL, NULL, 1.0f, 0, NULL);
	if (strcmp(second_type, "NiNode") == 0) {
		lf_test_mw_nif_refs(b, 1, &child_of_1);
		lf_tw_u32(b, 0);
	} else {
		lf_tw_i32(b, child_of_1);  /* the shape's data */
		lf_tw_i32(b, -1);
	}
	return lf_test_mw_nif_finish(w, 1, roots);
}

static void
test_nif_bad_structure(void)
{
	/* an unknown block type, another version, a dangling reference */
	{
		g_autoptr(GBytes) good = lf_test_mw_nif_quad();
		gsize size = g_bytes_get_size(good);
		guint8 *copy = g_memdup2(g_bytes_get_data(good, NULL), size);
		guint8 *hit = find_bytes(copy, size, "NiAlphaProperty");
		g_autoptr(GBytes) bad = NULL;

		g_assert_nonnull(hit);
		hit[14] = 'X';
		bad = g_bytes_new_take(copy, size);
		assert_fails(bad, LF_ERROR_UNSUPPORTED);
	}
	{
		g_autoptr(GBytes) good = lf_test_mw_nif_quad();
		gsize size = g_bytes_get_size(good);
		guint8 *copy = g_memdup2(g_bytes_get_data(good, NULL), size);
		g_autoptr(GBytes) bad = NULL;

		copy[40] = 0x14;  /* the version word right after the header line */
		bad = g_bytes_new_take(copy, size);
		assert_fails(bad, LF_ERROR_UNSUPPORTED);
	}
	{
		g_autoptr(GBytes) junk = g_bytes_new_static("Gamebryo File Format\n", 21);

		assert_fails(junk, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GBytes) dangling = two_blocks(7, "NiNode", -1);

		assert_fails(dangling, LF_ERROR_INVALID_DATA);
	}
	/* a shape whose data is a node */
	{
		g_autoptr(GBytes) wrong = two_blocks(1, "NiTriShape", 0);

		assert_fails(wrong, LF_ERROR_INVALID_DATA);
	}
	/* a cycle parses, but the mesh refuses it */
	{
		g_autoptr(GBytes) cycle = two_blocks(1, "NiNode", 0);
		g_autoptr(LfMwNif) nif = parse(cycle);
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, &error);
		g_autofree gchar *dump = lf_mw_nif_dump(nif);

		g_assert_null(mesh);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_nonnull(strstr(dump, "shared, see above"));
	}
	/* a triangle naming a vertex the shape does not have */
	{
		g_autoptr(GBytes) good = lf_test_mw_nif_skinned();
		gsize size = g_bytes_get_size(good);
		guint8 *copy = g_memdup2(g_bytes_get_data(good, NULL), size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfMwNif) nif = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwMesh) mesh = NULL;
		guint8 *tri;

		/* the skin's NiTriShapeData: 3 vertices, then triangle 0 1 2 */
		tri = find_bytes(copy, size, "NiTriShapeData");
		g_assert_nonnull(tri);
		/* name (14) + count u16 + has u32 + 36 floats + has u32 + center
		 * and radius (16) + has u32 + flags u16 + has u32 + tri count u16
		 * + points u32, then the first index */
		tri += 14 + 2 + 4 + 36 + 4 + 16 + 4 + 2 + 4 + 2 + 4;
		tri[0] = 9;
		bad = g_bytes_new_take(copy, size);
		nif = parse(bad);
		mesh = lf_mw_mesh_new_from_nif(nif, &error);
		g_assert_null(mesh);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_nonnull(strstr(error->message, "vertex 9"));
	}
	/* a KF with more controllers than bone names */
	{
		static const gint32 roots[1] = { 0 };
		LfTestMwNif *w = lf_test_mw_nif_new();
		GByteArray *b = lf_test_mw_nif_buffer(w);
		g_autoptr(GBytes) kf = NULL;
		g_autoptr(LfMwNif) nif = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwAnimation) anim = NULL;

		lf_test_mw_nif_block(w, "NiSequenceStreamHelper");
		lf_test_mw_nif_string(b, "kf");
		lf_tw_i32(b, -1);
		lf_tw_i32(b, 1);
		lf_test_mw_nif_block(w, "NiKeyframeController");
		lf_test_mw_nif_time_controller(b, -1, 0, 0.0f, 1.0f, -1);
		lf_tw_i32(b, 2);
		lf_test_mw_nif_block(w, "NiKeyframeData");
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		kf = lf_test_mw_nif_finish(w, 1, roots);
		nif = parse(kf);
		anim = lf_mw_animation_new_from_nif(nif, &error);
		g_assert_null(anim);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	/* a missing file */
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_mw_nif_new_from_file("/nonexistent/x.nif", &error));
		g_assert_nonnull(error);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/mw/nif/blocks", test_nif_blocks);
	g_test_add_func("/mw/mesh/quad", test_mesh_quad);
	g_test_add_func("/mw/mesh/batch", test_mesh_batch);
	g_test_add_func("/mw/mesh/obj", test_mesh_obj);
	g_test_add_func("/mw/mesh/skinned", test_mesh_skinned);
	g_test_add_func("/mw/animation/kf", test_animation_kf);
	g_test_add_func("/mw/animation/nodes", test_animation_nodes);
	g_test_add_func("/mw/nif/truncated", test_nif_truncated);
	g_test_add_func("/mw/nif/fuzz", test_nif_fuzz);
	g_test_add_func("/mw/nif/bad-structure", test_nif_bad_structure);

	return g_test_run();
}
