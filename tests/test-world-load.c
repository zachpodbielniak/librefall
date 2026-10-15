/*
 * test-world-load.c - end-to-end world loading on a synthetic ARENA2
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A whole synthetic ARENA2 directory (lf_tl_make_world) is loaded the
 * way the game loads it: MAPS.BSA (with its sibling PAK files) ->
 * location -> BLOCKS.BSA -> location/dungeon builders.  The librefall
 * binary is then run headless (--no-window) against the same
 * directory.  The binary lives one directory above this test binary
 * (build/<type>/librefall and build/<type>/tests/test-world-load).
 *
 * Expected numbers follow from the fixtures: every RMB is
 * lf_tb_rmb() (model 1000 = 2 triangles, 16 x 16 ground tiles =
 * 512 triangles, a light flat and one nature flat) and every RDB is
 * lf_tb_rdb() (model 1000, a start flat, a light flat, a light).
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-world.h"

#include <string.h>

#define EPS (1e-3f)

/* fixture names (see lf-test-maps.h) */
#define EXTERIOR_NAME  "Sentinel Docks"
#define DUNGEON_NAME   "Castle Test"
#define REGION2_NAME   "castle TEST"
#define MISSING_RMB    "TEMPBMD7.RMB"
#define MISSING_RDB    "M0001023.RDB"

/* per-block contributions of the synthetic blocks */
#define RMB_TRIANGLES  (2 + 16 * 16 * 2)
#define RMB_FLATS      (2)
#define RMB_LIGHTS     (1)
#define RDB_TRIANGLES  (2)
#define RDB_FLATS      (1)
#define RDB_LIGHTS     (2)

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
	LfScene   *scene;
} Fixture;

/* setup data: NULL, or a NULL-terminated list of blocks to omit */
static const gchar * const missing_blocks[] = { MISSING_RMB, MISSING_RDB, NULL };

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	f->root = g_dir_make_tmp("lf-world-load-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_world(f->root, (const gchar * const *)data);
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

/* MAPS.BSA through the VFS, exactly as main.c opens it */
static LfMapsFile *
open_maps(Fixture *f)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	path = lf_vfs_find_arena2(f->vfs, "MAPS.BSA");
	g_assert_nonnull(path);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(maps);
	return maps;
}

static LfBlocksFile *
open_blocks(Fixture *f)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfBlocksFile *blocks;

	path = lf_vfs_find_arena2(f->vfs, "BLOCKS.BSA");
	g_assert_nonnull(path);
	blocks = lf_blocks_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(blocks);
	return blocks;
}

static LfLocation *
find_location(
	LfMapsFile  *maps,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &r, &l, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_nonnull(location);
	return location;
}

/* build options from the location's climate, as main.c does */
static void
options_for(
	LfLocation     *location,
	LfBuildOptions *options
){
	LfClimateSettings climate;

	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(options, &climate, LF_CLIMATE_SEASON_SUMMER);
}

/*
 * test_exterior:
 * Sentinel Docks is 3 x 1 blocks, each lf_tb_rmb(): 3 * 514 triangles,
 * three materials shared by all blocks (TEXTURE.210 record 1, ground
 * records 2 and 5), 3 * 2 flats, 3 lights and one start marker just
 * outside the south edge.
 */
static void
test_exterior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	LfModelBatch *models;
	gfloat pos[3];

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);

	/* the sibling CLIMATE.PAK was found: temperate woodland, summer */
	location = find_location(maps, EXTERIOR_NAME);
	g_assert_cmpint(lf_location_get_climate_index(location), ==, LF_CLIMATE_WOODLANDS);
	g_assert_cmpuint(lf_location_get_width(location), ==, 3);
	g_assert_cmpuint(lf_location_get_height(location), ==, 1);
	options_for(location, &options);
	g_assert_cmpint(options.climate, ==, LF_CLIMATE_BASE_TEMPERATE);
	g_assert_cmpint(options.nature, ==, LF_CLIMATE_NATURE_TEMPERATE_WOODLAND);

	g_assert_true(lf_location_builder_build(f->scene, blocks, location, &options, &error));
	g_assert_no_error(error);

	models = lf_scene_get_models(f->scene);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(models), ==, 3 * RMB_TRIANGLES);
	g_assert_cmpuint(lf_model_batch_get_material_count(models), ==, 3);
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, 3 * RMB_FLATS);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LIGHT), ==,
	                 3 * RMB_LIGHTS);

	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	g_assert_cmpfloat_with_epsilon(pos[0], 1.5f * LF_RMB_SIDE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], 1.8f, EPS);
	/* outside the south edge, a tenth of a block out (DFU) */
	g_assert_cmpfloat_with_epsilon(pos[2], 0.1f * LF_RMB_SIDE, EPS);
}

