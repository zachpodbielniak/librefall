/*
 * lf-ui-hud-layout-window.h - the HUD layout editor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The window that moves, locks, hides and resets the
 * HUD's pieces (#LfHudLayout) and sets the HUD text size: every piece
 * that has a place on the screen shows as a labelled box over it; drag a
 * box to move the piece, click it to select it, the buttons act on the
 * selection.  See docs/ui/hud-layout.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUD_LAYOUT_WINDOW_H
#define LF_UI_HUD_LAYOUT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUD_LAYOUT_WINDOW_NAME:
 *
 * The editor's root (%LF_UI_WINDOW_KIND_HUD_LAYOUT).  Its parts:
 * "HudLayoutWindowBar" (the toolbar) with "HudLayoutWindowTitle",
 * "HudLayoutWindowSelected", "HudLayoutWindowStatus" and the buttons
 * "HudLayoutWindowLock", "HudLayoutWindowHide", "HudLayoutWindowReset",
 * "HudLayoutWindowResetAll", "HudLayoutWindowTextSmaller",
 * "HudLayoutWindowTextLarger", "HudLayoutWindowDone"; the boxes
 * "HudLayoutWindowBox0" .. with "...Back" and "...Text".
 */
#define LF_UI_HUD_LAYOUT_WINDOW_NAME "HudLayoutWindow"

/**
 * LF_UI_HUD_LAYOUT_WINDOW_BOXES:
 *
 * The most pieces the editor shows.
 */
#define LF_UI_HUD_LAYOUT_WINDOW_BOXES (64)

/**
 * LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP:
 *
 * How much the text size buttons change `ui.hud-text-scale`.
 */
#define LF_UI_HUD_LAYOUT_WINDOW_TEXT_STEP (0.25)

/**
 * lf_ui_hud_layout_window_create:
 * @ui: the UI manager
 * @session: the session (its #LfHud's layout)
 * @error: return location for a #GError
 *
 * Builds the editor (hidden).  lf_ui_hud_pieces_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root, %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_hud_layout_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hud_layout_window_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `hud-layout` opens or closes the editor (closing other windows).
 *
 * Returns: %TRUE when the action was taken
 */
gboolean
lf_ui_hud_layout_window_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_hud_layout_window_select:
 * @ui: the UI manager
 * @piece_id: (nullable): a piece, %NULL for none
 *
 * Returns: %TRUE when the editor is open and the piece is known (or
 *   %NULL)
 */
gboolean
lf_ui_hud_layout_window_select(
	LfUiManager *ui,
	const gchar *piece_id
);

/**
 * lf_ui_hud_layout_window_get_selected:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the selected piece
 */
const gchar *
lf_ui_hud_layout_window_get_selected(LfUiManager *ui);

/**
 * lf_ui_hud_layout_window_click:
 * @ui: the UI manager
 * @part: a button's name without the window's prefix ("Lock", "Hide",
 *   "Reset", "ResetAll", "TextSmaller", "TextLarger", "Done")
 *
 * Clicks a toolbar button (scripts and tests).
 *
 * Returns: %TRUE when the button exists
 */
gboolean
lf_ui_hud_layout_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_hud_layout_window_drag:
 * @ui: the UI manager
 * @piece_id: a piece with a box
 * @dx: canvas units right
 * @dy: canvas units down
 *
 * What dragging the piece's box by (@dx, @dy) and letting go does: the
 * piece is placed at its rectangle moved by the drag
 * (lf_hud_layout_place_rect()), and selected.
 *
 * Returns: %TRUE when the piece moved (%FALSE: closed editor, unknown,
 *   locked or never laid out)
 */
gboolean
lf_ui_hud_layout_window_drag(
	LfUiManager *ui,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
);

/**
 * lf_ui_hud_layout_window_set_pointer:
 * @ui: the UI manager
 * @x: the pointer, canvas units
 * @y: the pointer, canvas units
 *
 * The pointer a dragged box follows (the game window sets it every
 * frame).
 */
void
lf_ui_hud_layout_window_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
);

G_END_DECLS

#endif /* LF_UI_HUD_LAYOUT_WINDOW_H */
