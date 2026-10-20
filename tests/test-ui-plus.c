/*
 * test-ui-plus.c - the Plus UI skin (M14, U14.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the skin's interface, canvas, metrics and loading run on a
 * synthetic ARENA2 (one font, one IMG); the generated panel images are
 * checked pixel by pixel; with a display a hidden window draws a pass
 * into a render texture and the pixels are read back (skipped without
 * one).  The live switch between the three skins is in
 * test-ui-windows.c (/ui-windows/live-skin-switch).
 */

#include <librefall.h>
#include "ui/lf-ui-theme-private.h"
#include <libregnum.h>
#include <raylib.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-writer.h"

#include <math.h>
#include <string.h>

#define FNT_DATA_START (4 + LF_FNT_GLYPH_COUNT * 4)

/* ------------------------------------------------------------------ */
/* fixture: a font and an image                                         */

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
} Data;

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

/* fixed cell 6x7, every glyph 3 wide, 'W' 5 (test-ui.c's font) */
static GBytes *
build_fnt(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 6);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		guint16 width;

		width = 3;
		if (i == (guint)('W' - 33))
			width = 5;
		else if (i == 0)
			width = 0;
		lf_tw_u16(b, (guint16)(FNT_DATA_START + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, width);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	return g_byte_array_free_to_bytes(b);
}

/* a headered IMG of @w x @h, every pixel palette index @index */
static GBytes *
build_img(
	gint16 w,
	gint16 h,
	guint8 index
){
	GByteArray *b;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, w, h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, index);
	return g_byte_array_free_to_bytes(b);
}

static void
data_setup(
	Data          *d,
	gconstpointer  with_font
){
	g_autoptr(GBytes) fnt = NULL;
	g_autoptr(GBytes) art = NULL;

	d->root = g_dir_make_tmp("lf-ui-plus-XXXXXX", NULL);
	d->arena2 = lf_td_make_arena2(d->root);
	if (with_font != NULL) {
		fnt = build_fnt();
		write_file(d->arena2, "FONT0003.FNT", fnt);
	}
	art = build_img(9, 5, 3);
	write_file(d->arena2, "PANEL.IMG", art);
	d->vfs = lf_vfs_new(d->arena2);
	d->hooks = lf_hook_bus_new();
	d->assets = lf_assets_new(d->vfs, d->hooks);
}

static void
data_teardown(
	Data          *d,
	gconstpointer  unused
){
	(void)unused;
	g_clear_object(&d->assets);
	g_clear_object(&d->hooks);
	g_clear_object(&d->vfs);
	lf_td_rm_rf(d->root);
	g_free(d->root);
	g_free(d->arena2);
}

/* ------------------------------------------------------------------ */
/* the interface                                                        */

/* every LfUiSkinInterface slot is the Plus skin's own */
static void
test_interface(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(LfUiSkin) modern = NULL;
	LfUiSkinInterface *iface;
	LfUiSkinInterface *modern_iface;
	gint value;

	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_PLUS, &error);
	g_assert_no_error(error);
	g_assert_true(LF_IS_UI_SKIN_PLUS(skin));
	g_assert_cmpint(lf_ui_skin_get_kind(skin), ==, LF_UI_SKIN_KIND_PLUS);
	modern = lf_ui_skin_new(LF_UI_SKIN_KIND_MODERN, &error);
	g_assert_no_error(error);

	iface = LF_UI_SKIN_GET_IFACE(skin);
	modern_iface = LF_UI_SKIN_GET_IFACE(modern);
	g_assert_nonnull(iface->get_kind);
	g_assert_nonnull(iface->load);
	g_assert_nonnull(iface->release_gpu);
	g_assert_nonnull(iface->get_canvas);
	g_assert_nonnull(iface->begin);
	g_assert_nonnull(iface->end);
	g_assert_nonnull(iface->draw_texture);
	g_assert_nonnull(iface->draw_text);
	g_assert_nonnull(iface->measure_text);
	g_assert_nonnull(iface->draw_fill);
	/* its own implementations, not the modern skin's */
	g_assert_true(iface->get_kind != modern_iface->get_kind);
	g_assert_true(iface->draw_texture != modern_iface->draw_texture);
	g_assert_true(iface->draw_fill != modern_iface->draw_fill);
	g_assert_true(iface->begin != modern_iface->begin);

	/* the option's nick */
	g_assert_true(lf_enum_from_nick(LF_TYPE_UI_SKIN_KIND, "plus", &value));
	g_assert_cmpint(value, ==, LF_UI_SKIN_KIND_PLUS);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_SKIN_KIND, LF_UI_SKIN_KIND_PLUS), ==, "plus");
	g_assert_null(lf_ui_skin_new((LfUiSkinKind)42, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);

	/* the art decoder is the embedded modern skin's classic skin */
	g_assert_true(lf_ui_skin_get_art_skin(skin) ==
	              lf_ui_skin_modern_get_classic(lf_ui_skin_plus_get_modern(LF_UI_SKIN_PLUS(skin))));
	g_assert_true(lf_ui_skin_get_art_skin(modern) ==
	              lf_ui_skin_modern_get_classic(LF_UI_SKIN_MODERN(modern)));
}

