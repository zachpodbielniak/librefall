/*
 * test-dfmod-prefab.c - .dfmod prefabs drawn in place of models (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's MeshReplacement (docs/mods/models.org): a synthetic
 * ARENA2 (fixtures/lf-test-data) and synthetic bundles
 * (fixtures/lf-test-dfmod) whose prefabs are GameObject / Transform /
 * MeshFilter / MeshRenderer / Mesh / Material objects with Unity 2019's
 * field layout, mounted on the VFS as the game mounts them.  Checked: a
 * prefab replaces an ARCH3D model and draws an id ARCH3D lacks through
 * the builders; nested transforms place child meshes (the root's
 * position and rotation dropped, its scale kept); one submesh per
 * material (the material's own texture, a RuntimeMaterials Daggerfall
 * texture, a colour, FinaliseMaterials' swap for a replaced Daggerfall
 * texture); 16- and 32-bit index buffers; colliders; a texture reference
 * that does not resolve (logged, drawn untextured); the climate names
 * and the bundles' precedence; and malformed objects (GError, the
 * original drawn instead, no crash).  No Unity or Daggerfall data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-dfmod.h"
#include "mod/lf-dfmod-private.h"
#include "assets/lf-prefab-models-private.h"
#include "formats/lf-mesh-private.h"

#define EPS (1e-3f)

/* ------------------------------------------------------------------ */
/* building prefabs                                                   */
/* ------------------------------------------------------------------ */

#define MAX_ASSETS (48)

typedef struct {
	LfTestDfmodAsset a[MAX_ASSETS];
	guint            n;
} Bundle;

static guint
add(
	Bundle          *b,
	LfTestDfmodKind  kind,
	const gchar     *name
){
	g_assert_cmpuint(b->n, <, MAX_ASSETS);
	memset(&b->a[b->n], 0, sizeof(b->a[b->n]));
	b->a[b->n].kind = kind;
	b->a[b->n].name = name;
	return b->n++;
}

/* a GameObject with its Transform under @father (a Transform index, -1
 * for a root, which goes in the container as models/<name>.prefab);
 * returns the GameObject, *@out_transform its Transform */
static guint
node_new(
	Bundle       *b,
	const gchar  *name,
	gint          father,
	const gfloat *position,
	const gfloat *rotation,
	const gfloat *scale,
	guint        *out_transform
){
	guint go;
	guint t;

	go = add(b, LF_TEST_DFMOD_GAME_OBJECT, name);
	t = add(b, LF_TEST_DFMOD_TRANSFORM, "");
	b->a[go].refs[b->a[go].n_refs++] = LF_TEST_DFMOD_REF(t);
	b->a[t].owner = LF_TEST_DFMOD_REF(go);
	if (position != NULL)
		memcpy(&b->a[t].v[0], position, sizeof(gfloat) * 3);
	if (rotation != NULL)
		memcpy(&b->a[t].v[3], rotation, sizeof(gfloat) * 4);
	if (scale != NULL)
		memcpy(&b->a[t].v[7], scale, sizeof(gfloat) * 3);
	if (father >= 0) {
		b->a[t].father = LF_TEST_DFMOD_REF(father);
		b->a[father].refs[b->a[father].n_refs++] = LF_TEST_DFMOD_REF(t);
	} else {
		g_autofree gchar *container = NULL;

		container = g_strdup_printf("assets/game/mods/test/models/%s.prefab", name);
		b->a[go].container = g_intern_string(container);
	}
	if (out_transform != NULL)
		*out_transform = t;
	return go;
}

/* a component of GameObject @go */
static guint
component(
	Bundle          *b,
	guint            go,
	LfTestDfmodKind  kind
){
	guint c;

	c = add(b, kind, "");
	b->a[c].owner = LF_TEST_DFMOD_REF(go);
	b->a[go].refs[b->a[go].n_refs++] = LF_TEST_DFMOD_REF(c);
	return c;
}

/* MeshFilter + MeshRenderer on @go for @mesh; returns the renderer */
static guint
draw(
	Bundle *b,
	guint   go,
	guint   mesh
){
	guint f;

	f = component(b, go, LF_TEST_DFMOD_MESH_FILTER);
	b->a[f].refs[0] = LF_TEST_DFMOD_REF(mesh);
	b->a[f].n_refs = 1;
	return component(b, go, LF_TEST_DFMOD_MESH_RENDERER);
}

static void
renderer_material(
	Bundle *b,
	guint   renderer,
	gint    ref
){
	b->a[renderer].refs[b->a[renderer].n_refs++] = ref;
}