/*
 * test_dungeon:
 * Castle Test's dungeon has 14 blocks, each lf_tb_rdb().  Every block
 * carries a start flat, but only the starting block (W0000005.RDB at
 * grid (0, 0)) provides the start marker.
 */
static void
test_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	const LfDungeonBlock *list;
	LfBuildOptions options;
	gfloat pos[3];
	guint n;
	guint start;
	guint i;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_location(maps, DUNGEON_NAME);
	g_assert_true(lf_location_has_dungeon(location));
	list = lf_location_get_dungeon_blocks(location, &n);
	g_assert_cmpuint(n, ==, 14);

	start = G_MAXUINT;
	for (i = 0; i < n; i++) {
		if (list[i].is_starting_block) {
			g_assert_cmpuint(start, ==, G_MAXUINT);
			start = i;
		}
	}
	g_assert_cmpuint(start, !=, G_MAXUINT);

	options_for(location, &options);
	g_assert_true(lf_dungeon_builder_build(f->scene, blocks, location, NULL, &options, &error));
	g_assert_no_error(error);

	g_assert_cmpuint(lf_model_batch_get_triangle_count(lf_scene_get_models(f->scene)), ==,
	                 n * RDB_TRIANGLES);
	g_assert_cmpuint(lf_scene_get_flat_count(f->scene), ==, n * RDB_FLATS);
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_LIGHT), ==,
	                 n * RDB_LIGHTS);

	/* lf_tb_rdb's start flat (256, -64, 512) in the starting block */
	g_assert_cmpuint(lf_scene_get_marker_count(f->scene, LF_SCENE_MARKER_START), ==, 1);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_START, 0, pos));
	g_assert_cmpfloat_with_epsilon(pos[0],
	                               (gfloat)list[start].x * LF_RDB_SIDE + 256.0f * LF_WORLD_SCALE,
	                               EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], 64.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(pos[2],
	                               -((gfloat)list[start].z * LF_RDB_SIDE +
	                                 512.0f * LF_WORLD_SCALE), EPS);
}

/* a location whose dungeon is absent is reported, not built */
static void
test_no_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_location(maps, EXTERIOR_NAME);
	g_assert_false(lf_dungeon_builder_build(f->scene, blocks, location, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* BLOCKS.BSA lacks one RMB of Sentinel Docks and one RDB of Castle Test */
static void
test_missing_blocks(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) exterior = NULL;
	g_autoptr(LfLocation) dungeon = NULL;
	g_autoptr(LfLocation) intact = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	guint index;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	g_assert_false(lf_blocks_file_find_block(blocks, MISSING_RMB, &index));
	g_assert_false(lf_blocks_file_find_block(blocks, MISSING_RDB, &index));

	exterior = find_location(maps, EXTERIOR_NAME);
	options_for(exterior, &options);
	g_assert_false(lf_location_builder_build(f->scene, blocks, exterior, &options, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, EXTERIOR_NAME));
	g_assert_nonnull(strstr(error->message, MISSING_RMB));
	g_assert_nonnull(strstr(error->message, "(1, 0)"));
	g_clear_error(&error);

	dungeon = find_location(maps, DUNGEON_NAME);
	g_assert_false(lf_dungeon_builder_build(f->scene, blocks, dungeon, NULL, &options, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, MISSING_RDB));
	g_clear_error(&error);

	/* the dungeon location's own exterior is still complete */
	g_clear_object(&f->scene);
	f->scene = lf_scene_new(f->assets, f->hooks);
	intact = find_location(maps, DUNGEON_NAME);
	g_assert_true(lf_location_builder_build(f->scene, blocks, intact, &options, &error));
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* The librefall binary                                                 */

/*
 * binary_path:
 * build/<type>/librefall, found from this test's own path
 * build/<type>/tests/test-world-load.
 */
static gchar *
binary_path(void)
{
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autoptr(GError) error = NULL;

	self = g_file_read_link("/proc/self/exe", &error);
	g_assert_no_error(error);
	tests_dir = g_path_get_dirname(self);
	out_dir = g_path_get_dirname(tests_dir);
	return g_build_filename(out_dir, "librefall", NULL);
}

/*
 * run_librefall:
 * Runs the binary with LIBREFALL_ARENA2 set to @arena2, no
 * configuration files and @args appended.  Returns the exit status
 * (-1 when it did not exit normally); output is captured.
 */
static gint
run_librefall(
	const gchar          *arena2,
	const gchar * const  *args,
	gchar               **out_stdout,
	gchar               **out_stderr
){
	g_autofree gchar *binary = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	gint wait_status;
	guint i;

	binary = binary_path();
	if (!g_file_test(binary, G_FILE_TEST_IS_EXECUTABLE))
		g_error("%s not built; run `make bin tests`", binary);

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, binary);
	g_ptr_array_add(argv, (gpointer)"--no-c-config");
	g_ptr_array_add(argv, (gpointer)"--no-yaml-config");
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);

	/* the isolated HOME/XDG dirs of this test are inherited */
	envp = g_get_environ();
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);
	envp = g_environ_setenv(envp, "LIBREFALL_NO_AUTODETECT", "1", TRUE);

	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, envp, G_SPAWN_DEFAULT,
	                           NULL, NULL, out_stdout, out_stderr, &wait_status, &error));
	g_assert_no_error(error);

	if (g_spawn_check_wait_status(wait_status, &error))
		return 0;
	if (g_error_matches(error, G_SPAWN_EXIT_ERROR, error->code))
		return error->code;
	return -1;
}

