/*
 * test-sky.c - painted sky selection and decode (LfSky, DaggerfallSky)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic SKY07.DAT, NITE03I0.IMG and NIGHTSKY.COL in a
 * temporary ARENA2; no graphics context (lf_sky_apply() is not run).
 */

#include "librefall.h"
#include "world/lf-sky-private.h"
#include "fixtures/lf-test-data.h"

#include <string.h>

#define SKY_PALETTE_STRIDE (776)
#define SKY_PALETTE_HEADER (8)
#define SKY_IMAGE_POSITION (549120)
#define NITE_WIDTH         (512)
#define NITE_HEIGHT        (219)

/* --- selection --- */

static void
test_select_day(void)
{
	LfSkySelection s;

	/* morning: base + season, the frame as is */
	lf_sky_select(16, 3, LF_SKY_WEATHER_NORMAL, FALSE, 10, &s);
	g_assert_cmpint(s.sky_index, ==, 19);
	g_assert_cmpint(s.frame, ==, 10);
	g_assert_false(s.flip);
	g_assert_false(s.night);

	/* afternoon: 63 - frame with the halves swapped */
	lf_sky_select(16, 3, LF_SKY_WEATHER_NORMAL, FALSE, 40, &s);
	g_assert_cmpint(s.frame, ==, 23);
	g_assert_true(s.flip);
	lf_sky_select(16, 3, LF_SKY_WEATHER_NORMAL, FALSE, 32, &s);
	g_assert_cmpint(s.frame, ==, 31);
	g_assert_true(s.flip);

	/* the curve's end (64) clamps to frame 0 instead of -1 */
	lf_sky_select(0, 0, LF_SKY_WEATHER_NORMAL, FALSE, 64, &s);
	g_assert_cmpint(s.frame, ==, 0);
	g_assert_true(s.flip);
}

static void
test_select_night_and_weather(void)
{
	LfSkySelection s;

	/* a clear night shows the night picture of the set */
	lf_sky_select(16, 3, LF_SKY_WEATHER_NORMAL, TRUE, 0, &s);
	g_assert_true(s.night);
	g_assert_cmpint(s.night_sky, ==, 2);

	/* weather replaces the season; bad weather has no starry night */
	lf_sky_select(8, 2, LF_SKY_WEATHER_RAIN1, TRUE, 0, &s);
	g_assert_cmpint(s.sky_index, ==, 12);
	g_assert_false(s.night);
	g_assert_cmpint(s.frame, ==, 0);
	g_assert_false(s.flip);
	lf_sky_select(24, 0, LF_SKY_WEATHER_SNOW2, FALSE, 20, &s);
	g_assert_cmpint(s.sky_index, ==, 31);
	g_assert_cmpint(s.frame, ==, 20);

	g_assert_cmpint(lf_sky_night_sky_for_index(0), ==, 3);
	g_assert_cmpint(lf_sky_night_sky_for_index(7), ==, 3);
	g_assert_cmpint(lf_sky_night_sky_for_index(8), ==, 1);
	g_assert_cmpint(lf_sky_night_sky_for_index(15), ==, 1);
	g_assert_cmpint(lf_sky_night_sky_for_index(16), ==, 2);
	g_assert_cmpint(lf_sky_night_sky_for_index(23), ==, 2);
	g_assert_cmpint(lf_sky_night_sky_for_index(24), ==, 0);
	g_assert_cmpint(lf_sky_night_sky_for_index(31), ==, 0);
}

/* --- decode --- */

typedef struct {
	gchar *root;
	gchar *arena2;
	LfVfs *vfs;
} SkyFixture;

static void
write_file(
	const gchar  *dir,
	const gchar  *name,
	const guint8 *data,
	gsize         size
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_file_set_contents(path, (const gchar *)data, (gssize)size, &error);
	g_assert_no_error(error);
}

/*
 * SKY07.DAT: palette n maps index 1 to (n, 100, 200) and index 2 to
 * (9, 9, 9); frame 5 of record 0 (east) is index 2 except its
 * bottom-left pixel, record 1 (west) is index 1 with a bottom-left 2.
 */
