/*
 * lf-ui-travel-map-window.h - the travel map and the travel popup
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.1).  Daggerfall Unity's DaggerfallTravelMapWindow
 * and DaggerfallTravelPopUp (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop) over the user's art.  See
 * docs/travel/travel-map.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TRAVEL_MAP_WINDOW_H
#define LF_UI_TRAVEL_MAP_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_TRAVEL_MAP_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_TRAVEL_MAP_WINDOW_NAME "TravelMapWindow"

/**
 * LF_UI_TRAVEL_MAP_COUNTDOWN_TICK:
 *
 * Seconds per day of the popup's countdown before the trip
 * (DaggerfallTravelPopUp.secondsCountdownTickFastTravel).
 */
#define LF_UI_TRAVEL_MAP_COUNTDOWN_TICK (0.05)

/**
 * lf_ui_travel_map_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the travel map as the hidden frame tree
 * %LF_UI_TRAVEL_MAP_WINDOW_NAME (strata fullscreen, classic 320x200
 * layout) over the user's art: the overview TRAV0I00.IMG (a click on a
 * region opens it, TRAV0I01.IMG tells the regions apart; Enter opens
 * the player's region), the region map FMAP*.IMG at (0, 12) with its
 * MBRD00I0.IMG border, the location dots in FMAP_PAL.COL colours and a
 * flashing crosshair on the player (or the found location), the
 * region label, the find and "at" buttons (TRAV0I03.IMG), the four
 * filters (TRAV01I0.IMG / TRAV01I1.IMG), the map arrows (TRAV?I05.IMG)
 * and exit.  A click on a dot selects the location and opens the
 * travel popup (TRAV0I04.IMG: cautious / reckless, foot or horse / ship,
 * inns / camp out, the player's gold, the trip's cost and days); a
 * right click zooms the region map twice.  The mouse wheel zooms in
 * steps around the pointer (lf_ui_travel_map_window_wheel()).  Find
 * asks for a name (lf_travel_map_find(): one match is selected, several
 * are listed).  On the overview, Find searches every region.
 * Begin counts the days down (%LF_UI_TRAVEL_MAP_COUNTDOWN_TICK each)
 * and runs lf_travel_execute(); its refusals (not enough gold, a
 * handler) show under the popup.  Keys: Escape steps back (popup,
 * prompt, list, region, window), F finds (on the overview too), M
 * closes the map, L lists the region's
 * locations, B / Enter begin, S / T / I toggle the popup's speed,
 * transport and sleep, E closes the popup.
 *
 * Every rule is #LfTravelMap's and #LfTravel's (the session's,
 * lf_session_get_travel()).  The window is the #LfUiWindowKind
 * %LF_UI_WINDOW_KIND_TRAVEL_MAP: lf_ui_windows_install() creates it and
 * the `travel-map` action toggles it.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_travel_map_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_travel_map_window_open:
 * @ui: the UI manager the window was created on
 * @error: return location for a #GError
 *
 * DaggerfallUI's dfuiOpenTravelMapWindow: lf_travel_check_can_travel()
 * first (its refusal is returned and posted to the HUD), then the
 * overview with the player's region named, the keyboard focus on the
 * window and the UI event WINDOW_OPENED ("travel-map").
 *
 * Returns: %TRUE when the window opened; %LF_ERROR_NOT_FOUND without
 *   the window, %LF_ERROR_NOT_ALLOWED when the player may not travel
 */
gboolean
lf_ui_travel_map_window_open(
	LfUiManager  *ui,
	GError      **error
);

/**
 * lf_ui_travel_map_window_close:
 * @ui: the UI manager
 *
 * Closes the window (a running countdown is cancelled) and fires
 * WINDOW_CLOSED ("travel-map").
 */