/* asserts a clean exit, printing the child's stderr otherwise */
static void
assert_exit(
	gint         status,
	gint         expected,
	const gchar *err
){
	if (status != expected)
		g_test_message("librefall stderr:\n%s", err);
	g_assert_cmpint(status, ==, expected);
}

static void
test_binary_exterior(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = {
		"--no-window", "--location", EXTERIOR_NAME, NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *triangles = NULL;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	assert_exit(status, 0, err);
	g_assert_nonnull(strstr(out, EXTERIOR_NAME));
	g_assert_nonnull(strstr(out, "triangles"));
	triangles = g_strdup_printf("triangles  %u\n", 3 * RMB_TRIANGLES);
	g_assert_nonnull(strstr(out, triangles));
	g_assert_nonnull(strstr(out, "starts     1\n"));
}

static void
test_binary_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = {
		"--no-window", "--dungeon", DUNGEON_NAME, NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *triangles = NULL;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	assert_exit(status, 0, err);
	g_assert_nonnull(strstr(out, "Dungeon of " DUNGEON_NAME));
	triangles = g_strdup_printf("triangles  %u\n", 14 * RDB_TRIANGLES);
	g_assert_nonnull(strstr(out, triangles));
	g_assert_nonnull(strstr(out, "starts     1\n"));
}

static void
test_binary_list_locations(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = { "--list-locations", NULL };
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *line0 = NULL;
	g_autofree gchar *line1 = NULL;
	g_autofree gchar *line2 = NULL;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	assert_exit(status, 0, err);

	/* "Region: Location (type)"; region 1 has no locations */
	line0 = g_strdup_printf("%s: %s (", lf_maps_file_get_region_name(0), EXTERIOR_NAME);
	line1 = g_strdup_printf("%s: %s (", lf_maps_file_get_region_name(0), DUNGEON_NAME);
	line2 = g_strdup_printf("%s: %s (", lf_maps_file_get_region_name(2), REGION2_NAME);
	g_assert_nonnull(strstr(out, line0));
	g_assert_nonnull(strstr(out, line1));
	g_assert_nonnull(strstr(out, line2));
	g_assert_null(strstr(out, lf_maps_file_get_region_name(1)));
}

/* a missing block makes the binary fail with the reader's message */
static void
test_binary_missing_block(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = {
		"--no-window", "--location", EXTERIOR_NAME, NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	g_assert_cmpint(status, ==, 2);
	g_assert_nonnull(strstr(err, MISSING_RMB));
	g_assert_nonnull(strstr(err, "not found in BLOCKS.BSA"));
	g_assert_null(strstr(out, "triangles"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, data, func) \
	g_test_add(path, Fixture, data, fixture_setup, func, fixture_teardown)

	ADD("/world-load/exterior", NULL, test_exterior);
	ADD("/world-load/dungeon", NULL, test_dungeon);
	ADD("/world-load/no-dungeon", NULL, test_no_dungeon);
	ADD("/world-load/missing-blocks", missing_blocks, test_missing_blocks);
	ADD("/world-load/binary/exterior", NULL, test_binary_exterior);
	ADD("/world-load/binary/dungeon", NULL, test_binary_dungeon);
	ADD("/world-load/binary/list-locations", NULL, test_binary_list_locations);
	ADD("/world-load/binary/missing-block", missing_blocks, test_binary_missing_block);

#undef ADD

	return g_test_run();
}
