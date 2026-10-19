/*
 * test-m9-models.c - glTF model replacement and added models (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.3 (docs/mods/models.org).  A synthetic ARENA2
 * (fixtures/lf-test-data) gets a mod overlay whose models/ folder holds
 * tiny generated GLB cubes (fixtures/lf-test-gltf): a replacement for
 * ARCH3D model 1000 or 2000, a billboard replacement and a named model.
 * The tests check what the builders produce from synthetic blocks (the
 * batch draws the cube, collision follows it, doors stay the original's),
 * the conversion to Daggerfall units, the material naming convention,
 * the sidecar, the registry's lookups and registrations, and that a
 * malformed model falls back to the original with a warning.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-gltf.h"
#include "formats/lf-mesh-private.h"

#define EPS (1e-3f)
#define S   (LF_WORLD_SCALE)

#define RDB_NAME "N0000999.RDB"
#define RMB_NAME "TESTDOOR.RMB"

typedef struct {
	gchar     *root;
	gchar     *arena2;
	gchar     *models;    /* <root>/mod/models */
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
	LfScene   *scene;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *mod = NULL;

	(void)data;

	f->root = g_dir_make_tmp("lf-m9-models-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
	lf_td_add_interior_data(f->arena2);
	mod = g_build_filename(f->root, "mod", NULL);
	f->models = g_build_filename(mod, "models", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->models, 0755), ==, 0);

	f->vfs = lf_vfs_new(f->arena2);
	lf_vfs_add_overlay(f->vfs, mod, "test-mod");
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->scene);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
	g_free(f->models);
}

static void
write_cube(
	Fixture      *f,
	const gchar  *name,
	gfloat        size,
	const gchar  *material,
	gboolean      with_image
){
	static const gfloat red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(GBytes) glb = NULL;

	glb = lf_tg_cube_glb(size, material, red, with_image);
	lf_tg_write(f->models, name, glb);
}

static void
build_rdb(
	Fixture *f,
	guint32  model_id
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRdbBlock) block = NULL;

	bytes = lf_tb_rdb(model_id, 0);
	block = lf_rdb_block_new_from_bytes(bytes, RDB_NAME, -1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_dungeon_builder_add_rdb(f->scene, block, 0, 0, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);
}

static void
collision_size(
	LfScene *scene,
	gfloat  *min,
	gfloat  *max,
	gfloat  *size
){
	guint axis;

	g_assert_true(lf_collision_geometry_get_bounds(lf_scene_get_collision_geometry(scene),
	                                               min, max));
	for (axis = 0; axis < 3; axis++)
		size[axis] = max[axis] - min[axis];
}

/* --- the conversion --- */

/* glTF metres are engine units: a 2 m cube is 80 Daggerfall units, Y
 * down; every triangle a three-point face of one image submesh */
