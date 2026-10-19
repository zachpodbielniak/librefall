/*
 * test-arena2-furniture.c - the furniture catalog's models against real data (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10): every kind of data/tables/estate.yaml names an ARCH3D model
 * that reads and has a body (lf_estate_check_furniture_models()).  Skips
 * without the player's own install.
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>

static gchar *arena2 = NULL;

static void
test_catalog_models(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_auto(GStrv) bad = NULL;
	g_autofree gchar *joined = NULL;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	bad = lf_estate_check_furniture_models(assets);
	joined = g_strjoinv(", ", bad);
	g_assert_cmpstr(joined, ==, "");
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* resolved before the isolated directories hide the user's home */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/furniture/catalog-models", test_catalog_models);
	return g_test_run();
}
