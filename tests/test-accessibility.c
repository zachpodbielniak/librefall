/*
 * test-accessibility.c - accessibility and the retro view (M14, U14.8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The a11y.* and video.palettize / dither / aspect-correct options and
 * what they map to: the flash intensity (and the damage flash honouring
 * it on a started game of the synthetic world), the motion scales and
 * the capped recoil, the held map's still paper, the high-contrast
 * colours, the skin's outlined text and filtered fills (through a
 * recording skin), the colour-blind and palettize effects' setup and the
 * 4:3 view frame with its 1.2-tall retro pixels.  No real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define EPS (1e-4)

/* --- options --- */

static void
test_options(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	gboolean reduced;
	gboolean high;
	gboolean palettize;
	gboolean dither;
	gboolean aspect;
	gdouble flash;
	gint kind;
	gint mode;
	static const gchar yaml[] =
		"a11y:\n"
		"  reduced-motion: true\n"
		"  flash-intensity: 0.5\n"
		"  colour-blind: tritanopia\n"
		"  colour-blind-mode: simulate\n"
		"  high-contrast: true\n"
		"video:\n"
		"  palettize: true\n"
		"  dither: true\n"
		"  aspect-correct: true\n";

	/* every option defaults off: the base game */
	config = lf_config_new();
	g_object_get(config, "a11y-reduced-motion", &reduced, "a11y-flash-intensity", &flash,
	             "a11y-colour-blind", &kind, "a11y-colour-blind-mode", &mode,
	             "a11y-high-contrast", &high, "video-palettize", &palettize, "video-dither", &dither,
	             "video-aspect-correct", &aspect, NULL);
	g_assert_false(reduced);
	g_assert_cmpfloat(flash, ==, 1.0);
	g_assert_cmpint(kind, ==, LF_COLOUR_BLIND_OFF);
	g_assert_cmpint(mode, ==, LF_COLOUR_BLIND_MODE_CORRECT);
	g_assert_false(high);
	g_assert_false(palettize);
	g_assert_false(dither);
	g_assert_false(aspect);
	g_assert_false(lf_a11y_view_needs_target(config));
	g_assert_cmpfloat(lf_a11y_get_flash_intensity(config), ==, 1.0);

	/* the YAML keys map onto the properties */
	g_assert_true(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_no_error(error);
	g_object_get(config, "a11y-reduced-motion", &reduced, "a11y-flash-intensity", &flash,
	             "a11y-colour-blind", &kind, "a11y-colour-blind-mode", &mode,
	             "a11y-high-contrast", &high, "video-palettize", &palettize, "video-dither", &dither,
	             "video-aspect-correct", &aspect, NULL);
	g_assert_true(reduced);
	g_assert_cmpfloat(flash, ==, 0.5);
	g_assert_cmpint(kind, ==, LF_COLOUR_BLIND_TRITANOPIA);
	g_assert_cmpint(mode, ==, LF_COLOUR_BLIND_MODE_SIMULATE);
	g_assert_true(high);
	g_assert_true(palettize);
	g_assert_true(dither);
	g_assert_true(aspect);
	g_assert_true(lf_a11y_view_needs_target(config));

	/* a bad value is refused and changes nothing */
	g_assert_false(lf_config_load_yaml_data(config, "a11y:\n  colour-blind: purple\n  high-contrast: false\n",
	                                        -1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_object_get(config, "a11y-colour-blind", &kind, "a11y-high-contrast", &high, NULL);
	g_assert_cmpint(kind, ==, LF_COLOUR_BLIND_TRITANOPIA);
	g_assert_true(high);
	g_assert_false(lf_config_set_from_string(config, "a11y.flash-intensity", "2", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);

	/* the nicks */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_COLOUR_BLIND, LF_COLOUR_BLIND_DEUTERANOPIA), ==, "deuteranopia");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_COLOUR_BLIND_MODE, LF_COLOUR_BLIND_MODE_SIMULATE), ==, "simulate");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_MOTION_EFFECT, LF_MOTION_EFFECT_CAMERA_SHAKE), ==, "camera-shake");
}

/* --- flashes and motion --- */