static guint
material(
	Bundle       *b,
	const gchar  *name,
	gint          texture,
	gfloat        r,
	gfloat        g,
	gfloat        bl
){
	guint m;

	m = add(b, LF_TEST_DFMOD_MATERIAL, name);
	b->a[m].refs[0] = texture;
	b->a[m].v[0] = r;
	b->a[m].v[1] = g;
	b->a[m].v[2] = bl;
	b->a[m].v[3] = 1.0f;
	return m;
}

/* --- geometry, in Unity space --- */

/* two quads: a 1 m floor at y 0 facing up, a 1 m wall at z 0.5 facing -z;
 * clockwise from the front (Unity's front faces) */
static const gfloat CROSS_POS[] = {
	-0.5f, 0.0f, -0.5f,   0.5f, 0.0f, -0.5f,   0.5f, 0.0f, 0.5f,   -0.5f, 0.0f, 0.5f,
	-0.5f, 0.0f, 0.5f,    0.5f, 0.0f, 0.5f,    0.5f, 1.0f, 0.5f,   -0.5f, 1.0f, 0.5f
};
static const gfloat CROSS_NRM[] = {
	0, 1, 0,  0, 1, 0,  0, 1, 0,  0, 1, 0,
	0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1
};
static const gfloat CROSS_UV[] = {
	0, 0,  1, 0,  1, 1,  0, 1,
	0, 0,  1, 0,  1, 1,  0, 1
};
static const guint32 CROSS_IDX[] = { 0, 3, 2,  0, 2, 1,  4, 7, 6,  4, 6, 5 };
static const guint CROSS_ONE[] = { 12 };
static const guint CROSS_TWO[] = { 6, 6 };

/* one small triangle at the origin */
static const gfloat TRI_POS[] = { 0.0f, 0.0f, 0.0f,  0.1f, 0.0f, 0.0f,  0.0f, 0.0f, 0.1f };
static const guint32 TRI_IDX[] = { 0, 2, 1 };
static const guint TRI_ONE[] = { 3 };

/* three triangles, one per submesh */
static const gfloat TRIS_POS[] = {
	0, 0, 0,  1, 0, 0,  0, 0, 1,
	2, 0, 0,  3, 0, 0,  2, 0, 1,
	4, 0, 0,  5, 0, 0,  4, 0, 1,
	6, 0, 0,  7, 0, 0,  6, 0, 1
};
static const gfloat TRIS_UV[] = {
	0, 0,  1, 0,  0, 1,   0, 0,  1, 0,  0, 1,   0, 0,  1, 0,  0, 1,   0, 0,  1, 0,  0, 1
};
static const guint32 TRIS_IDX[] = { 0, 2, 1,  3, 5, 4,  6, 8, 7,  9, 11, 10 };
static const guint TRIS_FOUR[] = { 3, 3, 3, 3 };

static guint
mesh(
	Bundle        *b,
	const gchar   *name,
	const gfloat  *positions,
	const gfloat  *normals,
	const gfloat  *uvs,
	guint          n_vertices,
	const guint32 *indices,
	const guint   *counts,
	guint          n_submeshes,
	gboolean       wide
){
	guint m;

	m = add(b, LF_TEST_DFMOD_MESH, name);
	b->a[m].positions = positions;
	b->a[m].normals = normals;
	b->a[m].uvs = uvs;
	b->a[m].n_vertices = n_vertices;
	b->a[m].indices = indices;
	b->a[m].submesh_counts = counts;
	b->a[m].n_submeshes = n_submeshes;
	b->a[m].wide = wide;
	return m;
}

/* the bundle as an LfDfmod named @name */
static LfDfmod *
open_bundle(
	Bundle      *b,
	const gchar *name
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmod *mod;

	bytes = lf_test_dfmod_build(NULL, b->a, b->n);
	mod = lf_dfmod_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod);
	return mod;
}

/* ------------------------------------------------------------------ */
/* the fixture: a synthetic ARENA2 with bundles mounted on its VFS     */
/* ------------------------------------------------------------------ */

typedef struct {
	gchar     *root;
	gchar     *arena2;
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
	(void)data;

	f->root = g_dir_make_tmp("lf-dfmod-prefab-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
	lf_td_add_interior_data(f->arena2);
	f->vfs = lf_vfs_new(f->arena2);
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
}

static void
mount(
	Fixture     *f,
	Bundle      *b,
	const gchar *name
){
	g_autoptr(LfDfmod) mod = NULL;
	g_autofree gchar *owner = NULL;

	mod = open_bundle(b, name);
	owner = g_strconcat(LF_DFMOD_OWNER_PREFIX, name, NULL);
	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), owner);
}

