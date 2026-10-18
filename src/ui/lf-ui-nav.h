/*
 * lf-ui-nav.h - gamepad navigation of the windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 (U21.1).  A focus ring that the d-pad moves through the clickable
 * frames of the topmost window, so every window can be driven by a pad
 * without the stick's pointer: the d-pad (or a stick pushed one way)
 * jumps to the nearest button in that direction, the confirm button
 * clicks it as the mouse would (the game hands the focus's centre to the
 * UI as the pointer), the bumpers cycle the window's tabs.
 *
 * A frame is a stop when it is visible, mouse-enabled, has a size inside
 * the canvas and is a Button or has an OnClick script.  The topmost
 * window is the one holding the topmost stop whose top-level frame sits in
 * the strata %LF_UI_STRATA_HIGH or above (the windows; the HUD is below).
 * A tab is a stop whose name contains "Tab" (the windows' "...Tab0",
 * "TabMagicItems", ...; names ending in "Selected" or "Mark" are
 * decorations) or one marked with lf_ui_nav_mark_tab().  The state lives
 * on the manager (lf_ui_nav_*() take it), nothing is owned by frames.
 * Documented in docs/ui/gamepad-navigation.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_NAV_H
#define LF_UI_NAV_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-frame.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LfUiNavDirection:
 * @LF_UI_NAV_UP: towards the top of the screen
 * @LF_UI_NAV_DOWN: towards the bottom
 * @LF_UI_NAV_LEFT: towards the left
 * @LF_UI_NAV_RIGHT: towards the right
 *
 * A way the focus ring moves.
 */
typedef enum {
	LF_UI_NAV_UP,
	LF_UI_NAV_DOWN,
	LF_UI_NAV_LEFT,
	LF_UI_NAV_RIGHT
} LfUiNavDirection;

/**
 * lf_ui_nav_get_stops:
 * @ui: the UI manager
 *
 * The frames the focus ring can rest on in the topmost window, in
 * reading order (top to bottom, then left to right); empty while no
 * window is open.  The layout of the last lf_ui_manager_layout() is used.
 *
 * Returns: (transfer container) (element-type LfUiFrame): the stops
 */
GPtrArray *
lf_ui_nav_get_stops(LfUiManager *ui);

/**
 * lf_ui_nav_is_active:
 * @ui: the UI manager
 *
 * Returns: %TRUE while a window with at least one stop is open
 */
gboolean
lf_ui_nav_is_active(LfUiManager *ui);

/**
 * lf_ui_nav_get_focus:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the frame the ring rests on, %NULL
 *   when it rests nowhere (or the frame is gone or hidden)
 */
LfUiFrame *
lf_ui_nav_get_focus(LfUiManager *ui);

/**
 * lf_ui_nav_set_focus:
 * @ui: the UI manager
 * @frame: (nullable): a stop, or %NULL to clear
 *
 * Puts the ring on @frame.
 */
void
lf_ui_nav_set_focus(
	LfUiManager *ui,
	LfUiFrame   *frame
);

/**
 * lf_ui_nav_clear:
 * @ui: the UI manager
 *
 * Takes the ring off (the mouse or the stick's pointer took over).
 */
void
lf_ui_nav_clear(LfUiManager *ui);

/**
 * lf_ui_nav_move:
 * @ui: the UI manager
 * @direction: a #LfUiNavDirection
 *
 * Moves the ring to the nearest stop in @direction.  With the ring off
 * it comes up on the stop under the UI's hover, or else the first stop.
 * At the edge it wraps to the far side of the same row or column.
 *
 * Returns: %TRUE when the ring moved or came up
 */
gboolean
lf_ui_nav_move(
	LfUiManager      *ui,
	LfUiNavDirection  direction
);

/**
 * lf_ui_nav_cycle_tab:
 * @ui: the UI manager
 * @step: 1 for the next tab, -1 for the previous
 *
 * Clicks the next or previous tab of the topmost window (left to right,
 * wrapping), counted from the focused tab, else from the tab last
 * cycled to.  The ring stays where it is.
 *
 * Returns: %TRUE when a tab was clicked, %FALSE when the window has no tabs
 */
gboolean
lf_ui_nav_cycle_tab(
	LfUiManager *ui,
	gint         step
);

/**
 * lf_ui_nav_mark_tab:
 * @frame: a frame
 * @tab: whether it is a tab
 *
 * Marks a frame as a tab whatever its name.
 */
void
lf_ui_nav_mark_tab(
	LfUiFrame *frame,
	gboolean   tab
);

/**
 * lf_ui_nav_get_pointer:
 * @ui: the UI manager
 * @x: (out): the focus's centre, screen pixels
 * @y: (out): the focus's centre, screen pixels
 *
 * Where the game hands the pointer to the UI while the ring rests on a
 * frame: the confirm button then clicks it like the mouse would.
 *
 * Returns: %TRUE when the ring rests on a frame
 */
gboolean
lf_ui_nav_get_pointer(
	LfUiManager *ui,
	gfloat      *x,
	gfloat      *y
);

/**
 * lf_ui_nav_get_focus_rect:
 * @ui: the UI manager
 * @x: (out): left, screen pixels
 * @y: (out): top, screen pixels
 * @width: (out): width, screen pixels
 * @height: (out): height, screen pixels
 *
 * The ring's rectangle for the game to draw.
 *
 * Returns: %TRUE when the ring rests on a frame
 */
gboolean
lf_ui_nav_get_focus_rect(
	LfUiManager *ui,
	gfloat      *x,
	gfloat      *y,
	gfloat      *width,
	gfloat      *height
);

/**
 * lf_ui_nav_note_mouse:
 * @ui: the UI manager
 * @x: the mouse position, screen pixels
 * @y: the mouse position, screen pixels
 *
 * Clears the ring when the mouse moved since the last call (the mouse
 * takes the pointer back).
 *
 * Returns: %TRUE when the mouse moved
 */
gboolean
lf_ui_nav_note_mouse(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
);

G_END_DECLS

#endif /* LF_UI_NAV_H */
