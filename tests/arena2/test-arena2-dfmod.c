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
 * original archive still decodes through LfAssets.  Nothing outside the
 * test's temporary directories is written.
 */

#include <librefall.h>
#include <libregnum.h>

#include "formats/lf-unity-private.h"
#include "fixtures/lf-test-dfmod.h"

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
	return g_test_run();
}