/* the prefab @name of @mod, read */
static LfDfmodPrefab *
load(
	LfDfmod      *mod,
	const gchar  *name,
	GError      **error
){
	LfDfmodAsset *asset;

	asset = lf_dfmod_find_prefab(mod, name);
	g_assert_nonnull(asset);
	g_assert_cmpint(lf_dfmod_asset_get_kind(asset), ==, LF_DFMOD_ASSET_PREFAB);
	return lf_dfmod_load_prefab(mod, asset, NULL, error);
}

/* every face of submesh @s winds front-facing: its normal (engine
 * space) agrees with the triangle's winding once fanned */
static void
assert_front_facing(
	LfMesh *m,
	guint   s
){
	const LfMeshPoint *pts;
	guint n_points;
	guint i;

	pts = lf_mesh_get_submesh_points(m, s, &n_points);
	for (i = 0; i + 2 < n_points; i += 3) {
		gfloat p[3][3];
		gfloat df[3];
		gfloat n[3];
		gfloat e1[3];
		gfloat e2[3];
		gfloat c[3];
		guint k;

		for (k = 0; k < 3; k++) {
			df[0] = pts[i + k].x;
			df[1] = pts[i + k].y;
			df[2] = pts[i + k].z;
			lf_coords_df_to_engine(df, p[k]);
		}
		df[0] = pts[i].nx;
		df[1] = pts[i].ny;
		df[2] = pts[i].nz;
		lf_coords_df_normal_to_engine(df, n);
		for (k = 0; k < 3; k++) {
			e1[k] = p[1][k] - p[0][k];
			e2[k] = p[2][k] - p[0][k];
		}
		c[0] = e1[1] * e2[2] - e1[2] * e2[1];
		c[1] = e1[2] * e2[0] - e1[0] * e2[2];
		c[2] = e1[0] * e2[1] - e1[1] * e2[0];
		g_assert_cmpfloat(c[0] * n[0] + c[1] * n[1] + c[2] * n[2], >, 0.0f);
	}
}

/* ------------------------------------------------------------------ */
/* tests                                                              */
/* ------------------------------------------------------------------ */

/* prefab "1000" replaces the synthetic ARCH3D quad: the dungeon builder
 * draws its four triangles, collides with them (no collider), and the
 * original stays behind it for its layout */
static void
test_replaces_classic(
	Fixture       *f,
	gconstpointer  data
){
	static const gfloat four[3] = { 4.0f, 4.0f, 4.0f };
	g_autoptr(GBytes) rdb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	Bundle b;
	LfMesh *m;
	gfloat lo[3];
	gfloat hi[3];
	guint go;
	guint r;
	guint quad;

	(void)data;

	memset(&b, 0, sizeof(b));
	quad = mesh(&b, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1, FALSE);
	go = node_new(&b, "1000", -1, NULL, NULL, four, NULL);
	r = draw(&b, go, quad);
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "red", 0, 1.0f, 0.0f, 0.0f)));
	mount(f, &b, "testmod");

	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_true(lf_mesh_is_replacement(m));
	g_assert_true(g_str_has_prefix(lf_mesh_get_source(m), "dfmod:testmod/"));
	g_assert_cmpuint(lf_mesh_get_object_id(m), ==, 1000);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 4);
	g_assert_false(lf_mesh_is_replacement(lf_mesh_get_original(m)));
	g_assert_cmpuint(lf_mesh_get_triangle_count(lf_mesh_get_original(m)), ==, 2);
	g_assert_true(lf_mesh_get_collision_mesh(m) == m);
	g_assert_cmpuint(lf_model_registry_get_prefab_count(lf_assets_get_model_registry(f->assets)),
	                 ==, 1);
	assert_front_facing(m, 0);

	/* the root scale 4 multiplies: 4 m floor, 4 m wall, Daggerfall Y down */
	lf_mesh_get_bounds(m, lo, hi);
	g_assert_cmpfloat_with_epsilon(lo[0], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[0], 80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lo[1], -160.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lo[2], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[2], 80.0f, EPS);

	rdb = lf_tb_rdb(1000, 0);
	block = lf_rdb_block_new_from_bytes(rdb, "N0000999.RDB", -1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_dungeon_builder_add_rdb(f->scene, block, 0, 0, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==, 4);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(f->scene)), ==, 4);
}

/* an id ARCH3D lacks draws from its prefab in a town block, colliding
 * with its BoxCollider; nothing is skipped */
