/*
 * lf-ui-skin-plus.h - the Plus look: native resolution, our own panels
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5): the `ui.skin=plus` LfUiSkin.  The modern skin's canvas
 * and text (an embedded #LfUiSkinModern) with librefall's own procedural
 * art on top: nine-slice frames and drop shadows around every window's
 * art, nine-slice plates for librefall's own filled windows, and a hover
 * glow on every button.  No Bethesda or Daggerfall Unity art is shipped:
 * every panel image is generated at run time.  See docs/ui/skins.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SKIN_PLUS_H
#define LF_UI_SKIN_PLUS_H

#include <glib-object.h>
#include <graylib.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "ui/lf-ui-skin.h"
#include "ui/lf-ui-skin-modern.h"

G_BEGIN_DECLS

/**
 * LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH:
 *
 * Art at least this wide (virtual units) and
 * %LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT high is a window: it gets a frame
 * and a shadow.  Smaller art (icons, buttons, the paper doll) is drawn
 * as the modern skin draws it.
 */
#define LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH (140.0f)

/**
 * LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT:
 *
 * See %LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH.
 */
#define LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT (70.0f)

/**
 * LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH:
 *
 * Fills at least this wide, %LF_UI_SKIN_PLUS_PLATE_MIN_HEIGHT high and
 * %LF_UI_SKIN_PLUS_PLATE_MIN_ALPHA opaque are plates (window bodies,
 * list panes); smaller or fainter fills (bars, rules, selections) stay
 * flat.
 */
#define LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH (40.0f)

/**
 * LF_UI_SKIN_PLUS_PLATE_MIN_HEIGHT:
 *
 * See %LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH.
 */
#define LF_UI_SKIN_PLUS_PLATE_MIN_HEIGHT (16.0f)

/**
 * LF_UI_SKIN_PLUS_PLATE_MIN_ALPHA:
 *
 * See %LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH.
 */
#define LF_UI_SKIN_PLUS_PLATE_MIN_ALPHA (0.5f)

/**
 * LF_UI_SKIN_PLUS_FRAME_BORDER:
 *
 * Virtual units the frame reaches outside a window's art.
 */
#define LF_UI_SKIN_PLUS_FRAME_BORDER (5.0f)

/**
 * LF_UI_SKIN_PLUS_SHADOW_OFFSET:
 *
 * Virtual units the drop shadow is offset down and right.
 */
#define LF_UI_SKIN_PLUS_SHADOW_OFFSET (3.0f)

/**
 * LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE:
 *
 * Pixel size of the generated (square) panel images.
 */
#define LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE (48)

/**
 * LF_UI_SKIN_PLUS_PANEL_SLICE:
 *
 * Pixel size of a corner of a panel image's nine-slice grid.
 */
#define LF_UI_SKIN_PLUS_PANEL_SLICE (16)

#define LF_TYPE_UI_SKIN_PLUS (lf_ui_skin_plus_get_type())

G_DECLARE_FINAL_TYPE(LfUiSkinPlus, lf_ui_skin_plus, LF, UI_SKIN_PLUS, GObject)

/**
 * LfUiSkinPlus:
 *
 * The Plus #LfUiSkin (M14, U14.5).
 *
 * - Canvas, text and art decoding: the embedded #LfUiSkinModern's (a
 *   fractional scale at the window's native resolution, the theme font).
 * - Window art (lf_ui_skin_plus_is_panel()): a drop shadow and a
 *   %LF_UI_PLUS_PANEL_FRAME nine-slice frame %LF_UI_SKIN_PLUS_FRAME_BORDER
 *   units around it, then the art itself (the player's own Daggerfall
 *   art: its controls' labels are painted into it).
 * - Fills (lf_ui_skin_plus_is_plate()): %LF_UI_PLUS_PANEL_PLATE plates
 *   tinted by the fill's colour, so librefall's own windows keep their
 *   colours with a gradient body and a rim; small fills stay flat.
 * - Buttons: lf_ui_skin_plus_draw_highlight() under the pointer
 *   (#LfUiButton calls it for buttons without their own highlight art).
 *
 * Every panel image comes from lf_ui_skin_plus_build_panel_image().
 * Loading needs what the modern skin needs (the ARENA2 fonts and art).
 */

/**
 * lf_ui_skin_plus_new:
 *
 * Returns: (transfer full): a new, unloaded Plus skin (scale 0)
 */
LfUiSkinPlus *
lf_ui_skin_plus_new(void);

/**
 * lf_ui_skin_plus_get_modern:
 * @self: an #LfUiSkinPlus
 *
 * Returns: (transfer none): the embedded modern skin (text, canvas, art)
 */
