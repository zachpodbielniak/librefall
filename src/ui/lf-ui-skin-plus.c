/*
 * lf-ui-skin-plus.c - the Plus look: native resolution, our own panels
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  The Plus LfUiSkin wraps a modern skin (canvas, text,
 * art decoding) and adds librefall's own art, all generated here at run
 * time from signed distances to a rounded rectangle:
 *
 * - FRAME: a dark body with the theme's rim, a dark keyline, an inner
 *   highlight and four corner studs; drawn around every window's art,
 *   over a soft drop shadow;
 * - PLATE: a light vertical gradient with a bright rim, drawn tinted
 *   by a fill's colour so librefall's own filled windows keep their
 *   colours;
 * - GLOW: the theme's accent fading inwards, clear in the middle; the
 *   hover glow of buttons.
 *
 * The colours come from the active LfUiTheme (ui.theme).  A change
 * drops the uploaded panels on the next pass so they are built again.
 *
 * Panels are nine-sliced: the image's LF_UI_SKIN_PLUS_PANEL_SLICE
 * corners keep a fixed size in virtual units, the edges and centre
 * stretch.  Textures upload on first use inside a drawing pass and are
 * dropped by release_gpu().
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"
#include "ui/lf-ui-theme-private.h"

#include <math.h>
#include <string.h>

/* the corner size of each panel in virtual units */
#define FRAME_CORNER (7.0f)
#define PLATE_CORNER (3.0f)
#define GLOW_CORNER  (5.0f)

/* the glow reaches this far outside a button, virtual units */
#define GLOW_SPREAD  (2.0f)

/* the drop shadow's alpha */
#define SHADOW_ALPHA (0.35f)

/* rounded-rectangle corner radius in panel image pixels */
#define IMAGE_RADIUS (10.0f)

/* the number of panels (LfUiPlusPanel values) */
#define N_PANELS (3)

struct _LfUiSkinPlus {
	GObject         parent_instance;

	LfUiSkinModern *modern;               /* owned: canvas, text, art */
	gfloat          scale;                /* of the current pass */
	gboolean        gpu_ready;            /* a begin() ran since the last release */
	GrlTexture     *textures[N_PANELS];   /* owned, nullable: uploaded panels */
	LfUiTheme       panel_theme;          /* theme those textures were built for */

	/* what the current pass drew (lf_ui_skin_plus_get_pass_counts()) */
	guint           frames;
	guint           plates;
	guint           glows;
};

static void lf_ui_skin_plus_iface_init(LfUiSkinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfUiSkinPlus, lf_ui_skin_plus, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, lf_ui_skin_plus_iface_init))

/* ------------------------------------------------------------------ */
/* the generated art                                                    */

/*
 * rounded_distance:
 * Signed distance (pixels) from pixel centre (@px, @py) to the rounded
 * rectangle filling a @size square with corner @radius: negative inside.
 */
static gfloat
rounded_distance(
	gfloat px,
	gfloat py,
	gfloat size,
	gfloat radius
){
	gfloat half;
	gfloat qx;
	gfloat qy;
	gfloat outside;
	gfloat inside;

	half = size * 0.5f;
	qx = fabsf(px - half) - (half - radius);
	qy = fabsf(py - half) - (half - radius);
	outside = sqrtf(MAX(qx, 0.0f) * MAX(qx, 0.0f) + MAX(qy, 0.0f) * MAX(qy, 0.0f));
	inside = MIN(MAX(qx, qy), 0.0f);
	return outside + inside - radius;
}

/* linear blend of two RGBA colours */
static void
mix(
	const gfloat *a,
	const gfloat *b,
	gfloat        t,
	gfloat       *out
){
	guint k;

	for (k = 0; k < 4; k++)
		out[k] = a[k] + (b[k] - a[k]) * t;
}

