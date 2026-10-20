/*
 * lf-ui-skin-modern.h - the modern look: smooth scaling, vector-style text
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The `ui.skin=modern` LfUiSkin.  Same frame layouts as the classic
 * skin, drawn at the window's native resolution: a fractional UI
 * scale, bilinear art and text rendered through libregnum's default
 * LrgTheme (font, sizes, colours) at screen size.  See
 * docs/ui/skins.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SKIN_MODERN_H
#define LF_UI_SKIN_MODERN_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-skin.h"
#include "ui/lf-ui-skin-classic.h"

G_BEGIN_DECLS

/**
 * LF_UI_SKIN_MODERN_MIN_SCALE:
 *
 * The smallest automatic UI scale (windows narrower than the 320x200
 * canvas shrink it down to this).
 */
#define LF_UI_SKIN_MODERN_MIN_SCALE (0.25f)

/**
 * LF_UI_SKIN_MODERN_REF_HEIGHT:
 *
 * Automatic scale holds one virtual unit at the pixel size it has when
 * a 320x200 layout fills a window this many pixels tall (1280x720 is
 * 720 / 200 = 3.6).  A taller window keeps that pixel size, so the
 * canvas grows instead of stretching one 720p composition across it.
 */
#define LF_UI_SKIN_MODERN_REF_HEIGHT (720)

/**
 * LF_UI_SKIN_MODERN_DEFAULT_FONT_SIZE:
 *
 * Text height, in virtual units, used when no classic font is loaded to
 * take the size from.
 */
#define LF_UI_SKIN_MODERN_DEFAULT_FONT_SIZE (8.0f)

/**
 * LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR:
 *
 * The theme font names ("small", "normal", "large") take libregnum's
 * theme sizes, which are pixels at a 640x400 reference canvas: the
 * virtual size is the theme size divided by this.
 */
#define LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR (2.0f)

/**
 * LF_UI_SKIN_MODERN_LINE_SPACING:
 *
 * Virtual units between two lines of one text.
 */
#define LF_UI_SKIN_MODERN_LINE_SPACING (1.0f)

#define LF_TYPE_UI_SKIN_MODERN (lf_ui_skin_modern_get_type())

G_DECLARE_FINAL_TYPE(LfUiSkinModern, lf_ui_skin_modern, LF, UI_SKIN_MODERN, GObject)

/**
 * LfUiSkinModern:
 *
 * The modern #LfUiSkin.
 *
 * - Canvas: the window divided by a fractional UI scale.  A positive
 *   `ui.scale` is that many pixels per virtual unit, capped so a
 *   320x200 window still fits.  Scale 0 holds the pixel size of a
 *   1280x720 window (%LF_UI_SKIN_MODERN_REF_HEIGHT / 200), so a
 *   2560x1440 window is a larger canvas, not the same layout stretched.
 * - Art: every #LfUiTextureSource kind, decoded exactly as the classic
 *   skin does (an embedded #LfUiSkinClassic) but filtered bilinearly at
 *   the fractional scale.
 * - Text: libregnum's default theme font (raylib's built-in font when
 *   the theme sets none), rendered at screen size.  Classic font ids
 *   ("FONT0003.FNT") keep the classic font's height, so layouts match
 *   the classic skin; the theme font names "small", "normal" and
 *   "large" use the theme sizes (see
 *   %LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR); %NULL and unknown ids use
 *   the classic default font's height.  Text without a colour uses the theme's text
 *   colour with a soft dark shadow.  Until the first drawing pass (no
 *   graphics context yet) text is measured with the classic glyph
 *   metrics scaled to the size, so layout works headless.
 * - Fills: as given.
 *
 * Loading needs the ARENA2 fonts and art (as the classic skin).
 */

/**
 * lf_ui_skin_modern_new:
 *
 * Returns: (transfer full): a new, unloaded modern skin (scale 0)
 */
LfUiSkinModern *
lf_ui_skin_modern_new(void);

/**
 * lf_ui_skin_modern_set_scale:
 * @self: an #LfUiSkinModern
 * @scale: a fixed UI scale, 0 for automatic (clamped to
 *   0..%LF_UI_SKIN_CLASSIC_MAX_SCALE)
 */
void
lf_ui_skin_modern_set_scale(
	LfUiSkinModern *self,
	gint            scale
);

/**
 * lf_ui_skin_modern_get_scale:
 * @self: an #LfUiSkinModern
 *
 * Returns: the configured scale (0 = automatic)
 */
gint
lf_ui_skin_modern_get_scale(LfUiSkinModern *self);

/**
 * lf_ui_skin_modern_compute_scale:
 * @scale: the configured scale, 0 for automatic
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 *
 * Returns: the scale used for that window.  Automatic (@scale 0) is
 *   %LF_UI_SKIN_MODERN_REF_HEIGHT / 200, capped by the largest factor
 *   that still fits 320x200 (and by %LF_UI_SKIN_MODERN_MIN_SCALE).  A
 *   positive @scale is that many pixels per unit, also capped so
 *   320x200 fits (itself for an empty window; 1 when automatic and the
 *   window is empty)
 */
gfloat
lf_ui_skin_modern_compute_scale(
	gint scale,
	gint screen_width,
	gint screen_height
);

/**
 * lf_ui_skin_modern_get_font_size:
 * @self: an #LfUiSkinModern
 * @font_id: (nullable): a font id, %NULL for the default font
 *
 * The text height of a font id, in virtual units (see
 * #LfUiSkinModern).
 *
 * Returns: the size; unknown ids (and classic ids whose font is not
 *   loaded) get the default font's size
 */
gfloat
lf_ui_skin_modern_get_font_size(
	LfUiSkinModern *self,
	const gchar    *font_id
);

/**
 * lf_ui_skin_modern_get_classic:
 * @self: an #LfUiSkinModern
 *
 * The embedded classic skin that decodes the art and holds the classic
 * fonts (mods can add fonts to it).
 *
 * Returns: (transfer none): the classic skin
 */
LfUiSkinClassic *
lf_ui_skin_modern_get_classic(LfUiSkinModern *self);

G_END_DECLS

#endif /* LF_UI_SKIN_MODERN_H */