static void
test_flash_and_motion(void)
{
	g_autoptr(LfConfig) config = NULL;

	config = lf_config_new();
	g_assert_cmpfloat(lf_a11y_scale_flash(config, 0.8f), ==, 0.8f);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_HEAD_BOB), ==, 1.0);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_CAMERA_SHAKE), ==, 1.0);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_WEAPON_SWAY), ==, 1.0);
	g_object_set(config, "controls-camera-recoil", LF_CAMERA_RECOIL_VERY_HIGH, NULL);
	g_assert_cmpint(lf_a11y_get_camera_recoil(config), ==, LF_CAMERA_RECOIL_VERY_HIGH);

	/* the intensity scales every flash */
	g_object_set(config, "a11y-flash-intensity", 0.6, NULL);
	g_assert_cmpfloat_with_epsilon(lf_a11y_get_flash_intensity(config), 0.6, EPS);
	g_assert_cmpfloat_with_epsilon(lf_a11y_scale_flash(config, 0.5f), 0.3f, EPS);
	g_assert_cmpfloat(lf_a11y_scale_flash(config, NAN), ==, 0.0f);
	g_assert_cmpfloat(lf_a11y_scale_flash(config, 5.0f), ==, 1.0f);

	/* reduced motion: a quarter at most, the bob and sway gone, the shake low */
	g_object_set(config, "a11y-reduced-motion", TRUE, NULL);
	g_assert_cmpfloat_with_epsilon(lf_a11y_get_flash_intensity(config), LF_A11Y_REDUCED_FLASH, EPS);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_HEAD_BOB), ==, 0.0);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_WEAPON_SWAY), ==, 0.0);
	g_assert_cmpfloat(lf_a11y_get_motion_scale(config, LF_MOTION_EFFECT_CAMERA_SHAKE), ==,
	                  LF_A11Y_REDUCED_SHAKE);
	g_assert_cmpint(lf_a11y_get_camera_recoil(config), ==, LF_CAMERA_RECOIL_LOW);
	g_object_set(config, "controls-camera-recoil", LF_CAMERA_RECOIL_OFF, NULL);
	g_assert_cmpint(lf_a11y_get_camera_recoil(config), ==, LF_CAMERA_RECOIL_OFF);
	/* a lower intensity than the cap stays */
	g_object_set(config, "a11y-flash-intensity", 0.1, NULL);
	g_assert_cmpfloat_with_epsilon(lf_a11y_get_flash_intensity(config), 0.1, EPS);
	g_object_set(config, "a11y-flash-intensity", 0.0, NULL);
	g_assert_cmpfloat(lf_a11y_scale_flash(config, 1.0f), ==, 0.0f);
}

/* the held map's paper does not breathe under reduced motion */
static void
test_held_map_still(void)
{
	g_autoptr(LfHeldMap) held = NULL;
	gdouble a[8];
	gdouble b[8];
	guint i;

	held = lf_held_map_new();
	lf_held_map_set_held(held, TRUE);
	for (i = 0; i < 120; i++)
		lf_held_map_update(held, 1.0 / 30.0);
	lf_held_map_get_quad(held, 1280.0, 720.0, a);
	lf_held_map_update(held, 1.3);
	lf_held_map_get_quad(held, 1280.0, 720.0, b);
	g_assert_cmpfloat(fabs(a[0] - b[0]) + fabs(a[1] - b[1]), >, 0.01);

	lf_held_map_set_sway(held, 0.0);
	lf_held_map_get_quad(held, 1280.0, 720.0, a);
	lf_held_map_update(held, 1.3);
	lf_held_map_get_quad(held, 1280.0, 720.0, b);
	for (i = 0; i < 8; i++)
		g_assert_cmpfloat_with_epsilon(a[i], b[i], 1e-9);
}

/* --- high contrast --- */

static void
assert_rgba(
	const gfloat *got,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a
){
	g_assert_cmpfloat_with_epsilon(got[0], r, 1e-4f);
	g_assert_cmpfloat_with_epsilon(got[1], g, 1e-4f);
	g_assert_cmpfloat_with_epsilon(got[2], b, 1e-4f);
	g_assert_cmpfloat_with_epsilon(got[3], a, 1e-4f);
}