/* "over" compositing of @top onto @base (straight alpha) */
static void
over(
	gfloat       *base,
	const gfloat *top
){
	gfloat alpha;
	guint k;

	alpha = top[3] + base[3] * (1.0f - top[3]);
	if (alpha <= 0.0f) {
		base[0] = base[1] = base[2] = base[3] = 0.0f;
		return;
	}
	for (k = 0; k < 3; k++)
		base[k] = (top[k] * top[3] + base[k] * base[3] * (1.0f - top[3])) / alpha;
	base[3] = alpha;
}

/*
 * frame_pixel:
 * The frame from the active theme: body lighter at the top, inner
 * highlight 4..5 px in, a dark keyline 2.5..4 px in, the rim on the
 * outer 2.5 px (brighter at the top), and studs in the corner slices.
 */
static void
frame_pixel(
	gfloat  x,
	gfloat  y,
	gfloat  d,
	gfloat *rgba
){
	const LfUiThemePalette *theme;
	gfloat size;
	gfloat t;
	gfloat c;
	gfloat sx;
	gfloat sy;

	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	size = (gfloat)LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE;
	t = y / size;
	if (d > -2.5f)
		mix(theme->rim_top, theme->rim_bottom, t, rgba);
	else if (d > -4.0f)
		memcpy(rgba, theme->keyline, sizeof(gfloat) * 4);
	else {
		mix(theme->body_top, theme->body_bottom, t, rgba);
		if (d > -5.0f)
			over(rgba, theme->highlight);
	}

	/* a stud in the middle of each corner slice, over the keyline */
	c = (gfloat)LF_UI_SKIN_PLUS_PANEL_SLICE * 0.5f;
	sx = x < size * 0.5f ? c : size - c;
	sy = y < size * 0.5f ? c : size - c;
	if ((x - sx) * (x - sx) + (y - sy) * (y - sy) <= 2.2f * 2.2f)
		memcpy(rgba, theme->stud, sizeof(gfloat) * 4);
}

/* the plate: a light gradient (tinted when drawn) with a bright rim */
static void
plate_pixel(
	gfloat  y,
	gfloat  d,
	gfloat *rgba
){
	const LfUiThemePalette *theme;

	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	if (d > -1.5f)
		memcpy(rgba, theme->plate_edge, sizeof(gfloat) * 4);
	else if (d > -2.5f)
		memcpy(rgba, theme->plate_rim, sizeof(gfloat) * 4);
	else
		mix(theme->plate_top, theme->plate_bottom,
		    y / (gfloat)LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE, rgba);
}

/* the glow: the theme's accent, strongest on the rim, gone 7 px in */
static void
glow_pixel(
	gfloat  d,
	gfloat *rgba
){
	const LfUiThemePalette *theme;
	gfloat t;

	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	rgba[0] = theme->glow[0];
	rgba[1] = theme->glow[1];
	rgba[2] = theme->glow[2];
	t = CLAMP(1.0f + d / 7.0f, 0.0f, 1.0f);
	rgba[3] = 0.85f * t * t;
}

