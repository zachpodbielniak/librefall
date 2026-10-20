/*
 * lf-ui-hud-pieces.h - the modern HUD pieces on the screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The presentation of #LfHud: the world tooltip under the
 * crosshair, the quick-loot plaque, the foe target frame, the pickup
 * feed, the floating hit numbers, the damage flash at the screen's
 * edges and the interaction mode wheel, each switched by its `ui.*`
 * option (or `ui.modern-hud`), plus nameplates over characters' heads
 * (`ui.nameplates`, the V key, apart from the modern HUD), in the HUD text size
 * (`ui.hud-text-scale`); and the HUD layout (#LfHudLayout) applied to
 * every HUD piece, the older ones included.  See docs/ui/hud-pieces.org
 * and docs/ui/hud-layout.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUD_PIECES_H
#define LF_UI_HUD_PIECES_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUD_PIECES_NAME:
 *
 * The root of the pieces (fills the screen, stratum low, takes no
 * clicks).  Its parts: "HudWorldTooltip" ("...Back", "...Title",
 * "...Action", "...Detail"), "HudQuickLoot" ("...Back", "...Title",
 * "...Row0" .. "...Row5", "...Select", "...Hint"), "HudTargetFrame"
 * ("...Back", "...Name", "...BarBack", "...Bar"), "HudPickupFeed"
 * ("...Row0" .. "...Row5"), "HudHitNumbers" ("HudHitNumber0" ..
 * "HudHitNumber15"), "HudNameplates" ("HudNameplate0" ..
 * "HudNameplate15", each "...Name", "...BarBack", "...Bar"),
 * "HudDamageFlash" (its edge strips) and
 * "HudModeWheel" ("...Title", "...Item0" .. "...Item3" with "...Text").
 */
#define LF_UI_HUD_PIECES_NAME "HudPieces"

/**
 * lf_ui_hud_pieces_install:
 * @ui: the UI manager
 * @session: the session (its #LfHud)
 * @error: return location for a #GError
 *
 * Builds the pieces and the HUD layout editor window
 * (lf-ui-hud-layout-window.h).  lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_hud_pieces_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hud_pieces_update:
 * @ui: the UI manager
 * @delta: seconds since the last update
 *
 * What the root's OnUpdate does: every piece from #LfHud, then the HUD
 * layout on every piece (placements, moves, hidden pieces).
 *
 * Returns: %TRUE when the pieces are installed
 */
gboolean
lf_ui_hud_pieces_update(
	LfUiManager *ui,
	gdouble      delta
);

/**
 * lf_ui_hud_pieces_set_view:
 * @ui: the UI manager
 * @eye: (array fixed-size=3): the camera's position
 * @target: (array fixed-size=3): the point it looks at
 * @fovy: the vertical field of view, degrees
 *
 * The 3D view the hit numbers are projected with (the game window sets
 * it every frame; tests set their own).  The up vector is +Y.
 */
void
lf_ui_hud_pieces_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
);

/**
 * lf_ui_hud_pieces_get_piece_rect:
 * @ui: the UI manager
 * @piece_id: a HUD layout piece
 * @out: (out caller-allocates): where the piece is (or would be when
 *   shown), canvas units
 *
 * Returns: %FALSE for an unknown piece or one never laid out (an older
 *   piece that never showed)
 */
gboolean
lf_ui_hud_pieces_get_piece_rect(
	LfUiManager *ui,
	const gchar *piece_id,
	LfUiRect    *out
);

/**
 * lf_ui_hud_pieces_get_flash_alpha:
 * @ui: the UI manager
 *
 * Returns: the damage flash's opacity of the last update
 */
gfloat
lf_ui_hud_pieces_get_flash_alpha(LfUiManager *ui);

/**
 * lf_ui_hud_pieces_get_hit_numbers_shown:
 * @ui: the UI manager
 *
 * Returns: the hit numbers on the screen after the last update
 */
guint
lf_ui_hud_pieces_get_hit_numbers_shown(LfUiManager *ui);

