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
 * original drawn instead, no crash); (pack-finish) the spin behaviours
 * of a prefab's .imported components: the parts they turn, their world
 * axis, pivot, pace, clip and clock, placed and turned in a scene, a
 * broken document ignored.  No Unity or Daggerfall data.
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
#include "world/lf-scene-private.h"
#include "world/lf-particle-fx-private.h"
#include "world/lf-scene-geometry-private.h"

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

/* ------------------------------------------------------------------ */
/* the pack-gaps unit: particle systems, round colliders, CustomDoor   */
/* ------------------------------------------------------------------ */

/* chimney smoke, as the packs' (our own numbers): 4 a second, 2 s, a
 * sphere of 0.1 m, rising at 1 m/s (velocity module, world), shrinking,
 * fading out; a NoiseModule librefall does not simulate */
static const LfTestDfmodParticles SMOKE = {
	2.0f, 1.0f, TRUE, FALSE, TRUE,
	2.0f, 0.1f, 1.0f, 0.0f, 4.0f, 0.0f, { 1.0f, 1.0f, 1.0f, 1.0f }, 100,
	0, 25.0f, 0.1f, 0.0f, 360.0f, { 0.0f, 0.0f, 0.0f },
	TRUE, 2, { { 0.0f, 1.0f, -1.0f, -1.0f }, { 1.0f, 0.0f, -1.0f, -1.0f } },
	TRUE, 2, { 1.0f, 0.0f }, { 0.0f, 1.0f },
	TRUE, { 0.0f, 1.0f, 0.0f }, TRUE,
	TRUE
};

/* a particle-only prefab @name: a ParticleSystem with @p and a renderer
 * drawing an additive, Color-mode material with a 2 x 2 texture; the
 * renderer's index in *@out_renderer */
static guint
smoke_prefab(
	Bundle                     *b,
	const gchar                *name,
	const LfTestDfmodParticles *p,
	GBytes                     *pixels,
	guint                      *out_renderer
){
	guint go;
	guint ps;
	guint r;
	guint tex;
	guint m;

	go = node_new(b, name, -1, NULL, NULL, NULL, NULL);
	ps = component(b, go, LF_TEST_DFMOD_PARTICLE_SYSTEM);
	b->a[ps].particles = p;
	tex = add(b, LF_TEST_DFMOD_TEXTURE, "Smoke");
	b->a[tex].format = 4;
	b->a[tex].width = 2;
	b->a[tex].height = 2;
	b->a[tex].data = pixels;
	m = material(b, "Smoke", LF_TEST_DFMOD_REF(tex), 1.0f, 1.0f, 1.0f);
	b->a[m].dst_blend = 1;
	b->a[m].color_mode = 4;
	r = component(b, go, LF_TEST_DFMOD_PARTICLE_RENDERER);
	b->a[r].refs[0] = LF_TEST_DFMOD_REF(m);
	b->a[r].n_refs = 1;
	if (out_renderer != NULL)
		*out_renderer = r;
	return go;
}

typedef struct {
	guint  n;
	gfloat min[3];
	gfloat max[3];
	gfloat smallest;
	gfloat largest;
} Spread;

static void
spread_particle(
	const LrgParticle *p,
	gpointer           user_data
){
	Spread *s;
	gfloat at[3];
	guint k;

	s = (Spread *)user_data;
	at[0] = p->position_x;
	at[1] = p->position_y;
	at[2] = p->position_z;
	for (k = 0; k < 3; k++) {
		s->min[k] = s->n == 0 ? at[k] : MIN(s->min[k], at[k]);
		s->max[k] = s->n == 0 ? at[k] : MAX(s->max[k], at[k]);
	}
	s->smallest = s->n == 0 ? p->size : MIN(s->smallest, p->size);
	s->largest = s->n == 0 ? p->size : MAX(s->largest, p->size);
	s->n++;
}

/* a prefab of only a ParticleSystem reads its modules (the one it does
 * not simulate named), is a model of its id (an id ARCH3D lacks), and a
 * town block placing it gets an emitter whose smoke rises from it */
static void
test_particles(
	Fixture       *f,
	gconstpointer  data
){
	static const guint8 px[16] = { 255, 255, 255, 255,  255, 255, 255, 128,
	                               255, 255, 255, 128,  255, 255, 255, 0 };
	g_autoptr(GBytes) pixels = g_bytes_new_static(px, sizeof(px));
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	const LfDfmodPrefabParticles *rec;
	const LfParticleFxDef *def;
	LfParticleFxSet *fx;
	LfBuildOptions options;
	Spread spread;
	gfloat at[3];
	gfloat eye[3];
	LfMesh *m;
	guint n;
	Bundle b;

	(void)data;
	memset(&b, 0, sizeof(b));
	(void)smoke_prefab(&b, "52991", &SMOKE, pixels, NULL);

	/* --- the reader --- */
	mod = open_bundle(&b, "smokemod");
	prefab = load(mod, "52991", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(prefab->parts->len, ==, 0);
	g_assert_cmpuint(prefab->n_triangles, ==, 0);
	g_assert_cmpuint(prefab->particles->len, ==, 1);
	g_assert_cmpuint(prefab->skipped->len, ==, 0);
	g_assert_true(lf_prefab_models_draws(prefab));
	rec = (const LfDfmodPrefabParticles *)g_ptr_array_index(prefab->particles, 0);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&rec->params.rate, 0.0f, 0.5f), 4.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&rec->params.start_lifetime, 0.0f, 0.5f), 2.0f,
	                               EPS);
	g_assert_cmpint(rec->params.shape, ==, LF_FX_SHAPE_SPHERE);
	g_assert_cmpfloat_with_epsilon(rec->params.radius, 0.1f, EPS);
	g_assert_true(rec->params.looping);
	g_assert_true(rec->params.world_space);
	g_assert_true(rec->params.size_enabled);
	g_assert_cmpuint(rec->params.size.max_curve.n_keys, ==, 2);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&rec->params.size, 0.5f, 0.5f), 0.5f, EPS);
	g_assert_true(rec->params.color_enabled);
	g_assert_cmpfloat_with_epsilon(rec->params.color.max_gradient.alpha[1], 0.0f, EPS);
	g_assert_true(rec->params.velocity_enabled);
	g_assert_true(rec->params.velocity_world);
	g_assert_nonnull(rec->params.skipped);
	g_assert_nonnull(strstr(rec->params.skipped, "NoiseModule"));
	g_assert_nonnull(rec->material);
	g_assert_true(rec->material->additive);
	g_assert_true(rec->material->color_mode_color);
	g_assert_nonnull(rec->material->texture);

	/* --- a model of its own id: no triangles, one particle system --- */
	mount(f, &b, "smokemod");
	m = lf_assets_get_mesh(f->assets, 52991, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 0);
	g_assert_nonnull(lf_mesh_get_particles(m));
	g_assert_cmpuint(lf_mesh_get_particles(m)->len, ==, 1);
	def = (const LfParticleFxDef *)g_ptr_array_index(lf_mesh_get_particles(m), 0);
	g_assert_true(def->params.additive);
	g_assert_true(def->params.color_hue);
	g_assert_nonnull(def->image);
	g_assert_nonnull(def->texture_key);

	/* --- a town block places it: an emitter at the model --- */
	rmb = lf_tb_rmb(52991, 1024, 2048, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTSMOK.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	fx = lf_scene_get_particles(f->scene);
	g_assert_nonnull(fx);
	g_assert_cmpuint(lf_particle_fx_set_get_emitter_count(fx), ==, 1);
	g_assert_true(lf_particle_fx_set_get_emitter(fx, 0, at, &n));
	g_assert_cmpuint(n, ==, 0);
	/* where the builder placed the model (its origin: the mesh has no
	 * bounds), the building at (1024, 2048) Daggerfall units */
	{
		gboolean found;
		guint i;

		found = FALSE;
		for (i = 0; i < lf_scene_get_placement_count(f->scene); i++) {
			guint32 id;
			gfloat centre[3];

			g_assert_true(lf_scene_get_placement(f->scene, i, &id, centre, NULL));
			if (id != 52991)
				continue;
			found = TRUE;
			g_assert_cmpfloat_with_epsilon(at[0], centre[0], 0.05f);
			g_assert_cmpfloat_with_epsilon(at[1], centre[1], 0.05f);
			g_assert_cmpfloat_with_epsilon(at[2], centre[2], 0.05f);
		}
		g_assert_true(found);
		g_assert_cmpfloat_with_epsilon(at[0], 1024.0f / 40.0f, 0.05f);
	}
	g_assert_false(lf_particle_fx_set_get_emitter(fx, 1, NULL, NULL));

	/* a second at 4 a second: about eight alive, rising above it */
	eye[0] = at[0] + 5.0f;
	eye[1] = at[1];
	eye[2] = at[2];
	lf_scene_step_particles(f->scene, 2.0f, eye);
	g_assert_cmpuint(lf_particle_fx_set_get_active_emitter_count(fx), ==, 1);
	g_assert_true(lf_particle_fx_set_get_emitter(fx, 0, NULL, &n));
	g_assert_cmpuint(n, >=, 6);
	g_assert_cmpuint(n, <=, 9);
	memset(&spread, 0, sizeof(spread));
	lf_particle_fx_set_foreach(fx, spread_particle, &spread);
	g_assert_cmpuint(spread.n, ==, n);
	g_assert_cmpfloat(spread.min[1], >=, at[1] - 0.15f);
	g_assert_cmpfloat(spread.max[1], >, at[1] + 0.8f);
	g_assert_cmpfloat(spread.max[1], <, at[1] + 2.5f);
	g_assert_cmpfloat(fabsf(spread.max[0] - at[0]), <, 0.5f);
	/* the size over lifetime shrinks the old ones */
	g_assert_cmpfloat(spread.smallest, <, spread.largest);
	g_assert_cmpfloat(spread.largest, <=, 1.0f + EPS);
}

