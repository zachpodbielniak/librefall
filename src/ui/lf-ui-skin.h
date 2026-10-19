/*
 * lf-ui-skin.h - how UI frames look: the classic and modern skins
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); the classic skin is U2.7 (lf-ui-skin-classic.h),
 * the modern skin lf-ui-skin-modern.h.
 * See docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SKIN_H
#define LF_UI_SKIN_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "assets/lf-assets.h"
#include "config/lf-config.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

#define LF_TYPE_UI_SKIN (lf_ui_skin_get_type())

G_DECLARE_INTERFACE(LfUiSkin, lf_ui_skin, LF, UI_SKIN, GObject)

/**
 * LfUiSkinInterface:
 * @parent_iface: the parent interface
 * @get_kind: which #LfUiSkinKind the skin implements
 * @load: loads fonts and art (needs a graphics context for uploads)
 * @release_gpu: frees every GPU resource; @load may run again later
 * @get_canvas: the virtual canvas for a screen size: its size and the
 *   factor from virtual units to screen pixels (`ui.scale`, 0 = auto)
 * @begin: starts drawing a UI pass at the given screen size
 * @end: ends the UI pass
 * @draw_texture: draws a texture source ("classic:FILE.IMG#x,y,w,h",
 *   "cif:FILE.CIF/record/frame", "mod:path.png") into a rectangle with
 *   a tint (RGBA 0..1)
 * @draw_text: draws text with a font id ("FONT0003.FNT" in the classic
 *   skin) at a rectangle with justification and colour
 * @measure_text: measures text in a font, virtual units
 * @draw_fill: fills a rectangle with a colour (frame backgrounds,
 *   status bars)
 *
 * The drawing backend of the UI.  #LfUiFrame subclasses draw only
 * through these calls, so a skin switch (`ui.skin`, at runtime) changes
 * every window and addon at once.  All rectangles are virtual canvas
 * units.
 */
struct _LfUiSkinInterface {
	GTypeInterface parent_iface;

	LfUiSkinKind (*get_kind)     (LfUiSkin        *self);
	gboolean     (*load)         (LfUiSkin        *self,
	                              LfAssets        *assets,
	                              GError         **error);
	void         (*release_gpu)  (LfUiSkin        *self);
	void         (*get_canvas)   (LfUiSkin        *self,
	                              gint             screen_width,
	                              gint             screen_height,
	                              gfloat          *out_width,
	                              gfloat          *out_height,
	                              gfloat          *out_scale);
	void         (*begin)        (LfUiSkin        *self,
	                              gint             screen_width,
	                              gint             screen_height);
	void         (*end)          (LfUiSkin        *self);
	void         (*draw_texture) (LfUiSkin        *self,
	                              const gchar     *source,
	                              const LfUiRect  *rect,
	                              const gfloat    *tint);
	void         (*draw_text)    (LfUiSkin        *self,
	                              const gchar     *font,
	                              const gchar     *text,
	                              const LfUiRect  *rect,
	                              LfUiJustify      justify,
	                              const gfloat    *color);
	gboolean     (*measure_text) (LfUiSkin        *self,
	                              const gchar     *font,
	                              const gchar     *text,
	                              gfloat          *out_width,
	                              gfloat          *out_height);
	void         (*draw_fill)    (LfUiSkin        *self,
	                              const LfUiRect  *rect,
	                              const gfloat    *color);
};

/**
 * LfUiSkin:
 *
 * Interface implemented by the classic skin (Daggerfall's 320x200
 * canvas, FNT fonts through graylib's `grl_font_new_from_image`, IMG and
 * CIF art) and the modern skin (fractional scale, bilinear art, text in
 * libregnum's `LrgTheme` font at native resolution).  Presentation side only; single-threaded.
 */

/**
 * lf_ui_skin_new:
 * @kind: the skin wanted
 * @error: return location for a #GError
 *
 * Creates the built-in skin of @kind (not loaded yet).
 *
 * Returns: (transfer full) (nullable): the skin (#LfUiSkinClassic,
 *   #LfUiSkinModern or, M14, #LfUiSkinPlus), or %NULL with %LF_ERROR_UNSUPPORTED for a value
 *   that is not an #LfUiSkinKind
 */
LfUiSkin *
lf_ui_skin_new(
	LfUiSkinKind   kind,
	GError       **error
);

/**
 * lf_ui_skin_get_kind:
 * @self: an #LfUiSkin
 *
 * Returns: the skin's kind
 */
LfUiSkinKind
lf_ui_skin_get_kind(LfUiSkin *self);

/**
 * lf_ui_skin_load:
 * @self: an #LfUiSkin
 * @assets: the asset store (fonts, palettes, art)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the skin is ready to draw
 */
gboolean
lf_ui_skin_load(
	LfUiSkin  *self,
	LfAssets  *assets,
	GError   **error
);

/**
 * lf_ui_skin_release_gpu:
 * @self: an #LfUiSkin
 */
void
lf_ui_skin_release_gpu(LfUiSkin *self);

/**
 * lf_ui_skin_get_canvas:
 * @self: an #LfUiSkin
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 * @out_width: (out): virtual canvas width
 * @out_height: (out): virtual canvas height
 * @out_scale: (out): screen pixels per virtual unit
 */
void
lf_ui_skin_get_canvas(
	LfUiSkin *self,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
);

/**
 * lf_ui_skin_begin:
 * @self: an #LfUiSkin
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 */
void
lf_ui_skin_begin(
	LfUiSkin *self,
	gint      screen_width,
	gint      screen_height
);

/**
 * lf_ui_skin_end:
 * @self: an #LfUiSkin
 */
void
lf_ui_skin_end(LfUiSkin *self);

