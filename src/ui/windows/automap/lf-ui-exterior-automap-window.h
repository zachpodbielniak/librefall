/*
 * lf-ui-exterior-automap-window.h - the town map window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3), porting Daggerfall Unity's
 * DaggerfallExteriorAutomapWindow (MIT): AMAP00I0.IMG with the
 * TOWN00I0.IMG caption (the legend: temples and guilds, shops,
 * taverns), the town layout of the current location (#LfExteriorAutomap)
 * in the map area with name plates and the player's arrow, the same
 * button row as the dungeon automap (grid: colour every building;
 * upstairs / downstairs: zoom).  See docs/automap/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_EXTERIOR_AUTOMAP_WINDOW_H
#define LF_UI_EXTERIOR_AUTOMAP_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "automap/lf-exterior-automap.h"
#include "ui/windows/automap/lf-ui-automap-view.h"

G_BEGIN_DECLS

/**
 * LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME "ExteriorAutomapWindow"

/**
 * LF_UI_EXTERIOR_AUTOMAP_CAPTION_ART:
 *
 * The caption strip with the colour legend (DFU `nativeImgNameCaption`).
 */
#define LF_UI_EXTERIOR_AUTOMAP_CAPTION_ART "classic:TOWN00I0.IMG"

/**
 * lf_ui_exterior_automap_window_create:
 * @ui: the UI manager
 * @session: the session (weak); its world says where the player is
 * @error: return location for a #GError
 *
 * Builds the window hidden, as the frame tree
 * %LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME: `ExteriorAutomapWindowArt`,
 * `ExteriorAutomapWindowView` (an "AutomapView" widget once the manager
 * knows the type), the buttons `ExteriorAutomapWindowGrid`, `...Forward`,
 * `...Backward`, `...Left`, `...Right`, `...RotateLeft`,
 * `...RotateRight`, `...Upstairs`, `...Downstairs`, `...Exit`,
 * `...Compass`, the caption `ExteriorAutomapWindowCaption` with the
 * legend swatches `...TempleColor`, `...ShopColor`, `...TavernColor`,
 * and the location name `ExteriorAutomapWindowLocation`.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_exterior_automap_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_exterior_automap_window_open:
 * @ui: the UI manager
 *
 * Shows the town map of the location the player is in (the layout is
 * read once per location and kept until another location is shown),
 * centred on the player, and takes the keyboard focus.
 *
 * Returns: %FALSE when the window was not created, the player is not
 *   outside, or the map pixel has no town
 */
gboolean
lf_ui_exterior_automap_window_open(LfUiManager *ui);

/**
 * lf_ui_exterior_automap_window_close:
 * @ui: the UI manager
 *
 * Returns: %TRUE when it was open
 */
gboolean
lf_ui_exterior_automap_window_close(LfUiManager *ui);

/**
 * lf_ui_exterior_automap_window_is_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while shown
 */
gboolean
lf_ui_exterior_automap_window_is_open(LfUiManager *ui);

/**
 * lf_ui_exterior_automap_window_handle_key:
 * @ui: the UI manager
 * @key: a key name as lf_ui_manager_key() delivers it
 *
 * w a s d or the arrows pan, q e (, .) rotate, r f (PageUp PageDown)
 * and + - zoom, g, space or Tab colour every building, h or Home reset
 * the view, Escape closes.  m steps to the travel map (or closes this
 * map when travel is refused).  The mouse wheel zooms.
 *
 * Returns: %TRUE when the key was used
 */
gboolean
lf_ui_exterior_automap_window_handle_key(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_ui_exterior_automap_window_wheel:
 * @ui: the UI manager
 * @notches: wheel notches, positive zooming in
 *
 * Returns: %TRUE when the town map is open and took the wheel
 */
gboolean
lf_ui_exterior_automap_window_wheel(
	LfUiManager *ui,
	gfloat       notches
);

/**
 * lf_ui_exterior_automap_window_click:
 * @ui: the UI manager
 * @button: a button name without the prefix ("Grid", ..., "Exit")
 *
 * Returns: %FALSE for an unknown button or a closed window
 */
gboolean
lf_ui_exterior_automap_window_click(
	LfUiManager *ui,
	const gchar *button
);

/**
 * lf_ui_exterior_automap_window_get_automap:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the layout of the last town
 *   shown
 */
LfExteriorAutomap *
lf_ui_exterior_automap_window_get_automap(LfUiManager *ui);

/**
 * lf_ui_exterior_automap_window_get_view:
 * @ui: the UI manager
 *
 * The town view's state: the window's "AutomapView" frame, or a
 * detached view holding the state while the manager lacks the widget
 * type.
 *
 * Returns: (transfer none) (nullable): the view, %NULL before the
 *   window is created
 */
LfUiAutomapView *
lf_ui_exterior_automap_window_get_view(LfUiManager *ui);

/**
 * lf_ui_exterior_automap_window_set_name_provider:
 * @ui: the UI manager
 * @provider: (nullable): the building directory (M6), %NULL for type
 *   names
 *
 * Used for every town shown from now on (and the current one).
 */
void
lf_ui_exterior_automap_window_set_name_provider(
	LfUiManager           *ui,
	LfAutomapNameProvider *provider
);

G_END_DECLS

#endif /* LF_UI_EXTERIOR_AUTOMAP_WINDOW_H */
