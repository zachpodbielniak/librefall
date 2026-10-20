/*
 * lf-ui-automap-window.h - the dungeon and interior automap window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3), after Daggerfall Unity's
 * DaggerfallAutomapWindow (MIT): the classic AMAP00I0.IMG frame
 * (AMAP01I0.IMG over the grid button in the 3D view) from the user's
 * data, the automap view
 * in its 318 x 169 map area, the bottom row of buttons (grid / view
 * mode, forward, backward, left, right, rotate left, rotate right,
 * upstairs, downstairs, exit) at DFU's rectangles, the compass panel
 * (resets the view), user notes, and keys.  See docs/automap/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_AUTOMAP_WINDOW_H
#define LF_UI_AUTOMAP_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-camera.h"

G_BEGIN_DECLS

/**
 * LF_UI_AUTOMAP_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_AUTOMAP_WINDOW_NAME "AutomapWindow"

/**
 * LF_UI_AUTOMAP_ART:
 *
 * The window's art (DFU `nativeImgName`); its grid button shows the
 * top view.
 */
#define LF_UI_AUTOMAP_ART "classic:AMAP00I0.IMG"

/**
 * LF_UI_AUTOMAP_ART_3D:
 *
 * The grid button's picture in the 3D view, 27 x 19 (DFU
 * `nativeImgNameGrid3D`), shown over the grid button.
 */
#define LF_UI_AUTOMAP_ART_3D "classic:AMAP01I0.IMG"

/**
 * LF_UI_AUTOMAP_PAN_STEP:
 *
 * Metres a pan button or key moves the view at zoom 1.
 */
#define LF_UI_AUTOMAP_PAN_STEP (2.0f)

/**
 * LF_UI_AUTOMAP_ROTATE_STEP:
 *
 * Degrees a rotate button or key turns the view.
 */
#define LF_UI_AUTOMAP_ROTATE_STEP (15.0f)

/**
 * LF_UI_AUTOMAP_SLICE_STEP:
 *
 * Metres the upstairs and downstairs buttons move the slice plane.
 */
#define LF_UI_AUTOMAP_SLICE_STEP (1.0f)

/**
 * LF_UI_AUTOMAP_ZOOM_STEP:
 *
 * Zoom factor of one zoom key press.
 */
#define LF_UI_AUTOMAP_ZOOM_STEP (1.25f)

/**
 * lf_ui_automap_window_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @automap: the automap to show (the session's, once it owns one)
 * @error: return location for a #GError
 *
 * Builds the window hidden, as the frame tree %LF_UI_AUTOMAP_WINDOW_NAME
 * (strata fullscreen, classic 320x200): `AutomapWindowArt`,
 * `AutomapWindowGridArt` (the 3D grid picture, shown in the 3D view),
 * `AutomapWindowView` (an "AutomapView" widget once the manager knows
 * that type, a plain frame before), the buttons `AutomapWindowGrid`,
 * `...Forward`, `...Backward`, `...Left`, `...Right`, `...RotateLeft`,
 * `...RotateRight`, `...Upstairs`, `...Downstairs`, `...Exit`,
 * `...Compass`, the status line `AutomapWindowStatus` and the note
 * prompt `AutomapWindowNotePrompt` (+`Text`).
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_automap_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	LfAutomap    *automap,
	GError      **error
);

/**
 * lf_ui_automap_window_open:
 * @ui: the UI manager
 *
 * Shows the window with the view reset on the player (DFU
 * UpdateAutomapStateOnWindowPush), takes the keyboard focus and fires the
 * `WINDOW_OPENED` UI event ("window": "automap").
 *
 * Returns: %FALSE when the window was not created or the automap has
 *   no space (outside)
 */
gboolean
lf_ui_automap_window_open(LfUiManager *ui);

/**
 * lf_ui_automap_window_close:
 * @ui: the UI manager
 *
 * Returns: %TRUE when it was open
 */
gboolean
lf_ui_automap_window_close(LfUiManager *ui);

/**
 * lf_ui_automap_window_is_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while shown
 */
gboolean
lf_ui_automap_window_is_open(LfUiManager *ui);

/**
 * lf_ui_automap_window_handle_key:
 * @ui: the UI manager
 * @key: a key name as lf_ui_manager_key() delivers it
 *
 * The window's keys while it is open: w a s d or the arrows pan,
 * q e (or , .) rotate, r f (PageUp PageDown) move the slice, + - zoom,
 * g, space or Tab switch the view mode, h or Home reset the view, n
 * writes a note at the player (editing one within 2 m), x removes the
 * note nearest the player (within 3 m), Escape closes.  m steps to the
 * travel map, or closes this map when travel is refused.  The mouse
 * wheel zooms.  While the
 * note prompt is open, keys type into it (Enter keeps, Escape drops).
 *
 * Returns: %TRUE when the key was used
 */
gboolean
lf_ui_automap_window_handle_key(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_ui_automap_window_wheel:
 * @ui: the UI manager
 * @notches: wheel notches, positive zooming in
 *
 * Returns: %TRUE when the automap is open and took the wheel
 */
gboolean
lf_ui_automap_window_wheel(
	LfUiManager *ui,
	gfloat       notches
);

/**
 * lf_ui_automap_window_get_camera:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the window's view state
 */
LfAutomapCamera *
lf_ui_automap_window_get_camera(LfUiManager *ui);

/**
 * lf_ui_automap_window_click:
 * @ui: the UI manager
 * @button: a button's frame name without the "AutomapWindow" prefix
 *   ("Grid", "Forward", ..., "Exit", "Compass")
 *
 * Clicks a button as the player would (tests, scripts).
 *
 * Returns: %FALSE for an unknown button or a closed window
 */
gboolean
lf_ui_automap_window_click(
	LfUiManager *ui,
	const gchar *button
);

/**
 * lf_ui_automap_toggle:
 * @ui: the UI manager
 *
 * The `automap` action (M): closes whichever automap window is open;
 * otherwise opens the exterior automap outside (when its window was
 * created and the player is in a town) or this window inside.
 *
 * Returns: %TRUE when a window opened or closed
 */
gboolean
lf_ui_automap_toggle(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_AUTOMAP_WINDOW_H */
