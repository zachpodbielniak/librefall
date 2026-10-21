/*
 * test-builders.c - RMB location and RDB dungeon builder tests (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Synthetic blocks are built into scenes; geometry is checked through
 * the static batch's CPU arrays, so no graphics context is needed.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"
#include "world/lf-scene-private.h"

#define EPS (1e-3f)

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

	f->root = g_dir_make_tmp("lf-builders-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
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

static LrgStaticBatch *
batch_of(Fixture *f)
{
	return (LrgStaticBatch *)lf_model_batch_get_static_batch(lf_scene_get_models(f->scene));
}

/*
 * chunk_for_material:
 * Returns the index of the chunk holding @material, or -1.
 */
static gint
chunk_for_material(
	LrgStaticBatch *batch,
	guint           material
){
	guint i;

	for (i = 0; i < lrg_static_batch_get_chunk_count(batch); i++) {
		if (lrg_static_batch_get_chunk_material(batch, i) == material)
			return (gint)i;
	}
	return -1;
}

static LfRmbBlock *
make_rmb(
	gint32 x,
	gint32 z,
	gint32 rotation
){
	g_autoptr(GBytes) bytes = NULL;
	LfRmbBlock *block;
	g_autoptr(GError) error = NULL;

	bytes = lf_tb_rmb(1000, x, z, rotation);
	block = lf_rmb_block_new_from_bytes(bytes, "TEST.RMB", &error);
	g_assert_no_error(error);
	return block;
}

/* the model quad lands where DFU's matrices put it */
static void
test_rmb_model_placement(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	gfloat min[3];
	gfloat max[3];
	gint chunk;

	(void)data;

	/* building at x = 1024, z = 2048, no rotation; no ground */
	block = make_rmb(1024, 2048, 0);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 1, 0, &options, &error));
	g_assert_no_error(error);

	/* model 1000 is a 10-unit square at its origin.  Unity origin:
	 * x = 4096 + 1024 units, z = 4096 - 2048 units; engine z = -unity z */
	chunk = chunk_for_material(batch_of(f), 0);
	g_assert_cmpint(chunk, >=, 0);
	lrg_static_batch_get_chunk_bounds(batch_of(f), (guint)chunk,
	                                  &min[0], &min[1], &min[2], &max[0], &max[1], &max[2]);
	g_assert_cmpfloat_with_epsilon(min[0], (4096.0f + 1024.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(max[0], (4096.0f + 1024.0f + 10.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(max[2], -(4096.0f - 2048.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(min[2], -(4096.0f - 2048.0f + 10.0f) * LF_WORLD_SCALE, EPS);
}

/* gaps (G10): the building tint is asked for each building model, with the
 * location, block and record, and its answer darkens only that building */
typedef struct {
	guint  asked;
	guint  block_x;
	guint  record;
	gchar *location;
} TintLog;

static gboolean
tint_cb(
	const gchar *location,
	guint        block_x,
	guint        block_y,
	guint        record,
	guint8      *rgb,
	gpointer     user_data
){
	TintLog *log;

	(void)block_y;
	log = (TintLog *)user_data;
	log->asked++;
	log->block_x = block_x;
	log->record = record;
	g_free(log->location);
	log->location = g_strdup(location);
	rgb[0] = 60;
	rgb[1] = 50;
	rgb[2] = 40;
	return TRUE;
}

static void
test_rmb_building_tint(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	TintLog log = { 0, 0, 0, NULL };
	LfBuildOptions options;

	(void)data;
	block = make_rmb(1024, 2048, 0);
	lf_build_options_init(&options);
	options.ground = FALSE;
	options.location_name = "Testtown";
	options.building_tint = tint_cb;
	options.building_tint_data = &log;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 1, 0, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(log.asked, ==, 1);
	g_assert_cmpuint(log.block_x, ==, 1);
	g_assert_cmpuint(log.record, ==, 0);
	g_assert_cmpstr(log.location, ==, "Testtown");
	g_free(log.location);
}

/* a quarter turn of the building (512 raw units = 90 degrees) */
static void
test_rmb_rotation(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	gfloat min[3];
	gfloat max[3];

	(void)data;

	block = make_rmb(0, 4096, 512);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));

	/* Unity Euler Y = -90: local +X maps to unity +Z, local +Z (the
	 * square's depth) to unity -X.  In engine space that is x in
	 * [-0.25, 0] and z in [-0.25, 0]. */
	lrg_static_batch_get_chunk_bounds(batch_of(f), 0,
	                                  &min[0], &min[1], &min[2], &max[0], &max[1], &max[2]);
	g_assert_cmpfloat_with_epsilon(min[0], -0.25f, EPS);
	g_assert_cmpfloat_with_epsilon(max[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(min[2], -0.25f, EPS);
	g_assert_cmpfloat_with_epsilon(max[2], 0.0f, EPS);
}

static void
test_rmb_flats_and_markers(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	gfloat pos[3];
	guint archive;
	guint record;

	(void)data;

	block = make_rmb(0, 0, 0);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);

	/* block light flat + one nature flat */
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 2);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LIGHT), ==, 1);

	g_assert_true(lf_scene_get_flat(f->scene, 0, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 210);
	g_assert_cmpuint(record, ==, 1);
	g_assert_cmpfloat_with_epsilon(pos[0], 100.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], -6.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], -(200.0f + 4096.0f) * LF_WORLD_SCALE, EPS);

	/* scenery cell (0, 0) -> DFU row y = 15, temperate woodland 504 */
	g_assert_true(lf_scene_get_flat(f->scene, 1, &archive, &record, pos));
	g_assert_cmpuint(archive, ==, 504);
	g_assert_cmpuint(record, ==, 1);
	g_assert_cmpfloat_with_epsilon(pos[2], -(15.0f * 256.0f + 256.0f) * LF_WORLD_SCALE, EPS);

	/* winter woodland uses the snow archive */
	g_clear_object(&f->scene);
	f->scene = lf_scene_new(f->assets, f->hooks);
	options.season = LF_CLIMATE_SEASON_WINTER;
	g_assert_false(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "TEXTURE.505"));
}