GrlImage *
lf_ui_skin_plus_build_panel_image(LfUiPlusPanel panel)
{
	g_autofree guint8 *pixels = NULL;
	gint size;
	gint x;
	gint y;

	if ((gint)panel < (gint)LF_UI_PLUS_PANEL_FRAME || (gint)panel > (gint)LF_UI_PLUS_PANEL_GLOW)
		return NULL;

	size = LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE;
	pixels = (guint8 *)g_malloc0((gsize)(size * size * 4));
	for (y = 0; y < size; y++) {
		for (x = 0; x < size; x++) {
			gfloat rgba[4];
			gfloat px;
			gfloat py;
			gfloat d;
			gfloat coverage;
			guint8 *out;
			guint k;

			px = (gfloat)x + 0.5f;
			py = (gfloat)y + 0.5f;
			d = rounded_distance(px, py, (gfloat)size, IMAGE_RADIUS);
			/* anti-aliased outer edge: one pixel of coverage */
			coverage = CLAMP(0.5f - d, 0.0f, 1.0f);
			if (coverage <= 0.0f)
				continue;
			switch (panel) {
			case LF_UI_PLUS_PANEL_FRAME:
				frame_pixel(px, py, d, rgba);
				break;
			case LF_UI_PLUS_PANEL_PLATE:
				plate_pixel(py, d, rgba);
				break;
			case LF_UI_PLUS_PANEL_GLOW:
			default:
				glow_pixel(d, rgba);
				break;
			}
			rgba[3] *= coverage;
			out = pixels + (gsize)((y * size + x) * 4);
			for (k = 0; k < 4; k++)
				out[k] = (guint8)(CLAMP(rgba[k], 0.0f, 1.0f) * 255.0f + 0.5f);
		}
	}
	return grl_image_new_from_pixels(size, size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
}

/* ------------------------------------------------------------------ */
/* layout helpers                                                       */

gboolean
lf_ui_skin_plus_is_panel(const LfUiRect *rect)
{
	g_return_val_if_fail(rect != NULL, FALSE);

	return rect->width >= LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH &&
	       rect->height >= LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT;
}

gboolean
lf_ui_skin_plus_is_plate(
	const LfUiRect *rect,
	const gfloat   *color
){
	g_return_val_if_fail(rect != NULL && color != NULL, FALSE);

	return rect->width >= LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH &&
	       rect->height >= LF_UI_SKIN_PLUS_PLATE_MIN_HEIGHT &&
	       color[3] >= LF_UI_SKIN_PLUS_PLATE_MIN_ALPHA;
}

/*
 * lf_ui_skin_plus_nine_slice:
 * Columns: corner, middle, corner (the same for rows); a corner larger
 * than half the side shrinks to half, so a small rectangle shows only
 * corners.
 */
void
lf_ui_skin_plus_nine_slice(
	const LfUiRect *rect,
	gfloat          corner,
	gfloat         *out_rects
){
	gfloat xs[3];
	gfloat ws[3];
	gfloat ys[3];
	gfloat hs[3];
	gfloat cx;
	gfloat cy;
	guint row;
	guint col;

	g_return_if_fail(rect != NULL && out_rects != NULL);

	if (!(corner > 0.0f))
		corner = 0.0f;
	cx = MIN(corner, MAX(rect->width, 0.0f) * 0.5f);
	cy = MIN(corner, MAX(rect->height, 0.0f) * 0.5f);
	xs[0] = rect->x;
	ws[0] = cx;
	xs[1] = rect->x + cx;
	ws[1] = MAX(rect->width - 2.0f * cx, 0.0f);
	xs[2] = rect->x + cx + ws[1];
	ws[2] = cx;
	ys[0] = rect->y;
	hs[0] = cy;
	ys[1] = rect->y + cy;
	hs[1] = MAX(rect->height - 2.0f * cy, 0.0f);
	ys[2] = rect->y + cy + hs[1];
	hs[2] = cy;
	for (row = 0; row < 3; row++) {
		for (col = 0; col < 3; col++) {
			gfloat *r;

			r = out_rects + (row * 3 + col) * 4;
			r[0] = xs[col];
			r[1] = ys[row];
			r[2] = ws[col];
			r[3] = hs[row];
		}
	}
}

/* ------------------------------------------------------------------ */
/* public helpers                                                       */

LfUiSkinPlus *
lf_ui_skin_plus_new(void)
{
	return (LfUiSkinPlus *)g_object_new(LF_TYPE_UI_SKIN_PLUS, NULL);
}

LfUiSkinModern *
lf_ui_skin_plus_get_modern(LfUiSkinPlus *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_PLUS(self), NULL);

	return self->modern;
}

void
lf_ui_skin_plus_set_scale(
	LfUiSkinPlus *self,
	gint          scale
){
	g_return_if_fail(LF_IS_UI_SKIN_PLUS(self));

	lf_ui_skin_modern_set_scale(self->modern, scale);
}

gint
lf_ui_skin_plus_get_scale(LfUiSkinPlus *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_PLUS(self), 0);

	return lf_ui_skin_modern_get_scale(self->modern);
}

