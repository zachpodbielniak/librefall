/*
 * test-interiors.c - RMB building interior builder tests (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A synthetic RMB block (lf_tb_rmb_interior()) is built into a scene and
 * every placement is compared with Daggerfall Unity's
 * DaggerfallInterior math worked out by hand (GlobalScale s = 0.025,
 * engine z = -Unity z).
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"

#define EPS (1e-3f)
#define S   (LF_WORLD_SCALE)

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

	f->root = g_dir_make_tmp("lf-interiors-XXXXXX", NULL);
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

/*
 * make_block:
 * The fixture block under @name; "ARMRGL01.RMB" makes DFU's bad model
 * filter drop the missing model 31000 from building 1.
 */
static LfRmbBlock *
make_block(
	const gchar *name,
	gboolean     enter_marker
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfRmbBlock *block;

	bytes = lf_tb_rmb_interior(enter_marker);
	block = lf_rmb_block_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	return block;
}

/* builds building 1 of the filtered block into the fixture scene */
static void
build_default(
	Fixture               *f,
	const LfBuildOptions  *options
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	block = make_block("ARMRGL01.RMB", TRUE);
	g_assert_true(lf_interior_builder_build(f->scene, block, 1, options, &error));
	g_assert_no_error(error);
}

/* material id of the texture drawn as (archive, record), or -1 */
static gint
material_of(
	Fixture *f,
	guint    archive,
	guint    record
){
	LfModelBatch *models;
	guint i;

	models = lf_scene_get_models(f->scene);
	for (i = 0; i < lf_model_batch_get_material_count(models); i++) {
		guint a;
		guint r;

		g_assert_true(lf_model_batch_get_material_texture(models, i, &a, &r));
		if (a == archive && r == record)
			return (gint)i;
	}
	return -1;
}

/* bounds of the chunk drawn with (archive, record) */
static void
chunk_bounds(
	Fixture *f,
	guint    archive,
	guint    record,
	gfloat  *min,
	gfloat  *max
){
	LrgStaticBatch *batch;
	gint material;
	guint i;

	material = material_of(f, archive, record);
	g_assert_cmpint(material, >=, 0);

	batch = (LrgStaticBatch *)lf_model_batch_get_static_batch(lf_scene_get_models(f->scene));
	for (i = 0; i < lrg_static_batch_get_chunk_count(batch); i++) {
		if (lrg_static_batch_get_chunk_material(batch, i) == (guint)material) {
			lrg_static_batch_get_chunk_bounds(batch, i, &min[0], &min[1], &min[2],
			                                  &max[0], &max[1], &max[2]);
			return;
		}
	}
	g_assert_not_reached();
}

static void
assert_vec(
	const gfloat *v,
	gfloat        x,
	gfloat        y,
	gfloat        z
){
	g_assert_cmpfloat_with_epsilon(v[0], x, EPS);
	g_assert_cmpfloat_with_epsilon(v[1], y, EPS);
	g_assert_cmpfloat_with_epsilon(v[2], z, EPS);
}

/* models: plain, rotated door face, prop on its lowest point, action door */
static void
test_models(
	Fixture       *f,
	gconstpointer  data
){
	LfBuildOptions options;
	LfSceneObject *door;
	gfloat min[3];
	gfloat max[3];
	gfloat half;

	(void)data;

	lf_build_options_init(&options);
	build_default(f, &options);

	/* three static models of one quad each (31000 was filtered); the
	 * action door is a scene object, drawn outside the static batch */
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==, 6);
	g_assert_cmpuint(lf_model_batch_get_material_count(lf_scene_get_models(f->scene)), ==, 3);

	/* 1000 at (100, -40, 200): Unity (100s, 40s, 200s), 10 x 10 quad */
	chunk_bounds(f, 210, 1, min, max);
	assert_vec(min, 100.0f * S, 40.0f * S, -210.0f * S);
	assert_vec(max, 110.0f * S, 40.0f * S, -200.0f * S);

	/* 2000 at the origin, Unity Euler Y -90: local +X -> Unity +Z,
	 * local +Z -> Unity -X; temperate climate draws 74 as 374 */
	chunk_bounds(f, 374, 0, min, max);
	assert_vec(min, -10.0f * S, 0.0f, -10.0f * S);
	assert_vec(max, 0.0f, 0.0f, 0.0f);

	/* 3000 is a prop: DFU places it at +YPos * s - bottom.y.  Its quad
	 * sits at Daggerfall Y 5, Unity y -5s, so bottom.y = -5s and the
	 * origin goes to -40s + 5s; the quad itself then lands at -40s
	 * (a plain model with YPos -40 sits at +40s instead) */
	chunk_bounds(f, 364, 0, min, max);
	assert_vec(min, 300.0f * S, -40.0f * S, -410.0f * S);
	assert_vec(max, 310.0f * S, -40.0f * S, -400.0f * S);

	/* action door 9000 + 6 % 5 = 9001 at (128, 0, 256), Unity Euler Y
	 * -45: x' = (x - z) / sqrt2, z' = (x + z) / sqrt2 */
	half = 10.0f / (gfloat)G_SQRT2 * S;
	g_assert_cmpint(material_of(f, 210, 2), ==, -1);
	door = lf_scene_get_object(f->scene, lf_scene_get_object_count(f->scene) - 1);
	g_assert_nonnull(door);
	g_assert_cmpint(lf_scene_object_get_kind(door), ==, LF_SCENE_OBJECT_KIND_DOOR);
	g_assert_cmpuint(lf_scene_object_get_model_id(door), ==, 9001);
	lf_scene_object_get_world_bounds(door, min, max);
	assert_vec(min, 128.0f * S - half, 0.0f, -(256.0f * S + 2.0f * half));
	assert_vec(max, 128.0f * S + half, 0.0f, -256.0f * S);
}