static void
test_new_id(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	LfBuildOptions options;
	LfMesh *m;
	LfMesh *collider;
	gfloat lo[3];
	gfloat hi[3];
	Bundle b;
	guint go;
	guint r;
	guint box;

	(void)data;

	memset(&b, 0, sizeof(b));
	go = node_new(&b, "777777", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1,
	                      FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "grey", 0, 0.5f, 0.5f, 0.5f)));
	box = component(&b, go, LF_TEST_DFMOD_BOX_COLLIDER);
	b.a[box].v[0] = 0.0f;   /* centre */
	b.a[box].v[1] = 1.0f;
	b.a[box].v[2] = 0.0f;
	b.a[box].v[3] = 2.0f;   /* size */
	b.a[box].v[4] = 2.0f;
	b.a[box].v[5] = 2.0f;
	mount(f, &b, "newmod");

	m = lf_assets_get_mesh(f->assets, 777777, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_true(lf_mesh_get_original(m) == m);
	collider = lf_mesh_get_collision_mesh(m);
	g_assert_nonnull(collider);
	g_assert_true(collider != m);
	g_assert_cmpuint(lf_mesh_get_triangle_count(collider), ==, 12);
	lf_mesh_get_bounds(collider, lo, hi);
	g_assert_cmpfloat_with_epsilon(lo[0], -40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[0], 40.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lo[1], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[1], 0.0f, EPS);

	rmb = lf_tb_rmb(777777, 1024, 2048, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTDOOR.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 1, 0, &options, &error));
	g_assert_no_error(error);
	/* the prefab's four triangles drawn; its box and the 16 x 16 ground collide */
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), >=, 4);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(f->scene)), ==, 12 + 512);
}

/* the Transform hierarchy: the root's position and rotation dropped, its
 * scale kept; a child turned 90 degrees about Y moved 1 m along X; a
 * grandchild 1 m up with a triangle; an inactive child and a disabled
 * renderer drawn nothing; a MeshCollider on the grandchild */
static void
test_nested_transforms(
	Fixture       *f,
	gconstpointer  data
){
	static const gfloat far[3] = { 100.0f, 100.0f, 100.0f };
	static const gfloat tilt[4] = { 0.3826834f, 0.0f, 0.0f, 0.9238795f };
	static const gfloat two[3] = { 2.0f, 2.0f, 2.0f };
	static const gfloat x1[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat y1[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat turn[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(GError) error = NULL;
	LfMesh *m;
	gfloat lo[3];
	gfloat hi[3];
	Bundle b;
	guint root;
	guint child;
	guint grand;
	guint off;
	guint t_root;
	guint t_child;
	guint tri;
	guint r;
	guint red;
	guint mc;

	(void)data;

	memset(&b, 0, sizeof(b));
	tri = mesh(&b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE);
	red = material(&b, "red", 0, 1.0f, 0.0f, 0.0f);
	root = node_new(&b, "1000", -1, far, tilt, two, &t_root);
	child = node_new(&b, "arm", (gint)t_root, x1, turn, NULL, &t_child);
	grand = node_new(&b, "hand", (gint)t_child, y1, NULL, NULL, NULL);
	r = draw(&b, grand, tri);
	renderer_material(&b, r, LF_TEST_DFMOD_REF(red));
	mc = component(&b, grand, LF_TEST_DFMOD_MESH_COLLIDER);
	b.a[mc].refs[0] = LF_TEST_DFMOD_REF(tri);

	/* an inactive child with a mesh, and a disabled renderer */
	off = node_new(&b, "hidden", (gint)t_root, NULL, NULL, NULL, NULL);
	r = draw(&b, off, tri);
	renderer_material(&b, r, LF_TEST_DFMOD_REF(red));
	b.a[off].inactive = TRUE;
	r = draw(&b, child, tri);
	renderer_material(&b, r, LF_TEST_DFMOD_REF(red));
	b.a[r].inactive = TRUE;
	(void)root;

	mod = open_bundle(&b, "nested");
	prefab = load(mod, "1000", &error);
	g_assert_no_error(error);
	g_assert_nonnull(prefab);
	g_assert_cmpuint(prefab->n_nodes, ==, 3);
	g_assert_cmpuint(prefab->parts->len, ==, 1);
	g_assert_cmpuint(prefab->colliders->len, ==, 1);
	g_assert_cmpuint(prefab->n_triangles, ==, 1);
	g_assert_cmpuint(prefab->unresolved, ==, 0);

	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), "dfmod:nested");
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 1);

	/* (0 0 0) -> (2 2 0); (0.1 0 0) turned to (0 0 -0.1) -> (2 2 -0.2);
	 * (0 0 0.1) turned to (0.1 0 0) -> (2.2 2 0); Daggerfall (x, -y, z) * 40 */
	lf_mesh_get_bounds(m, lo, hi);
	g_assert_cmpfloat_with_epsilon(lo[0], 80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[0], 88.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lo[1], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[1], -80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lo[2], -8.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[2], 0.0f, EPS);
	assert_front_facing(m, 0);

	/* the MeshCollider sits where the drawn triangle does */
	lf_mesh_get_bounds(lf_mesh_get_collision_mesh(m), lo, hi);
	g_assert_cmpuint(lf_mesh_get_triangle_count(lf_mesh_get_collision_mesh(m)), ==, 1);
	g_assert_cmpfloat_with_epsilon(lo[0], 80.0f, EPS);
	g_assert_cmpfloat_with_epsilon(hi[0], 88.0f, EPS);
}