/* the canvas is the modern one: native resolution, fractional scale */
static void
test_canvas(void)
{
	g_autoptr(LfUiSkinPlus) skin = NULL;
	gfloat w;
	gfloat h;
	gfloat s;

	skin = lf_ui_skin_plus_new();
	g_assert_cmpint(lf_ui_skin_plus_get_scale(skin), ==, 0);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1920, 1080, &w, &h, &s);
	g_assert_cmpfloat_with_epsilon(s, 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(w, 1920.0f / 3.6f, 1e-2);
	g_assert_cmpfloat_with_epsilon(h, 1080.0f / 3.6f, 1e-2);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 2560, 1440, &w, &h, &s);
	g_assert_cmpfloat_with_epsilon(s, 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(h, 400.0f, 1e-2);
	g_assert_cmpfloat(w, >, 600.0f);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 0, 0, &w, &h, &s);
	g_assert_cmpfloat(w, ==, 320.0f);
	g_assert_cmpfloat(h, ==, 200.0f);
	g_assert_cmpfloat(s, ==, 1.0f);

	/* ui.scale is an upper bound, as the modern skin's */
	lf_ui_skin_plus_set_scale(skin, 3);
	g_assert_cmpint(lf_ui_skin_plus_get_scale(skin), ==, 3);
	g_assert_cmpint(lf_ui_skin_modern_get_scale(lf_ui_skin_plus_get_modern(skin)), ==, 3);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1280, 720, &w, &h, &s);
	g_assert_cmpfloat(s, ==, 3.0f);
	lf_ui_skin_plus_set_scale(skin, -5);
	g_assert_cmpint(lf_ui_skin_plus_get_scale(skin), ==, 0);
}