/* static doors of the models become enter markers; action doors and
 * spawn points get their own markers */
static void
test_doors_and_spawns(
	Fixture       *f,
	gconstpointer  data
){
	gfloat pos[3];

	(void)data;

	build_default(f, NULL);

	/* door face centre (5, 0, 5) * s rotated -90 about Y: Unity
	 * (-5s, 0, 5s), engine (-5s, 0, -5s) */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_ENTER), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_ENTER, 0, pos));
	assert_vec(pos, -5.0f * S, 0.0f, -5.0f * S);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_DOOR), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_DOOR, 0, pos));
	assert_vec(pos, 128.0f * S, 0.0f, -256.0f * S);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_SPAWN), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_SPAWN, 0, pos));
	assert_vec(pos, 16.0f * S, 8.0f * S, -24.0f * S);
}

/* flats stand on their position; editor flats are markers at their centre */
static void
test_flats_and_markers(
	Fixture       *f,
	gconstpointer  data
){
	gfloat pos[3];
	guint archive;
	guint record;

	(void)data;

	build_default(f, NULL);

	/* light, furniture, one person; editor flats are not drawn */
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 3);

	g_assert_true(lf_scene_get_flat(f->scene, 0, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 210);
	g_assert_cmpuint(record, ==, 3);
	assert_vec(pos, 256.0f * S, 128.0f * S, -256.0f * S);

	g_assert_true(lf_scene_get_flat(f->scene, 1, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 205);
	g_assert_cmpuint(record, ==, 0);
	assert_vec(pos, 32.0f * S, 0.0f, -64.0f * S);

	g_assert_true(lf_scene_get_flat(f->scene, 2, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 182);
	g_assert_cmpuint(record, ==, 2);
	assert_vec(pos, 400.0f * S, 0.0f, -300.0f * S);

	/* TEXTURE.199 flats are 16 texels high: centre = base + 8s */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	assert_vec(pos, 64.0f * S, 32.0f * S + 8.0f * S, -128.0f * S);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_REST), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_REST, 0, pos));
	assert_vec(pos, 500.0f * S, 8.0f * S, -500.0f * S);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_TREASURE), ==, 1);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LADDER_BOTTOM), ==, 1);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LADDER_TOP), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_LADDER_TOP, 0, pos));
	assert_vec(pos, 20.0f * S, 100.0f * S + 8.0f * S, -20.0f * S);

	/* light 210.3 (4 texels high): centre + DFU's candle offset 0.1 */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LIGHT), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_LIGHT, 0, pos));
	assert_vec(pos, 256.0f * S, 128.0f * S + 2.0f * S + 0.1f, -256.0f * S);
}

/* without a 199.8 enter marker the rest markers double as starts */
static void
test_rest_fallback(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	gfloat pos[3];

	(void)data;

	block = make_block("ARMRGL01.RMB", FALSE);
	g_assert_true(lf_interior_builder_build(f->scene, block, 1, NULL, &error));
	g_assert_no_error(error);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_REST), ==, 2);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 2);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	assert_vec(pos, 64.0f * S, 40.0f * S, -128.0f * S);
}