static void
make_sky(const gchar *arena2)
{
	g_autofree guint8 *data = NULL;
	gsize image;
	guint n;

	data = (guint8 *)g_malloc0(LF_SKY_FILE_SIZE);
	for (n = 0; n < LF_SKY_FRAME_COUNT; n++) {
		guint8 *pal;

		pal = data + n * SKY_PALETTE_STRIDE + SKY_PALETTE_HEADER;
		pal[3] = (guint8)n;
		pal[4] = 100;
		pal[5] = 200;
		pal[6] = 9;
		pal[7] = 9;
		pal[8] = 9;
	}
	image = (gsize)LF_SKY_FRAME_WIDTH * LF_SKY_FRAME_HEIGHT;
	memset(data + SKY_IMAGE_POSITION + 5 * image, 2, image);
	memset(data + SKY_IMAGE_POSITION + (32 + 5) * image, 1, image);
	data[SKY_IMAGE_POSITION + (32 + 5) * image + (LF_SKY_FRAME_HEIGHT - 1) * LF_SKY_FRAME_WIDTH] = 2;
	write_file(arena2, "SKY07.DAT", data, LF_SKY_FILE_SIZE);
}

/*
 * NITE03I0.IMG (headerless 512x219): clear sky index 20 everywhere but
 * the bottom row (index 40) and the second last column (index 50);
 * NIGHTSKY.COL maps index i to (i, i, i).
 */
static void
make_night(const gchar *arena2)
{
	g_autofree guint8 *pixels = NULL;
	guint8 col[776];
	guint y;
	guint i;

	pixels = (guint8 *)g_malloc(NITE_WIDTH * NITE_HEIGHT);
	memset(pixels, 20, NITE_WIDTH * NITE_HEIGHT);
	memset(pixels + (NITE_HEIGHT - 1) * NITE_WIDTH, 40, NITE_WIDTH);
	for (y = 0; y < NITE_HEIGHT; y++)
		pixels[y * NITE_WIDTH + NITE_WIDTH - 2] = 50;
	write_file(arena2, "NITE03I0.IMG", pixels, NITE_WIDTH * NITE_HEIGHT);

	memset(col, 0, sizeof(col));
	for (i = 0; i < 256; i++)
		col[8 + i * 3] = col[8 + i * 3 + 1] = col[8 + i * 3 + 2] = (guint8)i;
	write_file(arena2, "NIGHTSKY.COL", col, sizeof(col));
}

static void
sky_fixture_setup(
	SkyFixture    *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	f->root = g_dir_make_tmp("lf-sky-XXXXXX", &error);
	g_assert_no_error(error);
	f->arena2 = lf_td_make_arena2(f->root);
	make_sky(f->arena2);
	make_night(f->arena2);
	f->vfs = lf_vfs_new(f->arena2);
}

static void
sky_fixture_teardown(
	SkyFixture    *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->arena2);
	g_free(f->root);
}

/* pixel (x, y) of an RGBA half, top row first */
static const guint8 *
pixel(
	GBytes *half,
	guint   width,
	guint   x,
	guint   y
){
	return (const guint8 *)g_bytes_get_data(half, NULL) + ((gsize)y * width + x) * 4;
}

static void
test_decode_day(
	SkyFixture    *f,
	gconstpointer  data
){
	g_autoptr(LfSky) sky = NULL;
	g_autoptr(GError) error = NULL;
	LfSkySelection s;
	GBytes *half;
	guint8 rgb[3];
	guint w;
	guint h;

	(void)data;
	sky = lf_sky_new(f->vfs);
	g_assert_false(lf_sky_is_loaded(sky));
	g_assert_false(lf_sky_get_horizon_color(sky, rgb));

	/* morning: half 0 (north to south through east) is the west record */
	lf_sky_select(4, 3, LF_SKY_WEATHER_NORMAL, FALSE, 5, &s);
	g_assert_cmpint(s.sky_index, ==, 7);
	g_assert_true(lf_sky_set_selection(sky, &s, &error));
	g_assert_no_error(error);
	half = lf_sky_get_half(sky, 0, &w, &h);
	g_assert_cmpuint(w, ==, LF_SKY_FRAME_WIDTH);
	g_assert_cmpuint(h, ==, LF_SKY_FRAME_HEIGHT);
	g_assert_cmpuint(pixel(half, w, 10, 10)[0], ==, 5);   /* palette 5, index 1 */
	g_assert_cmpuint(pixel(half, w, 10, 10)[1], ==, 100);
	half = lf_sky_get_half(sky, 1, NULL, NULL);
	g_assert_cmpuint(pixel(half, w, 10, 10)[0], ==, 9);

	/* the clear colour: the west record's bottom-left pixel */
	g_assert_true(lf_sky_get_horizon_color(sky, rgb));
	g_assert_cmpuint(rgb[0], ==, 9);
	g_assert_cmpuint(rgb[1], ==, 9);
	g_assert_cmpuint(rgb[2], ==, 9);
	g_assert_true(lf_sky_get_zenith_color(sky, rgb));
	g_assert_cmpuint(rgb[1], ==, (100 + 9) / 2);

	/* afternoon (frame 58 -> 5): the halves swap, the clear colour not */
	lf_sky_select(4, 3, LF_SKY_WEATHER_NORMAL, FALSE, 58, &s);
	g_assert_cmpint(s.frame, ==, 5);
	g_assert_true(lf_sky_set_selection(sky, &s, &error));
	half = lf_sky_get_half(sky, 0, NULL, NULL);
	g_assert_cmpuint(pixel(half, w, 10, 10)[0], ==, 9);
	g_assert_true(lf_sky_get_horizon_color(sky, rgb));
	g_assert_cmpuint(rgb[0], ==, 9);
}