/*
 * Block-level editor flats (TEXTURE.199) are hidden markers: record 10
 * starts, record 8 enters, at eye level above the flat's base.  These are
 * a town's own spawn points (Daggerfall's are inside its gates).
 */
static void
test_rmb_editor_markers(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	gfloat pos[3];
	guint archive;
	guint i;

	(void)data;

	bytes = lf_tb_rmb_with_markers(1000);
	block = lf_rmb_block_new_from_bytes(bytes, "TEST.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);

	/* only the light and the nature flat are drawn */
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 2);
	for (i = 0; i < lf_scene_get_flat_count(f->scene); i++) {
		g_assert_true(lf_scene_get_flat(f->scene, i, &archive, NULL, NULL));
		g_assert_cmpuint(archive, !=, 199);
	}

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 1);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_ENTER), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	g_assert_cmpfloat_with_epsilon(pos[0], 300.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], -6.0f * LF_WORLD_SCALE + 1.8f, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], -(400.0f + 4096.0f) * LF_WORLD_SCALE, EPS);
}

/* lf_scene_get_start(): the start marker nearest the middle of the scene */
static void
test_scene_start_choice(
	Fixture       *f,
	gconstpointer  data
){
	const gfloat corner_a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat corner_b[3] = { 100.0f, 0.0f, -100.0f };
	const gfloat gate[3] = { 90.0f, 1.8f, -10.0f };
	const gfloat street[3] = { 45.0f, 1.8f, -60.0f };
	gfloat pos[3];

	(void)data;

	g_assert_false(lf_scene_get_start(f->scene, pos));

	/* the light markers only span the bounds; flats define them */
	g_assert_true(lf_scene_add_flat(f->scene, 210, 1, corner_a, NULL));
	g_assert_true(lf_scene_add_flat(f->scene, 210, 1, corner_b, NULL));
	lf_scene_add_marker(f->scene, LF_SCENE_MARKER_START, gate);
	lf_scene_add_marker(f->scene, LF_SCENE_MARKER_START, street);

	g_assert_true(lf_scene_get_start(f->scene, pos));
	g_assert_cmpfloat_with_epsilon(pos[0], street[0], EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], street[2], EPS);
}