void
lf_ui_skin_plus_get_pass_counts(
	LfUiSkinPlus *self,
	guint        *out_frames,
	guint        *out_plates,
	guint        *out_glows
){
	g_return_if_fail(LF_IS_UI_SKIN_PLUS(self));

	if (out_frames != NULL)
		*out_frames = self->frames;
	if (out_plates != NULL)
		*out_plates = self->plates;
	if (out_glows != NULL)
		*out_glows = self->glows;
}

/* the uploaded texture of a panel (inside a pass), NULL when it failed */
static GrlTexture *
panel_texture(
	LfUiSkinPlus  *self,
	LfUiPlusPanel  panel
){
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;

	if (self->textures[panel] != NULL)
		return self->textures[panel];
	image = lf_ui_skin_plus_build_panel_image(panel);
	texture = image != NULL ? grl_texture_new_from_image(image) : NULL;
	if (texture == NULL || !grl_texture_is_valid(texture)) {
		g_clear_object(&texture);
		return NULL;
	}
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_BILINEAR);
	self->textures[panel] = texture;
	return texture;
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
 * lf_ui_skin_plus_draw_panel:
 * The image's grid is (slice, size - 2 slice, slice) pixels; the
 * destination's corners are the panel's corner size in virtual units,
 * both turned into screen pixels by the pass scale.
 */
void
lf_ui_skin_plus_draw_panel(
	LfUiSkinPlus   *self,
	LfUiPlusPanel   panel,
	const LfUiRect *rect,
	const gfloat   *tint
){
	static const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	GrlTexture *texture;
	GrlVector2 origin;
	GrlColor color;
	gfloat dst[36];
	gfloat src_pos[3];
	gfloat src_len[3];
	gfloat corner;
	guint i;

	g_return_if_fail(LF_IS_UI_SKIN_PLUS(self));
	g_return_if_fail(rect != NULL);

	if ((gint)panel < (gint)LF_UI_PLUS_PANEL_FRAME || (gint)panel > (gint)LF_UI_PLUS_PANEL_GLOW)
		return;
	if (!self->gpu_ready || rect->width <= 0.0f || rect->height <= 0.0f)
		return;
	texture = panel_texture(self, panel);
	if (texture == NULL)
		return;

	corner = panel == LF_UI_PLUS_PANEL_FRAME ? FRAME_CORNER :
	         panel == LF_UI_PLUS_PANEL_PLATE ? PLATE_CORNER : GLOW_CORNER;
	lf_ui_skin_plus_nine_slice(rect, corner, dst);
	src_pos[0] = 0.0f;
	src_len[0] = (gfloat)LF_UI_SKIN_PLUS_PANEL_SLICE;
	src_pos[1] = (gfloat)LF_UI_SKIN_PLUS_PANEL_SLICE;
	src_len[1] = (gfloat)(LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE - 2 * LF_UI_SKIN_PLUS_PANEL_SLICE);
	src_pos[2] = (gfloat)(LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE - LF_UI_SKIN_PLUS_PANEL_SLICE);
	src_len[2] = (gfloat)LF_UI_SKIN_PLUS_PANEL_SLICE;
	origin.x = 0.0f;
	origin.y = 0.0f;
	color = to_color(tint != NULL ? tint : white);

	for (i = 0; i < 9; i++) {
		GrlRectangle src;
		GrlRectangle out;
		const gfloat *r;

		r = dst + i * 4;
		if (r[2] <= 0.0f || r[3] <= 0.0f)
			continue;
		src.x = src_pos[i % 3];
		src.y = src_pos[i / 3];
		src.width = src_len[i % 3];
		src.height = src_len[i / 3];
		out.x = r[0] * self->scale;
		out.y = r[1] * self->scale;
		out.width = r[2] * self->scale;
		out.height = r[3] * self->scale;
		grl_draw_texture_pro(texture, &src, &out, &origin, 0.0f, &color);
	}
}