static void
test_conversion(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfModelRegistry *registry;
	LfMesh *mesh;
	const LfMeshPoint *pts;
	const gchar *key = NULL;
	GrlImage *image;
	gboolean cutout = TRUE;
	guint8 rgba[4];
	gfloat min[3];
	gfloat max[3];
	guint archive;
	guint record;
	guint n_points;
	guint n_faces;
	guint i;

	(void)data;

	write_cube(f, "crate.glb", 2.0f, NULL, FALSE);
	registry = lf_assets_get_model_registry(f->assets);
	path = lf_model_registry_find_file(registry, "CRATE");   /* case ignored */
	g_assert_nonnull(path);

	mesh = lf_model_registry_load_file(registry, path, 77, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh);
	g_assert_true(lf_mesh_is_replacement(mesh));
	g_assert_cmpstr(lf_mesh_get_source(mesh), ==, path);
	g_assert_cmpuint(lf_mesh_get_object_id(mesh), ==, 77);
	g_assert_true(lf_mesh_get_original(mesh) == mesh);
	g_assert_cmpint(lf_mesh_get_collision(mesh), ==, LF_MESH_COLLISION_MODEL);
	g_assert_true(lf_mesh_get_collision_mesh(mesh) == mesh);
	g_assert_cmpuint(lf_mesh_get_triangle_count(mesh), ==, LF_TG_CUBE_TRIANGLES);
	g_assert_cmpuint(lf_mesh_get_submesh_count(mesh), ==, 1);

	/* engine (x, y, z) -> Daggerfall (x, -y, -z) * 40 */
	lf_mesh_get_bounds(mesh, min, max);
	g_assert_cmpfloat_with_epsilon(min[0], -40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[0], 40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(min[1], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mesh_get_radius(mesh), sqrtf(40 * 40 + 80 * 80 + 40 * 40),
	                               EPS);

	/* an unnamed material: its base colour on a white texel */
	g_assert_true(lf_mesh_get_submesh_texture(mesh, 0, &archive, &record));
	g_assert_cmpuint(archive, ==, LF_MESH_NO_TEXTURE);
	g_assert_cmpuint(record, ==, LF_MESH_NO_TEXTURE);
	image = lf_mesh_get_submesh_image(mesh, 0, &key, &cutout);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 1);
	g_assert_nonnull(key);
	g_assert_false(cutout);
	g_assert_true(lf_mesh_get_submesh_color(mesh, 0, rgba));
	g_assert_cmpuint(rgba[0], ==, 255);
	g_assert_cmpuint(rgba[1], ==, 0);

	/* faces are triangles; normals unit length and pointing out of the
	 * cube (+X face: Daggerfall +X too) */
	pts = lf_mesh_get_submesh_points(mesh, 0, &n_points);
	lf_mesh_get_submesh_faces(mesh, 0, &n_faces);
	g_assert_cmpuint(n_faces, ==, LF_TG_CUBE_TRIANGLES);
	g_assert_cmpuint(n_points, ==, 3 * LF_TG_CUBE_TRIANGLES);
	g_assert_cmpfloat_with_epsilon(pts[0].nx, 1.0f, EPS);
	for (i = 0; i < n_points; i++) {
		g_assert_cmpfloat_with_epsilon(pts[i].nx * pts[i].nx + pts[i].ny * pts[i].ny +
		                               pts[i].nz * pts[i].nz, 1.0f, EPS);
		g_assert_true(pts[i].u >= 0.0f && pts[i].u <= 1.0f);
	}

	/* front faces stay front faces: the fanned triangle's normal agrees
	 * with the stored one once in engine space */
	{
		gfloat a[3];
		gfloat b[3];
		gfloat c[3];
		gfloat df[3];
		gfloat n[3];
		gfloat e1[3];
		gfloat e2[3];
		gfloat cross[3];
		guint k;

		df[0] = pts[0].x; df[1] = pts[0].y; df[2] = pts[0].z;
		lf_coords_df_to_engine(df, a);
		df[0] = pts[1].x; df[1] = pts[1].y; df[2] = pts[1].z;
		lf_coords_df_to_engine(df, b);
		df[0] = pts[2].x; df[1] = pts[2].y; df[2] = pts[2].z;
		lf_coords_df_to_engine(df, c);
		df[0] = pts[0].nx; df[1] = pts[0].ny; df[2] = pts[0].nz;
		lf_coords_df_normal_to_engine(df, n);
		for (k = 0; k < 3; k++) {
			e1[k] = b[k] - a[k];
			e2[k] = c[k] - a[k];
		}
		cross[0] = e1[1] * e2[2] - e1[2] * e2[1];
		cross[1] = e1[2] * e2[0] - e1[0] * e2[2];
		cross[2] = e1[0] * e2[1] - e1[1] * e2[0];
		g_assert_cmpfloat(cross[0] * n[0] + cross[1] * n[1] + cross[2] * n[2], >, 0.0f);
	}

	lf_mesh_unref(mesh);
}

/* a material named after a Daggerfall texture draws it, UVs in its
 * original texels; an embedded image becomes its own (cut-out) texture */
