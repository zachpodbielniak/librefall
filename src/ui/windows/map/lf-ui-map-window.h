/*
 * lf-ui-map-window.h - the one map window and the held map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MAP_WINDOW_H
#define LF_UI_MAP_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "map/lf-map-model.h"
#include "map/lf-map-canvas.h"
#include "map/lf-held-map.h"

G_BEGIN_DECLS

/**
 * LF_UI_MAP_WINDOW_NAME:
 *
 * The map window's root frame (%LF_UI_WINDOW_KIND_MAP).
 */
#define LF_UI_MAP_WINDOW_NAME "MapWindow"

/**
 * LF_UI_HELD_MAP_NAME:
 *
 * The held map's full-screen frame.
 */
#define LF_UI_HELD_MAP_NAME "HeldMap"

/**
 * LF_UI_MAP_WINDOW_PAN_STEP:
 *
 * The share of the visible sheet one pan key moves.
 */
#define LF_UI_MAP_WINDOW_PAN_STEP (0.1)

/**
 * LF_UI_MAP_WINDOW_ZOOM_STEP:
 *
 * The zoom factor of one zoom key.
 */
#define LF_UI_MAP_WINDOW_ZOOM_STEP (1.25)

/**
 * lf_ui_map_window_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the map window (%LF_UI_MAP_WINDOW_NAME, hidden: a tab strip
 * (World, Region, Town, Dungeon; only the tabs the place offers, the
 * shown one in brackets), the sheet (#LfUiMapView over the session's #LfMapModel),
 * the place filters, the dungeon's style and storey buttons, Travel,
 * the status line) and the held map (%LF_UI_HELD_MAP_NAME).
 * lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_map_window_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_map_window_open:
 * @ui: the UI manager
 * @tab: the tab wanted, or -1 for the place's default
 *
 * Refreshes the model (where the player is, the markers), puts the
 * wanted tab up when the place offers it (lf_map_context_open_on()),
 * centres the view on the player and opens the window
 * (%LF_UI_WINDOW_KIND_MAP).
 *
 * Returns: %TRUE when it opened
 */
gboolean
lf_ui_map_window_open(
	LfUiManager *ui,
	gint         tab
);

/**
 * lf_ui_map_window_close:
 * @ui: the UI manager
 *
 * Returns: %TRUE when it was open
 */
gboolean
lf_ui_map_window_close(LfUiManager *ui);

/**
 * lf_ui_map_window_is_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while the window shows
 */
gboolean
lf_ui_map_window_is_open(LfUiManager *ui);

/**
 * lf_ui_map_window_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `map` toggles the window (the held map with `ui.held-map`),
 * `held-map` raises and lowers the held map; with `ui.map-window`
 * unified, `automap` toggles the window on the place's default tab
 * (the held map with `ui.held-map`) and `travel-map` on the world tab.
 *
 * Returns: %TRUE when the action was the map's
 */
gboolean
lf_ui_map_window_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_map_window_handle_key:
 * @ui: the UI manager
 * @key: a key name ("Tab", "1" .. "4", arrows / WASD, "+", "-", "Home",
 *   "PageUp", "PageDown", "q", "e", "r", "f", "y", "Enter", "Escape",
 *   "m")
 *
 * On the world and region tabs `f` starts a find typed into the status
 * line (Enter searches, Escape cancels, and `m` is a letter until it
 * ends).  On the dungeon tab `f` still tilts.  `m` otherwise closes.
 *
 * Returns: %TRUE when the open window took the key
 */
gboolean
lf_ui_map_window_handle_key(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_ui_map_window_wheel:
 * @ui: the UI manager
 * @notches: wheel notches, positive zooming in
 *
 * Zooms the open map window (or the held map, when that is up) by
 * %LF_UI_MAP_WINDOW_ZOOM_STEP per notch.
 *
 * Returns: %TRUE when a map took the wheel
 */
gboolean
lf_ui_map_window_wheel(
	LfUiManager *ui,
	gfloat       notches
);

/**
 * lf_ui_map_window_click:
 * @ui: the UI manager
 * @button: a button: "World", "Region", "Town", "Dungeon", "Close",
 *   "Travel", "Style", "Up", "Down", or a filter ("Towns", "Taverns",
 *   "Temples", "Homes", "Dungeons", "Graveyards", "Covens")
 *
 * Returns: %TRUE when the open window has the button and it acted
 */
gboolean
lf_ui_map_window_click(
	LfUiManager *ui,
	const gchar *button
);

/**
 * lf_ui_map_window_click_sheet:
 * @ui: the UI manager
 * @u: 0 .. 1 across the sheet
 * @v: 0 .. 1 down the sheet
 *
 * A click on the sheet: on the world and region tabs it selects the
 * nearest shown place (a click on the world tab's land without a place
 * opens that region's tab), elsewhere it centres the view there.
 *
 * Returns: %TRUE when something was selected or moved
 */
gboolean
lf_ui_map_window_click_sheet(
	LfUiManager *ui,
	gdouble      u,
	gdouble      v
);

/**
 * lf_ui_map_window_get_model:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the map the window and the held
 *   map show
 */
LfMapModel *
lf_ui_map_window_get_model(LfUiManager *ui);

/**
 * lf_ui_map_window_get_canvas:
 * @ui: the UI manager
 *
 * The window's sheet, painted when needed (no GPU needed).
 *
 * Returns: (transfer none) (nullable): the canvas
 */
LfMapCanvas *
lf_ui_map_window_get_canvas(LfUiManager *ui);

/**
 * lf_ui_map_window_get_identify:
 * @ui: the UI manager
 * @out_x: (out) (optional): the map pixel the crosshair crosses
 * @out_y: (out) (optional): its Y
 *
 * G7 (U10.1): the classic travel map's identify flashing, mirrored: the
 * crosshair flashes four times (half a second each) on the player's
 * pixel when the window opens on the world or region sheet, and on a
 * place selected by a click.
 *
 * Returns: whether the crosshair is drawn now
 */
gboolean
lf_ui_map_window_get_identify(
	LfUiManager *ui,
	gint        *out_x,
	gint        *out_y
);

/**
 * lf_ui_map_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line's text
 */
const gchar *
lf_ui_map_window_get_status(LfUiManager *ui);

/**
 * lf_ui_map_window_get_held_map:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the held map's geometry
 */
LfHeldMap *
lf_ui_map_window_get_held_map(LfUiManager *ui);

/**
 * lf_ui_map_window_get_held_canvas:
 * @ui: the UI manager
 *
 * The held map's sheet, painted when needed (no GPU needed).
 *
 * Returns: (transfer none) (nullable): the canvas
 */
LfMapCanvas *
lf_ui_map_window_get_held_canvas(LfUiManager *ui);

/**
 * lf_ui_map_window_set_held:
 * @ui: the UI manager
 * @held: raise (%TRUE) or lower the held map
 *
 * Raising refreshes the model and centres the sheet on the player (the
 * world and region sheets three times zoomed); the map window closes.
 *
 * Returns: %FALSE without the map installed
 */
gboolean
lf_ui_map_window_set_held(
	LfUiManager *ui,
	gboolean     held
);

G_END_DECLS

#endif /* LF_UI_MAP_WINDOW_H */