void
lf_ui_skin_plus_draw_highlight(
	LfUiSkinPlus   *self,
	const LfUiRect *rect,
	gboolean        pressed
){
	LfUiRect glow;
	gfloat tint[4];

	g_return_if_fail(LF_IS_UI_SKIN_PLUS(self));
	g_return_if_fail(rect != NULL);

	if (!self->gpu_ready)
		return;
	glow.x = rect->x - GLOW_SPREAD;
	glow.y = rect->y - GLOW_SPREAD;
	glow.width = rect->width + 2.0f * GLOW_SPREAD;
	glow.height = rect->height + 2.0f * GLOW_SPREAD;
	tint[0] = 1.0f;
	tint[1] = 1.0f;
	tint[2] = 1.0f;
	tint[3] = pressed ? 1.0f : 0.7f;
	lf_ui_skin_plus_draw_panel(self, LF_UI_PLUS_PANEL_GLOW, &glow, tint);
	self->glows++;
}

/* ------------------------------------------------------------------ */
/* LfUiSkin                                                             */

static LfUiSkinKind
plus_get_kind(LfUiSkin *skin)
{
	(void)skin;
	return LF_UI_SKIN_KIND_PLUS;
}

static gboolean
plus_load(
	LfUiSkin  *skin,
	LfAssets  *assets,
	GError   **error
){
	LfUiSkinPlus *self;
	g_autoptr(GError) local = NULL;

	self = LF_UI_SKIN_PLUS(skin);
	if (!lf_ui_skin_load(LF_UI_SKIN(self->modern), assets, &local)) {
		g_set_error(error, local->domain, local->code, "plus UI skin: %s", local->message);
		return FALSE;
	}
	return TRUE;
}

static void
plus_release_gpu(LfUiSkin *skin)
{
	LfUiSkinPlus *self;
	guint i;

	self = LF_UI_SKIN_PLUS(skin);
	lf_ui_skin_release_gpu(LF_UI_SKIN(self->modern));
	for (i = 0; i < N_PANELS; i++)
		g_clear_object(&self->textures[i]);
	self->gpu_ready = FALSE;
}

static void
plus_get_canvas(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
){
	lf_ui_skin_get_canvas(LF_UI_SKIN(LF_UI_SKIN_PLUS(skin)->modern), screen_width, screen_height,
	                      out_width, out_height, out_scale);
}

/* a pass: the modern skin's, with this pass's counts reset */
static void
plus_begin(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height
){
	LfUiSkinPlus *self;

	self = LF_UI_SKIN_PLUS(skin);
	/* a theme change rebuilds the panels; the images are generated */
	if (self->panel_theme != lf_ui_theme_get_active()) {
		guint i;

		for (i = 0; i < N_PANELS; i++)
			g_clear_object(&self->textures[i]);
		self->panel_theme = lf_ui_theme_get_active();
	}
	lf_ui_skin_begin(LF_UI_SKIN(self->modern), screen_width, screen_height);
	self->scale = lf_ui_skin_modern_compute_scale(lf_ui_skin_modern_get_scale(self->modern),
	                                              screen_width, screen_height);
	self->gpu_ready = TRUE;
	self->frames = 0;
	self->plates = 0;
	self->glows = 0;
}

static void
plus_end(LfUiSkin *skin)
{
	lf_ui_skin_end(LF_UI_SKIN(LF_UI_SKIN_PLUS(skin)->modern));
}

/*
 * plus_draw_texture:
 * Window art: the shadow, the frame around it, then the art; anything
 * smaller: the art alone.
 */