static void
test_high_contrast_colours(void)
{
	const gfloat grey[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	const gfloat red[4] = { 0.6f, 0.1f, 0.1f, 0.8f };
	const gfloat black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat backdrop[4] = { 0.1f, 0.08f, 0.05f, 0.55f };
	const gfloat bar[4] = { 0.5f, 0.0f, 0.0f, 1.0f };
	const gfloat flash[4] = { 0.75f, 0.03f, 0.03f, 0.3f };
	const gfloat clear[4] = { 0.3f, 0.3f, 0.3f, 0.0f };
	gfloat out[4];

	lf_a11y_high_contrast_text(grey, out);
	assert_rgba(out, 1.0f, 1.0f, 1.0f, 1.0f);
	lf_a11y_high_contrast_text(red, out);
	assert_rgba(out, 1.0f, 0.1f / 0.6f, 0.1f / 0.6f, 0.8f);
	lf_a11y_high_contrast_text(black, out);
	assert_rgba(out, 1.0f, 1.0f, 1.0f, 1.0f);

	lf_a11y_high_contrast_fill(backdrop, out);
	assert_rgba(out, 0.02f, 0.02f, 0.02f, 0.9f);
	lf_a11y_high_contrast_fill(bar, out);
	assert_rgba(out, 1.0f, 0.0f, 0.0f, 1.0f);
	lf_a11y_high_contrast_fill(flash, out);
	assert_rgba(out, 1.0f, 0.04f, 0.04f, 0.3f);
	lf_a11y_high_contrast_fill(clear, out);
	g_assert_cmpfloat(out[3], ==, 0.0f);
	/* in place */
	memcpy(out, grey, sizeof(out));
	lf_a11y_high_contrast_text(out, out);
	assert_rgba(out, 1.0f, 1.0f, 1.0f, 1.0f);
}

/* a skin that records its draws */
typedef struct {
	gfloat   x;
	gfloat   y;
	gfloat   colour[4];
	gboolean has_colour;
} Draw;

#define TEST_TYPE_REC_SKIN (test_rec_skin_get_type())
G_DECLARE_FINAL_TYPE(TestRecSkin, test_rec_skin, TEST, REC_SKIN, GObject)

struct _TestRecSkin {
	GObject  parent_instance;
	GArray  *texts;   /* Draw */
	GArray  *fills;   /* Draw */
};

static void test_rec_skin_iface_init(LfUiSkinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(TestRecSkin, test_rec_skin, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, test_rec_skin_iface_init))

static void
record(
	GArray         *into,
	const LfUiRect *rect,
	const gfloat   *colour
){
	Draw draw;

	memset(&draw, 0, sizeof(draw));
	draw.x = rect->x;
	draw.y = rect->y;
	draw.has_colour = colour != NULL;
	if (colour != NULL)
		memcpy(draw.colour, colour, sizeof(draw.colour));
	g_array_append_val(into, draw);
}

static void
rec_draw_text(
	LfUiSkin       *skin,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	(void)font;
	(void)text;
	(void)justify;
	record(TEST_REC_SKIN(skin)->texts, rect, color);
}

static void
rec_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	record(TEST_REC_SKIN(skin)->fills, rect, color);
}

/* the classic canvas at a scale of 4 */
static void
rec_get_canvas(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
){
	(void)skin;
	(void)screen_width;
	(void)screen_height;
	*out_width = 320.0f;
	*out_height = 200.0f;
	*out_scale = 4.0f;
}

static void
test_rec_skin_iface_init(LfUiSkinInterface *iface)
{
	iface->draw_text = rec_draw_text;
	iface->draw_fill = rec_draw_fill;
	iface->get_canvas = rec_get_canvas;
}

static void
test_rec_skin_finalize(GObject *object)
{
	TestRecSkin *self = TEST_REC_SKIN(object);

	g_array_unref(self->texts);
	g_array_unref(self->fills);
	G_OBJECT_CLASS(test_rec_skin_parent_class)->finalize(object);
}

static void
test_rec_skin_class_init(TestRecSkinClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_rec_skin_finalize;
}

static void
test_rec_skin_init(TestRecSkin *self)
{
	self->texts = g_array_new(FALSE, TRUE, sizeof(Draw));
	self->fills = g_array_new(FALSE, TRUE, sizeof(Draw));
}