static void
test_materials(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *df_path = NULL;
	g_autofree gchar *image_path = NULL;
	g_autofree gchar *missing_path = NULL;
	g_autoptr(LfMesh) df = NULL;
	g_autoptr(LfMesh) img = NULL;
	g_autoptr(LfMesh) missing = NULL;
	g_autoptr(LfModelBatch) batch = NULL;
	LfModelRegistry *registry;
	const LfMeshPoint *pts;
	GrlImage *image;
	gboolean cutout = FALSE;
	gfloat max_u;
	gfloat max_v;
	guint archive;
	guint record;
	guint n_points;
	guint i;

	(void)data;

	registry = lf_assets_get_model_registry(f->assets);
	write_cube(f, "dfu.glb", 1.0f, "TEXTURE.210 [Index=3]", FALSE);
	write_cube(f, "short.glb", 1.0f, "texture.210_2.001", FALSE);
	write_cube(f, "image.glb", 1.0f, "Painted", TRUE);
	write_cube(f, "missing.glb", 1.0f, "TEXTURE.399 [Index=0]", FALSE);
	df_path = lf_model_registry_find_file(registry, "dfu");
	image_path = lf_model_registry_find_file(registry, "image");
	missing_path = lf_model_registry_find_file(registry, "missing");

	df = lf_model_registry_load_file(registry, df_path, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mesh_get_submesh_texture(df, 0, &archive, &record));
	g_assert_cmpuint(archive, ==, 210);
	g_assert_cmpuint(record, ==, 3);
	g_assert_null(lf_mesh_get_submesh_image(df, 0, NULL, NULL));
	pts = lf_mesh_get_submesh_points(df, 0, &n_points);
	max_u = 0.0f;
	max_v = 0.0f;
	for (i = 0; i < n_points; i++) {
		max_u = MAX(max_u, pts[i].u);
		max_v = MAX(max_v, pts[i].v);
	}
	/* TEXTURE.210 records are 8 x 4 texels */
	g_assert_cmpfloat_with_epsilon(max_u, 8.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max_v, 4.0f, EPS);

	/* the short form, with an exporter's suffix, and climate swaps in
	 * the batch like any ARCH3D surface */
	{
		g_autofree gchar *short_path = lf_model_registry_find_file(registry, "short");
		g_autoptr(LfMesh) shortm = lf_model_registry_load_file(registry, short_path, 0, NULL,
		                                                       &error);

		g_assert_no_error(error);
		g_assert_true(lf_mesh_get_submesh_texture(shortm, 0, &archive, &record));
		g_assert_cmpuint(archive, ==, 210);
		g_assert_cmpuint(record, ==, 2);
	}

	img = lf_model_registry_load_file(registry, image_path, 0, NULL, &error);
	g_assert_no_error(error);
	image = lf_mesh_get_submesh_image(img, 0, NULL, &cutout);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 2);
	g_assert_cmpint(grl_image_get_height(image), ==, 2);
	g_assert_true(cutout);

	/* the batch: one Daggerfall material and one image material */
	batch = lf_model_batch_new(f->assets);
	g_assert_true(lf_model_batch_add_mesh(batch, df, NULL, 0, &error));
	g_assert_true(lf_model_batch_add_mesh(batch, img, NULL, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_model_batch_get_material_count(batch), ==, 2);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(batch), ==, 2 * LF_TG_CUBE_TRIANGLES);
	g_assert_true(lf_model_batch_get_material_texture(batch, 0, &archive, &record));
	g_assert_cmpuint(archive, ==, 210);
	g_assert_null(lf_model_batch_get_material_key(batch, 0));
	g_assert_true(lf_model_batch_get_material_texture(batch, 1, &archive, &record));
	g_assert_cmpuint(archive, ==, LF_MESH_NO_TEXTURE);
	g_assert_nonnull(lf_model_batch_get_material_key(batch, 1));

	/* a Daggerfall texture the data lacks is an error */
	missing = lf_model_registry_load_file(registry, missing_path, 0, NULL, &error);
	g_assert_null(missing);
	g_assert_nonnull(error);
}

/* --- builders --- */

/* model 1000 of a synthetic RDB block replaced by a 2 m cube: the batch
 * draws the cube and the collision is the cube's, where the quad was */
