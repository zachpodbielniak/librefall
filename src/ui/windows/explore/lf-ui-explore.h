/*
 * lf-ui-explore.h - the exploration aids on the HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8.  The presentation of #LfMapPins, the way out
 * (lf-way-out.h) and #LfDungeonSense: the way-out mark and the chosen
 * pin's mark on the compass, the chosen pin's label with its distance,
 * and the keys map-pin (a pin where the player stands, or the pin there
 * removed) and sense-pulse.  The 3D beacon of the chosen pin and the
 * sense and echo marks are drawn by the game window.  See
 * docs/explore/00_index.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_EXPLORE_H
#define LF_UI_EXPLORE_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_EXPLORE_HUD_NAME:
 *
 * The HUD frame tree of the exploration aids (stratum low, no clicks):
 * "HudPinLabel", and on the compass "HudCompassWayOutMark" and
 * "HudCompassPinMark".
 */
#define LF_UI_EXPLORE_HUD_NAME "HudExplore"

/**
 * LF_UI_EXPLORE_PIN_REACH:
 *
 * Metres around the player within which map-pin removes a pin instead
 * of placing one.
 */
#define LF_UI_EXPLORE_PIN_REACH (3.0f)

/**
 * lf_ui_explore_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the HUD parts (the compass marks join the compass on the first
 * update).  %LF_ERROR_FAILED when installed already.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_ui_explore_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_explore_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "map-pin" places a pin where the player stands (or removes the one
 * within %LF_UI_EXPLORE_PIN_REACH), "sense-pulse" pulses; both say what
 * happened on the message line.  "map-pins" (G7) opens the pin list.
 *
 * Returns: %TRUE when @action was one of them
 */
gboolean
lf_ui_explore_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_explore_open_pins:
 * @ui: the UI manager
 *
 * G7: the player's map pins in a list (the picker window): Choose makes
 * the selected one the beacon and the compass mark (again: none),
 * Rename types a new name, Remove deletes it.  The "map-pins" action
 * (unbound by default) and lf.explore.pins_window() open it.
 *
 * Returns: %TRUE when the window opened
 */
gboolean
lf_ui_explore_open_pins(LfUiManager *ui);

/**
 * lf_ui_explore_set_view:
 * @ui: the UI manager
 * @eye: (array fixed-size=3): the camera
 * @target: (array fixed-size=3): what it looks at
 * @fovy: vertical field of view, degrees
 *
 * The view the pin's label is placed for (the game window, every frame).
 */
void
lf_ui_explore_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
);

/**
 * lf_ui_explore_update:
 * @ui: the UI manager
 *
 * Places the compass marks and the label (the HUD does it every frame).
 *
 * Returns: %FALSE when not installed
 */
gboolean
lf_ui_explore_update(LfUiManager *ui);

/**
 * lf_ui_explore_get_way_out_mark:
 * @ui: the UI manager
 * @out_lerp: (out) (optional): where on the compass, 0 .. 1
 *
 * Returns: %TRUE when the way-out mark shows
 */
gboolean
lf_ui_explore_get_way_out_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
);

/**
 * lf_ui_explore_get_pin_mark:
 * @ui: the UI manager
 * @out_lerp: (out) (optional): where on the compass, 0 .. 1
 *
 * Returns: %TRUE when the chosen pin's mark shows
 */
gboolean
lf_ui_explore_get_pin_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
);

/**
 * lf_ui_explore_get_raid_mark:
 * @ui: the UI manager
 * @out_lerp: (out) (optional): where on the compass, 0 .. 1
 *
 * M19 (U19.3): online, the mark of the realm's raid where the player is
 * (its site, or the sigil stone of the gate's plane).
 *
 * Returns: %TRUE when it shows
 */
gboolean
lf_ui_explore_get_raid_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
);

/**
 * lf_ui_explore_get_pin_label:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the chosen pin's label ("Name
 *   34 m"), %NULL when hidden
 */
const gchar *
lf_ui_explore_get_pin_label(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_EXPLORE_H */