LfUiSkinModern *
lf_ui_skin_plus_get_modern(LfUiSkinPlus *self);

/**
 * lf_ui_skin_plus_set_scale:
 * @self: an #LfUiSkinPlus
 * @scale: a fixed UI scale, 0 for automatic (as
 *   lf_ui_skin_modern_set_scale())
 */
void
lf_ui_skin_plus_set_scale(
	LfUiSkinPlus *self,
	gint          scale
);

/**
 * lf_ui_skin_plus_get_scale:
 * @self: an #LfUiSkinPlus
 *
 * Returns: the configured scale (0 = automatic)
 */
gint
lf_ui_skin_plus_get_scale(LfUiSkinPlus *self);

/**
 * lf_ui_skin_plus_is_panel:
 * @rect: where art is drawn, virtual units
 *
 * Returns: %TRUE when art drawn into @rect is a window (it gets the
 *   frame and the shadow): at least %LF_UI_SKIN_PLUS_PANEL_MIN_WIDTH x
 *   %LF_UI_SKIN_PLUS_PANEL_MIN_HEIGHT
 */
gboolean
lf_ui_skin_plus_is_panel(const LfUiRect *rect);

/**
 * lf_ui_skin_plus_is_plate:
 * @rect: the fill's rectangle, virtual units
 * @color: (array fixed-size=4): its RGBA colour
 *
 * Returns: %TRUE when the fill is drawn as a plate (see
 *   %LF_UI_SKIN_PLUS_PLATE_MIN_WIDTH)
 */
gboolean
lf_ui_skin_plus_is_plate(
	const LfUiRect *rect,
	const gfloat   *color
);

/**
 * lf_ui_skin_plus_nine_slice:
 * @rect: the destination rectangle
 * @corner: the corners' size in the units of @rect (clamped to half the
 *   rectangle's smaller side, at least 0)
 * @out_rects: (array fixed-size=36) (out caller-allocates): nine
 *   rectangles as x, y, width, height: top-left, top, top-right, left,
 *   centre, right, bottom-left, bottom, bottom-right
 *
 * The destination grid of a nine-slice draw: corners keep their size,
 * edges stretch along one axis, the centre along both.
 */
void
lf_ui_skin_plus_nine_slice(
	const LfUiRect *rect,
	gfloat          corner,
	gfloat         *out_rects
);

/**
 * lf_ui_skin_plus_build_panel_image:
 * @panel: which panel
 *
 * Generates a panel's %LF_UI_SKIN_PLUS_PANEL_IMAGE_SIZE square RGBA
 * image (CPU only, no graphics context needed): a rounded rectangle
 * with the panel's rim, body and corner studs, laid out for a
 * %LF_UI_SKIN_PLUS_PANEL_SLICE nine-slice grid.
 *
 * Returns: (transfer full) (nullable): the image, %NULL for a value that
 *   is not an #LfUiPlusPanel
 */
GrlImage *
lf_ui_skin_plus_build_panel_image(LfUiPlusPanel panel);

/**
 * lf_ui_skin_plus_draw_panel:
 * @self: an #LfUiSkinPlus
 * @panel: which panel
 * @rect: the panel's rectangle, virtual units
 * @tint: (array fixed-size=4) (nullable): RGBA tint, %NULL for white
 *
 * Draws a nine-slice panel (inside a drawing pass; outside one it does
 * nothing).
 */
void
lf_ui_skin_plus_draw_panel(
	LfUiSkinPlus   *self,
	LfUiPlusPanel   panel,
	const LfUiRect *rect,
	const gfloat   *tint
);

/**
 * lf_ui_skin_plus_draw_highlight:
 * @self: an #LfUiSkinPlus
 * @rect: the button's rectangle, virtual units
 * @pressed: the button is held down (a stronger glow)
 *
 * The hover glow of a button (a %LF_UI_PLUS_PANEL_GLOW panel slightly
 * outside @rect).
 */
void
lf_ui_skin_plus_draw_highlight(
	LfUiSkinPlus   *self,
	const LfUiRect *rect,
	gboolean        pressed
);

/**
 * lf_ui_skin_plus_get_pass_counts:
 * @self: an #LfUiSkinPlus
 * @out_frames: (out) (optional): window frames drawn
 * @out_plates: (out) (optional): plates drawn
 * @out_glows: (out) (optional): button glows drawn
 *
 * What the current (or last) drawing pass drew of the skin's own art;
 * lf_ui_skin_begin() resets the counts.
 */
void
lf_ui_skin_plus_get_pass_counts(
	LfUiSkinPlus *self,
	guint        *out_frames,
	guint        *out_plates,
	guint        *out_glows
);

G_END_DECLS

#endif /* LF_UI_SKIN_PLUS_H */