static void
test_dungeon_replacement(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfScene) plain = NULL;
	LfMesh *mesh;
	gfloat min[3];
	gfloat max[3];
	gfloat size[3];
	gfloat plain_min[3];
	gfloat plain_max[3];
	gfloat plain_size[3];

	(void)data;

	/* the original first, in a scene of its own over a separate store */
	{
		g_autoptr(LfVfs) vfs = lf_vfs_new(f->arena2);
		g_autoptr(LfAssets) assets = lf_assets_new(vfs, NULL);
		g_autoptr(GBytes) bytes = lf_tb_rdb(1000, 0);
		g_autoptr(GError) error = NULL;
		g_autoptr(LfRdbBlock) block = lf_rdb_block_new_from_bytes(bytes, RDB_NAME, -1, &error);

		plain = lf_scene_new(assets, NULL);
		g_assert_true(lf_dungeon_builder_add_rdb(plain, block, 0, 0, TRUE, NULL, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(plain)), ==, 2);
		collision_size(plain, plain_min, plain_max, plain_size);
	}

	write_cube(f, "1000.glb", 2.0f, NULL, FALSE);
	build_rdb(f, 1000);

	mesh = lf_assets_get_mesh(f->assets, 1000, NULL);
	g_assert_nonnull(mesh);
	g_assert_true(lf_mesh_is_replacement(mesh));
	g_assert_cmpuint(lf_mesh_get_object_id(mesh), ==, 1000);
	g_assert_false(lf_mesh_is_replacement(lf_mesh_get_original(mesh)));
	g_assert_cmpuint(lf_mesh_get_triangle_count(lf_mesh_get_original(mesh)), ==, 2);
	g_assert_cmpuint(lf_model_registry_get_replaced_count(lf_assets_get_model_registry(f->assets)),
	                 ==, 1);

	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==,
	                 LF_TG_CUBE_TRIANGLES);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene)),
	                 ==, LF_TG_CUBE_TRIANGLES);

	/* the cube's 2 m box stands where the quad lay: same floor height,
	 * centred on the quad's centre */
	collision_size(f->scene, min, max, size);
	g_assert_cmpfloat_with_epsilon(size[0], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(size[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(size[2], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(min[1], plain_min[1], EPS);
	g_assert_cmpfloat_with_epsilon((min[0] + max[0]) / 2.0f, plain_min[0], 0.5f);
	g_assert_cmpfloat_with_epsilon((min[2] + max[2]) / 2.0f, plain_max[2], 0.5f);
}

/* an RMB building model replaced: drawn and collided as the cube, its
 * static door still the original's door face */
static void
test_exterior_doors_kept(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	const LfSceneObjectStaticDoor *rec;
	LfSceneObject *door;
	LfBuildOptions options;

	(void)data;

	write_cube(f, "2000.glb", 3.0f, NULL, FALSE);
	bytes = lf_tb_rmb(2000, 1024, 2048, 0);
	block = lf_rmb_block_new_from_bytes(bytes, RMB_NAME, &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 1, 0, &options, &error));
	g_assert_no_error(error);

	/* the cube and 16 x 16 ground tiles */
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(f->scene)), ==,
	                 LF_TG_CUBE_TRIANGLES + 512);

	/* the door the original's TEXTURE.074 face defines */
	g_assert_cmpuint(lf_scene_get_object_count(f->scene), ==, 1);
	door = lf_scene_get_object(f->scene, 0);
	g_assert_cmpint(lf_scene_object_get_kind(door), ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	rec = lf_scene_object_get_static_door(door);
	g_assert_cmpint(rec->type, ==, LF_STATIC_DOOR_TYPE_BUILDING);
	g_assert_cmpfloat_with_epsilon(rec->centre[0], 5.0f * S, EPS);
	g_assert_cmpfloat_with_epsilon(rec->centre[2], -5.0f * S, EPS);
	g_assert_cmpfloat_with_epsilon(rec->size[0], 10.0f * S, EPS);
}

/* a sidecar scales, turns and lifts the model and can drop its
 * collision or keep the original's */
static void
test_sidecar(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	LfModelRegistry *registry;
	gfloat min[3];
	gfloat max[3];

	(void)data;

	registry = lf_assets_get_model_registry(f->assets);
	write_cube(f, "box.glb", 2.0f, NULL, FALSE);
	lf_tg_write_text(f->models, "BOX.yaml",
	                 "# a test sidecar\nscale: [0.5, 1, 1]\nrotation: [0, 90, 0]\n"
	                 "offset: [0, 1, 0]\ncollision: none\n");
	path = lf_model_registry_find_file(registry, "box");
	mesh = lf_model_registry_load_file(registry, path, 0, NULL, &error);
	g_assert_no_error(error);

	/* x squeezed to +-0.5 m, then turned onto z: x +-1 m, z +-0.5 m;
	 * y: 1 .. 3 m engine = -120 .. -40 Daggerfall */
	lf_mesh_get_bounds(mesh, min, max);
	g_assert_cmpfloat_with_epsilon(min[0], -40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[0], 40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[2], 20.0f, EPS);
	g_assert_cmpfloat_with_epsilon(min[1], -120.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[1], -40.0f, EPS);
	g_assert_cmpint(lf_mesh_get_collision(mesh), ==, LF_MESH_COLLISION_NONE);
	g_assert_null(lf_mesh_get_collision_mesh(mesh));
	{
		g_autoptr(LfCollisionGeometry) sink = lf_collision_geometry_new();

		g_assert_cmpuint(lf_collision_geometry_append_mesh(sink, mesh, NULL, 0), ==, 0);
	}
	g_clear_pointer(&mesh, lf_mesh_unref);

	/* collision: original, as a replacement of model 1000 */
	lf_tg_write_text(f->models, "box.yaml", "collision: original\n");
	g_assert_true(lf_model_registry_set_replacement(registry, 1000, path, &error));
	lf_assets_clear_models(f->assets);
	build_rdb(f, 1000);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==,
	                 LF_TG_CUBE_TRIANGLES);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene)),
	                 ==, 2);

	/* a mirroring scale keeps the outward winding */
	lf_tg_write_text(f->models, "box.yaml", "scale: [-1, 1, 1]\n");
	mesh = lf_model_registry_load_file(registry, path, 0, NULL, &error);
	g_assert_no_error(error);
	{
		const LfMeshPoint *pts;
		guint n;
		gfloat e1[3];
		gfloat e2[3];
		gfloat cross_df[3];

		pts = lf_mesh_get_submesh_points(mesh, 0, &n);
		e1[0] = pts[1].x - pts[0].x; e1[1] = pts[1].y - pts[0].y; e1[2] = pts[1].z - pts[0].z;
		e2[0] = pts[2].x - pts[0].x; e2[1] = pts[2].y - pts[0].y; e2[2] = pts[2].z - pts[0].z;
		cross_df[0] = e1[1] * e2[2] - e1[2] * e2[1];
		cross_df[1] = e1[2] * e2[0] - e1[0] * e2[2];
		cross_df[2] = e1[0] * e2[1] - e1[1] * e2[0];
		/* Daggerfall space is a rotation of engine space: the sign of
		 * cross . normal is the same in both */
		g_assert_cmpfloat(cross_df[0] * pts[0].nx + cross_df[1] * pts[0].ny +
		                  cross_df[2] * pts[0].nz, >, 0.0f);
	}
	g_clear_pointer(&mesh, lf_mesh_unref);

	/* broken sidecars are errors */
	lf_tg_write_text(f->models, "box.yaml", "scale: [1, 2]\n");
	mesh = lf_model_registry_load_file(registry, path, 0, NULL, &error);
	g_assert_null(mesh);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_tg_write_text(f->models, "box.yaml", "collision: sometimes\n");
	mesh = lf_model_registry_load_file(registry, path, 0, NULL, &error);
	g_assert_null(mesh);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_tg_write_text(f->models, "box.yaml", "scale: 0\n");
	mesh = lf_model_registry_load_file(registry, path, 0, NULL, &error);
	g_assert_null(mesh);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* a billboard replaced by a model: the flat keeps its index and
 * records, the model stands on its base, collides, moves and hides
 * with it; DFU's flat name works too */
