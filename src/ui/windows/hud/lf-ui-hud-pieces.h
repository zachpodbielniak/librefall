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
 * option (or `ui.modern-hud`), in the HUD text size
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
 * "HudHitNumber15"), "HudDamageFlash" (its edge strips) and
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

G_END_DECLS

#endif /* LF_UI_HUD_PIECES_H */