static void
plus_draw_texture(
	LfUiSkin       *skin,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
){
	LfUiSkinPlus *self;

	self = LF_UI_SKIN_PLUS(skin);
	if (self->gpu_ready && lf_ui_skin_plus_is_panel(rect)) {
		LfUiRect frame;
		GrlRectangle shadow;
		GrlColor dark;
		gfloat alpha;

		alpha = tint != NULL ? CLAMP(tint[3], 0.0f, 1.0f) : 1.0f;
		frame.x = rect->x - LF_UI_SKIN_PLUS_FRAME_BORDER;
		frame.y = rect->y - LF_UI_SKIN_PLUS_FRAME_BORDER;
		frame.width = rect->width + 2.0f * LF_UI_SKIN_PLUS_FRAME_BORDER;
		frame.height = rect->height + 2.0f * LF_UI_SKIN_PLUS_FRAME_BORDER;

		shadow.x = (frame.x + LF_UI_SKIN_PLUS_SHADOW_OFFSET) * self->scale;
		shadow.y = (frame.y + LF_UI_SKIN_PLUS_SHADOW_OFFSET) * self->scale;
		shadow.width = frame.width * self->scale;
		shadow.height = frame.height * self->scale;
		dark.r = 0;
		dark.g = 0;
		dark.b = 0;
		dark.a = (guint8)(SHADOW_ALPHA * alpha * 255.0f + 0.5f);
		grl_draw_rectangle_rounded(&shadow, 0.06f, 4, &dark);
		{
			gfloat frame_tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

			frame_tint[3] = alpha;
			lf_ui_skin_plus_draw_panel(self, LF_UI_PLUS_PANEL_FRAME, &frame, frame_tint);
		}
		self->frames++;
	}
	lf_ui_skin_draw_texture(LF_UI_SKIN(self->modern), source, rect, tint);
}

/* plates for window bodies, flat fills for the rest */
static void
plus_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	LfUiSkinPlus *self;

	self = LF_UI_SKIN_PLUS(skin);
	/* outside a pass (no begin() since the last release) there is no
	 * context to draw into: nothing draws (the classic fill underneath
	 * would reach rlgl without a batch) */
	if (!self->gpu_ready)
		return;
	if (lf_ui_skin_plus_is_plate(rect, color)) {
		lf_ui_skin_plus_draw_panel(self, LF_UI_PLUS_PANEL_PLATE, rect, color);
		self->plates++;
		return;
	}
	lf_ui_skin_draw_fill(LF_UI_SKIN(self->modern), rect, color);
}

/* text: the modern skin's theme font at its text scale */
static void
plus_draw_text(
	LfUiSkin       *skin,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	LfUiSkinPlus *self;

	self = LF_UI_SKIN_PLUS(skin);
	lf_ui_skin_set_text_scale(LF_UI_SKIN(self->modern), lf_ui_skin_get_text_scale(skin));
	lf_ui_skin_draw_text(LF_UI_SKIN(self->modern), font, text, rect, justify, color);
	lf_ui_skin_set_text_scale(LF_UI_SKIN(self->modern), 1.0f);
}

/* measured unscaled: lf_ui_skin_measure_text() applies this skin's scale */
static gboolean
plus_measure_text(
	LfUiSkin    *skin,
	const gchar *font,
	const gchar *text,
	gfloat      *out_width,
	gfloat      *out_height
){
	return lf_ui_skin_measure_text(LF_UI_SKIN(LF_UI_SKIN_PLUS(skin)->modern), font, text,
	                               out_width, out_height);
}

static void
lf_ui_skin_plus_iface_init(LfUiSkinInterface *iface)
{
	iface->get_kind = plus_get_kind;
	iface->load = plus_load;
	iface->release_gpu = plus_release_gpu;
	iface->get_canvas = plus_get_canvas;
	iface->begin = plus_begin;
	iface->end = plus_end;
	iface->draw_texture = plus_draw_texture;
	iface->draw_text = plus_draw_text;
	iface->measure_text = plus_measure_text;
	iface->draw_fill = plus_draw_fill;
}

/* ------------------------------------------------------------------ */
/* GObject                                                              */

static void
lf_ui_skin_plus_dispose(GObject *object)
{
	LfUiSkinPlus *self;
	guint i;

	self = LF_UI_SKIN_PLUS(object);
	for (i = 0; i < N_PANELS; i++)
		g_clear_object(&self->textures[i]);
	g_clear_object(&self->modern);

	G_OBJECT_CLASS(lf_ui_skin_plus_parent_class)->dispose(object);
}

static void
lf_ui_skin_plus_class_init(LfUiSkinPlusClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_skin_plus_dispose;
}

static void
lf_ui_skin_plus_init(LfUiSkinPlus *self)
{
	self->modern = lf_ui_skin_modern_new();
	self->scale = 1.0f;
}