static void
test_skin_access(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(TestRecSkin) rec = NULL;
	g_autoptr(LrgColorblindFilter) filter = NULL;
	LfUiSkin *skin;
	LfUiRect rect = { 10.0f, 20.0f, 50.0f, 8.0f };
	const gfloat grey[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	const gfloat red[4] = { 0.8f, 0.1f, 0.1f, 1.0f };
	gfloat expect[4];
	gfloat out[4];
	Draw *last;
	guint i;

	config = lf_config_new();
	rec = g_object_new(TEST_TYPE_REC_SKIN, NULL);
	skin = LF_UI_SKIN(rec);

	/* nothing on: drawn as given */
	lf_ui_skin_apply_accessibility(skin, config, 1280, 800);
	g_assert_false(lf_ui_skin_get_high_contrast(skin));
	lf_ui_skin_draw_text(skin, NULL, "Hello", &rect, LF_UI_JUSTIFY_LEFT, grey);
	g_assert_cmpuint(rec->texts->len, ==, 1);
	assert_rgba(g_array_index(rec->texts, Draw, 0).colour, 0.5f, 0.5f, 0.5f, 1.0f);
	g_assert_false(lf_ui_skin_filter_color(skin, TRUE, grey, out));
	g_array_set_size(rec->texts, 0);

	/* high contrast: eight black copies around one bright copy */
	g_object_set(config, "a11y-high-contrast", TRUE, NULL);
	lf_ui_skin_apply_accessibility(skin, config, 1280, 800);
	g_assert_true(lf_ui_skin_get_high_contrast(skin));
	lf_ui_skin_draw_text(skin, NULL, "Hello", &rect, LF_UI_JUSTIFY_LEFT, grey);
	g_assert_cmpuint(rec->texts->len, ==, 9);
	for (i = 0; i < 8; i++) {
		Draw *edge = &g_array_index(rec->texts, Draw, i);

		assert_rgba(edge->colour, 0.0f, 0.0f, 0.0f, 1.0f);
		g_assert_cmpfloat(fabsf(edge->x - rect.x) + fabsf(edge->y - rect.y), >, 0.0f);
		g_assert_cmpfloat(fabsf(edge->x - rect.x), <=, LF_UI_SKIN_OUTLINE + 1e-4f);
	}
	last = &g_array_index(rec->texts, Draw, 8);
	g_assert_cmpfloat(last->x, ==, rect.x);
	assert_rgba(last->colour, 1.0f, 1.0f, 1.0f, 1.0f);
	/* a backdrop fill turns dark and opaque */
	{
		const gfloat backdrop[4] = { 0.2f, 0.2f, 0.2f, 0.5f };

		lf_ui_skin_draw_fill(skin, &rect, backdrop);
		g_assert_cmpuint(rec->fills->len, ==, 1);
		assert_rgba(g_array_index(rec->fills, Draw, 0).colour, 0.02f, 0.02f, 0.02f, 0.9f);
	}

	/* a colour-blind simulation recolours fills like the 3D view's shader */
	g_object_set(config, "a11y-high-contrast", FALSE, "a11y-colour-blind", LF_COLOUR_BLIND_DEUTERANOPIA,
	             "a11y-colour-blind-mode", LF_COLOUR_BLIND_MODE_SIMULATE, NULL);
	lf_ui_skin_apply_accessibility(skin, config, 1280, 800);
	filter = lrg_colorblind_filter_new();
	g_assert_true(lf_a11y_configure_colour_blind(config, filter));
	memcpy(expect, red, sizeof(expect));
	lrg_colorblind_filter_apply_rgb(filter, red, expect);
	lf_ui_skin_draw_fill(skin, &rect, red);
	g_assert_cmpuint(rec->fills->len, ==, 2);
	assert_rgba(g_array_index(rec->fills, Draw, 1).colour, expect[0], expect[1], expect[2], 1.0f);
	g_assert_cmpfloat(expect[1], >, 0.3f);  /* the red reads olive */
	g_assert_true(lf_ui_skin_filter_color(skin, FALSE, red, out));
	/* text keeps the skin's default colour when none is given */
	g_array_set_size(rec->texts, 0);
	lf_ui_skin_draw_text(skin, NULL, "Hello", &rect, LF_UI_JUSTIFY_LEFT, NULL);
	g_assert_cmpuint(rec->texts->len, ==, 1);
	g_assert_false(g_array_index(rec->texts, Draw, 0).has_colour);

	/* off again */
	g_object_set(config, "a11y-colour-blind", LF_COLOUR_BLIND_OFF, NULL);
	lf_ui_skin_apply_accessibility(skin, config, 1280, 800);
	g_assert_false(lf_ui_skin_filter_color(skin, FALSE, red, out));
	assert_rgba(out, 0.8f, 0.1f, 0.1f, 1.0f);
}

/* --- the view's effects --- */

static void
test_configure_effects(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LrgColorblindFilter) filter = NULL;
	g_autoptr(LrgPalettize) palettize = NULL;
	g_autoptr(LfPalette) grey = NULL;
	guint8 r;
	guint8 g;
	guint8 b;

	config = lf_config_new();
	filter = lrg_colorblind_filter_new();
	g_assert_false(lf_a11y_configure_colour_blind(config, filter));
	g_assert_cmpint(lrg_colorblind_filter_get_filter_type(filter), ==, LRG_COLORBLIND_NONE);
	g_object_set(config, "a11y-colour-blind", LF_COLOUR_BLIND_PROTANOPIA, NULL);
	g_assert_true(lf_a11y_configure_colour_blind(config, filter));
	g_assert_cmpint(lrg_colorblind_filter_get_filter_type(filter), ==, LRG_COLORBLIND_PROTANOPIA);
	g_assert_cmpint(lrg_colorblind_filter_get_mode(filter), ==, LRG_COLORBLIND_MODE_CORRECT);
	g_object_set(config, "a11y-colour-blind", LF_COLOUR_BLIND_TRITANOPIA,
	             "a11y-colour-blind-mode", LF_COLOUR_BLIND_MODE_SIMULATE, NULL);
	g_assert_true(lf_a11y_configure_colour_blind(config, filter));
	g_assert_cmpint(lrg_colorblind_filter_get_filter_type(filter), ==, LRG_COLORBLIND_TRITANOPIA);
	g_assert_cmpint(lrg_colorblind_filter_get_mode(filter), ==, LRG_COLORBLIND_MODE_SIMULATE);

	/* the palette: set once, the dither follows the option */
	palettize = lrg_palettize_new();
	grey = lf_palette_new_grayscale();
	g_assert_false(lf_a11y_configure_palettize(config, grey, palettize));  /* video.palettize off */
	g_assert_cmpuint(lrg_palettize_get_palette_size(palettize), ==, 256);
	g_object_set(config, "video-palettize", TRUE, NULL);
	g_assert_true(lf_a11y_configure_palettize(config, NULL, palettize));
	g_assert_false(lrg_palettize_get_dither(palettize));
	g_object_set(config, "video-dither", TRUE, NULL);
	g_assert_true(lf_a11y_configure_palettize(config, NULL, palettize));
	g_assert_true(lrg_palettize_get_dither(palettize));
	g_assert_cmpfloat_with_epsilon(lrg_palettize_get_dither_strength(palettize), LF_A11Y_DITHER_STRENGTH, 1e-6f);
	/* the grey palette maps a colour to its nearest grey */
	g_assert_true(lrg_palettize_get_color(palettize, lrg_palettize_find_nearest(palettize, 200, 100, 30),
	                                      &r, &g, &b));
	g_assert_cmpuint(r, ==, 110);
	g_assert_cmpuint(r, ==, g);
	g_assert_cmpuint(g, ==, b);
	/* without a palette the effect cannot run */
	lrg_palettize_clear_palette(palettize);
	g_assert_false(lf_a11y_configure_palettize(config, NULL, palettize));
}