/**
 * lf_ui_hud_pieces_claim:
 * @ui: the UI manager
 * @piece_id: a HUD layout piece drawn outside the frames (the online
 *   status line, the chat lines, the party frames, the journey strip,
 *   ...; registered in the layout like any piece, its frame name need
 *   not exist)
 * @width: what it needs, canvas units
 * @height: what it needs, canvas units
 * @min_height: the least height it can do with (0: @height)
 * @out: (out caller-allocates) (optional): where to draw it, canvas
 *   units (times lf_ui_manager_get_canvas_scale() for pixels)
 *
 * Called by the piece every frame it draws: the size goes into the next
 * HUD layout pass, the answer is the last pass's place for it.  A piece
 * not claimed for four passes (a frame or two) takes no space.
 *
 * Returns: %TRUE when the piece has a place (draw it there, at most
 *   @out's height); %FALSE when it is not laid out yet, hidden by the
 *   player or dropped for room (do not draw it)
 */
gboolean
lf_ui_hud_pieces_claim(
	LfUiManager *ui,
	const gchar *piece_id,
	gfloat       width,
	gfloat       height,
	gfloat       min_height,
	LfUiRect    *out
);

/**
 * lf_ui_hud_pieces_set_preview:
 * @ui: the UI manager
 * @preview: %TRUE to lay out every piece whose size is known, shown or
 *   not (what the layout editor shows)
 */
void
lf_ui_hud_pieces_set_preview(
	LfUiManager *ui,
	gboolean     preview
);

/**
 * lf_ui_hud_pieces_is_laid_out:
 * @ui: the UI manager
 * @piece_id: a HUD layout piece
 *
 * Returns: %TRUE when the last HUD layout pass placed the piece (shown,
 *   not hidden by the player, not dropped for room, not an overlay)
 */
gboolean
lf_ui_hud_pieces_is_laid_out(
	LfUiManager *ui,
	const gchar *piece_id
);

/**
 * lf_ui_hud_pieces_get_text_pixels:
 * @ui: the UI manager
 *
 * Pixels per canvas unit times `ui.hud-text-scale`: what a HUD piece
 * drawn in pixels multiplies its sizes by (designed in canvas units) so
 * it follows the window's size and the HUD text size as the frames do.
 *
 * Returns: the factor (at least a small positive number)
 */
gfloat
lf_ui_hud_pieces_get_text_pixels(LfUiManager *ui);

/**
 * lf_ui_hud_pieces_claim_pixels:
 * @ui: the UI manager
 * @piece_id: a HUD layout piece drawn in pixels
 * @width: what it needs, pixels
 * @height: what it needs, pixels
 * @min_height: the least height it can do with (0: @height)
 * @x: (out) (optional): its left edge, pixels
 * @y: (out) (optional): its top edge, pixels
 * @out_height: (out) (optional): the height it has (shrunk or not)
 *
 * lf_ui_hud_pieces_claim() in pixels.
 *
 * Returns: %TRUE when the piece has a place
 */
gboolean
lf_ui_hud_pieces_claim_pixels(
	LfUiManager *ui,
	const gchar *piece_id,
	gint         width,
	gint         height,
	gint         min_height,
	gint        *x,
	gint        *y,
	gint        *out_height
);

/**
 * lf_ui_hud_pieces_draw_line:
 * @ui: the UI manager
 * @piece_id: a HUD layout piece that is one line of text drawn in pixels
 *   (the helm's line, the journey strip, the realm status, ...)
 * @text: (nullable): the line; %NULL or empty draws nothing and claims
 *   no place
 * @size: the text's height in canvas units at HUD text size 1
 * @back: a box behind the text as 0xRRGGBBAA (0: none)
 * @ink: the text's colour as 0xRRGGBBAA
 *
 * Claims the line's place (lf_ui_hud_pieces_claim_pixels()) and draws it
 * there with a shadow: during the game window's UI drawing only.
 *
 * Returns: %TRUE when it was drawn
 */
gboolean
lf_ui_hud_pieces_draw_line(
	LfUiManager    *ui,
	const gchar    *piece_id,
	const gchar    *text,
	gfloat          size,
	guint32         back,
	guint32         ink
);

G_END_DECLS

#endif /* LF_UI_HUD_PIECES_H */