/* loading brings the fonts and art; text measures as the modern skin */
static void
test_load_and_metrics(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinPlus) skin = NULL;
	g_autoptr(LfUiSkinModern) modern = NULL;
	LfUiRect rect;
	gfloat color[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
	gfloat w;
	gfloat h;
	gfloat mw;
	gfloat mh;
	guint frames;
	guint plates;
	guint glows;
	guint iw;
	guint ih;

	(void)unused;
	skin = lf_ui_skin_plus_new();
	g_assert_false(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "A", &w, &h));

	g_assert_true(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_no_error(error);
	modern = lf_ui_skin_modern_new();
	g_assert_true(lf_ui_skin_load(LF_UI_SKIN(modern), d->assets, &error));
	g_assert_no_error(error);

	/* the same metrics as the modern skin, scaled by the text scale */
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "AW A", &w, &h));
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(modern), NULL, "AW A", &mw, &mh));
	g_assert_cmpfloat(w, ==, mw);
	g_assert_cmpfloat(h, ==, mh);
	g_assert_cmpfloat(w, ==, 20.0f);
	g_assert_cmpfloat(h, ==, 7.0f);
	lf_ui_skin_set_text_scale(LF_UI_SKIN(skin), 2.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "AW A", &w, &h));
	g_assert_cmpfloat(w, ==, 40.0f);
	g_assert_cmpfloat(h, ==, 14.0f);
	lf_ui_skin_set_text_scale(LF_UI_SKIN(skin), 1.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), "normal", "A", &w, &h));
	g_assert_cmpfloat(h, ==, 8.0f);

	/* the art decodes through the embedded skins */
	g_assert_true(lf_ui_skin_classic_get_image_size(lf_ui_skin_get_art_skin(LF_UI_SKIN(skin)),
	                                                "classic:PANEL.IMG", &iw, &ih, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(iw, ==, 9);
	g_assert_cmpuint(ih, ==, 5);

	/* outside a pass nothing draws and nothing counts (no context needed) */
	rect.x = 10.0f;
	rect.y = 10.0f;
	rect.width = 200.0f;
	rect.height = 100.0f;
	lf_ui_skin_draw_fill(LF_UI_SKIN(skin), &rect, color);
	lf_ui_skin_draw_text(LF_UI_SKIN(skin), NULL, "A", &rect, LF_UI_JUSTIFY_LEFT, NULL);
	lf_ui_skin_plus_draw_panel(skin, LF_UI_PLUS_PANEL_FRAME, &rect, NULL);
	lf_ui_skin_plus_draw_highlight(skin, &rect, TRUE);
	lf_ui_skin_plus_get_pass_counts(skin, &frames, &plates, &glows);
	g_assert_cmpuint(frames, ==, 0);
	g_assert_cmpuint(plates, ==, 0);
	g_assert_cmpuint(glows, ==, 0);
	lf_ui_skin_release_gpu(LF_UI_SKIN(skin));
	lf_ui_skin_release_gpu(LF_UI_SKIN(skin));
}

/* without fonts the load fails, named after the Plus skin */
static void
test_load_errors(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinPlus) skin = NULL;

	(void)unused;
	skin = lf_ui_skin_plus_new();
	g_assert_false(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_nonnull(error);
	g_assert_true(g_str_has_prefix(error->message, "plus UI skin: "));
}

/* ------------------------------------------------------------------ */
/* layout helpers and the generated art                                 */

static void
test_classify(void)
{
	LfUiRect rect;
	gfloat solid[4] = { 0.2f, 0.2f, 0.3f, 0.9f };
	gfloat faint[4] = { 0.2f, 0.2f, 0.3f, 0.3f };

	rect.x = 0.0f;
	rect.y = 0.0f;
	rect.width = LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH;
	rect.height = LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT;
	g_assert_true(lf_ui_skin_plus_is_panel(&rect));
	rect.width = 320.0f;
	rect.height = 200.0f;
	g_assert_true(lf_ui_skin_plus_is_panel(&rect));
	rect.width = LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH - 0.5f;
	g_assert_false(lf_ui_skin_plus_is_panel(&rect));
	rect.width = 300.0f;
	rect.height = 20.0f;   /* a strip, an item icon row */
	g_assert_false(lf_ui_skin_plus_is_panel(&rect));

	rect.width = LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH;
	rect.height = LF_UI_SKIN_PLUS_PLATE_MIN_HEIGHT;
	g_assert_true(lf_ui_skin_plus_is_plate(&rect, solid));
	g_assert_false(lf_ui_skin_plus_is_plate(&rect, faint));
	rect.height = 2.0f;   /* a rule */
	g_assert_false(lf_ui_skin_plus_is_plate(&rect, solid));
	rect.width = 10.0f;
	rect.height = 100.0f; /* a bar */
	g_assert_false(lf_ui_skin_plus_is_plate(&rect, solid));
}

static void
test_nine_slice(void)
{
	LfUiRect rect;
	gfloat r[36];
	guint i;

	rect.x = 10.0f;
	rect.y = 20.0f;
	rect.width = 100.0f;
	rect.height = 50.0f;
	lf_ui_skin_plus_nine_slice(&rect, 7.0f, r);
	/* corners keep their size, edges and centre stretch */
	g_assert_cmpfloat(r[0], ==, 10.0f);
	g_assert_cmpfloat(r[1], ==, 20.0f);
	g_assert_cmpfloat(r[2], ==, 7.0f);
	g_assert_cmpfloat(r[3], ==, 7.0f);
	g_assert_cmpfloat(r[4 * 4 + 0], ==, 17.0f);   /* the centre */
	g_assert_cmpfloat(r[4 * 4 + 1], ==, 27.0f);
	g_assert_cmpfloat(r[4 * 4 + 2], ==, 86.0f);
	g_assert_cmpfloat(r[4 * 4 + 3], ==, 36.0f);
	g_assert_cmpfloat(r[8 * 4 + 0], ==, 103.0f);  /* bottom-right */
	g_assert_cmpfloat(r[8 * 4 + 1], ==, 63.0f);
	/* the three columns and rows tile the rectangle */
	for (i = 0; i < 3; i++) {
		g_assert_cmpfloat(r[(i * 3) * 4 + 2] + r[(i * 3 + 1) * 4 + 2] + r[(i * 3 + 2) * 4 + 2], ==,
		                  100.0f);
		g_assert_cmpfloat(r[i * 4 + 3] + r[(3 + i) * 4 + 3] + r[(6 + i) * 4 + 3], ==, 50.0f);
	}

	/* a corner larger than half a side shrinks to half: no centre */
	rect.width = 10.0f;
	rect.height = 6.0f;
	lf_ui_skin_plus_nine_slice(&rect, 7.0f, r);
	g_assert_cmpfloat(r[2], ==, 5.0f);
	g_assert_cmpfloat(r[3], ==, 3.0f);
	g_assert_cmpfloat(r[4 * 4 + 2], ==, 0.0f);
	g_assert_cmpfloat(r[4 * 4 + 3], ==, 0.0f);

	/* no corner: the centre is everything */
	rect.width = 30.0f;
	lf_ui_skin_plus_nine_slice(&rect, -3.0f, r);
	g_assert_cmpfloat(r[2], ==, 0.0f);
	g_assert_cmpfloat(r[4 * 4 + 2], ==, 30.0f);
	g_assert_cmpfloat(r[4 * 4 + 3], ==, 6.0f);
}

/* one pixel of a generated image, RGBA */
static void
pixel(
	GrlImage *image,
	gint      x,
	gint      y,
	guint8   *out
){
	guint8 *pixels;
	gsize size;

	pixels = grl_image_get_pixels(image, &size);
	g_assert_nonnull(pixels);
	g_assert_cmpuint(size, ==, (gsize)(LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE *
	                                   LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE * 4));
	memcpy(out, pixels + (gsize)((y * LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE + x) * 4), 4);
}

static void
test_panel_images(void)
{
	g_autoptr(GrlImage) frame = NULL;
	g_autoptr(GrlImage) again = NULL;
	g_autoptr(GrlImage) plate = NULL;
	g_autoptr(GrlImage) glow = NULL;
	guint8 p[4];
	gsize a_size;
	gsize b_size;
	gint mid;

	mid = LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE / 2;
	lf_ui_theme_set_active(LF_UI_THEME_ELLESMERE);
	frame = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_FRAME);
	plate = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_PLATE);
	glow = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_GLOW);
	g_assert_nonnull(frame);
	g_assert_nonnull(plate);
	g_assert_nonnull(glow);
	g_assert_cmpint(grl_image_get_width(frame), ==, LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE);
	g_assert_null(lf_ui_skin_plus_build_panel_image((LfUiPlusPanel)7));

	/* the rounded corner is outside every panel */
	pixel(frame, 0, 0, p);
	g_assert_cmpuint(p[3], ==, 0);
	pixel(plate, 0, 0, p);
	g_assert_cmpuint(p[3], ==, 0);
	pixel(glow, 0, 0, p);
	g_assert_cmpuint(p[3], ==, 0);

	/* default theme is ellesmere: dark body, teal rim and stud */
	lf_ui_theme_set_active(LF_UI_THEME_ELLESMERE);
	g_clear_object(&frame);
	frame = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_FRAME);
	pixel(frame, mid, mid, p);
	g_assert_cmpuint(p[3], >, 240);
	g_assert_cmpuint(p[0], <, 60);
	pixel(frame, mid, 1, p);
	g_assert_cmpuint(p[3], ==, 255);
	g_assert_cmpuint(p[1], >, 150);
	g_assert_cmpuint(p[1], >, p[0]);
	g_assert_cmpuint(p[1], >, p[2]);
	pixel(frame, LF_UI_SKIN_PLUS_PANEL_SLICE / 2, LF_UI_SKIN_PLUS_PANEL_SLICE / 2, p);
	g_assert_cmpuint(p[1], >, 180);
	g_assert_cmpuint(p[3], ==, 255);

	/* gilt keeps the original gold rim */
	lf_ui_theme_set_active(LF_UI_THEME_GILT);
	g_clear_object(&frame);
	frame = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_FRAME);
	pixel(frame, mid, 1, p);
	g_assert_cmpuint(p[3], ==, 255);
	g_assert_cmpuint(p[0], >, 150);
	g_assert_cmpuint(p[0], >, p[1]);
	g_assert_cmpuint(p[1], >, p[2]);
	pixel(frame, LF_UI_SKIN_PLUS_PANEL_SLICE / 2, LF_UI_SKIN_PLUS_PANEL_SLICE / 2, p);
	g_assert_cmpuint(p[0], >, 230);

	/* plate: a light grey body, lighter at the top (tinted when drawn) */
	{
		guint8 top[4];
		guint8 bottom[4];

		pixel(plate, mid, 6, top);
		pixel(plate, mid, LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE - 7, bottom);
		g_assert_cmpuint(top[3], ==, 255);
		g_assert_cmpuint(top[0], ==, top[1]);
		g_assert_cmpuint(top[0], >, bottom[0]);
		g_assert_cmpuint(bottom[0], >, 120);
	}

	/* glow: clear in the middle, strong on the rim */
	pixel(glow, mid, mid, p);
	g_assert_cmpuint(p[3], ==, 0);
	pixel(glow, mid, 1, p);
	g_assert_cmpuint(p[3], >, 100);
	/* built above, before the gilt switch: ellesmere glow is teal, not white-red */
	g_assert_cmpuint(p[1], >, p[0]);

	/* generated, not loaded: the same bytes every time */
	again = lf_ui_skin_plus_build_panel_image(LF_UI_PLUS_PANEL_FRAME);
	g_assert_cmpint(memcmp(grl_image_get_pixels(frame, &a_size), grl_image_get_pixels(again, &b_size),
	                       (gsize)(LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE *
	                               LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE * 4)), ==, 0);
	g_assert_cmpuint(a_size, ==, b_size);
	lf_ui_theme_set_active(LF_UI_THEME_ELLESMERE);
}

