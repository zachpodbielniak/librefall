/*
 * lf-ui-skin-modern.c - the modern look: smooth scaling, theme text
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The modern LfUiSkin.  Art and fills go through an embedded classic
 * skin driven at a fractional scale with bilinear filtering (one
 * decoder for both skins); text is drawn with libregnum's default
 * LrgTheme font at screen resolution.  The font needs a graphics
 * context, so it is picked up on the first begin(); until then text is
 * measured with the classic glyph metrics scaled to the wanted size.
 * Font ids with LF_UI_SKIN_ART_FONT_PREFIX (text written into classic
 * art) go to the embedded classic skin's FNT fonts (M7 polish).
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"
#include "ui/lf-ui-theme-private.h"

#include <libregnum.h>
#include <string.h>

/* shadow of text without an explicit colour: black, this much alpha */
#define LF_UI_MODERN_SHADOW_ALPHA (0.6f)

/* raylib's convention: glyph spacing is a tenth of the font size */
#define LF_UI_MODERN_SPACING_FACTOR (0.1f)

struct _LfUiSkinModern {
	GObject          parent_instance;

	LfUiSkinClassic *classic;      /* owned: art, classic fonts */
	gint             scale_setting;
	gfloat           scale;        /* of the current pass */
	GrlFont         *builtin_font; /* owned, nullable: raylib's font */
	gboolean         gpu_ready;    /* a begin() ran since the last release */
};

static void lf_ui_skin_modern_iface_init(LfUiSkinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfUiSkinModern, lf_ui_skin_modern, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, lf_ui_skin_modern_iface_init))

/* --- fonts --- */

/* "small", "normal", "large": the theme size; else -1 */
static gfloat
theme_font_size(const gchar *font_id)
{
	LrgTheme *theme;

	theme = lrg_theme_get_default();
	if (g_ascii_strcasecmp(font_id, "small") == 0)
		return lrg_theme_get_font_size_small(theme) / LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR;
	if (g_ascii_strcasecmp(font_id, "normal") == 0)
		return lrg_theme_get_font_size_normal(theme) / LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR;
	if (g_ascii_strcasecmp(font_id, "large") == 0)
		return lrg_theme_get_font_size_large(theme) / LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR;
	return -1.0f;
}

/*
 * the classic font id whose metrics stand in for @font_id before the
 * theme font is usable: classic ids map to themselves, everything else
 * to the default font (NULL)
 */
static const gchar *
metrics_font_id(const gchar *font_id)
{
	if (font_id == NULL || theme_font_size(font_id) > 0.0f)
		return NULL;
	return font_id;
}

/* the font text is drawn with (needs a graphics context) */
static GrlFont *
draw_font(LfUiSkinModern *self)
{
	GrlFont *font;

	font = lrg_theme_get_default_font(lrg_theme_get_default());
	if (font != NULL)
		return font;
	if (self->builtin_font == NULL)
		self->builtin_font = grl_font_new_default();
	return self->builtin_font;
}

/* --- public helpers --- */

LfUiSkinModern *
lf_ui_skin_modern_new(void)
{
	return (LfUiSkinModern *)g_object_new(LF_TYPE_UI_SKIN_MODERN, NULL);
}

void
lf_ui_skin_modern_set_scale(
	LfUiSkinModern *self,
	gint            scale
){
	g_return_if_fail(LF_IS_UI_SKIN_MODERN(self));

	self->scale_setting = CLAMP(scale, 0, LF_UI_SKIN_CLASSIC_MAX_SCALE);
}

gint
lf_ui_skin_modern_get_scale(LfUiSkinModern *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_MODERN(self), 0);

	return self->scale_setting;
}