static void
test_view_frame(void)
{
	LfViewFrame frame;
	gint tw;
	gint th;
	gboolean point;
	gfloat pixel_w;
	gfloat pixel_h;

	/* off: lf_render_target_size() over the whole window */
	g_assert_false(lf_a11y_get_view_frame(FALSE, LF_RETRO_MODE_OFF, 1.0, 1920, 1080, &frame));
	g_assert_cmpfloat(frame.x, ==, 0.0f);
	g_assert_cmpfloat(frame.width, ==, 1920.0f);
	g_assert_cmpfloat(frame.height, ==, 1080.0f);
	g_assert_cmpfloat(frame.camera_aspect, ==, 0.0f);
	g_assert_true(lf_a11y_get_view_frame(FALSE, LF_RETRO_MODE_320X200, 1.0, 1920, 1080, &frame));
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_320X200, 1.0, 1920, 1080, &tw, &th, &point));
	g_assert_cmpint(frame.target_width, ==, tw);
	g_assert_cmpint(frame.target_height, ==, th);
	g_assert_true(frame.point);

	/* 4:3 in a wide window: pillarboxed */
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_OFF, 1.0, 1920, 1080, &frame));
	g_assert_cmpfloat(frame.x, ==, 240.0f);
	g_assert_cmpfloat(frame.y, ==, 0.0f);
	g_assert_cmpfloat(frame.width, ==, 1440.0f);
	g_assert_cmpfloat(frame.height, ==, 1080.0f);
	g_assert_cmpint(frame.target_width, ==, 1440);
	g_assert_cmpint(frame.target_height, ==, 1080);
	g_assert_false(frame.point);
	g_assert_cmpfloat(frame.camera_aspect, ==, 0.0f);
	/* the render scale still applies */
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_OFF, 0.5, 1920, 1080, &frame));
	g_assert_cmpint(frame.target_width, ==, 720);
	g_assert_cmpint(frame.target_height, ==, 540);

	/* a tall window: letterboxed */
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_OFF, 1.0, 800, 1000, &frame));
	g_assert_cmpfloat(frame.x, ==, 0.0f);
	g_assert_cmpfloat(frame.width, ==, 800.0f);
	g_assert_cmpfloat(frame.height, ==, 600.0f);
	g_assert_cmpfloat(frame.y, ==, 200.0f);

	/* retro: Daggerfall's grid stretched, pixels 1.2 tall, the camera at 4:3 */
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_320X200, 1.0, 1920, 1080, &frame));
	g_assert_cmpint(frame.target_width, ==, 320);
	g_assert_cmpint(frame.target_height, ==, 200);
	g_assert_true(frame.point);
	g_assert_cmpfloat_with_epsilon(frame.camera_aspect, 4.0f / 3.0f, 1e-4f);
	pixel_w = frame.width / (gfloat)frame.target_width;
	pixel_h = frame.height / (gfloat)frame.target_height;
	g_assert_cmpfloat_with_epsilon(pixel_h / pixel_w, 1.2f, 1e-3f);
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_640X400, 1.0, 1920, 1080, &frame));
	g_assert_cmpint(frame.target_width, ==, 640);
	g_assert_cmpint(frame.target_height, ==, 400);
	/* even in a window no taller than the grid */
	g_assert_true(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_320X200, 1.0, 320, 200, &frame));
	g_assert_cmpint(frame.target_width, ==, 320);

	/* a degenerate window: nothing to place */
	g_assert_false(lf_a11y_get_view_frame(TRUE, LF_RETRO_MODE_OFF, 1.0, 0, 0, &frame));
}

