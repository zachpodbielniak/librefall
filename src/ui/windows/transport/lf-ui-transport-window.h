/*
 * lf-ui-transport-window.h - foot, horse, cart or ship; the wagon
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallTransportWindow
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop): the
 * MOVE00I0.IMG popup 50 units down, the foot, horse, cart and ship
 * buttons, MOVE01I0.IMG over the choices the player lacks, and the
 * exit.  The rules are #LfTransport's.  See docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TRANSPORT_WINDOW_H
#define LF_UI_TRANSPORT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_TRANSPORT_WINDOW_NAME:
 *
 * Global name of the transport window's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_TRANSPORT).  Parts: "TransportWindowArt",
 * "TransportWindowFoot", "TransportWindowHorse", "TransportWindowCart",
 * "TransportWindowShip", "TransportWindowExit" and the disabled marks
 * "TransportWindowHorseOff", "TransportWindowCartOff",
 * "TransportWindowShipOff".
 */
#define LF_UI_TRANSPORT_WINDOW_NAME "TransportWindow"

/**
 * lf_ui_transport_window_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the window hidden (lf_ui_parity_install() calls it).
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_transport_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_transport_window_open:
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * DaggerfallUI's dfuiOpenTransportWindow: refused inside (the HUD says
 * so) and in the air, else the window opens.
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED inside or airborne,
 *   %LF_ERROR_NOT_FOUND without the window or the session's transport
 */
gboolean
lf_ui_transport_window_open(
	LfUiManager  *ui,
	GError      **error
);

/**
 * lf_ui_transport_window_open_wagon:
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * The inventory's wagon button: the loot window over the wagon when
 * lf_transport_can_access_wagon() allows it.
 *
 * Returns: %TRUE when the wagon is shown; else the transport's
 *   %LF_ERROR_NOT_ALLOWED (also posted to the HUD)
 */
gboolean
lf_ui_transport_window_open_wagon(
	LfUiManager  *ui,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_TRANSPORT_WINDOW_H */