/* one submesh per material: the material's own texture (scaled), a
 * RuntimeMaterials Daggerfall texture, a plain colour, and a material
 * named like a Daggerfall texture a loose file replaces */
static void
test_submesh_materials(
	Fixture       *f,
	gconstpointer  data
){
	static const gint runtime[] = { 1, 210, 1, 1 };
	static const guint8 pixels[16] = {
		255, 0, 0, 255,   0, 255, 0, 255,   0, 0, 255, 255,   255, 255, 255, 255
	};
	g_autoptr(GBytes) tex_bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) png = NULL;
	g_autofree gchar *overlay = NULL;
	g_autofree gchar *textures = NULL;
	g_autofree gchar *png_path = NULL;
	Bundle b;
	LfMesh *m;
	guint go;
	guint r;
	guint tex;
	guint own;
	guint beh;
	guint script;
	guint s;
	gboolean seen_image;
	gboolean seen_df;
	gboolean seen_white;
	gboolean seen_named;

	(void)data;

	/* a loose replacement for TEXTURE.210 record 2 */
	overlay = g_build_filename(f->root, "loose", NULL);
	textures = g_build_filename(overlay, "Textures", NULL);
	g_assert_cmpint(g_mkdir_with_parents(textures, 0755), ==, 0);
	png_path = g_build_filename(textures, "210_2-0.png", NULL);
	png = grl_image_new_from_pixels(2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	g_assert_true(grl_image_export(png, png_path));
	lf_vfs_add_overlay(f->vfs, overlay, "loose");

	memset(&b, 0, sizeof(b));
	tex_bytes = g_bytes_new(pixels, sizeof(pixels));
	tex = add(&b, LF_TEST_DFMOD_TEXTURE, "bricks");
	b.a[tex].format = 4;   /* RGBA32 */
	b.a[tex].width = 2;
	b.a[tex].height = 2;
	b.a[tex].data = tex_bytes;
	own = material(&b, "bricks", LF_TEST_DFMOD_REF(tex), 1.0f, 1.0f, 1.0f);
	b.a[own].v[4] = 2.0f;   /* _MainTex scale 2 x 1 */
	b.a[own].v[5] = 1.0f;
	script = add(&b, LF_TEST_DFMOD_SCRIPT, "RuntimeMaterials");

	go = node_new(&b, "1000", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "tris", TRIS_POS, NULL, TRIS_UV, 12, TRIS_IDX, TRIS_FOUR, 4, FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(own));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "placeholder", 0, 1, 1, 1)));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "green", 0, 0.0f, 1.0f, 0.0f)));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "210_2-0", 0, 1, 1, 1)));
	beh = component(&b, go, LF_TEST_DFMOD_BEHAVIOUR);
	b.a[beh].refs[0] = LF_TEST_DFMOD_REF(script);
	b.a[beh].runtime = runtime;
	b.a[beh].n_runtime = 1;
	mount(f, &b, "materials");

	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_submesh_count(m), ==, 4);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 4);

	seen_image = seen_df = seen_white = seen_named = FALSE;
	for (s = 0; s < lf_mesh_get_submesh_count(m); s++) {
		const LfMeshPoint *pts;
		const gchar *key;
		GrlImage *image;
		gboolean cutout;
		guint archive;
		guint record;
		guint n;
		guint k;

		lf_mesh_get_submesh_texture(m, s, &archive, &record);
		image = lf_mesh_get_submesh_image(m, s, &key, &cutout);
		pts = lf_mesh_get_submesh_points(m, s, &n);
		g_assert_cmpuint(n, ==, 3);
		if (image != NULL && g_str_has_prefix(key, "materials#tex:")) {
			gfloat max_u;

			/* the bundle's texture, its UVs scaled by _MainTex_ST and
			 * flipped to rows from the top */
			seen_image = TRUE;
			g_assert_cmpint(grl_image_get_width(image), ==, 2);
			max_u = 0.0f;
			for (k = 0; k < n; k++) {
				max_u = MAX(max_u, pts[k].u);
				g_assert_true(pts[k].v == 0.0f || pts[k].v == 1.0f);
			}
			g_assert_cmpfloat_with_epsilon(max_u, 2.0f, EPS);
		} else if (image != NULL) {
			const guint8 *colors;

			/* the colour on the shared white texel */
			seen_white = TRUE;
			g_assert_cmpstr(key, ==, "prefab#white");
			colors = lf_mesh_get_submesh_colors(m, s);
			g_assert_nonnull(colors);
			g_assert_cmpuint(colors[0], ==, 0);
			g_assert_cmpuint(colors[1], ==, 255);
		} else if (record == 1) {
			/* RuntimeMaterials: TEXTURE.210 record 1, UVs in its 8 x 4 texels */
			seen_df = TRUE;
			g_assert_cmpuint(archive, ==, 210);
			for (k = 0; k < n; k++)
				g_assert_cmpfloat(pts[k].u, <=, 8.0f + EPS);
		} else {
			/* "210_2-0" with a loose TEXTURE.210 record 2: the Daggerfall material */
			seen_named = TRUE;
			g_assert_cmpuint(archive, ==, 210);
			g_assert_cmpuint(record, ==, 2);
		}
	}
	g_assert_true(seen_image);
	g_assert_true(seen_df);
	g_assert_true(seen_white);
	g_assert_true(seen_named);
}

