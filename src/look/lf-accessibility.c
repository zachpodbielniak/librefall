/*
 * lf-accessibility.c - accessibility and retro presentation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.8 (docs/look/accessibility.org).  The colour arithmetic
 * of the filters is libregnum's (#LrgColorblindFilter, #LrgPalettize:
 * the same steps in their shaders and their CPU references); this file
 * maps the options onto them and answers the motion, flash, contrast and
 * aspect questions the game, the HUD and the weather ask.
 */

#include "librefall.h"

#include <math.h>

G_DEFINE_ENUM_TYPE(LfColourBlind, lf_colour_blind,
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_OFF, "off"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_PROTANOPIA, "protanopia"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_DEUTERANOPIA, "deuteranopia"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_TRITANOPIA, "tritanopia"))

G_DEFINE_ENUM_TYPE(LfColourBlindMode, lf_colour_blind_mode,
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_MODE_CORRECT, "correct"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_BLIND_MODE_SIMULATE, "simulate"))

G_DEFINE_ENUM_TYPE(LfMotionEffect, lf_motion_effect,
	G_DEFINE_ENUM_VALUE(LF_MOTION_EFFECT_HEAD_BOB, "head-bob"),
	G_DEFINE_ENUM_VALUE(LF_MOTION_EFFECT_CAMERA_SHAKE, "camera-shake"),
	G_DEFINE_ENUM_VALUE(LF_MOTION_EFFECT_WEAPON_SWAY, "weapon-sway"))

/* a translucent fill under high contrast: near black, mostly opaque */
#define HC_BACKDROP     (0.02f)
#define HC_BACKDROP_MIN (0.9f)
/* a translucent fill darker than this (its brightest channel) is a backdrop */
#define HC_BACKDROP_DARK (0.4f)
/* below this brightness a colour has no hue worth keeping: white */
#define HC_DARK         (0.05f)

static gboolean
reduced_motion(LfConfig *config)
{
	gboolean reduced;

	reduced = FALSE;
	g_object_get(config, "a11y-reduced-motion", &reduced, NULL);
	return reduced;
}

/* --- motion and flashes --- */

gdouble
lf_a11y_get_flash_intensity(LfConfig *config)
{
	gdouble intensity;

	g_return_val_if_fail(LF_IS_CONFIG(config), 1.0);

	intensity = 1.0;
	g_object_get(config, "a11y-flash-intensity", &intensity, NULL);
	intensity = isfinite(intensity) ? CLAMP(intensity, 0.0, 1.0) : 1.0;
	if (reduced_motion(config))
		intensity = MIN(intensity, LF_A11Y_REDUCED_FLASH);
	return intensity;
}

gfloat
lf_a11y_scale_flash(
	LfConfig *config,
	gfloat    alpha
){
	g_return_val_if_fail(LF_IS_CONFIG(config), alpha);

	if (!isfinite(alpha))
		return 0.0f;
	return CLAMP(alpha * (gfloat)lf_a11y_get_flash_intensity(config), 0.0f, 1.0f);
}

gdouble
lf_a11y_get_motion_scale(
	LfConfig       *config,
	LfMotionEffect  effect
){
	g_return_val_if_fail(LF_IS_CONFIG(config), 1.0);

	if (!reduced_motion(config))
		return 1.0;
	switch (effect) {
	case LF_MOTION_EFFECT_CAMERA_SHAKE:
		return LF_A11Y_REDUCED_SHAKE;
	case LF_MOTION_EFFECT_HEAD_BOB:
	case LF_MOTION_EFFECT_WEAPON_SWAY:
	default:
		return 0.0;
	}
}

LfCameraRecoil
lf_a11y_get_camera_recoil(LfConfig *config)
{
	gint recoil;

	g_return_val_if_fail(LF_IS_CONFIG(config), LF_CAMERA_RECOIL_OFF);

	recoil = LF_CAMERA_RECOIL_OFF;
	g_object_get(config, "controls-camera-recoil", &recoil, NULL);
	/* "low" is a quarter of "very-high": LF_A11Y_REDUCED_SHAKE */
	if (reduced_motion(config))
		recoil = MIN(recoil, (gint)LF_CAMERA_RECOIL_LOW);
	return (LfCameraRecoil)recoil;
}

/* --- high contrast --- */