void
lf_ui_travel_map_window_close(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_is_open:
 * @ui: the UI manager
 *
 * Returns: %TRUE while the travel map shows
 */
gboolean
lf_ui_travel_map_window_is_open(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_toggle:
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * The `travel-map` action (unbound; M reaches this map): closes an open map, else opens it.
 *
 * Returns: %TRUE when the map is open afterwards
 */
gboolean
lf_ui_travel_map_window_toggle(
	LfUiManager  *ui,
	GError      **error
);

/**
 * lf_ui_travel_map_window_open_region:
 * @ui: the UI manager
 * @region: a region index, -1 for the player's
 *
 * OpenRegionPanel (scripts and tests; clicks do the same).
 *
 * Returns: %TRUE when the region has a map
 */
gboolean
lf_ui_travel_map_window_open_region(
	LfUiManager *ui,
	gint         region
);

/**
 * lf_ui_travel_map_window_get_region:
 * @ui: the UI manager
 *
 * Returns: the open region, -1 on the overview
 */
gint
lf_ui_travel_map_window_get_region(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_get_dot_count:
 * @ui: the UI manager
 *
 * Returns: location dots shown
 */
guint
lf_ui_travel_map_window_get_dot_count(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_get_zoom:
 * @ui: the UI manager
 *
 * Returns: the region map's zoom (1 shows the whole region)
 */
gfloat
lf_ui_travel_map_window_get_zoom(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_wheel:
 * @ui: the UI manager
 * @notches: wheel notches, positive zooming in
 * @x: pointer X in the same space as a click, or a non-finite value
 *   to zoom on the centre
 * @y: pointer Y
 *
 * Zooms the open region map around the pointer.  On the overview the
 * wheel is taken and nothing zooms.
 *
 * Returns: %TRUE when the travel map is open
 */
gboolean
lf_ui_travel_map_window_wheel(
	LfUiManager *ui,
	gfloat       notches,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_travel_map_window_find:
 * @ui: the UI manager
 * @name: a location name (what the find prompt takes)
 *
 * HandleLocationFindEvent in the open region: one match is selected
 * and marked, several are listed.
 *
 * Returns: the number of matches
 */
guint
lf_ui_travel_map_window_find(
	LfUiManager *ui,
	const gchar *name
);

/**
 * lf_ui_travel_map_window_get_selection:
 * @ui: the UI manager
 * @out_x: (out) (optional): the selected location's map pixel X
 * @out_y: (out) (optional): its map pixel Y
 *
 * Returns: (transfer none) (nullable): the selected location's name
 */
const gchar *
lf_ui_travel_map_window_get_selection(
	LfUiManager *ui,
	gint        *out_x,
	gint        *out_y
);

/**
 * lf_ui_travel_map_window_open_popup:
 * @ui: the UI manager
 *
 * CreatePopUpWindow for the selected location.
 *
 * Returns: %TRUE when a location is selected and the popup opened
 */
gboolean
lf_ui_travel_map_window_open_popup(LfUiManager *ui);

/**
 * LfUiTravelMapPickFunc:
 * @ui: the UI manager
 * @name: the selected location's name
 * @map_x: its map pixel column
 * @map_y: its map pixel row
 * @user_data: (closure): the data given to
 *   lf_ui_travel_map_window_set_pick_func()
 *
 * A location picked on the travel map in pick mode (M7 parity, U7.3:
 * the Mages Guild's teleport, DaggerfallTravelMapWindow's teleport
 * mode).
 *
 * Returns: %TRUE when the pick was taken (no travel popup opens)
 */
typedef gboolean (*LfUiTravelMapPickFunc) (LfUiManager *ui,
                                           const gchar *name,
                                           gint         map_x,
                                           gint         map_y,
                                           gpointer     user_data);

/**
 * lf_ui_travel_map_window_set_pick_func:
 * @ui: the UI manager
 * @func: (scope notified) (closure user_data) (destroy destroy)
 *   (nullable): the receiver, %NULL to end the pick mode
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Puts the travel map in pick mode until it closes: a selected
 * location (a click on its dot, the location list) goes to @func instead
 * of opening the travel popup.  Call it before opening the map.
 *
 * Returns: %FALSE when the window is not installed (@destroy runs)
 */
gboolean
lf_ui_travel_map_window_set_pick_func(
	LfUiManager           *ui,
	LfUiTravelMapPickFunc  func,
	gpointer               user_data,
	GDestroyNotify         destroy
);

/**
 * lf_ui_travel_map_window_get_pick_mode:
 * @ui: the UI manager
 *
 * Returns: %TRUE while a pick function waits
 */
gboolean
lf_ui_travel_map_window_get_pick_mode(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_show_place:
 * @ui: the UI manager
 * @region: a region index
 * @location: a location index of the region, -1 for none
 * @error: return location for a #GError
 *
 * U8.2 (Daggerfall Unity's HandleQuestClicks): opens the travel map
 * (when it can open: outside, no enemy near) on @region with @location
 * selected and the crosshair flashing on it.  The quest journal's
 * entries and the quest log's map button call it.
 *
 * Returns: %TRUE when the map shows the place; %FALSE with the travel
 *   map's refusal (posted to the HUD) or %LF_ERROR_NOT_FOUND
 */
gboolean
lf_ui_travel_map_window_show_place(
	LfUiManager  *ui,
	gint          region,
	gint          location,
	GError      **error
);

/**
 * lf_ui_travel_map_window_get_quest_mark_count:
 * @ui: the UI manager
 *
 * Returns: the quest marks the open region shows (U8.2)
 */
guint
lf_ui_travel_map_window_get_quest_mark_count(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_toggle_pin:
 * @ui: the UI manager
 *
 * U8.8: pins the selected location, or removes its pin (what a middle
 * click on its dot does), and says which on the HUD.
 *
 * Returns: %TRUE when a location was selected
 */
gboolean
lf_ui_travel_map_window_toggle_pin(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_get_event_mark_count:
 * @ui: the UI manager
 *
 * M13 (U13.4): the Oblivion gate and world boss marks shown on the open
 * region (the gate's town in deep red, bosses' sites in orange).
 *
 * Returns: marks shown
 */
guint
lf_ui_travel_map_window_get_event_mark_count(LfUiManager *ui);

/**
 * lf_ui_travel_map_window_get_pin_mark_count:
 * @ui: the UI manager
 *
 * Returns: the map pins the open region shows (U8.8)
 */
guint
lf_ui_travel_map_window_get_pin_mark_count(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_TRAVEL_MAP_WINDOW_H */
