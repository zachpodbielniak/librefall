/*
 * lf-ui-teleport-window.h - the Mages Guild's teleport over the travel map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallTeleportPopUp and
 * the travel map's teleport mode (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): the guild's teleport service opens the travel
 * map; a picked location asks "teleport there?" over TELE00I0.IMG and
 * Yes jumps.  See docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TELEPORT_WINDOW_H
#define LF_UI_TELEPORT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_TELEPORT_WINDOW_NAME:
 *
 * Global name of the teleport popup's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_TELEPORT).  Parts: "TeleportWindowArt",
 * "TeleportWindowDestination", "TeleportWindowYes", "TeleportWindowNo".
 */
#define LF_UI_TELEPORT_WINDOW_NAME "TeleportWindow"

/**
 * lf_ui_teleport_window_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the popup hidden (lf_ui_parity_install() calls it).
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_teleport_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_teleport_window_begin:
 * @ui: the UI manager
 * @faction_id: the guild hall's faction (lf_guild_manager_teleport()'s)
 * @error: return location for a #GError
 *
 * The teleport service: opens the travel map in pick mode
 * (lf_ui_travel_map_window_set_pick_func()); a picked location opens
 * the popup.
 *
 * Returns: %TRUE when the map is open; %LF_ERROR_NOT_FOUND without the
 *   windows, or the travel map's refusal
 */
gboolean
lf_ui_teleport_window_begin(
	LfUiManager  *ui,
	gint          faction_id,
	GError      **error
);

/**
 * lf_ui_teleport_window_ask:
 * @ui: the UI manager
 * @name: the destination's name
 * @map_x: its map pixel column
 * @map_y: its map pixel row
 *
 * Opens the popup for a destination (the pick mode calls it).
 *
 * Returns: %FALSE when the popup is not installed
 */
gboolean
lf_ui_teleport_window_ask(
	LfUiManager *ui,
	const gchar *name,
	gint         map_x,
	gint         map_y
);

/**
 * lf_ui_teleport_window_get_destination:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the asked destination, %NULL
 *   while the popup is closed
 */
const gchar *
lf_ui_teleport_window_get_destination(LfUiManager *ui);

/**
 * lf_ui_teleport_window_confirm:
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * The Yes button (TeleportAway): lf_guild_manager_teleport() to the
 * destination; the popup, the travel map and the guild window close.
 * A refusal is posted to the HUD and only the popup closes.
 *
 * Returns: %TRUE after the jump; the guild manager's error
 */
gboolean
lf_ui_teleport_window_confirm(
	LfUiManager  *ui,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_TELEPORT_WINDOW_H */
