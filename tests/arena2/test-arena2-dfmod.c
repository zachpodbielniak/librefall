/*
 * test-arena2-dfmod.c - a synthetic .dfmod over the user's own install (M9 U9.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`), the M9 exit check for bundles: the
 * synthetic Daggerfall Unity mod bundle of tests/fixtures/lf-test-dfmod.c
 * is written into an isolated dfmod.mods-dir, discovered through the
 * configuration, mounted on the VFS of the real ARENA2 (as the game does
 * at startup) and its assets resolve as overrides of real data: the
 * bundle's TEXTURE.210 replacement decodes from the cache while the
 * original archive still decodes through LfAssets.  A second bundle
 * carries a world-data override of a real BLOCKS.BSA block (dumped from
 * the user's own archive, its first building moved): mounted, the
 * VFS's world-data layer serves it under the bundle's owner (the M9
 * integration seam).  Nothing outside the test's temporary directories
 * is written, and no game data is committed.
 */

#include <librefall.h>
#include <libregnum.h>

#include "formats/lf-unity-private.h"
#include "fixtures/lf-test-dfmod.h"

#include <json-glib/json-glib.h>
#include <string.h>

static gchar *arena2 = NULL;

static void
test_dfmod_over_real_data(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GrlImage) original = NULL;
	g_autoptr(GrlImage) replacement = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *bundle = NULL;
	g_autofree gchar *texture = NULL;
	g_autofree gchar *sound = NULL;
	g_autofree gchar *world = NULL;
	g_autofree gchar *archive = NULL;
	LfTestDfmodOptions options;
	const gchar *owner;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}

	/* a chunk-compressed bundle, as Daggerfall Unity's mod builder writes them */
	mods = g_build_filename(g_get_user_data_dir(), "dfu", "StreamingAssets", "Mods", NULL);
	g_assert_cmpint(g_mkdir_with_parents(mods, 0755), ==, 0);
	bundle = g_build_filename(mods, "testmod.dfmod", NULL);
	memset(&options, 0, sizeof(options));
	options.compression = lf_unity_compression_available(2) ? 2 : 0;
	options.info_compression = options.compression;
	options.block_size = 4096;
	{
		g_autoptr(GBytes) bytes = lf_test_dfmod_standard(&options);

		g_assert_true(g_file_set_contents(bundle, g_bytes_get_data(bytes, NULL),
		                                  (gssize)g_bytes_get_size(bytes), NULL));
	}

	/* the startup path: configuration, discovery, mount on the real VFS */
	config = lf_config_new();
	g_object_set(config, "dfmod-mods-dir", mods, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	vfs = lf_vfs_new(arena2);
	g_assert_cmpuint(lf_dfmod_library_mount(library, vfs), ==, 1);

	/* the real archive the bundle replaces a frame of */
	archive = lf_vfs_find_arena2(vfs, "TEXTURE.210");
	g_assert_nonnull(archive);
	assets = lf_assets_new(vfs, NULL);
	original = lf_assets_load_texture_image(assets, 210, 3, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(original);

	/* the replacement resolves through the overlay stack and decodes */
	texture = lf_vfs_find_override(vfs, "Textures/TEXTURE.210_3-0.png", &owner);
	g_assert_nonnull(texture);
	g_assert_cmpstr(owner, ==, "dfmod:testmod");
	replacement = grl_image_new_from_file(texture);
	g_assert_nonnull(replacement);
	g_assert_cmpint(grl_image_get_width(replacement), ==, 4);
	g_assert_cmpint(grl_image_get_height(replacement), ==, 2);

	sound = lf_vfs_find_override(vfs, "Sound/WATER.wav", NULL);
	g_assert_nonnull(sound);
	world = lf_vfs_find_override(vfs, "WorldData/location-1.json", NULL);
	g_assert_nonnull(world);
	g_test_message("TEXTURE.210 3-0: original %dx%d, bundle replacement %s",
	               grl_image_get_width(original), grl_image_get_height(original), texture);

	/* unmounted, the real data is all that is left */
	g_assert_cmpuint(lf_dfmod_library_unmount(library, vfs), ==, 1);
	g_assert_null(lf_vfs_find_override(vfs, "Textures/TEXTURE.210_3-0.png", NULL));
}

/* the real block whose override the second bundle carries */
#define WD_BLOCK "TVRNAS01.RMB"

static void
test_dfmod_world_data(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autoptr(GBytes) bundle = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *stem = NULL;
	g_autofree gchar *container = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *bundle_path = NULL;
	LfTestDfmodOptions options;
	LfTestDfmodAsset asset;
	LfWorldData *registry;
	gchar *owner;
	JsonObject *record;
	JsonArray *subrecords;
	gint32 classic_x;
	guint index;
	guint n;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}

	vfs = lf_vfs_new(arena2);
	blocks_path = lf_vfs_find_arena2(vfs, "BLOCKS.BSA");
	g_assert_nonnull(blocks_path);
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	g_assert_true(lf_blocks_file_find_block(blocks, WD_BLOCK, &index));
	classic = lf_blocks_file_get_rmb(blocks, index, &error);
	g_assert_no_error(error);
	classic_x = lf_rmb_block_get_subrecords(classic, &n)[0].x_pos;
	g_assert_cmpuint(n, >, 0);

	/* the override: the first building 256 units east */
	text = lf_world_data_dump_rmb(classic, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, text, -1, &error));
	subrecords = json_object_get_array_member(json_object_get_object_member(
		json_node_get_object(json_parser_get_root(parser)), "RmbBlock"), "SubRecords");
	record = json_array_get_object_element(subrecords, 0);
	json_object_set_int_member(record, "XPos", classic_x + 256);
	generator = json_generator_new();
	json_generator_set_root(generator, json_parser_get_root(parser));
	edited = json_generator_to_data(generator, NULL);

	/* the bundle holds it as a TextAsset under worlddata/ */
	file = lf_world_data_block_file_name(WD_BLOCK, LF_WORLD_DATA_FORMAT_JSON);
	stem = g_strndup(file, strlen(file) - strlen(".json"));
	container = g_strconcat("assets/game/mods/wdmod/worlddata/", file, NULL);
	memset(&options, 0, sizeof(options));
	options.compression = lf_unity_compression_available(2) ? 2 : 0;
	options.info_compression = options.compression;
	memset(&asset, 0, sizeof(asset));
	asset.kind = LF_TEST_DFMOD_TEXT;
	asset.name = stem;
	asset.container = container;
	asset.data = g_bytes_new(edited, strlen(edited));
	bundle = lf_test_dfmod_build(&options, &asset, 1);
	g_bytes_unref(asset.data);
	mods = g_build_filename(g_get_user_data_dir(), "wd-bundles", NULL);
	g_assert_cmpint(g_mkdir_with_parents(mods, 0755), ==, 0);
	bundle_path = g_build_filename(mods, "wdmod.dfmod", NULL);
	g_assert_true(g_file_set_contents(bundle_path, g_bytes_get_data(bundle, NULL),
	                                  (gssize)g_bytes_get_size(bundle), NULL));

	/* the startup path: configuration, discovery, mount */
	config = lf_config_new();
	g_object_set(config, "dfmod-mods-dir", mods, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_mount(library, vfs), ==, 1);

	/* the real archive is served through the bundle's override */
	registry = lf_world_data_get_for_vfs(vfs);
	owner = lf_world_data_get_owner(registry, LF_WORLD_DATA_KIND_BLOCK, WD_BLOCK);
	g_assert_cmpstr(owner, ==, "dfmod:wdmod");
	g_free(owner);
	lf_blocks_file_set_world_data(blocks, registry);
	served = lf_blocks_file_get_rmb(blocks, index, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_rmb_block_get_subrecords(served, &n)[0].x_pos, ==, classic_x + 256);
	g_test_message("%s: building 0 at %d, the bundle's override at %d", WD_BLOCK, classic_x,
	               classic_x + 256);

	g_assert_cmpuint(lf_dfmod_library_unmount(library, vfs), ==, 1);
	owner = lf_world_data_get_owner(registry, LF_WORLD_DATA_KIND_BLOCK, WD_BLOCK);
	g_assert_null(owner);
	lf_blocks_file_set_world_data(blocks, NULL);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* resolved before the tests: env var first, then autodetection */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* then isolated directories: the bundle, its cache and nothing else */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/dfmod/over-real-data", test_dfmod_over_real_data);
	g_test_add_func("/arena2/dfmod/world-data", test_dfmod_world_data);
	return g_test_run();
}