static void
test_flat_replacement(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gfloat at[3] = { 10.0f, 0.0f, -10.0f };
	static const gfloat moved[3] = { 12.0f, 0.0f, -10.0f };
	LfTransform engine;
	guint archive;
	guint record;
	gfloat min[3];
	gfloat max[3];
	gfloat size[3];

	(void)data;

	write_cube(f, "504_1.glb", 1.0f, NULL, FALSE);
	write_cube(f, "504_2-0.gltf", 1.0f, NULL, FALSE);   /* a GLB under .gltf: content decides */
	g_assert_true(lf_scene_add_flat(f->scene, 504, 1, at, &error));
	g_assert_true(lf_scene_add_flat(f->scene, 504, 0, at, &error));
	g_assert_true(lf_scene_add_flat(f->scene, 504, 2, at, &error));
	g_assert_no_error(error);

	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 3);
	g_assert_true(lf_scene_get_flat(f->scene, 0, &archive, &record, NULL));
	g_assert_cmpuint(archive, ==, 504);
	g_assert_cmpuint(record, ==, 1);
	g_assert_cmpint(lf_scene_get_flat_model(f->scene, 0), ==, 0);
	g_assert_cmpint(lf_scene_get_flat_model(f->scene, 1), ==, -1);
	g_assert_cmpint(lf_scene_get_flat_model(f->scene, 2), ==, 1);
	g_assert_cmpuint(lf_scene_get_model_count(f->scene), ==, 2);

	g_assert_nonnull(lf_scene_get_model(f->scene, 0, &engine));
	g_assert_cmpfloat_with_epsilon(engine.m[12], 10.0f, EPS);
	g_assert_cmpfloat_with_epsilon(engine.m[14], -10.0f, EPS);

	/* two cubes standing on the flats' base */
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene)),
	                 ==, 2 * LF_TG_CUBE_TRIANGLES);
	collision_size(f->scene, min, max, size);
	g_assert_cmpfloat_with_epsilon(min[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(size[1], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(min[0], 9.5f, EPS);

	lf_scene_set_flat_position(f->scene, 0, moved);
	g_assert_nonnull(lf_scene_get_model(f->scene, 0, &engine));
	g_assert_cmpfloat_with_epsilon(engine.m[12], 12.0f, EPS);
	lf_scene_set_flat_visible(f->scene, 0, FALSE);
	g_assert_false(lf_scene_get_flat_visible(f->scene, 0));
	lf_scene_set_flat_visible(f->scene, 0, TRUE);
	g_assert_true(lf_scene_get_flat_visible(f->scene, 0));

	/* the registry caches the absence too */
	g_assert_null(lf_assets_get_flat_model(f->assets, 504, 0));
	g_assert_nonnull(lf_assets_get_flat_model(f->assets, 504, 1));
}

/*
 * gaps G8: a glTF with a morph target, a clip, PBR textures and a texture
 * transform: the mesh stands in its rest pose with the normal and
 * metallic-gloss maps on its submesh and the U shifted, and carries a rig
 * that poses the clip.
 */
/* gaps G8: COLOR_0 reaches the mesh's points, and the emissive map and
 * factor (times its strength) its emission */
static void
test_colored_model(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) glb = NULL;
	LfModelRegistry *registry;
	LfMesh *mesh;
	const guint8 *colors;
	gfloat emission[3];
	guint n_points;

	(void)data;
	glb = lf_tg_colored_glb();
	lf_tg_write(f->models, "sign.glb", glb);
	registry = lf_assets_get_model_registry(f->assets);
	mesh = lf_model_registry_lookup(registry, "sign", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh);
	g_assert_cmpuint(lf_mesh_get_submesh_count(mesh), ==, 1);
	(void)lf_mesh_get_submesh_points(mesh, 0, &n_points);
	g_assert_cmpuint(n_points, ==, 6);

	/* the first triangle is corners 0, 1, 2: red, green, blue */
	colors = lf_mesh_get_submesh_colors(mesh, 0);
	g_assert_nonnull(colors);
	g_assert_cmpuint(colors[0], ==, 255);
	g_assert_cmpuint(colors[1], ==, 0);
	g_assert_cmpuint(colors[5], ==, 255);
	g_assert_cmpuint(colors[10], ==, 255);
	/* the second is 0, 2, 3: the last corner white at half alpha */
	g_assert_cmpuint(colors[20], ==, 255);
	g_assert_cmpuint(colors[23], ==, 128);

	g_assert_true(lf_mesh_get_submesh_emission(mesh, 0, emission));
	g_assert_cmpfloat_with_epsilon(emission[0], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(emission[1], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(emission[2], 0.0f, EPS);
	g_assert_nonnull(lf_mesh_get_submesh_map(mesh, 0, LF_MESH_MAP_EMISSION));
}

/* points added without colours to a coloured submesh are white, and the
 * points before the first coloured face too */
static void
test_mesh_colors(void)
{
	LfMesh *mesh;
	LfMeshPoint face[3];
	guint8 rgba[12];
	const guint8 *colors;
	guint s;

	mesh = lf_mesh_new(1, 1.0f);
	s = lf_mesh_submesh_for_texture(mesh, 1, 2);
	memset(face, 0, sizeof(face));
	face[1].x = 1.0f;
	face[2].y = 1.0f;
	lf_mesh_add_face(mesh, s, face, 3);
	g_assert_null(lf_mesh_get_submesh_colors(mesh, s));
	memset(rgba, 10, sizeof(rgba));
	lf_mesh_add_face_colored(mesh, s, face, rgba, 3);
	lf_mesh_add_face(mesh, s, face, 3);
	colors = lf_mesh_get_submesh_colors(mesh, s);
	g_assert_nonnull(colors);
	g_assert_cmpuint(colors[0], ==, 255);
	g_assert_cmpuint(colors[11], ==, 255);
	g_assert_cmpuint(colors[12], ==, 10);
	g_assert_cmpuint(colors[23], ==, 10);
	g_assert_cmpuint(colors[24], ==, 255);
	g_assert_cmpuint(colors[35], ==, 255);
	g_assert_false(lf_mesh_get_submesh_emission(mesh, s, NULL));
	lf_mesh_unref(mesh);
}

static void
test_rigged_model(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) glb = NULL;
	LfModelRegistry *registry;
	LfMeshRig *rig;
	LfMesh *mesh;
	const LfMeshPoint *pts;
	GrlImage *map;
	gfloat posed[12];
	guint n_points;

	(void)data;
	glb = lf_tg_rigged_glb();
	lf_tg_write(f->models, "rigged.glb", glb);
	registry = lf_assets_get_model_registry(f->assets);
	mesh = lf_model_registry_lookup(registry, "rigged", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh);

	/* the rest pose: weight 0, a 2 m quad (80 DF units wide) */
	g_assert_cmpuint(lf_mesh_get_submesh_count(mesh), ==, 1);
	pts = lf_mesh_get_submesh_points(mesh, 0, &n_points);
	g_assert_cmpuint(n_points, ==, 6);
	g_assert_cmpfloat_with_epsilon(pts[0].x, -40.0f, EPS);

	/* KHR_texture_transform: U shifted by half a texture */
	g_assert_cmpfloat_with_epsilon(pts[0].u, 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(pts[1].u, 1.5f, EPS);

	/* the normal map and the metallic-gloss map (metallic in red, smoothness in alpha) */
	map = lf_mesh_get_submesh_map(mesh, 0, LF_MESH_MAP_NORMAL);
	g_assert_nonnull(map);
	map = lf_mesh_get_submesh_map(mesh, 0, LF_MESH_MAP_METALLIC);
	g_assert_nonnull(map);
	{
		const guint8 *px;
		gsize size;

		size = 0;
		px = grl_image_get_pixels(map, &size);
		g_assert_cmpuint(size, ==, 16);
		/* pixel 2 was (0,0,255): metallic 1 x 255 -> red 255; roughness 0 x 0.5 -> alpha 255 */
		g_assert_cmpuint(px[8], ==, 255);
		g_assert_cmpuint(px[11], ==, 255);
		/* pixel 0 was (255,0,0): green 0 roughness, blue 0 metallic */
		g_assert_cmpuint(px[0], ==, 0);
	}
	g_assert_null(lf_mesh_get_submesh_map(mesh, 0, LF_MESH_MAP_HEIGHT));

	/* the rig poses the clip: the target's weight rises to 1 */
	rig = lf_mesh_get_rig(mesh);
	g_assert_nonnull(rig);
	g_assert_cmpint(rig->clip, ==, 0);
	g_assert_cmpfloat_with_epsilon(rig->duration, 1.0, 1e-6);
	lrg_gltf_geometry_pose(rig->geometry, rig->clip, 1.0, FALSE);
	g_assert_true(lrg_gltf_geometry_get_posed(rig->geometry, 0, posed, NULL));
	g_assert_cmpfloat_with_epsilon(posed[10], 3.0f, EPS);   /* top-left: 2 + 1 */
	g_assert_cmpfloat_with_epsilon(posed[7], 2.0f, EPS);    /* top-right unmoved */
	lrg_gltf_geometry_pose(rig->geometry, rig->clip, 0.0, FALSE);
	g_assert_true(lrg_gltf_geometry_get_posed(rig->geometry, 0, posed, NULL));
	g_assert_cmpfloat_with_epsilon(posed[10], 2.0f, EPS);

	/* a static model has none */
	{
		g_autoptr(GBytes) cube = lf_tg_cube_glb(1.0f, NULL, NULL, FALSE);
		LfMesh *plain;

		lf_tg_write(f->models, "plain.glb", cube);
		plain = lf_model_registry_lookup(registry, "plain", &error);
		g_assert_no_error(error);
		g_assert_nonnull(plain);
		g_assert_null(lf_mesh_get_rig(plain));
	}
}

/* added models by name: overlay files, registrations, bad names */
static void
test_named_models(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *elsewhere = NULL;
	g_autofree gchar *elsewhere_file = NULL;
	LfModelRegistry *registry;
	LfTransform engine;
	LfMesh *mesh;
	gfloat min[3];
	gfloat max[3];
	gfloat size[3];
	gint index;

	(void)data;

	registry = lf_assets_get_model_registry(f->assets);
	write_cube(f, "Statue.glb", 4.0f, NULL, FALSE);

	lf_transform_identity(&engine);
	engine.m[12] = 5.0f;
	engine.m[14] = 5.0f;
	index = lf_scene_add_named_model(f->scene, "statue", &engine, TRUE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(index, ==, 0);
	collision_size(f->scene, min, max, size);
	g_assert_cmpfloat_with_epsilon(min[0], 3.0f, EPS);
	g_assert_cmpfloat_with_epsilon(size[1], 4.0f, EPS);

	/* cached: the same mesh twice */
	mesh = lf_assets_get_named_model(f->assets, "statue", &error);
	g_assert_true(mesh == lf_model_registry_lookup(registry, "statue", NULL));
	index = lf_scene_add_named_model(f->scene, "statue", NULL, FALSE, &error);
	g_assert_cmpint(index, ==, 1);
	g_assert_cmpuint(lf_scene_get_model_count(f->scene), ==, 2);
	lf_scene_set_model_visible(f->scene, 1, FALSE);

	/* a registration wins over the overlay */
	elsewhere = g_build_filename(f->root, "elsewhere", NULL);
	{
		g_autoptr(GBytes) glb = lf_tg_cube_glb(1.0f, NULL, NULL, FALSE);

		lf_tg_write(elsewhere, "small.glb", glb);
	}
	elsewhere_file = g_build_filename(elsewhere, "small.glb", NULL);
	g_assert_true(lf_model_registry_register(registry, "statue", elsewhere_file, &error));
	mesh = lf_model_registry_lookup(registry, "statue", &error);
	g_assert_no_error(error);
	lf_mesh_get_bounds(mesh, min, max);
	g_assert_cmpfloat_with_epsilon(max[0] - min[0], 40.0f, EPS);

	/* unknown names, bad names, missing files */
	g_assert_null(lf_model_registry_lookup(registry, "nothing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_model_registry_lookup(registry, "../statue", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_model_registry_lookup(registry, "a/b", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_scene_add_named_model(f->scene, "nothing", NULL, TRUE, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_model_registry_register(registry, "x", "/nonexistent/x.glb", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_model_registry_set_replacement(registry, 5, "/nonexistent.glb", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* clearing the cache forgets loaded models, not registrations */
	lf_model_registry_clear_cache(registry);
	g_assert_cmpuint(lf_model_registry_get_replaced_count(registry), ==, 0);
	g_assert_nonnull(lf_model_registry_lookup(registry, "statue", &error));
	g_assert_no_error(error);
}

/* a malformed replacement: a warning, the original drawn and collided */
static void
test_malformed_fallback(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) glb = NULL;
	g_autoptr(GBytes) cut = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfModelRegistry *registry;
	LfMesh *mesh;
	gsize size;

	(void)data;

	lf_tg_write_text(f->models, "1000.glb", "glTF this is not");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*replacement for model 1000*original*");
	build_rdb(f, 1000);
	g_test_assert_expected_messages();

	mesh = lf_assets_get_mesh(f->assets, 1000, NULL);
	g_assert_false(lf_mesh_is_replacement(mesh));
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==, 2);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene)),
	                 ==, 2);

	/* the reasons reach the caller of the explicit call: a GLB cut in
	 * half, a file whose material names a texture the data lacks */
	registry = lf_assets_get_model_registry(f->assets);
	glb = lf_tg_cube_glb(1.0f, NULL, NULL, FALSE);
	size = g_bytes_get_size(glb);
	cut = g_bytes_new_from_bytes(glb, 0, size / 2);
	lf_tg_write(f->models, "half.glb", cut);
	path = lf_model_registry_find_file(registry, "half");
	g_assert_null(lf_model_registry_load_file(registry, path, 0, NULL, &error));
	g_assert_error(error, LRG_GLTF_ERROR, LRG_GLTF_ERROR_INVALID_CONTAINER);
	g_clear_error(&error);

	write_cube(f, "1000.glb", 1.0f, "TEXTURE.399 [Index=0]", FALSE);
	lf_assets_clear_models(f->assets);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*replacement for model 1000*TEXTURE.399*");
	mesh = lf_assets_get_mesh(f->assets, 1000, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_false(lf_mesh_is_replacement(mesh));

	/* a replaced flat whose file is broken stays a billboard */
	lf_tg_write_text(f->models, "504_3.glb", "{ \"asset\": ");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*flat TEXTURE.504 record 3*billboard*");
	{
		static const gfloat at[3] = { 0.0f, 0.0f, 0.0f };

		g_assert_true(lf_scene_add_flat(f->scene, 504, 3, at, &error));
	}
	g_test_assert_expected_messages();
	g_assert_cmpint(lf_scene_get_flat_model(f->scene, 0), ==, -1);
	g_assert_cmpuint(lf_scene_get_model_count(f->scene), ==, 0);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/m9-models/conversion", Fixture, NULL, fixture_setup, test_conversion,
	           fixture_teardown);
	g_test_add("/m9-models/materials", Fixture, NULL, fixture_setup, test_materials,
	           fixture_teardown);
	g_test_add("/m9-models/dungeon-replacement", Fixture, NULL, fixture_setup,
	           test_dungeon_replacement, fixture_teardown);
	g_test_add("/m9-models/exterior-doors-kept", Fixture, NULL, fixture_setup,
	           test_exterior_doors_kept, fixture_teardown);
	g_test_add("/m9-models/sidecar", Fixture, NULL, fixture_setup, test_sidecar,
	           fixture_teardown);
	g_test_add("/m9-models/flat-replacement", Fixture, NULL, fixture_setup,
	           test_flat_replacement, fixture_teardown);
	g_test_add("/m9-models/named-models", Fixture, NULL, fixture_setup, test_named_models,
	           fixture_teardown);
	g_test_add("/m9-models/rigged", Fixture, NULL, fixture_setup, test_rigged_model,
	           fixture_teardown);
	g_test_add("/m9-models/colored", Fixture, NULL, fixture_setup, test_colored_model,
	           fixture_teardown);
	g_test_add_func("/m9-models/mesh-colors", test_mesh_colors);
	g_test_add("/m9-models/malformed-fallback", Fixture, NULL, fixture_setup,
	           test_malformed_fallback, fixture_teardown);

	return g_test_run();
}