/* interiors swap for the climate but always for summer */
static void
test_climate(
	Fixture       *f,
	gconstpointer  data
){
	LfBuildOptions options;

	(void)data;

	/* village 64 has winter variants: summer temperate is 364, winter
	 * would be 365 */
	lf_build_options_init(&options);
	options.season = LF_CLIMATE_SEASON_WINTER;
	build_default(f, &options);
	g_assert_cmpint(material_of(f, 364, 0), >=, 0);
	g_assert_cmpint(material_of(f, 365, 0), ==, -1);
	g_assert_cmpint(material_of(f, 374, 0), >=, 0);

	/* desert base offset is 0 */
	g_clear_object(&f->scene);
	f->scene = lf_scene_new(f->assets, f->hooks);
	options.climate = LF_CLIMATE_BASE_DESERT;
	build_default(f, &options);
	g_assert_cmpint(material_of(f, 64, 0), >=, 0);
	g_assert_cmpint(material_of(f, 74, 0), >=, 0);

	/* swaps off: archives as stored */
	g_clear_object(&f->scene);
	f->scene = lf_scene_new(f->assets, f->hooks);
	options.climate = LF_CLIMATE_BASE_SWAMP;
	options.apply_climate = FALSE;
	build_default(f, &options);
	g_assert_cmpint(material_of(f, 64, 0), >=, 0);
	g_assert_cmpint(material_of(f, 74, 0), >=, 0);

	/* a scene that held a dungeon stops remapping */
	g_clear_object(&f->scene);
	f->scene = lf_scene_new(f->assets, f->hooks);
	lf_model_batch_set_dungeon_textures(lf_scene_get_models(f->scene),
	                                    lf_dungeon_default_texture_table(), 300);
	lf_build_options_init(&options);
	build_default(f, &options);
	g_assert_cmpint(material_of(f, 374, 0), >=, 0);
	g_assert_cmpint(material_of(f, 364, 0), >=, 0);
}

static void
test_errors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	/* outside ARMRGL01.RMB the bad-model filter keeps 31000, which the
	 * synthetic ARCH3D lacks: like a Daggerfall Unity mod's prefab model
	 * it is left out (reported once), not the building */
	block = make_block("TEST.RMB", TRUE);
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*model 31000*skipped*");
	g_assert_true(lf_interior_builder_build(f->scene, block, 1, NULL, &error));
	g_assert_no_error(error);
	g_test_assert_expected_messages();

	/* building 0 has no interior models (DFU AssignBlockData throws) */
	g_assert_false(lf_interior_builder_build(f->scene, block, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "no interior models"));
	g_clear_error(&error);

	g_assert_false(lf_interior_builder_build(f->scene, block, 2, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a missing billboard texture fails the build too */
	g_clear_pointer(&block, lf_rmb_block_unref);
	block = make_block("ARMRGL01.RMB", TRUE);
	{
		g_autofree gchar *people = NULL;

		people = g_build_filename(f->arena2, "TEXTURE.182", NULL);
		g_assert_cmpint(g_unlink(people), ==, 0);
	}
	/* fresh assets: the build above cached the archive */
	g_clear_object(&f->scene);
	g_clear_object(&f->assets);
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
	g_assert_false(lf_interior_builder_build(f->scene, block, 1, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "TEXTURE.182"));
}

static void
test_building_type(void)
{
	g_autoptr(LfRmbBlock) block = NULL;

	block = make_block("TEST.RMB", TRUE);
	g_assert_cmpint(lf_interior_builder_get_building_type(block, 1), ==,
	                LF_BUILDING_TYPE_TAVERN);
	g_assert_cmpint(lf_interior_builder_get_building_type(block, 0), ==,
	                LF_BUILDING_TYPE_HOUSE1);
	g_assert_cmpint(lf_interior_builder_get_building_type(block, 2), ==, -1);

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, LF_BUILDING_TYPE_TAVERN), ==,
	                "tavern");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, LF_BUILDING_TYPE_SPECIAL2), ==,
	                "special2");
	g_assert_null(lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, 99));
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SCENE_MARKER, LF_SCENE_MARKER_LADDER_TOP), ==,
	                "ladder-top");
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/interiors/models", test_models);
	ADD("/interiors/doors-and-spawns", test_doors_and_spawns);
	ADD("/interiors/flats-and-markers", test_flats_and_markers);
	ADD("/interiors/rest-fallback", test_rest_fallback);
	ADD("/interiors/climate", test_climate);
	ADD("/interiors/errors", test_errors);

#undef ADD

	g_test_add_func("/interiors/building-type", test_building_type);

	return g_test_run();
}