gfloat
lf_ui_skin_modern_compute_scale(
	gint scale,
	gint screen_width,
	gint screen_height
){
	gfloat fit;

	gfloat held;

	if (screen_width <= 0 || screen_height <= 0)
		return scale > 0 ? (gfloat)MIN(scale, LF_UI_SKIN_CLASSIC_MAX_SCALE) : 1.0f;
	/* 320x200 must still fit: an explicit scale is an upper bound on that
	 * fit, as the classic skin's (M7, the render lane's finding) */
	fit = MIN((gfloat)screen_width / (gfloat)LF_UI_SKIN_CLASSIC_WIDTH,
	          (gfloat)screen_height / (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT);
	fit = CLAMP(fit, LF_UI_SKIN_MODERN_MIN_SCALE, (gfloat)LF_UI_SKIN_CLASSIC_MAX_SCALE);
	if (scale > 0)
		return MIN((gfloat)MIN(scale, LF_UI_SKIN_CLASSIC_MAX_SCALE), fit);
	/* automatic: the pixel size of a 1280x720 window, so a larger window
	 * grows the canvas instead of stretching one composition */
	held = (gfloat)LF_UI_SKIN_MODERN_REF_HEIGHT / (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT;
	held = CLAMP(held, LF_UI_SKIN_MODERN_MIN_SCALE, (gfloat)LF_UI_SKIN_CLASSIC_MAX_SCALE);
	return MIN(held, fit);
}

/*
 * lf_ui_skin_modern_get_font_size:
 * Theme names first, then classic ids (their FNT height); NULL and
 * unknown ids take the classic default font's height (as the classic
 * skin draws unknown ids in its default font), or
 * LF_UI_SKIN_MODERN_DEFAULT_FONT_SIZE when that is not loaded.
 */
gfloat
lf_ui_skin_modern_get_font_size(
	LfUiSkinModern *self,
	const gchar    *font_id
){
	LfFntFile *fnt;
	gfloat size;

	g_return_val_if_fail(LF_IS_UI_SKIN_MODERN(self), -1.0f);

	if (font_id != NULL) {
		size = theme_font_size(font_id);
		if (size > 0.0f)
			return size;
	}
	fnt = lf_ui_skin_classic_get_font(self->classic, font_id);
	if (fnt == NULL)
		fnt = lf_ui_skin_classic_get_font(self->classic, NULL);
	if (fnt != NULL && lf_fnt_file_get_fixed_height(fnt) > 0)
		return (gfloat)lf_fnt_file_get_fixed_height(fnt);
	return LF_UI_SKIN_MODERN_DEFAULT_FONT_SIZE;
}

LfUiSkinClassic *
lf_ui_skin_modern_get_classic(LfUiSkinModern *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_MODERN(self), NULL);

	return self->classic;
}

/* --- LfUiSkin --- */

static LfUiSkinKind
modern_get_kind(LfUiSkin *skin)
{
	(void)skin;
	return LF_UI_SKIN_KIND_MODERN;
}

/* the classic loader brings fonts (sizes, headless metrics) and art */
static gboolean
modern_load(
	LfUiSkin  *skin,
	LfAssets  *assets,
	GError   **error
){
	LfUiSkinModern *self;
	g_autoptr(GError) local = NULL;

	self = LF_UI_SKIN_MODERN(skin);
	if (!lf_ui_skin_load(LF_UI_SKIN(self->classic), assets, &local)) {
		g_set_error(error, local->domain, local->code, "modern UI skin: %s",
		            local->message);
		return FALSE;
	}
	return TRUE;
}

static void
modern_release_gpu(LfUiSkin *skin)
{
	LfUiSkinModern *self;

	self = LF_UI_SKIN_MODERN(skin);
	lf_ui_skin_release_gpu(LF_UI_SKIN(self->classic));
	g_clear_object(&self->builtin_font);
	self->gpu_ready = FALSE;
}

static void
modern_get_canvas(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
){
	LfUiSkinModern *self;
	gfloat scale;

	self = LF_UI_SKIN_MODERN(skin);
	if (screen_width <= 0 || screen_height <= 0) {
		*out_width = (gfloat)LF_UI_SKIN_CLASSIC_WIDTH;
		*out_height = (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT;
		*out_scale = 1.0f;
		return;
	}
	scale = lf_ui_skin_modern_compute_scale(self->scale_setting, screen_width, screen_height);
	*out_width = (gfloat)screen_width / scale;
	*out_height = (gfloat)screen_height / scale;
	*out_scale = scale;
}

/* begin() only runs inside a drawing pass, so the font may load now */
static void
modern_begin(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height
){
	LfUiSkinModern *self;

	self = LF_UI_SKIN_MODERN(skin);
	self->scale = lf_ui_skin_modern_compute_scale(self->scale_setting,
	                                              screen_width, screen_height);
	lf_ui_skin_classic_begin_pass(self->classic, self->scale);
	self->gpu_ready = TRUE;
}

static void
modern_end(LfUiSkin *skin)
{
	(void)skin;
}

static void
modern_draw_texture(
	LfUiSkin       *skin,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
){
	lf_ui_skin_draw_texture(LF_UI_SKIN(LF_UI_SKIN_MODERN(skin)->classic), source, rect, tint);
}

static void
modern_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	lf_ui_skin_draw_fill(LF_UI_SKIN(LF_UI_SKIN_MODERN(skin)->classic), rect, color);
}

/*
 * line_width:
 * One line's width in virtual units: the theme font once a pass ran,
 * else the classic metrics scaled from the classic font's height to
 * @size.  FALSE when neither is available.
 */
static gboolean
line_width(
	LfUiSkinModern *self,
	const gchar    *font_id,
	const gchar    *line,
	gfloat          size,
	gfloat         *out_width
){
	const gchar *classic_id;
	LfFntFile *fnt;
	gfloat width;
	gfloat height;

	if (*line == '\0') {
		*out_width = 0.0f;
		return TRUE;
	}
	if (self->gpu_ready) {
		g_autoptr(GrlVector2) measured = NULL;
		GrlFont *font;

		font = draw_font(self);
		if (font != NULL && grl_font_is_valid(font)) {
			measured = grl_font_measure_text(font, line, size,
			                                 size * LF_UI_MODERN_SPACING_FACTOR);
			if (measured != NULL) {
				*out_width = measured->x;
				return TRUE;
			}
		}
	}

	classic_id = metrics_font_id(font_id);
	fnt = lf_ui_skin_classic_get_font(self->classic, classic_id);
	if (fnt == NULL) {
		classic_id = NULL;
		fnt = lf_ui_skin_classic_get_font(self->classic, NULL);
	}
	if (fnt == NULL || lf_fnt_file_get_fixed_height(fnt) == 0)
		return FALSE;
	if (!lf_ui_skin_measure_text(LF_UI_SKIN(self->classic), classic_id, line, &width, &height))
		return FALSE;
	*out_width = width * size / (gfloat)lf_fnt_file_get_fixed_height(fnt);
	return TRUE;
}

/* width: the widest line; height: lines times the size plus spacing */
static gboolean
modern_measure_text(
	LfUiSkin    *skin,
	const gchar *font_id,
	const gchar *text,
	gfloat      *out_width,
	gfloat      *out_height
){
	LfUiSkinModern *self;
	g_auto(GStrv) lines = NULL;
	gfloat size;
	gfloat widest;
	guint count;
	guint i;

	self = LF_UI_SKIN_MODERN(skin);
	/* text of the art: measured as the classic skin draws it */
	if (font_id != NULL && g_str_has_prefix(font_id, LF_UI_SKIN_ART_FONT_PREFIX))
		return lf_ui_skin_measure_text(LF_UI_SKIN(self->classic), font_id, text, out_width,
		                               out_height);
	size = lf_ui_skin_modern_get_font_size(self, font_id);
	if (size <= 0.0f)
		return FALSE;

	lines = g_strsplit(text, "\n", -1);
	count = g_strv_length(lines);
	if (count == 0)
		count = 1;
	widest = 0.0f;
	for (i = 0; lines[i] != NULL; i++) {
		gfloat width;

		if (!line_width(self, font_id, lines[i], size, &width))
			return FALSE;
		widest = MAX(widest, width);
	}
	*out_width = widest;
	*out_height = (gfloat)count * size + (gfloat)(count - 1) * LF_UI_SKIN_MODERN_LINE_SPACING;
	return TRUE;
}

/* RGBA 0..1 to a graylib colour */
static GrlColor
to_color(const gfloat *rgba)
{
	GrlColor color;

	color.r = (guint8)(CLAMP(rgba[0], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.g = (guint8)(CLAMP(rgba[1], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.b = (guint8)(CLAMP(rgba[2], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.a = (guint8)(CLAMP(rgba[3], 0.0f, 1.0f) * 255.0f + 0.5f);
	return color;
}

/*
 * modern_draw_text:
 * Lines split at '\n', each justified inside @rect in virtual units and
 * drawn at screen size (size times the pass scale) so text stays sharp.
 * Without an explicit colour: the theme's text colour over a shadow one
 * screen pixel down and right.
 */
static void
modern_draw_text(
	LfUiSkin       *skin,
	const gchar    *font_id,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	LfUiSkinModern *self;
	const LfUiThemePalette *theme;
	g_auto(GStrv) lines = NULL;
	GrlFont *font;
	GrlColor fg;
	GrlColor shadow;
	gfloat size;
	gfloat screen_size;
	gfloat y;
	guint i;

	self = LF_UI_SKIN_MODERN(skin);
	if (!self->gpu_ready)
		return;  /* outside a drawing pass there is no context */
	/* M7 polish: text written into classic art keeps the art's FNT font
	 * (the embedded classic skin draws it at this pass's scale) */
	if (font_id != NULL && g_str_has_prefix(font_id, LF_UI_SKIN_ART_FONT_PREFIX)) {
		/* M8: the classic skin draws with this skin's text scale */
		lf_ui_skin_set_text_scale(LF_UI_SKIN(self->classic), lf_ui_skin_get_text_scale(skin));
		lf_ui_skin_draw_text(LF_UI_SKIN(self->classic), font_id, text, rect, justify, color);
		lf_ui_skin_set_text_scale(LF_UI_SKIN(self->classic), 1.0f);
		return;
	}
	size = lf_ui_skin_modern_get_font_size(self, font_id);
	if (size <= 0.0f)
		return;
	/* M8 (U8.4): a separate text size (lf_ui_skin_set_text_scale()) */
	size *= lf_ui_skin_get_text_scale(skin);
	font = draw_font(self);
	if (font == NULL || !grl_font_is_valid(font))
		return;

	if (color != NULL) {
		fg = to_color(color);
	} else {
		/* ui.theme, not the process-wide LrgTheme: a theme switch must
		 * not repaint every other libregnum widget */
		theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
		fg = to_color(theme->text);
	}
	shadow.r = 0;
	shadow.g = 0;
	shadow.b = 0;
	shadow.a = (guint8)((gfloat)fg.a * LF_UI_MODERN_SHADOW_ALPHA);

	screen_size = size * self->scale;
	lines = g_strsplit(text, "\n", -1);
	y = rect->y;
	for (i = 0; lines[i] != NULL; i++) {
		GrlVector2 pos;
		gfloat width;
		gfloat x;

		if (!line_width(self, font_id, lines[i], size, &width))
			width = 0.0f;
		x = rect->x;
		if (justify == LF_UI_JUSTIFY_CENTER)
			x = rect->x + (rect->width - width) * 0.5f;
		else if (justify == LF_UI_JUSTIFY_RIGHT)
			x = rect->x + rect->width - width;

		if (lines[i][0] != '\0') {
			pos.x = x * self->scale + 1.0f;
			pos.y = y * self->scale + 1.0f;
			if (color == NULL)
				grl_draw_text_ex(font, lines[i], &pos, screen_size,
				                 screen_size * LF_UI_MODERN_SPACING_FACTOR, &shadow);
			pos.x -= 1.0f;
			pos.y -= 1.0f;
			grl_draw_text_ex(font, lines[i], &pos, screen_size,
			                 screen_size * LF_UI_MODERN_SPACING_FACTOR, &fg);
		}
		y += size + LF_UI_SKIN_MODERN_LINE_SPACING * lf_ui_skin_get_text_scale(skin);
	}
}

static void
lf_ui_skin_modern_iface_init(LfUiSkinInterface *iface)
{
	iface->get_kind = modern_get_kind;
	iface->load = modern_load;
	iface->release_gpu = modern_release_gpu;
	iface->get_canvas = modern_get_canvas;
	iface->begin = modern_begin;
	iface->end = modern_end;
	iface->draw_texture = modern_draw_texture;
	iface->draw_text = modern_draw_text;
	iface->measure_text = modern_measure_text;
	iface->draw_fill = modern_draw_fill;
}

/* --- GObject --- */

static void
lf_ui_skin_modern_dispose(GObject *object)
{
	LfUiSkinModern *self;

	self = LF_UI_SKIN_MODERN(object);
	g_clear_object(&self->builtin_font);
	g_clear_object(&self->classic);

	G_OBJECT_CLASS(lf_ui_skin_modern_parent_class)->dispose(object);
}

static void
lf_ui_skin_modern_class_init(LfUiSkinModernClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_skin_modern_dispose;
}

static void
lf_ui_skin_modern_init(LfUiSkinModern *self)
{
	self->classic = lf_ui_skin_classic_new();
	lf_ui_skin_classic_set_smooth(self->classic, TRUE);
	self->scale = 1.0f;
}
