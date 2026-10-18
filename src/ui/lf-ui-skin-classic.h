/*
 * lf-ui-skin-classic.h - Daggerfall's look: 320x200 pixel art, FNT fonts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 unit U2.7.  Font metrics follow Daggerfall Unity's DaggerfallFont
 * (MIT, Copyright (C) 2009-2023 Daggerfall Workshop); see
 * docs/licenses.org and docs/ui/skins.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SKIN_CLASSIC_H
#define LF_UI_SKIN_CLASSIC_H

#include <glib-object.h>
#include <graylib.h>
#include "lf-types.h"
#include "assets/lf-assets.h"
#include "formats/lf-fnt-file.h"
#include "ui/lf-ui-skin.h"

G_BEGIN_DECLS

/**
 * LF_UI_SKIN_CLASSIC_WIDTH:
 *
 * Width of Daggerfall's native screen; the automatic UI scale is the
 * largest whole factor that fits it (and %LF_UI_SKIN_CLASSIC_HEIGHT)
 * into the window.
 */
#define LF_UI_SKIN_CLASSIC_WIDTH (320)

/**
 * LF_UI_SKIN_CLASSIC_HEIGHT:
 *
 * Height of Daggerfall's native screen.
 */
#define LF_UI_SKIN_CLASSIC_HEIGHT (200)

/**
 * LF_UI_SKIN_CLASSIC_MAX_SCALE:
 *
 * The largest `ui.scale`.
 */
#define LF_UI_SKIN_CLASSIC_MAX_SCALE (16)

/**
 * LF_UI_SKIN_CLASSIC_DEFAULT_FONT:
 *
 * The font used when a font string names none (Daggerfall Unity's
 * DefaultFont).
 */
#define LF_UI_SKIN_CLASSIC_DEFAULT_FONT "FONT0003.FNT"

/**
 * LF_UI_SKIN_ART_FONT_PREFIX:
 *
 * A font id starting with this ("art:FONT0003.FNT") names a classic
 * FNT font that every skin draws as the classic skin does: text written
 * into classic art (a guild's service row, the merchant's "SELL") keeps
 * the art's pixel font in the modern skin too (M7 polish).  The classic
 * skin ignores the prefix.
 */
#define LF_UI_SKIN_ART_FONT_PREFIX "art:"

/**
 * LF_UI_SKIN_ART_FONT:
 *
 * The classic default font with %LF_UI_SKIN_ART_FONT_PREFIX: the font
 * of labels drawn over classic art.
 */
#define LF_UI_SKIN_ART_FONT LF_UI_SKIN_ART_FONT_PREFIX LF_UI_SKIN_CLASSIC_DEFAULT_FONT

/**
 * LF_UI_SKIN_CLASSIC_GLYPH_SPACING:
 *
 * Pixels added after every glyph (classic fonts).
 */
#define LF_UI_SKIN_CLASSIC_GLYPH_SPACING (1)

/**
 * LF_UI_SKIN_CLASSIC_LINE_SPACING:
 *
 * Pixels between two lines of one text.
 */
#define LF_UI_SKIN_CLASSIC_LINE_SPACING (1)

#define LF_TYPE_UI_SKIN_CLASSIC (lf_ui_skin_classic_get_type())

G_DECLARE_FINAL_TYPE(LfUiSkinClassic, lf_ui_skin_classic, LF, UI_SKIN_CLASSIC, GObject)

/**
 * LfUiSkinClassic:
 *
 * The classic #LfUiSkin.
 *
 * - Canvas: the window divided by a whole UI scale (`ui.scale`; 0 picks
 *   the largest factor that fits 320x200), so a 1920x1080 window at
 *   scale 5 is a 384x216 canvas.  Frames anchored to the root's edges
 *   reach the window's edges; classic windows are 320x200 frames
 *   anchored to the centre.  Pixel art is drawn point-filtered at the
 *   whole scale.
 * - Fonts: ARENA2's FONT0000.FNT .. FONT0004.FNT, loaded by
 *   lf_ui_skin_load() (the default %LF_UI_SKIN_CLASSIC_DEFAULT_FONT is
 *   required).  Glyph 0 is ASCII 33; a space is the font's fixed width
 *   minus one; every glyph advances by its width plus
 *   %LF_UI_SKIN_CLASSIC_GLYPH_SPACING; characters without a glyph draw
 *   as '?'.  Text without a colour is Daggerfall's yellow (243, 239,
 *   44) with a brown (93, 77, 12) shadow one pixel down and right.
 *   Glyphs are drawn from one atlas texture per font (a custom glyph
 *   renderer, so measuring needs no graphics context).
 * - Art: every #LfUiTextureSource kind.  IMG files use their own or
 *   their named palette, CIF/RCI frames ART_PAL.COL; palette index 0 is
 *   transparent (as Daggerfall Unity's UI textures).  Decoded images
 *   are cached by lf_ui_texture_source_get_key(); GPU textures upload
 *   on first draw and go with lf_ui_skin_release_gpu().
 *
 * Everything except drawing works without a graphics context.
 */

/**
 * lf_ui_skin_classic_new:
 *
 * Returns: (transfer full): a new, unloaded classic skin (scale 0)
 */
LfUiSkinClassic *
lf_ui_skin_classic_new(void);