/* ------------------------------------------------------------------ */
/* drawing (a hidden window)                                            */

static gboolean graphics_available = FALSE;
static GrlWindow *test_window = NULL;
static gchar *real_runtime_dir = NULL;

static gboolean
init_graphics(void)
{
	const gchar *display;
	const gchar *wayland;

	display = g_getenv("DISPLAY");
	wayland = g_getenv("WAYLAND_DISPLAY");
	if ((display == NULL || display[0] == '\0') && (wayland == NULL || wayland[0] == '\0'))
		return FALSE;
	/* the isolated XDG_RUNTIME_DIR hides the Wayland socket */
	if (wayland != NULL && wayland[0] != '\0' && !g_path_is_absolute(wayland) &&
	    real_runtime_dir != NULL) {
		g_autofree gchar *socket = NULL;

		socket = g_build_filename(real_runtime_dir, wayland, NULL);
		if (!g_file_test(socket, G_FILE_TEST_EXISTS))
			return FALSE;
		g_setenv("WAYLAND_DISPLAY", socket, TRUE);
	}
	SetTraceLogLevel(LOG_WARNING);
	SetConfigFlags(FLAG_WINDOW_HIDDEN);
	test_window = grl_window_new(8, 8, "lf-ui-plus-test");
	if (test_window == NULL || !grl_window_is_ready(test_window)) {
		g_clear_object(&test_window);
		return FALSE;
	}
	return TRUE;
}