/* 16- and 32-bit index buffers give the same triangles */
static void
test_index_widths(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) narrow = NULL;
	g_autoptr(LfDfmodPrefab) wide = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmodPrefabPart *a;
	LfDfmodPrefabPart *c;
	Bundle b;
	guint go;
	guint i;

	memset(&b, 0, sizeof(b));
	go = node_new(&b, "100", -1, NULL, NULL, NULL, NULL);
	draw(&b, go, mesh(&b, "narrow", CROSS_POS, NULL, NULL, 8, CROSS_IDX, CROSS_TWO, 2, FALSE));
	go = node_new(&b, "200", -1, NULL, NULL, NULL, NULL);
	draw(&b, go, mesh(&b, "wide", CROSS_POS, NULL, NULL, 8, CROSS_IDX, CROSS_TWO, 2, TRUE));
	mod = open_bundle(&b, "indices");

	narrow = load(mod, "100", &error);
	g_assert_no_error(error);
	wide = load(mod, "200", &error);
	g_assert_no_error(error);
	a = (LfDfmodPrefabPart *)g_ptr_array_index(narrow->parts, 0);
	c = (LfDfmodPrefabPart *)g_ptr_array_index(wide->parts, 0);
	g_assert_false(a->mesh->wide_indices);
	g_assert_true(c->mesh->wide_indices);
	g_assert_cmpuint(a->mesh->n_submeshes, ==, 2);
	g_assert_cmpuint(c->mesh->n_submeshes, ==, 2);
	for (i = 0; i < 2; i++) {
		g_assert_cmpuint(a->mesh->submeshes[i].n_indices, ==, 6);
		g_assert_cmpmem(a->mesh->submeshes[i].indices, 6 * sizeof(guint32),
		                c->mesh->submeshes[i].indices, 6 * sizeof(guint32));
	}
	g_assert_cmpuint(c->mesh->submeshes[1].indices[0], ==, 4);
	/* no material slot: nothing to draw, but the geometry reads */
	g_assert_cmpuint(a->materials->len, ==, 0);
}

/* a texture reference that names nothing: logged, the material drawn
 * untextured in its colour */
static void
test_missing_texture(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmodPrefabPart *part;
	LfDfmodMaterial *mat;
	const gchar *key;
	const guint8 *colors;
	LfMesh *m;
	Bundle b;
	guint go;
	guint r;

	(void)data;

	memset(&b, 0, sizeof(b));
	go = node_new(&b, "1000", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1,
	                      FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "lost", LF_TEST_DFMOD_DANGLING,
	                                                    0.0f, 0.0f, 1.0f)));
	mod = open_bundle(&b, "missing");

	prefab = load(mod, "1000", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(prefab->unresolved, >=, 1);
	part = (LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, 0);
	mat = (LfDfmodMaterial *)g_ptr_array_index(part->materials, 0);
	g_assert_nonnull(mat);
	g_assert_null(mat->texture);
	g_assert_nonnull(mat->missing);

	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), "dfmod:missing");
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 4);
	g_assert_nonnull(lf_mesh_get_submesh_image(m, 0, &key, NULL));
	g_assert_cmpstr(key, ==, "prefab#white");
	colors = lf_mesh_get_submesh_colors(m, 0);
	g_assert_nonnull(colors);
	g_assert_cmpuint(colors[2], ==, 255);
	g_assert_cmpuint(colors[0], ==, 0);
}

/* malformed objects: a GError from the reader, the original drawn by
 * the asset store with a warning, never a crash */
