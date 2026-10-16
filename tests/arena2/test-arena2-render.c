/*
 * test-arena2-render.c - the painted sky, window glass and spectral
 *                        enemies against real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (render lane; built by the tests/arena2 pattern rule and run by
 * `make test-arena2`): uses $LIBREFALL_ARENA2 or the autodetected
 * install and skips every case without one.  Checks that every sky set
 * a climate, season or weather can select decodes (both halves, the
 * afternoon swap, the four night pictures with stars), that the window
 * records of the city texture sets have glass texels, and that the
 * ghost, wraith and Lysandus frames decode see-through.  Nothing is
 * written and no window is opened.
 */

#include "librefall.h"
#include "world/lf-sky-private.h"

#include <libregnum.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* every SKY set of the four sky bases (seasons and weathers) and the four
 * night pictures decode; colours are not black */
static void
test_sky_sets(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSky) sky = NULL;
	gint base;
	gint offset;
	gint night;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	sky = lf_sky_new(vfs);

	for (base = 0; base < 32; base += 8) {
		for (offset = 0; offset < 8; offset++) {
			LfSkySelection s;
			g_autoptr(GError) error = NULL;
			guint8 horizon[3];
			guint w;
			guint h;

			/* a morning frame and its afternoon mirror */
			lf_sky_select(base, offset < 4 ? offset : 0,
			              offset < 4 ? LF_SKY_WEATHER_NORMAL : offset, FALSE, 20, &s);
			if (!lf_sky_set_selection(sky, &s, &error))
				g_error("SKY%02d.DAT: %s", s.sky_index, error->message);
			g_assert_nonnull(lf_sky_get_half(sky, 0, &w, &h));
			g_assert_cmpuint(w, ==, LF_SKY_FRAME_WIDTH);
			g_assert_cmpuint(h, ==, LF_SKY_FRAME_HEIGHT);
			g_assert_true(lf_sky_get_horizon_color(sky, horizon));
			g_assert_cmpuint((guint)horizon[0] + horizon[1] + horizon[2], >, 0);

			lf_sky_select(base, offset < 4 ? offset : 0,
			              offset < 4 ? LF_SKY_WEATHER_NORMAL : offset, FALSE, 43, &s);
			g_assert_true(s.flip);
			if (!lf_sky_set_selection(sky, &s, &error))
				g_error("SKY%02d.DAT afternoon: %s", s.sky_index, error->message);
		}
	}

	/* the night pictures (all four) */
	for (night = 0; night < 4; night++) {
		LfSkySelection s;
		g_autoptr(GError) error = NULL;
		guint w;
		guint h;

		lf_sky_select(night == 3 ? 0 : night == 1 ? 8 : night == 2 ? 16 : 24, 0,
		              LF_SKY_WEATHER_NORMAL, TRUE, 0, &s);
		g_assert_cmpint(s.night_sky, ==, night);
		if (!lf_sky_set_selection(sky, &s, &error))
			g_error("NITE%02dI0.IMG: %s", night, error->message);
		g_assert_nonnull(lf_sky_get_half(sky, 1, &w, &h));
		g_assert_cmpuint(w, ==, 512);
		g_assert_cmpuint(h, ==, 219);
	}
}

/* the share of white texels of a window mask */
static gdouble
glass_share(
	LfAssets *assets,
	guint     archive,
	guint     record
){
	g_autoptr(GrlImage) mask = NULL;
	g_autoptr(GError) error = NULL;
	gint w;
	gint h;
	gint x;
	gint y;
	guint lit;

	mask = lf_assets_load_window_mask(assets, archive, record, 0, &error);
	if (mask == NULL)
		g_error("TEXTURE.%03u %u: %s", archive, record, error->message);
	w = grl_image_get_width(mask);
	h = grl_image_get_height(mask);
	lit = 0;
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			g_autoptr(GrlColor) c = NULL;

			c = grl_image_get_pixel(mask, x, y);
			if (c->r == 255)
				lit++;
		}
	}
	return (gdouble)lit / (gdouble)(w * h);
}

/* window records have glass, a plain wall has none */
static void
test_window_glass(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	assets = lf_assets_new(vfs, NULL);

	/* temperate city wall set 9 (record 3 = window) and a gable set */
	g_assert_true(lf_assets_is_exterior_window(9, 3));
	g_assert_cmpfloat(glass_share(assets, 9, 3), >, 0.01);
	g_assert_cmpfloat(glass_share(assets, 9, 0), <, 0.01);
	g_assert_true(lf_assets_is_exterior_window(75, 0));
	g_assert_cmpfloat(glass_share(assets, 75, 0), >, 0.01);
}

/* ghost, wraith and Lysandus: some texels see-through (alpha 180),
 * none of them the plain palette's opaque colour */
static void
test_spectral(void)
{
	static const guint archives[] = { 273, 278, 473 };
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	assets = lf_assets_new(vfs, NULL);

	for (i = 0; i < G_N_ELEMENTS(archives); i++) {
		g_autoptr(GrlImage) image = NULL;
		g_autoptr(GError) error = NULL;
		guint shroud;
		gint x;
		gint y;

		image = lf_assets_load_texture_image(assets, archives[i], 0, 0, TRUE, &error);
		if (image == NULL)
			g_error("TEXTURE.%03u: %s", archives[i], error->message);
		shroud = 0;
		for (y = 0; y < grl_image_get_height(image); y++) {
			for (x = 0; x < grl_image_get_width(image); x++) {
				g_autoptr(GrlColor) c = NULL;

				c = grl_image_get_pixel(image, x, y);
				g_assert_true(c->a == 0 || c->a == 180 || c->a == 255);
				if (c->a == 180)
					shroud++;
			}
		}
		g_assert_cmpuint(shroud, >, 100);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones: saves, addons and caches never reach the
	 * user's (M7 contract) */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/render/sky-sets", test_sky_sets);
	g_test_add_func("/arena2/render/window-glass", test_window_glass);
	g_test_add_func("/arena2/render/spectral", test_spectral);
	return g_test_run();
}