static gboolean
veto_lights(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;

	if (lf_hook_event_get_int(event, "archive", -1) == 210)
		lf_hook_event_set_boolean(event, "skip", TRUE);
	return FALSE;
}

static void
test_spawn_flat_hook(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;

	(void)data;

	lf_hook_bus_connect(f->hooks, LF_HOOK_SPAWN_FLAT, veto_lights, NULL, NULL, 0);
	block = make_rmb(0, 0, 0);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 1);
}

/* 256 ground quads, upward facing in engine space */
static void
test_rmb_ground(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LrgStaticBatch *batch;
	guint chunk;
	guint ground_tris;

	(void)data;

	block = make_rmb(0, 0, 0);
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, NULL, &error));
	g_assert_no_error(error);

	/* model quad (2 tris) + 256 tiles (512 tris) */
	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==, 514);
	/* materials: TEXTURE.210 record 1, ground records 2 and 5 */
	g_assert_cmpuint(lf_model_batch_get_material_count(lf_scene_get_models(f->scene)), ==, 3);

	batch = batch_of(f);
	ground_tris = 0;
	for (chunk = 0; chunk < lrg_static_batch_get_chunk_count(batch); chunk++) {
		const gfloat *pos;
		const guint16 *idx;
		guint n_pos;
		guint n_idx;
		guint t;

		if (lrg_static_batch_get_chunk_material(batch, chunk) == 0)
			continue;
		pos = lrg_static_batch_get_chunk_positions(batch, chunk, &n_pos);
		idx = lrg_static_batch_get_chunk_indices(batch, chunk, &n_idx);

		for (t = 0; t + 2 < n_idx; t += 3) {
			const gfloat *a;
			const gfloat *b;
			const gfloat *c;
			gfloat ny;

			a = &pos[idx[t] * 3];
			b = &pos[idx[t + 1] * 3];
			c = &pos[idx[t + 2] * 3];
			/* y of (b - a) x (c - a): counter-clockwise from above is +Y */
			ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
			g_assert_cmpfloat(ny, >, 0.0f);
			g_assert_cmpfloat_with_epsilon(a[1], 1.0f * LF_WORLD_SCALE * -1.0f, EPS);
			ground_tris++;
		}
	}
	g_assert_cmpuint(ground_tris, ==, 512);
}

static void
test_rdb_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	gfloat pos[3];
	gfloat min[3];
	gfloat max[3];
	gfloat w;
	gfloat h;

	(void)data;

	bytes = lf_tb_rdb(1000, 0);
	block = lf_rdb_block_new_from_bytes(bytes, "TEST.RDB", -1, &error);
	g_assert_no_error(error);

	g_assert_true(lf_dungeon_builder_add_rdb(f->scene, block, 1, 2, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);

	/* block (1, 2): unity origin (2048, 0, 4096) */
	lrg_static_batch_get_chunk_bounds(batch_of(f), 0,
	                                  &min[0], &min[1], &min[2], &max[0], &max[1], &max[2]);
	g_assert_cmpfloat_with_epsilon(min[0], 2048.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(max[2], -4096.0f * LF_WORLD_SCALE, EPS);

	/* the editor start flat is a marker, not a billboard */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	g_assert_cmpfloat_with_epsilon(pos[0], (2048.0f + 256.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], 64.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2], -(4096.0f + 512.0f) * LF_WORLD_SCALE, EPS);

	/* the light flat is centred: its base sits half its height lower */
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 1);
	g_assert_true(lf_scene_get_flat(f->scene, 0, NULL, NULL, pos));
	g_assert_true(lf_assets_get_billboard_size(f->assets, 210, 1, &w, &h, &error));
	g_assert_cmpfloat_with_epsilon(pos[1], 128.0f * LF_WORLD_SCALE - h / 2.0f, EPS);

	/* light flat + light object */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LIGHT), ==, 2);
}

static void
test_dungeon_textures(void)
{
	const gint *table;

	table = lf_dungeon_default_texture_table();
	g_assert_cmpint(table[0], ==, 119);
	g_assert_cmpint(table[5], ==, 168);
}