static void
test_malformed(
	Fixture       *f,
	gconstpointer  data
){
	static const guint32 bad_idx[] = { 0, 3, 99 };
	static const guint bad_one[] = { 3 };
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmodPrefab *prefab;
	LfMesh *m;
	Bundle b;
	guint go;
	guint go2;
	guint go3;
	guint go4;
	guint t3;
	guint t3child;
	guint short_mesh;
	guint r;

	(void)data;

	memset(&b, 0, sizeof(b));
	/* an index past the vertices */
	go = node_new(&b, "1000", -1, NULL, NULL, NULL, NULL);
	draw(&b, go, mesh(&b, "bad", CROSS_POS, NULL, NULL, 8, bad_idx, bad_one, 1, FALSE));
	/* more vertices claimed than written */
	go2 = node_new(&b, "2000", -1, NULL, NULL, NULL, NULL);
	short_mesh = mesh(&b, "short", CROSS_POS, NULL, NULL, 8, CROSS_IDX, CROSS_ONE, 1, FALSE);
	b.a[short_mesh].vertex_count = 4000;
	draw(&b, go2, short_mesh);
	/* a hierarchy that loops back on itself */
	go3 = node_new(&b, "3000", -1, NULL, NULL, NULL, &t3);
	(void)node_new(&b, "loop", (gint)t3, NULL, NULL, NULL, &t3child);
	b.a[t3child].refs[b.a[t3child].n_refs++] = LF_TEST_DFMOD_REF(t3);
	(void)go3;
	/* a material slot naming a Transform: unresolved, not drawn */
	go4 = node_new(&b, "4000", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go4, mesh(&b, "ok", CROSS_POS, NULL, NULL, 8, CROSS_IDX, CROSS_ONE, 1, FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(t3));
	mod = open_bundle(&b, "broken");

	prefab = load(mod, "1000", &error);
	g_assert_null(prefab);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	prefab = load(mod, "2000", &error);
	g_assert_null(prefab);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	prefab = load(mod, "3000", &error);
	g_assert_null(prefab);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "loops"));
	g_clear_error(&error);
	prefab = load(mod, "4000", &error);
	g_assert_no_error(error);
	g_assert_nonnull(prefab);
	g_assert_cmpuint(prefab->unresolved, >=, 1);
	g_assert_cmpuint(prefab->parts->len, ==, 1);
	g_assert_cmpuint(prefab->n_triangles, ==, 0);
	lf_dfmod_prefab_unref(prefab);

	/* the store draws the ARCH3D quad instead, with a warning */
	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), "dfmod:broken");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*prefab for model 1000*");
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_false(lf_mesh_is_replacement(m));
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 2);
}

/* MeshReplacement's names: "<id>_<Climate><Season>" ("<id>_Desert")
 * before "<id>"; the bundle that wins first; an empty prefab passed over,
 * or standing for an id ARCH3D lacks */