/**
 * lf_ui_skin_draw_texture:
 * @self: an #LfUiSkin
 * @source: texture source specification (see #LfUiTexture)
 * @rect: destination rectangle
 * @tint: (array fixed-size=4) (nullable): RGBA tint, %NULL for white
 */
void
lf_ui_skin_draw_texture(
	LfUiSkin       *self,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
);

/**
 * lf_ui_skin_draw_text:
 * @self: an #LfUiSkin
 * @font: (nullable): font id, %NULL for the skin's default font
 * @text: UTF-8 text
 * @rect: destination rectangle
 * @justify: horizontal alignment within @rect
 * @color: (array fixed-size=4) (nullable): RGBA colour, %NULL for the
 *   skin's default
 *
 * Draws text.  M9: a whole string that is an engine string the default
 * #LfL10n's pack translates is drawn translated (lf_l10n_translate()),
 * so labels follow a language switch; lf_ui_skin_measure_text() measures
 * the same text.
 */
void
lf_ui_skin_draw_text(
	LfUiSkin       *self,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
);

/**
 * lf_ui_skin_measure_text:
 * @self: an #LfUiSkin
 * @font: (nullable): font id, %NULL for the default font
 * @text: UTF-8 text
 * @out_width: (out) (optional): width, virtual units
 * @out_height: (out) (optional): height, virtual units
 *
 * Returns: %FALSE when the font is unknown or not loaded
 */
gboolean
lf_ui_skin_measure_text(
	LfUiSkin    *self,
	const gchar *font,
	const gchar *text,
	gfloat      *out_width,
	gfloat      *out_height
);

/**
 * lf_ui_skin_set_text_scale:
 * @self: an #LfUiSkin
 * @scale: the size factor of the text drawn and measured from now on
 *   (1 for the font's own size; clamped to 0.25 .. 4)
 *
 * M8 (U8.4): a separate text size.  #LfUiFontString sets its own
 * text scale around each of its draws and measurements (the HUD's pieces
 * use `ui.hud-text-scale`); both built-in skins scale glyphs, advances
 * and line heights by it, and lf_ui_skin_measure_text() reports scaled
 * sizes.
 */
void
lf_ui_skin_set_text_scale(
	LfUiSkin *self,
	gfloat    scale
);

/**
 * lf_ui_skin_get_text_scale:
 * @self: an #LfUiSkin
 *
 * Returns: the text scale in effect (1 by default)
 */
gfloat
lf_ui_skin_get_text_scale(LfUiSkin *self);

/**
 * lf_ui_skin_draw_fill:
 * @self: an #LfUiSkin
 * @rect: rectangle
 * @color: (array fixed-size=4): RGBA colour
 */
void
lf_ui_skin_draw_fill(
	LfUiSkin       *self,
	const LfUiRect *rect,
	const gfloat   *color
);

/**
 * LF_UI_SKIN_OUTLINE:
 * The high-contrast text outline, canvas units (at least a pixel).
 */
#define LF_UI_SKIN_OUTLINE (0.34f)

/**
 * lf_ui_skin_apply_accessibility:
 * @self: an #LfUiSkin
 * @config: the configuration
 * @screen_width: the screen's width (for the outline's pixel size)
 * @screen_height: the screen's height
 *
 * M14 (U14.8): takes a11y.high-contrast and a11y.colour-blind for the
 * draws that follow.  #LfUiManager calls it before every UI pass, so
 * both skins (and any later one: it is done in the interface's dispatch)
 * draw text and fills through it: under high contrast text is drawn at
 * full brightness (lf_a11y_high_contrast_text()) with a black outline of
 * %LF_UI_SKIN_OUTLINE units, fills as lf_a11y_high_contrast_fill(); a
 * colour-blind filter then recolours both (its CPU reference, the same
 * arithmetic as the 3D view's shader).  Textures are drawn unchanged unless
 * a11y.colour-blind-textures is on (lf_ui_skin_get_texture_filter()).
 */
void
lf_ui_skin_apply_accessibility(
	LfUiSkin *self,
	LfConfig *config,
	gint      screen_width,
	gint      screen_height
);

/**
 * lf_ui_skin_get_texture_filter: (skip)
 * @serial: (out) (optional): a counter that moves whenever the filter
 *   (or its absence) changes
 *
 * Gaps (G10): the filter the UI's textures are recoloured by
 * (a11y.colour-blind-textures with a11y.colour-blind on), %NULL for
 * none.  The skins that upload textures (the classic art) drop them when
 * @serial moves and filter the copy they upload.
 *
 * Returns: (transfer none) (nullable): the filter
 */
LrgColorblindFilter *
lf_ui_skin_get_texture_filter(guint *serial);

/**
 * lf_ui_skin_get_high_contrast:
 * @self: an #LfUiSkin
 *
 * Returns: whether the last lf_ui_skin_apply_accessibility() turned high
 *   contrast on
 */
gboolean
lf_ui_skin_get_high_contrast(LfUiSkin *self);

/**
 * lf_ui_skin_filter_color:
 * @self: an #LfUiSkin
 * @text: whether the colour is a text colour (else a fill's)
 * @in: (array fixed-size=4): an RGBA colour
 * @out: (out caller-allocates) (array fixed-size=4): the colour drawn
 *
 * The colour lf_ui_skin_draw_text() or lf_ui_skin_draw_fill() draws for
 * @in under the skin's accessibility state.
 *
 * Returns: %TRUE when the state changes colours (@out may then differ)
 */
gboolean
lf_ui_skin_filter_color(
	LfUiSkin     *self,
	gboolean      text,
	const gfloat *in,
	gfloat       *out
);

G_END_DECLS

#endif /* LF_UI_SKIN_H */