static void
test_scene_animation_and_bounds(
	Fixture       *f,
	gconstpointer  data
){
	const gfloat origin[3] = { 1.0f, 2.0f, 3.0f };
	g_autoptr(GError) error = NULL;
	gfloat min[3];
	gfloat max[3];

	(void)data;

	g_assert_true(lf_scene_add_flat(f->scene, 504, 2, origin, &error));
	lf_scene_update(f->scene, 0.1f);
	lf_scene_update(f->scene, 10.0f);
	lf_scene_get_bounds(f->scene, min, max);
	g_assert_cmpfloat(min[0], ==, 1.0f);
	g_assert_cmpfloat(max[2], ==, 3.0f);

	/* a missing archive of the classic range is an error */
	g_assert_false(lf_scene_add_flat(f->scene, 377, 0, origin, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* past it, an archive without TEXTURE.nnn is custom: with no pack
	 * image the flat is skipped (reported once), not the build */
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*custom flat archive 777 record 0*");
	g_assert_true(lf_scene_add_flat(f->scene, 777, 0, origin, &error));
	g_assert_no_error(error);
	g_test_assert_expected_messages();
	g_assert_true(lf_assets_is_custom_archive(f->assets, 777));
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 1);
}

/* the culling box: the flat's quad (half its width around the base on
 * X and Z, its height above), cached until the content changes */
static void
test_scene_draw_bounds(
	Fixture       *f,
	gconstpointer  data
){
	const gfloat origin[3] = { 1.0f, 2.0f, 3.0f };
	const gfloat moved[3] = { 11.0f, 2.0f, 3.0f };
	g_autoptr(GError) error = NULL;
	gfloat min[3];
	gfloat max[3];
	gfloat width;
	gfloat height;
	guint serial;

	(void)data;

	g_assert_false(lf_scene_get_draw_bounds(f->scene, min, max));
	g_assert_true(lf_scene_add_flat(f->scene, 504, 2, origin, &error));
	g_assert_true(lf_assets_get_billboard_size(f->assets, 504, 2, &width, &height, &error));

	g_assert_true(lf_scene_get_draw_bounds(f->scene, min, max));
	g_assert_cmpfloat_with_epsilon(min[0], 1.0f - width / 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon(max[0], 1.0f + width / 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon(min[1], 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon(max[1], 2.0f + height, 1e-5);
	g_assert_cmpfloat_with_epsilon(min[2], 3.0f - width / 2.0f, 1e-5);

	/* moving the flat moves the box (the cache follows the serial) */
	serial = lf_scene_get_content_serial(f->scene);
	lf_scene_set_flat_position(f->scene, 0, moved);
	g_assert_cmpuint(lf_scene_get_content_serial(f->scene), !=, serial);
	g_assert_true(lf_scene_get_draw_bounds(f->scene, min, max));
	g_assert_cmpfloat_with_epsilon(min[0], 11.0f - width / 2.0f, 1e-5);

	/* a hidden flat draws nothing */
	lf_scene_set_flat_visible(f->scene, 0, FALSE);
	g_assert_false(lf_scene_get_draw_bounds(f->scene, min, max));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/builders/rmb/model-placement", test_rmb_model_placement);
	ADD("/builders/rmb/rotation", test_rmb_rotation);
	ADD("/builders/rmb/building-tint", test_rmb_building_tint);
	ADD("/builders/rmb/flats-and-markers", test_rmb_flats_and_markers);
	ADD("/builders/rmb/editor-markers", test_rmb_editor_markers);
	ADD("/builders/scene/start-choice", test_scene_start_choice);
	ADD("/builders/rmb/spawn-flat-hook", test_spawn_flat_hook);
	ADD("/builders/rmb/ground", test_rmb_ground);
	ADD("/builders/rdb/dungeon", test_rdb_dungeon);
	ADD("/builders/scene/animation-and-bounds", test_scene_animation_and_bounds);
	ADD("/builders/scene/draw-bounds", test_scene_draw_bounds);

#undef ADD

	g_test_add_func("/builders/rdb/texture-table", test_dungeon_textures);

	return g_test_run();
}