static void
test_names_and_precedence(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfModelRegistry *registry;
	LfMesh *m;
	Bundle low;
	Bundle top;
	guint go;
	guint r;
	guint quad;
	guint red;

	(void)data;

	/* the lower bundle: "1000" (4 triangles), "1000_Desert" (1),
	 * "1000_TemperateWinter" (2 submeshes' worth: 4 triangles in two) */
	memset(&low, 0, sizeof(low));
	quad = mesh(&low, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1, FALSE);
	red = material(&low, "red", 0, 1.0f, 0.0f, 0.0f);
	go = node_new(&low, "1000", -1, NULL, NULL, NULL, NULL);
	renderer_material(&low, draw(&low, go, quad), LF_TEST_DFMOD_REF(red));
	go = node_new(&low, "1000_Desert", -1, NULL, NULL, NULL, NULL);
	r = draw(&low, go, mesh(&low, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE));
	renderer_material(&low, r, LF_TEST_DFMOD_REF(red));
	go = node_new(&low, "1000_TemperateWinter", -1, NULL, NULL, NULL, NULL);
	r = draw(&low, go, mesh(&low, "tris", TRIS_POS, NULL, NULL, 12, TRIS_IDX, TRIS_FOUR, 4, FALSE));
	renderer_material(&low, r, LF_TEST_DFMOD_REF(red));
	renderer_material(&low, r, LF_TEST_DFMOD_REF(red));
	mount(f, &low, "low");

	/* the bundle that wins: an empty "1000" (passed over) and an empty
	 * "888888" (an id ARCH3D lacks: stands, drawing nothing) */
	memset(&top, 0, sizeof(top));
	(void)node_new(&top, "1000", -1, NULL, NULL, NULL, NULL);
	(void)node_new(&top, "888888", -1, NULL, NULL, NULL, NULL);
	mount(f, &top, "top");

	registry = lf_assets_get_model_registry(f->assets);
	lf_model_registry_set_climate(registry, TRUE, LF_CLIMATE_BASE_DESERT, LF_WORLD_SEASON_SUMMER);
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 1);

	lf_model_registry_set_climate(registry, TRUE, LF_CLIMATE_BASE_TEMPERATE, LF_WORLD_SEASON_WINTER);
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 2);

	lf_model_registry_set_climate(registry, TRUE, LF_CLIMATE_BASE_SWAMP, LF_WORLD_SEASON_FALL);
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 4);

	/* back in the desert: the per-climate cache */
	lf_model_registry_set_climate(registry, TRUE, LF_CLIMATE_BASE_DESERT, LF_WORLD_SEASON_WINTER);
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 1);

	m = lf_assets_get_mesh(f->assets, 888888, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 0);
	g_assert_null(lf_mesh_get_collision_mesh(m));

	/* an id nobody has stays not found */
	g_assert_null(lf_assets_get_mesh(f->assets, 999999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* the name rules, and a ".prefab" winning over a model file of its name */
static void
test_name_rules(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	LfDfmodAsset *a;
	const gchar *variant;
	gboolean billboard;
	Bundle b;
	guint go;

	g_assert_cmpuint(lf_dfmod_prefab_name_model("42077", &variant, &billboard), ==, 42077);
	g_assert_null(variant);
	g_assert_false(billboard);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("41600_desert", &variant, NULL), ==, 41600);
	g_assert_cmpstr(variant, ==, "desert");
	g_assert_cmpuint(lf_dfmod_prefab_name_model("1_MountainWinter", &variant, NULL), ==, 1);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("301_21", NULL, &billboard), ==, 0);
	g_assert_true(billboard);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("42071_0", NULL, &billboard), ==, 0);
	g_assert_false(billboard);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("42071_DesertSummer", NULL, NULL), ==, 0);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("wod_rock", NULL, NULL), ==, 0);
	g_assert_cmpuint(lf_dfmod_prefab_name_model("99999999999", NULL, NULL), ==, 0);
	{
		g_autofree gchar *v = lf_prefab_models_variant_name(5, LF_CLIMATE_BASE_DESERT,
		                                                    LF_WORLD_SEASON_WINTER);
		g_autofree gchar *w = lf_prefab_models_variant_name(5, LF_CLIMATE_BASE_MOUNTAIN,
		                                                    LF_WORLD_SEASON_SPRING);

		g_assert_cmpstr(v, ==, "5_Desert");
		g_assert_cmpstr(w, ==, "5_MountainSpring");
	}

	memset(&b, 0, sizeof(b));
	go = node_new(&b, "1000", -1, NULL, NULL, NULL, NULL);
	b.a[go].container = "assets/game/mods/test/models/1000.dae";
	go = node_new(&b, "1000", -1, NULL, NULL, NULL, NULL);
	mod = open_bundle(&b, "names");
	g_assert_cmpuint(lf_dfmod_get_prefab_count(mod), ==, 2);
	a = lf_dfmod_find_prefab(mod, "1000");
	g_assert_nonnull(a);
	g_assert_cmpstr(lf_dfmod_asset_get_container(a), ==, "assets/game/mods/test/models/1000.prefab");
	g_assert_cmpstr(lf_dfmod_asset_get_detail(a), ==, "prefab for model 1000");
	g_assert_null(lf_dfmod_asset_get_reason(a));
	g_assert_null(lf_dfmod_find_prefab(mod, "1001"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/dfmod-prefab/replaces-classic", Fixture, NULL, fixture_setup,
	           test_replaces_classic, fixture_teardown);
	g_test_add("/dfmod-prefab/new-id", Fixture, NULL, fixture_setup, test_new_id,
	           fixture_teardown);
	g_test_add("/dfmod-prefab/nested-transforms", Fixture, NULL, fixture_setup,
	           test_nested_transforms, fixture_teardown);
	g_test_add("/dfmod-prefab/submesh-materials", Fixture, NULL, fixture_setup,
	           test_submesh_materials, fixture_teardown);
	g_test_add_func("/dfmod-prefab/index-widths", test_index_widths);
	g_test_add("/dfmod-prefab/missing-texture", Fixture, NULL, fixture_setup,
	           test_missing_texture, fixture_teardown);
	g_test_add("/dfmod-prefab/malformed", Fixture, NULL, fixture_setup, test_malformed,
	           fixture_teardown);
	g_test_add("/dfmod-prefab/names-and-precedence", Fixture, NULL, fixture_setup,
	           test_names_and_precedence, fixture_teardown);
	g_test_add_func("/dfmod-prefab/name-rules", test_name_rules);
	return g_test_run();
}