gboolean
lf_a11y_get_high_contrast(LfConfig *config)
{
	gboolean high;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	high = FALSE;
	g_object_get(config, "a11y-high-contrast", &high, NULL);
	return high;
}

/* the hue at full brightness; white for a colour too dark to have one */
static void
brightest(
	const gfloat *in,
	gfloat       *out
){
	gfloat top;
	guint k;

	top = MAX(in[0], MAX(in[1], in[2]));
	if (!isfinite(top) || top < HC_DARK) {
		out[0] = 1.0f;
		out[1] = 1.0f;
		out[2] = 1.0f;
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = CLAMP(in[k] / top, 0.0f, 1.0f);
}

void
lf_a11y_high_contrast_text(
	const gfloat *in,
	gfloat       *out
){
	gfloat alpha;

	g_return_if_fail(in != NULL && out != NULL);

	alpha = in[3];
	brightest(in, out);
	out[3] = alpha;
}

void
lf_a11y_high_contrast_fill(
	const gfloat *in,
	gfloat       *out
){
	gfloat alpha;

	g_return_if_fail(in != NULL && out != NULL);

	alpha = in[3];
	if (alpha <= 0.0f) {
		out[0] = in[0];
		out[1] = in[1];
		out[2] = in[2];
		out[3] = 0.0f;
		return;
	}
	if (alpha < 1.0f && MAX(in[0], MAX(in[1], in[2])) < HC_BACKDROP_DARK) {
		/* a backdrop: dark and nearly opaque */
		out[0] = HC_BACKDROP;
		out[1] = HC_BACKDROP;
		out[2] = HC_BACKDROP;
		out[3] = MAX(alpha, HC_BACKDROP_MIN);
		return;
	}
	/* a bar, a marker, a flash: its hue at full brightness */
	brightest(in, out);
	out[3] = alpha;
}

/* --- the view's filters --- */

gboolean
lf_a11y_configure_colour_blind(
	LfConfig            *config,
	LrgColorblindFilter *filter
){
	gint kind;
	gint mode;
	LrgColorblindType type;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(LRG_IS_COLORBLIND_FILTER(filter), FALSE);

	kind = LF_COLOUR_BLIND_OFF;
	mode = LF_COLOUR_BLIND_MODE_CORRECT;
	g_object_get(config, "a11y-colour-blind", &kind, "a11y-colour-blind-mode", &mode, NULL);
	switch ((LfColourBlind)kind) {
	case LF_COLOUR_BLIND_PROTANOPIA:
		type = LRG_COLORBLIND_PROTANOPIA;
		break;
	case LF_COLOUR_BLIND_DEUTERANOPIA:
		type = LRG_COLORBLIND_DEUTERANOPIA;
		break;
	case LF_COLOUR_BLIND_TRITANOPIA:
		type = LRG_COLORBLIND_TRITANOPIA;
		break;
	case LF_COLOUR_BLIND_OFF:
	default:
		type = LRG_COLORBLIND_NONE;
		break;
	}
	lrg_colorblind_filter_set_filter_type(filter, type);
	lrg_colorblind_filter_set_mode(filter, (LfColourBlindMode)mode == LF_COLOUR_BLIND_MODE_SIMULATE
	                               ? LRG_COLORBLIND_MODE_SIMULATE : LRG_COLORBLIND_MODE_CORRECT);
	lrg_colorblind_filter_set_strength(filter, 1.0f);
	return !lrg_colorblind_filter_is_identity(filter);
}

gboolean
lf_a11y_get_colour_blind_textures(LfConfig *config)
{
	gboolean value;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	value = FALSE;
	g_object_get(config, "a11y-colour-blind-textures", &value, NULL);
	return value;
}

void
lf_a11y_filter_image(
	LrgColorblindFilter *filter,
	GrlImage            *image
){
	guint8 *pixels;
	gsize size;
	gsize i;

	g_return_if_fail(LRG_IS_COLORBLIND_FILTER(filter));
	g_return_if_fail(image != NULL);

	pixels = grl_image_get_pixels(image, &size);
	if (pixels == NULL)
		return;
	/* four bytes a pixel; alpha stays */
	for (i = 0; i + 3 < size; i += 4) {
		gfloat c[4];

		if (pixels[i + 3] == 0)
			continue;
		c[0] = (gfloat)pixels[i] / 255.0f;
		c[1] = (gfloat)pixels[i + 1] / 255.0f;
		c[2] = (gfloat)pixels[i + 2] / 255.0f;
		c[3] = 1.0f;
		lrg_colorblind_filter_apply_rgb(filter, c, c);
		pixels[i] = (guint8)(CLAMP(c[0], 0.0f, 1.0f) * 255.0f + 0.5f);
		pixels[i + 1] = (guint8)(CLAMP(c[1], 0.0f, 1.0f) * 255.0f + 0.5f);
		pixels[i + 2] = (guint8)(CLAMP(c[2], 0.0f, 1.0f) * 255.0f + 0.5f);
	}
}

gboolean
lf_a11y_configure_palettize(
	LfConfig     *config,
	LfPalette    *palette,
	LrgPalettize *effect
){
	gboolean on;
	gboolean dither;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(LRG_IS_PALETTIZE(effect), FALSE);

	on = FALSE;
	dither = FALSE;
	g_object_get(config, "video-palettize", &on, "video-dither", &dither, NULL);
	if (palette != NULL) {
		g_autoptr(GBytes) rgb = NULL;
		g_autoptr(GError) error = NULL;

		/* 768 bytes always: an LfPalette has 256 entries */
		rgb = g_bytes_new(lf_palette_get_data(palette), 768);
		if (!lrg_palettize_set_palette(effect, rgb, &error))
			g_warning("video.palettize: %s", error->message);
	}
	lrg_palettize_set_dither(effect, dither);
	lrg_palettize_set_dither_strength(effect, LF_A11Y_DITHER_STRENGTH);
	return on && lrg_palettize_get_palette_size(effect) > 0;
}

/* --- the view's frame --- */

gboolean
lf_a11y_get_view_frame(
	gboolean     aspect_correct,
	LfRetroMode  retro_mode,
	gdouble      render_scale,
	gint         width,
	gint         height,
	LfViewFrame *out
){
	gboolean target;
	gfloat aspect;
	gint rows;

	g_return_val_if_fail(out != NULL, FALSE);

	out->x = 0.0f;
	out->y = 0.0f;
	out->width = (gfloat)MAX(width, 0);
	out->height = (gfloat)MAX(height, 0);
	out->camera_aspect = 0.0f;
	target = lf_render_target_size(retro_mode, render_scale, width, height,
	                               &out->target_width, &out->target_height, &out->point);
	if (!aspect_correct || width <= 0 || height <= 0)
		return target;

	/* the largest centred 4:3 rectangle */
	aspect = (gfloat)width / (gfloat)height;
	if (aspect > LF_A11Y_VIEW_ASPECT) {
		out->width = floorf((gfloat)height * LF_A11Y_VIEW_ASPECT + 0.5f);
		out->x = floorf(((gfloat)width - out->width) * 0.5f);
	} else {
		out->height = floorf((gfloat)width / LF_A11Y_VIEW_ASPECT + 0.5f);
		out->y = floorf(((gfloat)height - out->height) * 0.5f);
	}

	switch (retro_mode) {
	case LF_RETRO_MODE_320X200:
		rows = 200;
		break;
	case LF_RETRO_MODE_640X400:
		rows = 400;
		break;
	case LF_RETRO_MODE_OFF:
	default:
		rows = 0;
		break;
	}
	if (rows > 0) {
		/* Daggerfall's 16:10 grid on a 4:3 picture: pixels 1.2 tall */
		out->target_height = rows;
		out->target_width = rows * 8 / 5;
		out->point = TRUE;
		out->camera_aspect = out->width / out->height;
		return TRUE;
	}
	render_scale = isfinite(render_scale) ? CLAMP(render_scale, 0.25, 1.0) : 1.0;
	out->target_width = MAX((gint)(out->width * (gfloat)render_scale + 0.5f), 1);
	out->target_height = MAX((gint)(out->height * (gfloat)render_scale + 0.5f), 1);
	out->point = FALSE;
	return TRUE;
}

gboolean
lf_a11y_view_needs_target(LfConfig *config)
{
	gint kind;
	gboolean palettize;
	gboolean aspect;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	kind = LF_COLOUR_BLIND_OFF;
	palettize = FALSE;
	aspect = FALSE;
	g_object_get(config, "a11y-colour-blind", &kind, "video-palettize", &palettize,
	             "video-aspect-correct", &aspect, NULL);
	return kind != LF_COLOUR_BLIND_OFF || palettize || aspect;
}