/* the pixel at canvas (x, y) of a 320x200 render target read back */
static Color
read_at(
	Image *shot,
	gint   x,
	gint   y
){
	/* render textures come back upside down */
	return GetImageColor(*shot, x, 199 - y);
}

/*
 * test_draw_gpu:
 * One pass at 320x200 (scale 1): a window's art gets a frame and a
 * shadow, a large fill becomes a plate, a small one stays flat, a button
 * glow; the pixels show each and the counts follow.
 */
static void
test_draw_gpu(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinPlus) skin = NULL;
	RenderTexture2D rt;
	Image shot;
	LfUiRect art;
	LfUiRect plate;
	LfUiRect bar;
	LfUiRect button;
	gfloat red[4] = { 1.0f, 0.1f, 0.1f, 1.0f };
	gfloat green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
	guint frames;
	guint plates;
	guint glows;
	Color c;

	(void)unused;
	if (!graphics_available) {
		g_test_skip("no display for a hidden window");
		return;
	}
	lf_ui_theme_set_active(LF_UI_THEME_ELLESMERE);
	skin = lf_ui_skin_plus_new();
	g_assert_true(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_no_error(error);

	art.x = 20.0f;
	art.y = 20.0f;
	art.width = 160.0f;
	art.height = 80.0f;
	plate.x = 200.0f;
	plate.y = 20.0f;
	plate.width = 100.0f;
	plate.height = 60.0f;
	bar.x = 200.0f;
	bar.y = 120.0f;
	bar.width = 30.0f;
	bar.height = 4.0f;
	button.x = 60.0f;
	button.y = 140.0f;
	button.width = 60.0f;
	button.height = 30.0f;

	rt = LoadRenderTexture(320, 200);
	BeginTextureMode(rt);
	ClearBackground((Color){ 0, 0, 255, 255 });
	lf_ui_skin_begin(LF_UI_SKIN(skin), 320, 200);
	lf_ui_skin_draw_texture(LF_UI_SKIN(skin), "classic:PANEL.IMG", &art, NULL);
	lf_ui_skin_draw_fill(LF_UI_SKIN(skin), &plate, red);
	lf_ui_skin_draw_fill(LF_UI_SKIN(skin), &bar, green);
	lf_ui_skin_plus_draw_highlight(skin, &button, FALSE);
	lf_ui_skin_end(LF_UI_SKIN(skin));
	EndTextureMode();
	shot = LoadImageFromTexture(rt.texture);

	lf_ui_skin_plus_get_pass_counts(skin, &frames, &plates, &glows);
	g_assert_cmpuint(frames, ==, 1);
	g_assert_cmpuint(plates, ==, 1);
	g_assert_cmpuint(glows, ==, 1);

	/* the frame's teal rim just outside the art (left edge, middle) */
	c = read_at(&shot, (gint)(art.x - LF_UI_SKIN_PLUS_FRAME_BORDER) + 0, 60);
	g_assert_cmpuint(c.g, >, 120);
	g_assert_cmpuint(c.g, >, c.r);
	/* the plate: red, darker at the bottom than at the top */
	{
		Color top;
		Color bottom;

		top = read_at(&shot, 250, 26);
		bottom = read_at(&shot, 250, 74);
		g_assert_cmpuint(top.r, >, 150);
		g_assert_cmpuint(top.b, <, 60);
		g_assert_cmpuint(top.r, >, bottom.r);
	}
	/* the bar stays a flat fill */
	c = read_at(&shot, 215, 122);
	g_assert_cmpuint(c.g, ==, 255);
	g_assert_cmpuint(c.r, ==, 0);
	/* the glow warms the button's edge, its middle stays clear */
	c = read_at(&shot, 90, (gint)button.y - 2);
	g_assert_cmpuint(c.g, >, 40);
	c = read_at(&shot, 90, 155);
	g_assert_cmpuint(c.r, ==, 0);
	g_assert_cmpuint(c.b, ==, 255);

	UnloadImage(shot);
	UnloadRenderTexture(rt);
	lf_ui_skin_release_gpu(LF_UI_SKIN(skin));
}

int
main(
	int   argc,
	char *argv[]
){
	gint result;

	real_runtime_dir = g_strdup(g_getenv("XDG_RUNTIME_DIR"));
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	graphics_available = init_graphics();

	g_test_add_func("/ui-plus/interface", test_interface);
	g_test_add_func("/ui-plus/canvas", test_canvas);
	g_test_add("/ui-plus/load-and-metrics", Data, "font", data_setup, test_load_and_metrics,
	           data_teardown);
	g_test_add("/ui-plus/load-errors", Data, NULL, data_setup, test_load_errors, data_teardown);
	g_test_add_func("/ui-plus/classify", test_classify);
	g_test_add_func("/ui-plus/nine-slice", test_nine_slice);
	g_test_add_func("/ui-plus/panel-images", test_panel_images);
	g_test_add("/ui-plus/draw-gpu", Data, "font", data_setup, test_draw_gpu, data_teardown);

	result = g_test_run();
	g_clear_object(&test_window);
	g_free(real_runtime_dir);
	return result;
}