/* --- the damage flash honours the flash intensity --- */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfHud       *hud;
	LfUiManager *ui;
	LfEntity    *enemy;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	gfloat at[3];

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-modern-hud", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->hud = lf_hud_get_for_session(f->session);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
	lf_session_get_player_position(f->session, at);
	at[0] += 2.0f;
	f->enemy = LF_ENTITY(lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, at, &error));
	g_assert_no_error(error);
	g_assert_nonnull(f->enemy);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
tick(Fx *f)
{
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
	lf_ui_manager_layout(f->ui, 320, 200);
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
	lf_ui_manager_layout(f->ui, 320, 200);
}

/* hurts the player; returns the flash's raw strength and the drawn alpha */
static void
hurt(
	Fx     *f,
	gfloat *raw,
	gfloat *drawn
){
	LfEntity *player;

	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_hud_update(f->hud, LF_HIT_NUMBERS_FLASH_SECONDS + 0.1);
	lf_entity_damage(player, 10, LF_DAMAGE_SOURCE_HAND_TO_HAND, f->enemy);
	tick(f);
	*raw = lf_hit_numbers_get_flash(lf_hud_get_hit_numbers(f->hud));
	*drawn = lf_ui_hud_pieces_get_flash_alpha(f->ui);
}

static void
test_damage_flash(
	Fx            *f,
	gconstpointer  data
){
	LfUiFrame *flash;
	gfloat raw;
	gfloat drawn;

	(void)data;
	flash = lf_ui_manager_get_frame(f->ui, "HudDamageFlash");
	g_assert_nonnull(flash);

	/* classic strength */
	hurt(f, &raw, &drawn);
	g_assert_cmpfloat(raw, >, 0.2f);
	g_assert_cmpfloat_with_epsilon(drawn, raw, 1e-5f);
	g_assert_true(lf_ui_frame_is_visible(flash));

	/* half */
	g_object_set(f->world.config, "a11y-flash-intensity", 0.5, NULL);
	hurt(f, &raw, &drawn);
	g_assert_cmpfloat_with_epsilon(drawn, raw * 0.5f, 1e-5f);

	/* reduced motion caps it at a quarter */
	g_object_set(f->world.config, "a11y-flash-intensity", 1.0, "a11y-reduced-motion", TRUE, NULL);
	hurt(f, &raw, &drawn);
	g_assert_cmpfloat_with_epsilon(drawn, raw * (gfloat)LF_A11Y_REDUCED_FLASH, 1e-5f);

	/* none: the flash is not shown at all */
	g_object_set(f->world.config, "a11y-flash-intensity", 0.0, NULL);
	hurt(f, &raw, &drawn);
	g_assert_cmpfloat(raw, >, 0.0f);
	g_assert_cmpfloat(drawn, ==, 0.0f);
	g_assert_false(lf_ui_frame_is_visible(flash));
}