static void
test_decode_night(
	SkyFixture    *f,
	gconstpointer  data
){
	g_autoptr(LfSky) sky = NULL;
	g_autoptr(GError) error = NULL;
	LfSkySelection s;
	GBytes *half;
	guint stars;
	guint w;
	guint h;
	guint x;
	guint y;

	(void)data;
	sky = lf_sky_new(f->vfs);
	lf_sky_select(4, 3, LF_SKY_WEATHER_NORMAL, TRUE, 0, &s);
	g_assert_true(s.night);
	g_assert_cmpint(s.night_sky, ==, 3);
	g_assert_true(lf_sky_set_selection(sky, &s, &error));
	g_assert_no_error(error);

	/* one picture on both halves */
	half = lf_sky_get_half(sky, 0, &w, &h);
	g_assert_cmpuint(w, ==, NITE_WIDTH);
	g_assert_cmpuint(h, ==, NITE_HEIGHT);
	g_assert_true(lf_sky_get_half(sky, 1, NULL, NULL) == half ||
	              g_bytes_equal(lf_sky_get_half(sky, 1, NULL, NULL), half));

	/* stars only replace clear sky (index 20), never the bottom row
	 * (40); about 0.4 percent of the clear sky becomes a star */
	stars = 0;
	for (y = 0; y < h; y++) {
		for (x = 0; x + 2 < w; x++) {
			guint8 v;

			v = pixel(half, w, x, y)[0];
			if (y == h - 1)
				g_assert_cmpuint(v, ==, 40);
			else if (v != 20)
				stars++;
		}
	}
	g_assert_cmpuint(stars, >, 100);
	g_assert_cmpuint(stars, <, 1000);

	/* the seam: the last column repeats the one before (index 50) */
	for (y = 0; y < h; y++)
		g_assert_cmpuint(pixel(half, w, w - 1, y)[0], ==, 50);

	/* the clear colour is the bottom-left pixel */
	{
		guint8 rgb[3];

		g_assert_true(lf_sky_get_horizon_color(sky, rgb));
		g_assert_cmpuint(rgb[0], ==, 40);
	}
}

static void
test_decode_missing(
	SkyFixture    *f,
	gconstpointer  data
){
	g_autoptr(LfSky) sky = NULL;
	g_autoptr(GError) error = NULL;
	LfSkySelection s;

	(void)data;
	sky = lf_sky_new(f->vfs);
	lf_sky_select(16, 0, LF_SKY_WEATHER_NORMAL, FALSE, 3, &s);
	g_assert_false(lf_sky_set_selection(sky, &s, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_false(lf_sky_is_loaded(sky));
	g_assert_null(lf_sky_get_half(sky, 0, NULL, NULL));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/sky/select/day", test_select_day);
	g_test_add_func("/sky/select/night-weather", test_select_night_and_weather);
	g_test_add("/sky/decode/day", SkyFixture, NULL,
	           sky_fixture_setup, test_decode_day, sky_fixture_teardown);
	g_test_add("/sky/decode/night", SkyFixture, NULL,
	           sky_fixture_setup, test_decode_night, sky_fixture_teardown);
	g_test_add("/sky/decode/missing", SkyFixture, NULL,
	           sky_fixture_setup, test_decode_missing, sky_fixture_teardown);

	return g_test_run();
}