/* what is not drawn: a ParticleSystem without a renderer, with a disabled
 * one, with render mode None; such a prefab draws nothing and is passed
 * over for an id ARCH3D has (the classic model stays) */
static void
test_particles_not_drawn(
	Fixture       *f,
	gconstpointer  data
){
	static const guint8 px[4] = { 255, 255, 255, 255 };
	g_autoptr(GBytes) pixels = g_bytes_new_static(px, sizeof(px));
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	LfMesh *m;
	Bundle b;
	guint go;
	guint ps;
	guint r;

	(void)data;
	memset(&b, 0, sizeof(b));
	go = node_new(&b, "lonely", -1, NULL, NULL, NULL, NULL);
	ps = component(&b, go, LF_TEST_DFMOD_PARTICLE_SYSTEM);
	b.a[ps].particles = &SMOKE;
	(void)smoke_prefab(&b, "disabled", &SMOKE, pixels, &r);
	b.a[r].inactive = TRUE;
	(void)smoke_prefab(&b, "1000", &SMOKE, pixels, &r);
	b.a[r].format = 5;   /* ParticleSystemRenderMode.None */
	mod = open_bundle(&b, "quietmod");
	{
		g_autoptr(LfDfmodPrefab) p = load(mod, "lonely", &error);

		g_assert_no_error(error);
		g_assert_cmpuint(p->particles->len, ==, 0);
		g_assert_false(lf_prefab_models_draws(p));
	}
	{
		g_autoptr(LfDfmodPrefab) p = load(mod, "disabled", &error);

		g_assert_no_error(error);
		g_assert_cmpuint(p->particles->len, ==, 0);
	}
	mount(f, &b, "quietmod");
	m = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	g_assert_false(lf_mesh_is_replacement(m));
	g_assert_null(lf_mesh_get_particles(m));
}

/* a SphereCollider and a CapsuleCollider collide (their triangles span
 * the shapes); a disabled sphere is left out */
static void
test_round_colliders(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMesh *m;
	LfMesh *collider;
	gfloat lo[3];
	gfloat hi[3];
	Bundle b;
	guint go;
	guint r;
	guint c;

	(void)data;
	memset(&b, 0, sizeof(b));
	go = node_new(&b, "888888", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "grey", 0, 0.5f, 0.5f, 0.5f)));
	/* a sphere of radius 1 one metre up */
	c = component(&b, go, LF_TEST_DFMOD_SPHERE_COLLIDER);
	b.a[c].v[1] = 1.0f;
	b.a[c].v[3] = 1.0f;
	/* a capsule along X: radius 0.5, 4 m long, centred 3 m east */
	c = component(&b, go, LF_TEST_DFMOD_CAPSULE_COLLIDER);
	b.a[c].v[0] = 3.0f;
	b.a[c].v[3] = 0.5f;
	b.a[c].v[4] = 4.0f;
	b.a[c].format = 0;
	/* a disabled sphere far away */
	c = component(&b, go, LF_TEST_DFMOD_SPHERE_COLLIDER);
	b.a[c].v[0] = 100.0f;
	b.a[c].v[3] = 1.0f;
	b.a[c].inactive = TRUE;
	mount(f, &b, "roundmod");

	m = lf_assets_get_mesh(f->assets, 888888, &error);
	g_assert_no_error(error);
	collider = lf_mesh_get_collision_mesh(m);
	g_assert_nonnull(collider);
	g_assert_true(collider != m);
	g_assert_cmpuint(lf_mesh_get_triangle_count(collider), >, 80);
	/* Daggerfall units (40 a metre, Y down): the sphere spans x -1 .. 1,
	 * y 0 .. 2 m; the capsule x 1 .. 5 m (the tessellation is inscribed:
	 * a side may fall short by 5%) */
	lf_mesh_get_bounds(collider, lo, hi);
	g_assert_cmpfloat(lo[0], <=, -38.0f);
	g_assert_cmpfloat(lo[0], >=, -40.0f - EPS);
	g_assert_cmpfloat_with_epsilon(hi[0], 200.0f, 0.5f);
	g_assert_cmpfloat_with_epsilon(lo[1], -80.0f, 0.5f);
	g_assert_cmpfloat(hi[1], >=, 18.0f);
	g_assert_cmpfloat(hi[1], <=, 20.0f + EPS);
}

/* CustomDoor: a building door of the prefab's own trigger box (its
 * thinnest side the normal) beside the classic doors, keyed to the
 * building; a door without a trigger box is listed skipped */