/**
 * lf_ui_skin_classic_set_scale:
 * @self: an #LfUiSkinClassic
 * @scale: the whole UI scale, 0 for automatic (clamped to
 *   0..%LF_UI_SKIN_CLASSIC_MAX_SCALE)
 */
void
lf_ui_skin_classic_set_scale(
	LfUiSkinClassic *self,
	gint             scale
);

/**
 * lf_ui_skin_classic_get_scale:
 * @self: an #LfUiSkinClassic
 *
 * Returns: the configured scale (0 = automatic)
 */
gint
lf_ui_skin_classic_get_scale(LfUiSkinClassic *self);

/**
 * lf_ui_skin_classic_compute_scale:
 * @scale: the configured scale, 0 for automatic
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 *
 * Returns: the scale used for that window: the largest whole factor
 *   fitting 320x200 into the window (at least 1), capped by @scale when
 *   positive (an explicit scale never makes the UI larger than the
 *   window; with an unknown window size, 0, @scale is used as is)
 */
gint
lf_ui_skin_classic_compute_scale(
	gint scale,
	gint screen_width,
	gint screen_height
);

/**
 * lf_ui_skin_classic_add_font:
 * @self: an #LfUiSkinClassic
 * @font_id: the font id ("FONT0003.FNT"; matched ignoring case, ".FNT"
 *   may be omitted)
 * @font: the font
 *
 * Registers (or replaces) a font.  lf_ui_skin_load() does this for the
 * five ARENA2 fonts; mods and tests can add their own.
 */
void
lf_ui_skin_classic_add_font(
	LfUiSkinClassic *self,
	const gchar     *font_id,
	LfFntFile       *font
);

/**
 * lf_ui_skin_classic_get_font:
 * @self: an #LfUiSkinClassic
 * @font_id: (nullable): a font id, %NULL for the default font
 *
 * Returns: (transfer none) (nullable): the font, or %NULL when it is not
 *   loaded
 */
LfFntFile *
lf_ui_skin_classic_get_font(
	LfUiSkinClassic *self,
	const gchar     *font_id
);

/**
 * lf_ui_skin_classic_get_font_count:
 * @self: an #LfUiSkinClassic
 *
 * Returns: the number of fonts loaded
 */
guint
lf_ui_skin_classic_get_font_count(LfUiSkinClassic *self);

/**
 * lf_ui_skin_classic_get_char_advance:
 * @self: an #LfUiSkinClassic
 * @font_id: (nullable): a font id, %NULL for the default font
 * @character: a Unicode character
 *
 * Returns: how far @character moves the pen (glyph width plus spacing),
 *   or -1 when the font is not loaded
 */
gint
lf_ui_skin_classic_get_char_advance(
	LfUiSkinClassic *self,
	const gchar     *font_id,
	gunichar         character
);

/**
 * lf_ui_skin_classic_load_image:
 * @self: an #LfUiSkinClassic
 * @source: a texture source (see #LfUiTextureSource); a sub-rectangle
 *   is ignored, the whole image is returned
 * @error: return location for a #GError
 *
 * Decodes (once) the RGBA image of a source.  Needs lf_ui_skin_load()
 * (the asset store) first; no graphics context.  A replacement pack's
 * or mod's `Textures/Img/<FILE>.IMG.png` or
 * `Textures/CifRci/<FILE>_<record>-<frame>.png` is returned instead of
 * the decoded original (lf_assets_load_img_replacement()); it may be
 * larger, while lf_ui_skin_classic_get_image_size() and the
 * `#x,y,w,h` rectangles keep the original's pixels, so a UI pack never
 * moves the layout.
 *
 * Returns: (transfer none) (nullable): the cached image, or %NULL with
 *   %LF_ERROR_INVALID_DATA (bad source), %LF_ERROR_NOT_FOUND (missing
 *   file, record or mod image) or %LF_ERROR_FAILED (not loaded)
 */
GrlImage *
lf_ui_skin_classic_load_image(
	LfUiSkinClassic  *self,
	const gchar      *source,
	GError          **error
);

/**
 * lf_ui_skin_classic_get_image_size:
 * @self: an #LfUiSkinClassic
 * @source: a texture source
 * @width: (out) (optional): width in source pixels (of the
 *   sub-rectangle when one is given)
 * @height: (out) (optional): height in source pixels
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; errors as lf_ui_skin_classic_load_image()
 *   and %LF_ERROR_INVALID_DATA for a sub-rectangle outside the image
 */
gboolean
lf_ui_skin_classic_get_image_size(
	LfUiSkinClassic  *self,
	const gchar      *source,
	guint            *width,
	guint            *height,
	GError          **error
);

/**
 * lf_ui_skin_get_art_skin:
 * @self: an #LfUiSkin
 *
 * M14 (U14.5): the classic skin that decodes @self's art (image sizes,
 * fonts): @self when it is an #LfUiSkinClassic, the embedded one of an
 * #LfUiSkinModern or #LfUiSkinPlus.
 *
 * Returns: (transfer none) (nullable): the classic decoder, %NULL for
 *   other skins
 */
LfUiSkinClassic *
lf_ui_skin_get_art_skin(LfUiSkin *self);

G_END_DECLS

#endif /* LF_UI_SKIN_CLASSIC_H */