/* the crosshair grows under high contrast */
static void
test_crosshair(
	Fx            *f,
	gconstpointer  data
){
	LfUiFrame *crosshair;
	LfUiFrame *bar;
	LfUiRect rect;

	(void)data;
	crosshair = lf_ui_manager_get_frame(f->ui, LF_UI_HUD_CROSSHAIR_NAME);
	g_assert_nonnull(crosshair);
	tick(f);
	g_assert_true(lf_ui_frame_get_rect(crosshair, &rect));
	g_assert_cmpfloat(rect.width, ==, 9.0f);
	g_object_set(f->world.config, "a11y-high-contrast", TRUE, NULL);
	tick(f);
	g_assert_true(lf_ui_frame_get_rect(crosshair, &rect));
	g_assert_cmpfloat(rect.width, ==, LF_A11Y_CROSSHAIR_SIZE);
	bar = lf_ui_manager_get_frame(f->ui, "HudCrosshairVertical");
	g_assert_true(lf_ui_frame_get_rect(bar, &rect));
	g_assert_cmpfloat(rect.width, ==, 2.0f);
	g_assert_cmpfloat(rect.height, ==, LF_A11Y_CROSSHAIR_SIZE);
	g_object_set(f->world.config, "a11y-high-contrast", FALSE, NULL);
	tick(f);
	g_assert_true(lf_ui_frame_get_rect(crosshair, &rect));
	g_assert_cmpfloat(rect.width, ==, 9.0f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/accessibility/options", test_options);
	g_test_add_func("/accessibility/flash-and-motion", test_flash_and_motion);
	g_test_add_func("/accessibility/held-map-still", test_held_map_still);
	g_test_add_func("/accessibility/high-contrast-colours", test_high_contrast_colours);
	g_test_add_func("/accessibility/skin", test_skin_access);
	g_test_add_func("/accessibility/configure-effects", test_configure_effects);
	g_test_add_func("/accessibility/view-frame", test_view_frame);
	g_test_add("/accessibility/damage-flash", Fx, NULL, fx_setup, test_damage_flash, fx_teardown);
	g_test_add("/accessibility/crosshair", Fx, NULL, fx_setup, test_crosshair, fx_teardown);
	return g_test_run();
}