static void
test_custom_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	const LfMeshCustomDoor *door;
	LfBuildOptions options;
	const LfSceneObjectStaticDoor *sd;
	LfBuildingKey wanted;
	LfMesh *m;
	Bundle b;
	guint go;
	guint root;
	guint child;
	guint r;
	guint box;
	guint script;
	guint cd;
	guint i;
	guint doors;
	guint keyed;

	(void)data;
	memset(&b, 0, sizeof(b));
	go = node_new(&b, "999999", -1, NULL, NULL, NULL, &root);
	r = draw(&b, go, mesh(&b, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1,
	                      FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(material(&b, "grey", 0, 0.5f, 0.5f, 0.5f)));
	/* the trigger: 0.2 x 2 x 1 m, 2 m east, 1 m up */
	box = component(&b, go, LF_TEST_DFMOD_BOX_COLLIDER);
	b.a[box].v[0] = 2.0f;
	b.a[box].v[1] = 1.0f;
	b.a[box].v[3] = 0.2f;
	b.a[box].v[4] = 2.0f;
	b.a[box].v[5] = 1.0f;
	b.a[box].trigger = TRUE;
	script = add(&b, LF_TEST_DFMOD_SCRIPT, "CustomDoor");
	cd = component(&b, go, LF_TEST_DFMOD_CUSTOM_DOOR);
	b.a[cd].refs[0] = LF_TEST_DFMOD_REF(script);
	b.a[cd].refs[1] = LF_TEST_DFMOD_REF(box);
	b.a[cd].v[0] = 1.0f;    /* DoorTypes.Building */
	b.a[cd].v[1] = -1.0f;   /* its own door */
	/* a child with a CustomDoor and no box: skipped */
	child = node_new(&b, "nobox", (gint)root, NULL, NULL, NULL, NULL);
	cd = component(&b, child, LF_TEST_DFMOD_CUSTOM_DOOR);
	b.a[cd].refs[0] = LF_TEST_DFMOD_REF(script);
	b.a[cd].v[0] = 1.0f;
	b.a[cd].v[1] = -1.0f;
	mod = open_bundle(&b, "doormod");
	prefab = load(mod, "999999", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(prefab->doors->len, ==, 1);
	g_assert_cmpuint(prefab->colliders->len, ==, 0);   /* the trigger does not collide */
	g_assert_cmpuint(prefab->skipped->len, ==, 1);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(prefab->skipped, 0), "CustomDoor"));

	mount(f, &b, "doormod");
	m = lf_assets_get_mesh(f->assets, 999999, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_mesh_get_custom_doors(m));
	g_assert_cmpuint(lf_mesh_get_custom_doors(m)->len, ==, 1);
	door = &g_array_index(lf_mesh_get_custom_doors(m), LfMeshCustomDoor, 0);
	g_assert_cmpint(door->type, ==, LF_STATIC_DOOR_TYPE_BUILDING);
	g_assert_cmpfloat_with_epsilon(door->centre[0], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(door->centre[1], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(door->normal[0], 1.0f, EPS);
	/* the hit box is as deep as it is wide on its normal's axis */
	g_assert_cmpfloat_with_epsilon(door->size[0], 1.0f, EPS);

	rmb = lf_tb_rmb(999999, 1024, 2048, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTCDOR.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 2, 3, &options, &error));
	g_assert_no_error(error);
	doors = 0;
	keyed = 0;
	for (i = 0; i < lf_scene_get_object_count(f->scene); i++) {
		LfSceneObject *o;
		const LfBuildingKey *key;

		o = lf_scene_get_object(f->scene, i);
		if (lf_scene_object_get_kind(o) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		sd = lf_scene_object_get_static_door(o);
		/* the custom door: its box in model space, its normal +X */
		if (sd == NULL || fabsf(sd->centre[0] - 2.0f) > EPS || fabsf(sd->centre[1] - 1.0f) > EPS)
			continue;
		doors++;
		g_assert_cmpfloat_with_epsilon(sd->normal[0], 1.0f, EPS);
		key = lf_scene_object_get_building(o);
		if (key != NULL && key->block_x == 2 && key->block_y == 3 && key->record == 0)
			keyed++;
	}
	g_assert_cmpuint(doors, ==, 1);
	g_assert_cmpuint(keyed, ==, 1);
	wanted.block_x = 2;
	wanted.block_y = 3;
	wanted.record = 0;
	wanted.door_index = 0;
	g_assert_nonnull(lf_scene_find_building_door(f->scene, &wanted, FALSE));
}

/* ------------------------------------------------------------------ */
/* pack-finish: spinning parts                                        */
/* ------------------------------------------------------------------ */

/* the .imported document of the spin prefabs: the Blade is Spin_Up
 * (world Z, clip 11), the Roller is SpinTime_Roller (world X, silent),
 * a script librefall does not know is only listed */
static const gchar SPIN_IMPORTED[] =
	"{ \"Components\": [ { \"$type\": \"Other.Script\", \"Speed\": 3 } ],\n"
	"  \"Children\": {\n"
	"    \"Blade\": { \"Components\": [ { \"$type\": \"Spin_Up\" } ], \"Children\": null },\n"
	"    \"Roller\": { \"Components\": [ { \"$type\": \"Windmills.SpinTime_Roller\" } ], \"Children\": null }\n"
	"  } }";

/*
 * spin_bundle:
 * Prefab @name: a still root (the cross, its MeshCollider) with a
 * "Blade" 2 m up turned 90 degrees about Y (the cross, its MeshCollider,
 * and a "Tip" child 1 m along its local X with a triangle), and a
 * "Roller" 3 m east (a triangle); @imported is its .imported text (NULL:
 * none).  Returns the text's bytes (the bundle borrows them; the caller
 * drops them after building), NULL without one.
 */
static GBytes *
spin_bundle(
	Bundle      *b,
	const gchar *name,
	const gchar *imported
){
	static const gfloat up2[3] = { 0.0f, 2.0f, 0.0f };
	static const gfloat x1[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat x3[3] = { 3.0f, 0.0f, 0.0f };
	static const gfloat turn[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
	guint cross;
	guint tri;
	guint grey;
	guint root;
	guint t_root;
	guint blade;
	guint t_blade;
	guint tip;
	guint roller;
	guint r;
	guint mc;

	memset(b, 0, sizeof(*b));
	cross = mesh(b, "cross", CROSS_POS, CROSS_NRM, CROSS_UV, 8, CROSS_IDX, CROSS_ONE, 1, FALSE);
	tri = mesh(b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE);
	grey = material(b, "grey", 0, 0.5f, 0.5f, 0.5f);
	root = node_new(b, name, -1, NULL, NULL, NULL, &t_root);
	r = draw(b, root, cross);
	renderer_material(b, r, LF_TEST_DFMOD_REF(grey));
	mc = component(b, root, LF_TEST_DFMOD_MESH_COLLIDER);
	b->a[mc].refs[0] = LF_TEST_DFMOD_REF(cross);
	blade = node_new(b, "Blade", (gint)t_root, up2, turn, NULL, &t_blade);
	r = draw(b, blade, cross);
	renderer_material(b, r, LF_TEST_DFMOD_REF(grey));
	mc = component(b, blade, LF_TEST_DFMOD_MESH_COLLIDER);
	b->a[mc].refs[0] = LF_TEST_DFMOD_REF(cross);
	tip = node_new(b, "Tip", (gint)t_blade, x1, NULL, NULL, NULL);
	r = draw(b, tip, tri);
	renderer_material(b, r, LF_TEST_DFMOD_REF(grey));
	roller = node_new(b, "Roller", (gint)t_root, x3, NULL, NULL, NULL);
	r = draw(b, roller, tri);
	renderer_material(b, r, LF_TEST_DFMOD_REF(grey));
	if (imported != NULL) {
		g_autofree gchar *text = NULL;
		g_autofree gchar *container = NULL;
		guint t;

		text = g_strdup_printf("%s.imported", name);
		container = g_strdup_printf("assets/untracked/modbuilder/test/%s.imported.json", name);
		t = add(b, LF_TEST_DFMOD_TEXT, g_intern_string(text));
		b->a[t].container = g_intern_string(container);
		b->a[t].data = g_bytes_new_static(imported, strlen(imported));
		return b->a[t].data;
	}
	return NULL;
}

/* the spinner of @m whose name ends in @node */
static LfMeshSpinner *
find_spinner(
	LfMesh      *m,
	const gchar *node
){
	GPtrArray *spinners;
	guint i;

	spinners = lf_mesh_get_spinners(m);
	g_assert_nonnull(spinners);
	for (i = 0; i < spinners->len; i++) {
		LfMeshSpinner *s;

		s = (LfMeshSpinner *)g_ptr_array_index(spinners, i);
		if (g_str_has_suffix(s->name, node))
			return s;
	}
	g_assert_not_reached();
	return NULL;
}

/* Windmills of Daggerfall's spin behaviours: the parts they turn leave
 * the still mesh and its collision, turn about the behaviour's world
 * axis through the GameObject's origin at the pack's pace, all day,
 * the same at any step size.  The Blade loops clip 11; the Roller does
 * not. */
static void
test_spin(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(LfScene) other = NULL;
	g_autoptr(GBytes) text = NULL;
	LfMeshSpinner *blade;
	LfMeshSpinner *roller;
	LfBuildOptions options;
	LfTransform pose;
	gdouble degrees;
	gdouble degrees_b;
	guint spinning_parts;
	guint spinning_colliders;
	guint blade_index;
	guint roller_index;
	guint collide;
	guint i;
	LfMesh *m;
	Bundle b;

	(void)data;
	text = spin_bundle(&b, "999997", SPIN_IMPORTED);

	/* --- the reader: three imported components, two spinning nodes --- */
	mod = open_bundle(&b, "spinmod");
	prefab = load(mod, "999997", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(prefab->imported->len, ==, 3);
	g_assert_cmpuint(prefab->n_spinning, ==, 2);
	g_assert_cmpuint(prefab->unresolved, ==, 0);
	g_assert_cmpuint(prefab->parts->len, ==, 4);
	spinning_parts = 0;
	for (i = 0; i < prefab->parts->len; i++) {
		const LfDfmodPrefabPart *part;

		part = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, i);
		if (part->spin == NULL) {
			g_assert_cmpstr(part->node, ==, "999997");
			continue;
		}
		spinning_parts++;
		/* the Tip turns with the Blade, its nearest spinning GameObject */
		if (g_str_has_suffix(part->node, "Tip") || g_str_has_suffix(part->node, "Blade"))
			g_assert_cmpstr(part->spin_node, ==, "999997/Blade");
		else
			g_assert_cmpstr(part->spin_node, ==, "999997/Roller");
	}
	g_assert_cmpuint(spinning_parts, ==, 3);
	spinning_colliders = 0;
	for (i = 0; i < prefab->colliders->len; i++)
		if (((const LfDfmodPrefabCollider *)g_ptr_array_index(prefab->colliders, i))->spins)
			spinning_colliders++;
	g_assert_cmpuint(prefab->colliders->len, ==, 2);
	g_assert_cmpuint(spinning_colliders, ==, 1);
	g_assert_null(lf_dfmod_spin_behaviour("Other.Script"));
	{
		const LfDfmodSpinBehaviour *desert;

		desert = lf_dfmod_spin_behaviour("Spin_Desert");
		g_assert_nonnull(desert);
		g_assert_cmpfloat_with_epsilon(desert->rpm, 15.0f / 6.0f, EPS);
		g_assert_true(desert->world);
		g_assert_cmpint(desert->clock, ==, LF_DFMOD_SPIN_CLOCK_ALWAYS);
		g_assert_cmpint(desert->sound_clip, ==, LF_DFMOD_SPIN_SOUND_CLIP);
	}

	/* --- the model: the still cross; the Blade (cross + tip) and the Roller on their own --- */
	mount(f, &b, "spinmod");
	m = lf_assets_get_mesh(f->assets, 999997, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mesh_get_triangle_count(m), ==, 4);
	g_assert_cmpuint(lf_mesh_get_spinners(m)->len, ==, 2);
	/* the still collision is the root's MeshCollider alone */
	g_assert_cmpuint(lf_mesh_get_triangle_count(lf_mesh_get_collision_mesh(m)), ==, 4);
	blade = find_spinner(m, "Blade");
	roller = find_spinner(m, "Roller");
	g_assert_cmpuint(lf_mesh_get_triangle_count(blade->mesh), ==, 5);
	g_assert_cmpuint(lf_mesh_get_triangle_count(roller->mesh), ==, 1);
	/* the Blade's origin 2 m up.  Spin_Up is world Z, which the yaw of
	 * the GameObject does not move: engine (0, 0, -1), -13/6 turns a
	 * minute, clip 11.  The Roller's world X is engine +X through
	 * (3, 0, 0), silent, and it turns at night too. */
	g_assert_cmpfloat_with_epsilon(blade->pivot[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(blade->pivot[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(blade->pivot[2], 0.0f, EPS);
	g_assert_true(blade->world_axis);
	g_assert_cmpfloat_with_epsilon(blade->axis[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(blade->axis[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(blade->axis[2], -1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(blade->rpm, -13.0f / 6.0f, EPS);
	g_assert_cmpint(blade->clock, ==, LF_MESH_SPINNER_ALWAYS);
	g_assert_cmpint(blade->sound_clip, ==, LF_DFMOD_SPIN_SOUND_CLIP);
	g_assert_cmpfloat_with_epsilon(blade->sound_min, LF_DFMOD_SPIN_SOUND_MIN, EPS);
	g_assert_cmpfloat_with_epsilon(blade->sound_max, LF_DFMOD_SPIN_SOUND_MAX, EPS);
	g_assert_cmpfloat_with_epsilon(blade->sound_rolloff, LF_DFMOD_SPIN_SOUND_ROLLOFF, EPS);
	g_assert_cmpfloat_with_epsilon(roller->pivot[0], 3.0f, EPS);
	g_assert_true(roller->world_axis);
	g_assert_cmpfloat_with_epsilon(roller->axis[0], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(roller->axis[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(roller->axis[2], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(roller->rpm, 13.0f / 6.0f, EPS);
	g_assert_cmpint(roller->clock, ==, LF_MESH_SPINNER_ALWAYS);
	g_assert_cmpint(roller->sound_clip, ==, -1);
	g_assert_true(lf_mesh_spinner_turns_at(roller, 23));
	g_assert_true(lf_mesh_spinner_turns_at(blade, 2));

	/* --- placed by a block: the spinners stand with it, never collide --- */
	rmb = lf_tb_rmb(999997, 0, 0, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTSPIN.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_scene_get_spinner_count(f->scene), ==, 2);
	collide = lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene));
	blade_index = lf_scene_get_spinner(f->scene, 0, NULL, NULL) == blade ? 0 : 1;
	roller_index = 1 - blade_index;
	g_assert_true(lf_scene_get_spinner(f->scene, roller_index, NULL, NULL) == roller);
	{
		gint clip;
		gfloat at[3];
		gfloat mn;
		gfloat mx;
		gfloat roll;

		g_assert_true(lf_scene_get_spinner_sound(f->scene, blade_index, &clip, at, &mn, &mx, &roll));
		g_assert_cmpint(clip, ==, LF_DFMOD_SPIN_SOUND_CLIP);
		g_assert_cmpfloat_with_epsilon(mn, LF_DFMOD_SPIN_SOUND_MIN, EPS);
		g_assert_cmpfloat_with_epsilon(mx, LF_DFMOD_SPIN_SOUND_MAX, EPS);
		g_assert_cmpfloat_with_epsilon(roll, LF_DFMOD_SPIN_SOUND_ROLLOFF, EPS);
		g_assert_false(lf_scene_get_spinner_sound(f->scene, roller_index, NULL, NULL, NULL, NULL,
		                                         NULL));
	}

	/* 2.5 s at -13/6 and +13/6 turns a minute is -32.5 and +32.5 degrees */
	lf_scene_update(f->scene, 2.5f);
	(void)lf_scene_get_spinner(f->scene, blade_index, &degrees, &pose);
	g_assert_cmpfloat_with_epsilon(degrees, -32.5, 1e-3);
	(void)lf_scene_get_spinner(f->scene, roller_index, &degrees, NULL);
	g_assert_cmpfloat_with_epsilon(degrees, 32.5, 1e-3);
	{
		gfloat at[3];
		gfloat probe[3];
		gfloat turned[3];
		gfloat s;
		gfloat c;

		/* -32.5 deg about engine (0, 0, -1) sends +Y to (-sin, cos, 0) */
		lf_transform_apply(&pose, blade->pivot, at);
		probe[0] = blade->pivot[0];
		probe[1] = blade->pivot[1] + 1.0f;
		probe[2] = blade->pivot[2];
		lf_transform_apply(&pose, probe, turned);
		s = sinf(32.5f * (gfloat)G_PI / 180.0f);
		c = cosf(32.5f * (gfloat)G_PI / 180.0f);
		g_assert_cmpfloat_with_epsilon(turned[0] - at[0], -s, 1e-3);
		g_assert_cmpfloat_with_epsilon(turned[1] - at[1], c, 1e-3);
		g_assert_cmpfloat_with_epsilon(turned[2] - at[2], 0.0f, 1e-3);
	}

	/* the roller keeps turning at night: another 1.25 s is +/-48.75 deg */
	lf_scene_set_hour(f->scene, 23);
	lf_scene_update(f->scene, 1.25f);
	(void)lf_scene_get_spinner(f->scene, blade_index, &degrees, NULL);
	g_assert_cmpfloat_with_epsilon(degrees, -48.75, 1e-3);
	(void)lf_scene_get_spinner(f->scene, roller_index, &degrees, NULL);
	g_assert_cmpfloat_with_epsilon(degrees, 48.75, 1e-3);

	/* the same turn in many small steps as in one */
	other = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_add_rmb(other, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	for (i = 0; i < 225; i++)
		lf_scene_update(other, 1.0f / 60.0f);
	(void)lf_scene_get_spinner(other, blade_index, &degrees_b, NULL);
	(void)lf_scene_get_spinner(f->scene, blade_index, &degrees, NULL);
	g_assert_cmpfloat_with_epsilon(degrees_b, -48.75, 1e-2);
	g_assert_cmpfloat_with_epsilon(degrees, -48.75, 1e-2);
	/* turning moved no collision */
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(f->scene)),
	                 ==, collide);
}

/* an .imported document that is not one: logged and counted, the prefab
 * still reads and nothing spins; no document at all is the same, silently */
static void
test_spin_malformed(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar *const BAD[] = {
		"{ \"Components\": [ { \"$type\": \"Spin_Up\" } ], \"Children\": { \"Blade\": ",
		"[ 1, 2, 3 ]",
		"{ \"Components\": 7 }",
		"{ \"Children\": { \"Blade\": { \"Components\": [ 5 ] } } }"
	};
	guint k;

	(void)f;
	(void)data;
	for (k = 0; k <= G_N_ELEMENTS(BAD); k++) {
		g_autoptr(LfDfmod) mod = NULL;
		g_autoptr(LfDfmodPrefab) prefab = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) text = NULL;
		Bundle b;
		guint i;

		text = spin_bundle(&b, "999996", k < G_N_ELEMENTS(BAD) ? BAD[k] : NULL);
		mod = open_bundle(&b, "badspin");
		prefab = load(mod, "999996", &error);
		g_assert_no_error(error);
		g_assert_nonnull(prefab);
		g_assert_cmpuint(prefab->n_spinning, ==, 0);
		g_assert_cmpuint(prefab->imported->len, ==, 0);
		g_assert_cmpuint(prefab->unresolved, ==, k < G_N_ELEMENTS(BAD) ? 1 : 0);
		for (i = 0; i < prefab->parts->len; i++)
			g_assert_null(((const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, i))->spin);
	}
}


/* ------------------------------------------------------------------ */
/* pack-behaviours: material swaps, winter only, crop fields           */
/* ------------------------------------------------------------------ */

/* a material swap document as the RMB Resource Pack writes them (with a
 * trailing comma and a leading zero, as Daggerfall Expanded Textures'
 * have): woodlands 302 / 303, Hammerfell and Balfiera mountains, a desert
 * whose winter slot differs from its summer one, empty desert2,
 * mountain woods, rainforest and swamp, an empty ocean */
static const gchar SWAP_DOC[] =
	"{ \"ocean\": {},\n"
	"  \"desert\": { \"defaultMaterials\": [ { \"archive\": 2000, \"record\": 1, \"frame\": 0 } ],\n"
	"              \"winterMaterials\": [ { \"archive\": 2001, \"record\": 1, \"frame\": 0 }, ] },\n"
	"  \"desert2\": {},\n"
	"  \"mountain\": { \"defaultMaterials\": [ { \"archive\": 102, \"record\": 02, \"frame\": 0 } ],\n"
	"                \"winterMaterials\": [ { \"archive\": 103, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"mountainWoods\": {},\n"
	"  \"rainforest\": {},\n"
	"  \"swamp\": {},\n"
	"  \"mountainHammerfell\": { \"defaultMaterials\": [ { \"archive\": 104, \"record\": 2, \"frame\": 0 } ],\n"
	"                          \"winterMaterials\": [ { \"archive\": 103, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"mountainBalfiera\": { \"defaultMaterials\": [ { \"archive\": 105, \"record\": 2, \"frame\": 0 } ],\n"
	"                        \"winterMaterials\": [ { \"archive\": 106, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"woodlands\": { \"defaultMaterials\": [ { \"archive\": 302, \"record\": 2, \"frame\": 0 } ],\n"
	"                 \"winterMaterials\": [ { \"archive\": 303, \"record\": 2, \"frame\": 0 } ] } }";

/* mountain's own slots empty: Hammerfell and Balfiera still apply */
static const gchar SWAP_EMPTY_MOUNTAIN[] =
	"{ \"mountain\": {},\n"
	"  \"mountainHammerfell\": { \"defaultMaterials\": [ { \"archive\": 104, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"mountainBalfiera\": { \"defaultMaterials\": [ { \"archive\": 105, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"woodlands\": { \"defaultMaterials\": [ { \"archive\": 302, \"record\": 2, \"frame\": 0 } ] } }";

/* haunted woodlands present, so an ocean climate uses it */
static const gchar SWAP_HAUNTED[] =
	"{ \"ocean\": {},\n"
	"  \"hauntedWoodlands\": { \"defaultMaterials\": [ { \"archive\": 2320, \"record\": 2, \"frame\": 0 } ],\n"
	"                        \"winterMaterials\": [ { \"archive\": 2321, \"record\": 2, \"frame\": 0 } ] },\n"
	"  \"woodlands\": { \"defaultMaterials\": [ { \"archive\": 302, \"record\": 2, \"frame\": 0 } ],\n"
	"                 \"winterMaterials\": [ { \"archive\": 303, \"record\": 2, \"frame\": 0 } ] } }";

/* by region (Daggerfall Expanded Textures' DETCustomRegionMaterials) */
static const gchar SWAP_REGIONS[] =
	"{ \"regions\": [ { \"regionName\": \"Daggerfall\",\n"
	"    \"defaultMaterials\": [ { \"archive\": 302, \"record\": 3, \"frame\": 0 }, { \"archive\": 302, \"record\": 4, \"frame\": 0 } ],\n"
	"    \"winterMaterials\": [ { \"archive\": 303, \"record\": 3, \"frame\": 0 } ] } ] }";

static const GArray *
pick(
	const LfDfmodMaterialSwap *swap,
	gint                       climate,
	const gchar               *region,
	gboolean                   biomes_mounted,
	gboolean                   winter
){
	return lf_dfmod_material_swap_pick(swap, climate, region, biomes_mounted, winter);
}

static gint
slot_archive(
	const GArray *slots,
	guint         i
){
	g_assert_nonnull(slots);
	g_assert_cmpuint(i, <, slots->len);
	return g_array_index(slots, LfDfmodSwapTexture, i).archive;
}

/* the documents read, leniently; each place and season picks its slots;
 * malformed documents are refused with LF_ERROR_INVALID_DATA */
static void
test_swap_documents(void)
{
	static const gchar *const BAD[] = {
		"[ 1, 2 ]",
		"{ \"woodlands\": 5 }",
		"{ \"woodlands\": { \"defaultMaterials\": [ { \"record\": 2 } ] } }",
		"{ \"woodlands\": { \"defaultMaterials\": [ { \"archive\": -3, \"record\": 2 } ] } }",
		"{ \"woodlands\": { \"defaultMaterials\": { \"archive\": 302 } } }",
		"{ \"regions\": 7 }",
		"{ \"regions\": [ { \"defaultMaterials\": [] } ] }",
		"{ \"woodlands\": ",
		"{ \"woodlands\": { \"defaultMaterials\": [ {\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},"
		"{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},"
		"{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},"
		"{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},"
		"{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},"
		"{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1},{\"archive\":1,\"record\":1} ] } }"
	};
	g_autoptr(LfDfmodMaterialSwap) swap = NULL;
	g_autoptr(LfDfmodMaterialSwap) haunted = NULL;
	g_autoptr(LfDfmodMaterialSwap) wod = NULL;
	g_autoptr(LfDfmodMaterialSwap) det = NULL;
	g_autoptr(LfDfmodMaterialSwap) det_ocean = NULL;
	g_autoptr(LfDfmodMaterialSwap) empty_mountain = NULL;
	g_autoptr(LfDfmodMaterialSwap) regions = NULL;
	g_autoptr(GError) error = NULL;
	guint k;

	swap = lf_dfmod_material_swap_parse("RMBRocksMaterials", SWAP_DOC, strlen(SWAP_DOC), &error);
	g_assert_no_error(error);
	g_assert_nonnull(swap);
	g_assert_cmpint(swap->kind, ==, LF_DFMOD_SWAP_BY_CLIMATE);
	/* woodlands (231): summer 302, winter 303 */
	g_assert_cmpint(slot_archive(pick(swap, 231, NULL, FALSE, FALSE), 0), ==, 302);
	g_assert_cmpint(slot_archive(pick(swap, 231, NULL, FALSE, TRUE), 0), ==, 303);
	/* the leading zero read as meant */
	g_assert_cmpint(g_array_index(pick(swap, 226, NULL, FALSE, FALSE), LfDfmodSwapTexture, 0).record, ==, 2);
	/* no region is not Hammerfell, biomes or not */
	g_assert_cmpint(slot_archive(pick(swap, 226, NULL, TRUE, FALSE), 0), ==, 102);
	g_assert_cmpint(slot_archive(pick(swap, 226, NULL, FALSE, FALSE), 0), ==, 102);
	g_assert_cmpint(slot_archive(pick(swap, 226, "Daggerfall", TRUE, FALSE), 0), ==, 102);
	/* Sentinel is Redguard and not one of the seven */
	g_assert_cmpint(slot_archive(pick(swap, 226, "Sentinel", TRUE, FALSE), 0), ==, 102);
	/* the seven, and only while the biomes bundle is mounted */
	g_assert_cmpint(slot_archive(pick(swap, 226, "Alik'r Desert", TRUE, FALSE), 0), ==, 104);
	g_assert_cmpint(slot_archive(pick(swap, 226, "alik'r desert", TRUE, TRUE), 0), ==, 103);
	g_assert_cmpint(slot_archive(pick(swap, 226, "Santaki", TRUE, FALSE), 0), ==, 104);
	/* without the biomes bundle a Hammerfell mountain uses Balfiera */
	g_assert_cmpint(slot_archive(pick(swap, 226, "Alik'r Desert", FALSE, FALSE), 0), ==, 105);
	g_assert_cmpint(slot_archive(pick(swap, 226, "Ephesus", FALSE, TRUE), 0), ==, 106);
	/* the Isle of Balfiera, biomes or not */
	g_assert_cmpint(slot_archive(pick(swap, 226, "Isle of Balfiera", TRUE, FALSE), 0), ==, 105);
	g_assert_cmpint(slot_archive(pick(swap, 226, "isle of balfiera", FALSE, TRUE), 0), ==, 106);
	/* mountain woods is empty, so it uses the mountain's slots, and the
	 * Hammerfell entry does not apply (the climate is not Mountain) */
	g_assert_cmpint(slot_archive(pick(swap, 230, "Alik'r Desert", TRUE, TRUE), 0), ==, 103);
	/* the desert ignores its winter slot (the trailing comma still reads) */
	g_assert_cmpint(slot_archive(pick(swap, 224, NULL, FALSE, TRUE), 0), ==, 2000);
	g_assert_cmpint(slot_archive(pick(swap, 225, NULL, FALSE, TRUE), 0), ==, 2000);
	/* subtropical is absent, so it uses the desert, and still not its winter */
	g_assert_cmpint(slot_archive(pick(swap, 229, NULL, FALSE, TRUE), 0), ==, 2000);
	/* an empty rainforest stays empty; swamp stops there */
	g_assert_null(pick(swap, 227, NULL, FALSE, FALSE));
	g_assert_null(pick(swap, 228, NULL, FALSE, TRUE));
	/* an empty ocean, with no haunted entry, uses the woodlands */
	g_assert_cmpint(slot_archive(pick(swap, 223, NULL, FALSE, FALSE), 0), ==, 302);
	g_assert_cmpint(slot_archive(pick(swap, 223, NULL, FALSE, TRUE), 0), ==, 303);
	/* a climate the document lacks uses the woodlands; no climate does too */
	g_assert_cmpint(slot_archive(pick(swap, 232, NULL, FALSE, FALSE), 0), ==, 302);
	g_assert_cmpint(slot_archive(pick(swap, -1, NULL, FALSE, FALSE), 0), ==, 302);
	g_assert_true(lf_dfmod_rmb_climate_snows(-1));
	g_assert_true(lf_dfmod_rmb_climate_snows(223));
	g_assert_false(lf_dfmod_rmb_climate_snows(224));
	g_assert_false(lf_dfmod_rmb_climate_snows(225));
	g_assert_false(lf_dfmod_rmb_climate_snows(229));
	g_assert_true(lf_dfmod_rmb_climate_snows(227));
	g_assert_true(lf_dfmod_is_swap_behaviour("RMBRocksMaterials.RMBRocksMaterials"));
	g_assert_true(lf_dfmod_is_swap_behaviour("WODRocksMaterials.WODRocksMaterials"));
	g_assert_true(lf_dfmod_is_swap_behaviour("DETCustomRuntimeMaterials.DETCustomRuntimeMaterialsMod"));
	g_assert_true(lf_dfmod_is_swap_behaviour("DETCustomRegionMaterials.DETCustomRegionMaterials"));
	g_assert_false(lf_dfmod_is_swap_behaviour("Spin_Up"));

	regions = lf_dfmod_material_swap_parse("DETCustomRegionMaterials", SWAP_REGIONS, strlen(SWAP_REGIONS),
	                                       &error);
	g_assert_no_error(error);
	g_assert_cmpint(regions->kind, ==, LF_DFMOD_SWAP_BY_REGION);
	g_assert_cmpuint(pick(regions, 231, "daggerfall", FALSE, FALSE)->len, ==, 2);
	g_assert_cmpint(g_array_index(pick(regions, 231, "Daggerfall", FALSE, TRUE), LfDfmodSwapTexture, 0).record,
	                ==, 3);
	g_assert_null(pick(regions, 231, "Wayrest", FALSE, FALSE));
	g_assert_null(pick(regions, 231, NULL, FALSE, FALSE));

	/* an empty mountain entry still takes Hammerfell or Balfiera */
	empty_mountain = lf_dfmod_material_swap_parse("RMBRocksMaterials", SWAP_EMPTY_MOUNTAIN,
	                                              strlen(SWAP_EMPTY_MOUNTAIN), &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_archive(pick(empty_mountain, 226, "Santaki", TRUE, FALSE), 0), ==, 104);
	g_assert_cmpint(slot_archive(pick(empty_mountain, 226, "Santaki", FALSE, FALSE), 0), ==, 105);
	g_assert_cmpint(slot_archive(pick(empty_mountain, 226, "Isle of Balfiera", TRUE, FALSE), 0), ==, 105);
	g_assert_null(pick(empty_mountain, 226, "Daggerfall", TRUE, FALSE));

	/* the same document read as World of Daggerfall's rocks: the same ocean */
	wod = lf_dfmod_material_swap_parse("WODRocksMaterials", SWAP_DOC, strlen(SWAP_DOC), &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_archive(pick(wod, 223, NULL, FALSE, FALSE), 0), ==, 302);

	/* haunted present: ocean and haunted woodlands use it */
	haunted = lf_dfmod_material_swap_parse("RMBRocksMaterials", SWAP_HAUNTED, strlen(SWAP_HAUNTED), &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_archive(pick(haunted, 223, NULL, FALSE, FALSE), 0), ==, 2320);
	g_assert_cmpint(slot_archive(pick(haunted, 232, NULL, FALSE, TRUE), 0), ==, 2321);

	/* DET keeps the calendar's winter, desert included, and an ocean uses
	 * haunted woodlands when that entry has summer slots */
	det = lf_dfmod_material_swap_parse("DETCustomRuntimeMaterials", SWAP_DOC, strlen(SWAP_DOC), &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_archive(pick(det, 224, NULL, FALSE, TRUE), 0), ==, 2001);
	g_assert_cmpint(slot_archive(pick(det, 223, NULL, FALSE, FALSE), 0), ==, 302);
	det_ocean = lf_dfmod_material_swap_parse("DETCustomRuntimeMaterialsMod", SWAP_HAUNTED,
	                                         strlen(SWAP_HAUNTED), &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_archive(pick(det_ocean, 223, NULL, FALSE, TRUE), 0), ==, 2321);

	for (k = 0; k < G_N_ELEMENTS(BAD); k++) {
		g_autoptr(LfDfmodMaterialSwap) bad = NULL;
		g_autoptr(GError) bad_error = NULL;

		bad = lf_dfmod_material_swap_parse("RMBRocksMaterials", BAD[k], strlen(BAD[k]), &bad_error);
		g_assert_null(bad);
		g_assert_nonnull(bad_error);
	}
}

/* a prefab @name with one triangle drawn with a material "Grass_2-0"
 * (a colour, no texture) and, when @behaviour is given, an .imported
 * document naming it on the root and a text asset @name holding @doc;
 * a mod material "2000_1-0" with its own 2 x 2 texture */
static void
swap_bundle(
	Bundle      *b,
	const gchar *name,
	const gchar *behaviour,
	const gchar *doc,
	GBytes      *pixels
){
	g_autofree gchar *imported = NULL;
	g_autofree gchar *imported_name = NULL;
	g_autofree gchar *doc_container = NULL;
	guint grass;
	guint go;
	guint r;
	guint t;
	guint tex;

	memset(b, 0, sizeof(*b));
	grass = material(b, "Grass_2-0", 0, 0.4f, 0.8f, 0.4f);
	go = node_new(b, name, -1, NULL, NULL, NULL, NULL);
	r = draw(b, go, mesh(b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE));
	renderer_material(b, r, LF_TEST_DFMOD_REF(grass));
	tex = add(b, LF_TEST_DFMOD_TEXTURE, "rock_2000_1");
	b->a[tex].format = 4;
	b->a[tex].width = 2;
	b->a[tex].height = 2;
	b->a[tex].data = pixels;
	(void)material(b, "2000_1-0", LF_TEST_DFMOD_REF(tex), 1.0f, 1.0f, 1.0f);
	if (behaviour == NULL)
		return;
	imported = g_strdup_printf("{ \"Components\": [ { \"$type\": \"%s\" } ], \"Children\": null }", behaviour);
	imported_name = g_strdup_printf("%s.imported", name);
	t = add(b, LF_TEST_DFMOD_TEXT, g_intern_string(imported_name));
	b->a[t].container = g_intern_string("assets/untracked/modbuilder/test/swap.imported.json");
	b->a[t].data = g_bytes_new(imported, strlen(imported));
	if (doc != NULL) {
		doc_container = g_strdup_printf("assets/untracked/modbuilder/test/%s.json", name);
		t = add(b, LF_TEST_DFMOD_TEXT, g_intern_string(name));
		b->a[t].container = g_intern_string(doc_container);
		b->a[t].data = g_bytes_new_static(doc, strlen(doc));
	}
}

/* releases what swap_bundle() made */
static void
swap_bundle_clear(Bundle *b)
{
	guint i;

	for (i = 0; i < b->n; i++)
		if (b->a[i].kind == LF_TEST_DFMOD_TEXT && b->a[i].data != NULL)
			g_bytes_unref(b->a[i].data);
}

/* the submesh @m draws: its Daggerfall texture and whether it is fixed,
 * or an own image (archive LF_MESH_NO_TEXTURE) */
static void
submesh_of(
	LfMesh   *m,
	guint    *archive,
	gboolean *fixed,
	gboolean *image
){
	const gchar *key;
	gboolean cutout;
	guint record;

	g_assert_cmpuint(lf_mesh_get_submesh_count(m), ==, 1);
	lf_mesh_get_submesh_texture(m, 0, archive, &record);
	*fixed = lf_mesh_get_submesh_fixed(m, 0);
	*image = lf_mesh_get_submesh_image(m, 0, &key, &cutout) != NULL;
}

/* RMBRocksMaterials: the prefab's material follows where it stands and
 * the season (its document's Daggerfall texture, a mod material by that
 * name, or its own), each mesh cached per place, the texture drawn as
 * named whatever the batch's climate; a document that does not read
 * keeps the prefab's own material */
static void
test_swap_prefab(
	Fixture       *f,
	gconstpointer  data
){
	static const guint8 px[16] = { 90, 90, 90, 255,  90, 90, 90, 255,  90, 90, 90, 255,  90, 90, 90, 255 };
	g_autoptr(GBytes) pixels = g_bytes_new_static(px, sizeof(px));
	g_autoptr(GBytes) winter_ground = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(LfModelBatch) batch = NULL;
	g_autofree gchar *path = NULL;
	LfModelRegistry *registry;
	LfMesh *summer;
	LfMesh *winter;
	LfMesh *desert;
	LfMesh *ocean;
	gboolean fixed;
	gboolean image;
	guint archive;
	guint drawn;
	guint i;
	Bundle b;
	Bundle bad;

	(void)data;
	/* the synthetic data has the temperate ground; winter's too */
	winter_ground = lf_td_texture_archive(56, 4, 4);
	path = g_build_filename(f->arena2, "TEXTURE.303", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(winter_ground, NULL),
	                                  (gssize)g_bytes_get_size(winter_ground), NULL));

	/* --- the reader: the behaviour and its document --- */
	swap_bundle(&b, "999990", "RMBRocksMaterials.RMBRocksMaterials", SWAP_DOC, pixels);
	mod = open_bundle(&b, "swapmod");
	prefab = load(mod, "999990", &error);
	g_assert_no_error(error);
	g_assert_nonnull(prefab->swap);
	g_assert_cmpuint(prefab->n_behaviours, ==, 1);
	g_assert_cmpuint(prefab->unresolved, ==, 0);
	g_assert_true(lf_dfmod_has_material_swap(mod, "999990"));

	/* --- the model, by place and season --- */
	mount(f, &b, "swapmod");
	registry = lf_assets_get_model_registry(f->assets);
	lf_model_registry_set_location(registry, TRUE, 231, -1, FALSE);
	summer = lf_assets_get_mesh(f->assets, 999990, &error);
	g_assert_no_error(error);
	submesh_of(summer, &archive, &fixed, &image);
	g_assert_cmpuint(archive, ==, 302);
	g_assert_true(fixed);
	lf_model_registry_set_location(registry, TRUE, 231, -1, TRUE);
	winter = lf_assets_get_mesh(f->assets, 999990, &error);
	g_assert_no_error(error);
	g_assert_true(winter != summer);
	submesh_of(winter, &archive, &fixed, &image);
	g_assert_cmpuint(archive, ==, 303);
	/* the desert: the mod's material "2000_1-0" and its own image */
	lf_model_registry_set_location(registry, TRUE, 224, -1, FALSE);
	desert = lf_assets_get_mesh(f->assets, 999990, &error);
	g_assert_no_error(error);
	submesh_of(desert, &archive, &fixed, &image);
	g_assert_true(image);
	/* an empty ocean, with no haunted entry, uses the woodlands' texture,
	 * drawn as named (fixed), not the placeholder grass */
	lf_model_registry_set_location(registry, TRUE, 223, -1, FALSE);
	ocean = lf_assets_get_mesh(f->assets, 999990, &error);
	g_assert_no_error(error);
	g_assert_true(ocean != summer);
	submesh_of(ocean, &archive, &fixed, &image);
	g_assert_false(image);
	g_assert_true(fixed);
	g_assert_cmpuint(archive, ==, 302);
	g_assert_cmpuint(lf_model_registry_get_swapped_count(registry), ==, 4);
	/* the summer mesh comes back from the cache */
	lf_model_registry_set_location(registry, TRUE, 231, -1, FALSE);
	g_assert_true(lf_assets_get_mesh(f->assets, 999990, &error) == summer);

	/* a winter batch draws the summer mesh's 302 as named (no +1) and a
	 * classic model's ground the climate's way */
	batch = lf_model_batch_new(f->assets);
	lf_model_batch_set_climate(batch, TRUE, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER);
	g_assert_true(lf_model_batch_add_mesh(batch, summer, NULL, 0, &error));
	g_assert_no_error(error);
	drawn = 0;
	for (i = 0; i < lf_model_batch_get_material_count(batch); i++)
		if (lf_model_batch_get_material_texture(batch, i, &archive, NULL))
			drawn = archive;
	g_assert_cmpuint(drawn, ==, 302);
	/* the ocean fallback names 302 itself, so a winter batch does not snow it */
	g_clear_object(&batch);
	batch = lf_model_batch_new(f->assets);
	lf_model_batch_set_climate(batch, TRUE, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER);
	g_assert_true(lf_model_batch_add_mesh(batch, ocean, NULL, 0, &error));
	g_assert_no_error(error);
	drawn = 0;
	for (i = 0; i < lf_model_batch_get_material_count(batch); i++)
		if (lf_model_batch_get_material_texture(batch, i, &archive, NULL))
			drawn = archive;
	g_assert_cmpuint(drawn, ==, 302);

	/* --- a document that does not read: logged, the prefab's own --- */
	{
		g_autoptr(LfDfmod) badmod = NULL;
		g_autoptr(LfDfmodPrefab) badprefab = NULL;

		swap_bundle(&bad, "999989", "WODRocksMaterials.WODRocksMaterials", "{ \"woodlands\": 7 }", pixels);
		badmod = open_bundle(&bad, "badswap");
		badprefab = load(badmod, "999989", &error);
		g_assert_no_error(error);
		g_assert_null(badprefab->swap);
		g_assert_cmpuint(badprefab->unresolved, ==, 1);
		swap_bundle_clear(&bad);
		/* a behaviour without its document: the same */
		swap_bundle(&bad, "999988", "DETCustomRuntimeMaterials.DETCustomRuntimeMaterialsMod", NULL, pixels);
		g_clear_pointer(&badprefab, lf_dfmod_prefab_unref);
		g_clear_object(&badmod);
		badmod = open_bundle(&bad, "nodoc");
		badprefab = load(badmod, "999988", &error);
		g_assert_no_error(error);
		g_assert_null(badprefab->swap);
		g_assert_cmpuint(badprefab->unresolved, ==, 1);
		g_assert_false(lf_dfmod_has_material_swap(badmod, "999988"));
		swap_bundle_clear(&bad);
	}
	swap_bundle_clear(&b);
}

/* the RMB Resource Pack's winter smoke (DisableOutsideWinter): placed by
 * a block, its emitter runs in winter only and follows the calendar as
 * it turns; a winter-only prefab with triangles is a model of its own,
 * hidden out of winter and never colliding */
static void
test_winter_only(
	Fixture       *f,
	gconstpointer  data
){
	static const guint8 px[16] = { 255, 255, 255, 255,  255, 255, 255, 128,
	                               255, 255, 255, 128,  255, 255, 255, 0 };
	static const gchar WINTER[] =
		"{ \"Components\": [ { \"$type\": \"DisableOutsideWinter.DisableOutsideWinterMod\" } ], "
		"\"Children\": null }";
	g_autoptr(GBytes) pixels = g_bytes_new_static(px, sizeof(px));
	g_autoptr(GBytes) text = g_bytes_new_static(WINTER, strlen(WINTER));
	g_autoptr(GBytes) text2 = g_bytes_new_static(WINTER, strlen(WINTER));
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(LfScene) other = NULL;
	LfParticleFxSet *fx;
	LfBuildOptions options;
	guint t;
	guint go;
	guint r;
	guint grey;
	gfloat eye[3];
	LfMesh *m;
	Bundle b;

	(void)data;
	memset(&b, 0, sizeof(b));
	(void)smoke_prefab(&b, "999985", &SMOKE, pixels, NULL);
	t = add(&b, LF_TEST_DFMOD_TEXT, "999985.imported");
	b.a[t].container = "assets/untracked/modbuilder/test/999985.imported.json";
	b.a[t].data = text;
	/* a winter-only prefab that draws: a triangle */
	grey = material(&b, "grey", 0, 0.5f, 0.5f, 0.5f);
	go = node_new(&b, "999984", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(grey));
	t = add(&b, LF_TEST_DFMOD_TEXT, "999984.imported");
	b.a[t].container = "assets/untracked/modbuilder/test/999984.imported.json";
	b.a[t].data = text2;
	/* the same triangle without the behaviour */
	go = node_new(&b, "999983", -1, NULL, NULL, NULL, NULL);
	r = draw(&b, go, mesh(&b, "tri", TRI_POS, NULL, NULL, 3, TRI_IDX, TRI_ONE, 1, FALSE));
	renderer_material(&b, r, LF_TEST_DFMOD_REF(grey));

	/* --- the reader --- */
	mod = open_bundle(&b, "wintermod");
	prefab = load(mod, "999985", &error);
	g_assert_no_error(error);
	g_assert_true(prefab->winter_only);
	g_assert_cmpuint(prefab->n_behaviours, ==, 1);

	/* --- placed by a block in summer: there, but off --- */
	mount(f, &b, "wintermod");
	m = lf_assets_get_mesh(f->assets, 999985, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mesh_get_winter_only(m));
	rmb = lf_tb_rmb(999985, 0, 0, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTWNTR.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	fx = lf_scene_get_particles(f->scene);
	g_assert_nonnull(fx);
	g_assert_cmpuint(lf_particle_fx_set_get_emitter_count(fx), ==, 1);
	g_assert_cmpuint(lf_scene_get_winter_only_count(f->scene), ==, 1);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	(void)lf_particle_fx_set_get_emitter(fx, 0, eye, NULL);
	lf_scene_step_particles(f->scene, 3.0f, eye);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(fx), ==, 0);

	/* --- the calendar turns to winter: it smokes --- */
	lf_scene_set_season(f->scene, LF_WORLD_SEASON_WINTER);
	g_assert_true(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_step_particles(f->scene, 3.0f, eye);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(fx), >, 0);
	g_assert_cmpuint(lf_particle_fx_set_get_active_emitter_count(fx), ==, 1);

	/* --- and to spring: off at once, its smoke gone with its lifetime --- */
	lf_scene_set_season(f->scene, LF_WORLD_SEASON_SPRING);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_step_particles(f->scene, 0.1f, eye);
	g_assert_cmpuint(lf_particle_fx_set_get_active_emitter_count(fx), ==, 0);
	lf_scene_step_particles(f->scene, 3.0f, eye);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(fx), ==, 0);

	/* RMB winter: desert, desert2 and subtropical never smoke.  An unset
	 * climate (-1) follows the calendar, which is what the block above used. */
	g_assert_true(lf_dfmod_rmb_climate_snows(-1));
	lf_scene_set_season(f->scene, LF_WORLD_SEASON_WINTER);
	lf_scene_set_rmb_climate(f->scene, 224);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_set_rmb_climate(f->scene, 225);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_set_rmb_climate(f->scene, 229);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_set_rmb_climate(f->scene, 227);
	g_assert_true(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_set_season(f->scene, LF_WORLD_SEASON_SUMMER);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	lf_scene_set_rmb_climate(f->scene, -1);
	lf_scene_set_season(f->scene, LF_WORLD_SEASON_SPRING);
	g_assert_false(lf_particle_fx_set_get_emitter_on(fx, 0));
	{
		g_autoptr(LfDfmod) fda = NULL;
		g_autoptr(LfDfmod) fda_file = NULL;
		g_autoptr(LfDfmod) other_pack = NULL;

		fda = open_bundle(&b, "fixed desert architecture");
		fda_file = open_bundle(&b, "fixed-desert-architecture");
		other_pack = open_bundle(&b, "wintermod");
		g_assert_true(lf_dfmod_is_fixed_desert_architecture(fda));
		g_assert_true(lf_dfmod_is_fixed_desert_architecture(fda_file));
		g_assert_false(lf_dfmod_is_fixed_desert_architecture(other_pack));
	}

	/* --- a winter-only model: hidden in summer, shown in winter, no
	 * collision (the same triangle without the behaviour collides) --- */
	{
		g_autoptr(LfScene) still = NULL;
		g_autoptr(GBytes) rmb_still = NULL;
		g_autoptr(GBytes) rmb_winter = NULL;
		g_autoptr(LfRmbBlock) block_still = NULL;
		g_autoptr(LfRmbBlock) block_winter = NULL;
		guint with_still;
		guint with_winter;

		other = lf_scene_new(f->assets, f->hooks);
		still = lf_scene_new(f->assets, f->hooks);
		rmb_winter = lf_tb_rmb(999984, 0, 0, 0);
		rmb_still = lf_tb_rmb(999983, 0, 0, 0);
		block_winter = lf_rmb_block_new_from_bytes(rmb_winter, "TESTWNT2.RMB", &error);
		g_assert_no_error(error);
		block_still = lf_rmb_block_new_from_bytes(rmb_still, "TESTWNT3.RMB", &error);
		g_assert_no_error(error);
		g_assert_true(lf_location_builder_add_rmb(other, block_winter, 0, 0, &options, &error));
		g_assert_no_error(error);
		g_assert_true(lf_location_builder_add_rmb(still, block_still, 0, 0, &options, &error));
		g_assert_no_error(error);
		with_winter = lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(other));
		with_still = lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(still));
		g_assert_cmpuint(with_winter + 1, ==, with_still);
		g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(other)) + 1, ==,
		                 lf_model_batch_get_triangle_count(lf_scene_get_models(still)));
		g_assert_cmpuint(lf_scene_get_model_count(other), ==, 1);
		g_assert_cmpuint(lf_scene_get_winter_only_count(other), ==, 1);
		g_assert_false(lf_scene_get_model_visible(other, 0));
		lf_scene_set_season(other, LF_WORLD_SEASON_WINTER);
		g_assert_true(lf_scene_get_model_visible(other, 0));
		lf_scene_set_season(other, LF_WORLD_SEASON_FALL);
		g_assert_false(lf_scene_get_model_visible(other, 0));
		g_assert_cmpuint(lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(other)), ==,
		                 with_winter);
	}
}

/* the TEXTURE.210 flats a fresh scene of @block has (dfmod-settings) */
static guint
count_crops(
	Fixture              *f,
	LfRmbBlock           *block,
	const LfBuildOptions *options
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	guint archive;
	guint crops;
	guint i;

	scene = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_add_rmb(scene, block, 0, 0, options, &error));
	g_assert_no_error(error);
	crops = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		g_assert_true(lf_scene_get_flat(scene, i, &archive, NULL, NULL));
		if (archive == 210)
			crops++;
	}
	return crops;
}

/* the RMB Resource Pack's RMBCropBillboardBatch: a field of crop flats
 * laid on a grid with its noise, the same every build, none beside a
 * model standing in the field; fields with bad fields lay nothing */
static void
test_crop_field(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar FIELD[] =
		"{ \"Components\": [ { \"textureArchive\": 210, \"initialTextureRecord\": 1, \"gridDensity\": 0.5,"
		" \"noiseAmount\": 0.5, \"rangeX\": 8, \"rangeY\": 4, \"overlapCheckRadius\": 1.0,"
		" \"$type\": \"RMBCropBillboardBatch\" } ], \"Children\": null }";
	static const gchar BAD_FIELD[] =
		"{ \"Components\": [ { \"textureArchive\": 210, \"initialTextureRecord\": 1, \"gridDensity\": -1,"
		" \"$type\": \"RMBCropBillboardBatch\" } ], \"Children\": null }";
	/* dfmod-settings: the RMB Resource Pack's CropDensity */
	static const gchar SETTINGS[] =
		"{ \"Version\": null, \"Sections\": [ { \"Name\": \"General\", \"Keys\": [ { \"Min\": 1, \"Max\": 10,"
		" \"Value\": 6, \"Name\": \"CropDensity\", \"Description\": \"Sets the density of crops in cropfields\","
		" \"$type\": \"DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderIntKey\" } ] } ] }";
	g_autoptr(GBytes) text = g_bytes_new_static(FIELD, strlen(FIELD));
	g_autoptr(GBytes) bad_text = g_bytes_new_static(BAD_FIELD, strlen(BAD_FIELD));
	g_autoptr(GBytes) settings_text = g_bytes_new_static(SETTINGS, strlen(SETTINGS));
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfDfmod) mounted = NULL;
	g_autoptr(GBytes) rmb = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(LfDfmodPrefab) bad = NULL;
	g_autoptr(LfScene) again = NULL;
	g_autoptr(LfScene) crowded = NULL;
	LfBuildOptions options;
	guint flats;
	guint crops;
	guint i;
	guint t;
	LfMesh *m;
	Bundle b;

	(void)data;
	memset(&b, 0, sizeof(b));
	(void)node_new(&b, "999980", -1, NULL, NULL, NULL, NULL);
	t = add(&b, LF_TEST_DFMOD_TEXT, "999980.imported");
	b.a[t].container = "assets/untracked/modbuilder/test/999980.imported.json";
	b.a[t].data = text;
	(void)node_new(&b, "999979", -1, NULL, NULL, NULL, NULL);
	t = add(&b, LF_TEST_DFMOD_TEXT, "999979.imported");
	b.a[t].container = "assets/untracked/modbuilder/test/999979.imported.json";
	b.a[t].data = bad_text;
	t = add(&b, LF_TEST_DFMOD_TEXT, "modsettings");
	b.a[t].container = "assets/untracked/modbuilder/test/modsettings.json";
	b.a[t].data = settings_text;

	/* --- the reader --- */
	mod = open_bundle(&b, "cropmod");
	prefab = load(mod, "999980", &error);
	g_assert_no_error(error);
	g_assert_nonnull(prefab->crop_batch);
	g_assert_cmpint(prefab->crop_batch->archive, ==, 210);
	g_assert_cmpint(prefab->crop_batch->record, ==, 1);
	g_assert_cmpfloat_with_epsilon(prefab->crop_batch->range[0], 8.0f, EPS);
	g_assert_true(lf_prefab_models_draws(prefab));
	bad = load(mod, "999979", &error);
	g_assert_no_error(error);
	g_assert_null(bad->crop_batch);
	g_assert_cmpuint(bad->unresolved, ==, 1);
	g_assert_false(lf_prefab_models_draws(bad));

	/* --- a block places it: range 8 x 4, CropDensity 6, gridDensity 0.5,
	 * spacing 1/(0.5*6*0.1) = 3.333 m, from -4..4 (3) and -2..2 (2):
	 * 6 crops, plus the block's own flat (TEXTURE.210 record 1) --- */
	mount(f, &b, "cropmod");
	m = lf_assets_get_mesh(f->assets, 999980, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_mesh_get_crop_batch(m));
	rmb = lf_tb_rmb(999980, 0, 0, 0);
	block = lf_rmb_block_new_from_bytes(rmb, "TESTCROP.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	flats = lf_scene_get_flat_count(f->scene);
	/* the crops stand apart from each other (the block also has its
	 * nature cell and a flat of TEXTURE.210 record 1 of its own) */
	crops = 0;
	for (i = 0; i < flats; i++) {
		guint archive;
		guint record;
		gfloat at[3];
		guint k;

		g_assert_true(lf_scene_get_flat(f->scene, i, &archive, &record, at));
		if (archive != 210)
			continue;
		g_assert_cmpuint(record, ==, 1);
		if (lf_scene_flat_is_scenery(f->scene, i))
			crops++;
		for (k = i + 1; k < flats; k++) {
			gfloat other[3];
			guint other_archive;

			g_assert_true(lf_scene_get_flat(f->scene, k, &other_archive, NULL, other));
			if (other_archive != 210)
				continue;
			g_assert_cmpfloat((at[0] - other[0]) * (at[0] - other[0]) + (at[2] - other[2]) * (at[2] - other[2]),
			                  >, 0.25f);
		}
	}
	g_assert_cmpuint(crops, ==, 6);
	{
		guint plain;

		plain = 0;
		for (i = 0; i < flats; i++) {
			guint archive;

			g_assert_true(lf_scene_get_flat(f->scene, i, &archive, NULL, NULL));
			if (archive == 210 && !lf_scene_flat_is_scenery(f->scene, i))
				plain++;
		}
		g_assert_cmpuint(plain, ==, 1);
	}

	/* --- the same field every build --- */
	again = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_add_rmb(again, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_scene_get_flat_count(again), ==, flats);
	for (i = 0; i < flats; i++) {
		gfloat a[3];
		gfloat c[3];

		g_assert_true(lf_scene_get_flat(f->scene, i, NULL, NULL, a));
		g_assert_true(lf_scene_get_flat(again, i, NULL, NULL, c));
		g_assert_cmpfloat_with_epsilon(a[0], c[0], 1e-4f);
		g_assert_cmpfloat_with_epsilon(a[2], c[2], 1e-4f);
	}

	/* --- a model standing in the field clears the crops round it --- */
	crowded = lf_scene_new(f->assets, f->hooks);
	{
		gfloat centre[3];
		guint32 id;
		guint p;

		/* a well-sized model where the field's own placement stands */
		for (p = 0; lf_scene_get_placement(f->scene, p, &id, centre, NULL); p++)
			if (id == 999980)
				break;
		g_assert_cmpuint(id, ==, 999980);
		lf_scene_add_placement(crowded, 1000, centre, 1.0f);
		g_assert_true(lf_location_builder_add_rmb(crowded, block, 0, 0, &options, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_scene_get_flat_count(crowded), <, flats);
		g_assert_cmpuint(lf_scene_get_flat_count(crowded), >, 1);
		/* nothing left queued */
		g_assert_cmpuint(lf_scene_geometry_lay_crop_fields(crowded), ==, 0);
	}

	/* --- dfmod-settings: CropDensity is the pack's slider (default 6).
	 * spacing = 1/(gridDensity * CropDensity * 0.1): 3 lays 2 crops
	 * (spacing 6.667, 2 by 1), 10 lays 15 (spacing 2, 5 by 3).  No key
	 * is 6, the same as the published default. --- */
	g_assert_cmpfloat_with_epsilon(lf_scene_geometry_crop_density("dfmod:cropmod"), 6.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_scene_geometry_crop_density(NULL), 6.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_scene_geometry_crop_density("dfmod:no-such-pack"), 6.0f, EPS);
	mounted = lf_dfmod_lookup("dfmod:cropmod");
	g_assert_nonnull(mounted);
	store = lf_mod_settings_new();
	lf_dfmod_set_settings_store(mounted, store);
	g_assert_true(lf_dfmod_set_setting(mounted, "General", "CropDensity", g_variant_new_int64(3), &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(lf_scene_geometry_crop_density("dfmod:cropmod"), 3.0f, EPS);
	g_assert_cmpuint(count_crops(f, block, &options) - 1, ==, 2);
	g_assert_true(lf_dfmod_set_setting(mounted, "General", "CropDensity", g_variant_new_int64(10), &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_crops(f, block, &options) - 1, ==, 15);
	lf_dfmod_set_settings_store(mounted, NULL);
	g_assert_cmpuint(count_crops(f, block, &options) - 1, ==, 6);
	{
		guint archive;
		guint records[2];
		guint n;
		gboolean winter_plant;

		g_assert_false(lf_scene_geometry_crop_records(-1, 0, &archive, records, &n, &winter_plant));
		g_assert_false(lf_scene_geometry_crop_records(222, 1, &archive, records, &n, &winter_plant));
		g_assert_true(lf_scene_geometry_crop_records(226, 0, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(archive, ==, 301);
		g_assert_cmpuint(n, ==, 2);
		g_assert_cmpuint(records[0], ==, 0);
		g_assert_cmpuint(records[1], ==, 1);
		g_assert_true(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(226, 5, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(records[0], ==, 1);
		g_assert_true(lf_scene_geometry_crop_records(224, 0, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(records[0], ==, 2);
		g_assert_cmpuint(n, ==, 1);
		g_assert_false(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(225, 9, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(records[0], ==, 20);
		g_assert_false(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(229, 0, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(records[0], ==, 3);
		g_assert_cmpuint(records[1], ==, 4);
		g_assert_cmpuint(n, ==, 2);
		g_assert_false(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(229, 1, &archive, records, &n, NULL));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(records[0], ==, 4);
		g_assert_true(lf_scene_geometry_crop_records(227, 0, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(records[0], ==, 7);
		g_assert_cmpuint(records[1], ==, 8);
		g_assert_true(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(228, 1, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(records[0], ==, 8);
		g_assert_true(lf_scene_geometry_crop_records(231, 0, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(records[0], ==, 19);
		g_assert_cmpuint(records[1], ==, 21);
		g_assert_true(winter_plant);
		g_assert_true(lf_scene_geometry_crop_records(223, 3, &archive, records, &n, &winter_plant));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(records[0], ==, 21);
	}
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
	g_test_add("/dfmod-prefab/particles", Fixture, NULL, fixture_setup, test_particles,
	           fixture_teardown);
	g_test_add("/dfmod-prefab/particles-not-drawn", Fixture, NULL, fixture_setup,
	           test_particles_not_drawn, fixture_teardown);
	g_test_add("/dfmod-prefab/round-colliders", Fixture, NULL, fixture_setup, test_round_colliders,
	           fixture_teardown);
	g_test_add("/dfmod-prefab/custom-door", Fixture, NULL, fixture_setup, test_custom_door,
	           fixture_teardown);
	g_test_add("/dfmod-prefab/spin", Fixture, NULL, fixture_setup, test_spin, fixture_teardown);
	g_test_add_func("/dfmod-prefab/swap-documents", test_swap_documents);
	g_test_add("/dfmod-prefab/swap-prefab", Fixture, NULL, fixture_setup, test_swap_prefab, fixture_teardown);
	g_test_add("/dfmod-prefab/winter-only", Fixture, NULL, fixture_setup, test_winter_only, fixture_teardown);
	g_test_add("/dfmod-prefab/crop-field", Fixture, NULL, fixture_setup, test_crop_field, fixture_teardown);
	g_test_add("/dfmod-prefab/spin-malformed", Fixture, NULL, fixture_setup, test_spin_malformed,
	           fixture_teardown);
	return g_test_run();
}
