/*
 * lf-ui-sea.h - the harbour window: a shipyard's and a crew hall's offers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1.  The presentation of #LfSea's trades: the window a
 * shipyard's or crew hall's post opens (lf_sea_get_offers(): buy,
 * repair, upgrade, sell; hire and dismiss), Take and Exit.  See
 * docs/sea/harbours.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SEA_H
#define LF_UI_SEA_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "sea/lf-sea.h"

G_BEGIN_DECLS

/**
 * LF_UI_HARBOUR_WINDOW_NAME:
 *
 * Global name of the harbour window's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_HARBOUR).  Parts: "HarbourWindowBack",
 * "HarbourWindowTitle", "HarbourWindowGold", the offer rows
 * "HarbourWindowRow0" .. "HarbourWindowRow8" with "HarbourWindowRowUp" /
 * "HarbourWindowRowDown", "HarbourWindowNote", "HarbourWindowTake",
 * "HarbourWindowExit".
 */
#define LF_UI_HARBOUR_WINDOW_NAME "HarbourWindow"

/**
 * lf_ui_sea_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 *
 * Builds the harbour window hidden and opens it when the player
 * activates a shipyard's or crew hall's post (#LfSea::service-activated).
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_sea_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_harbour_window_open:
 * @ui: the UI manager
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 * @service: the trade
 * @error: return location for a #GError
 *
 * Opens the harbour window on the trade's offers.
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED with sea.enabled off,
 *   %LF_ERROR_NOT_FOUND when not installed or away from a harbour
 */
gboolean
lf_ui_harbour_window_open(
	LfUiManager   *ui,
	const gchar   *harbour,
	LfSeaService   service,
	GError       **error
);

/**
 * lf_ui_harbour_window_take:
 * @ui: the UI manager
 * @index: an offer's row (0 the first offer)
 * @error: return location for a #GError
 *
 * Selects offer @index and takes it, as a click on its row and Take.
 *
 * Returns: %TRUE when taken; the offer's error otherwise
 */
gboolean
lf_ui_harbour_window_take(
	LfUiManager  *ui,
	guint         index,
	GError      **error
);

/**
 * lf_ui_harbour_window_get_lines:
 * @ui: the UI manager
 *
 * Returns: (transfer full) (nullable): the open window's offer lines,
 *   %NULL when closed
 */
gchar **
lf_ui_harbour_window_get_lines(LfUiManager *ui);

/**
 * lf_ui_sea_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * "ship-helm" boards the ship in reach or leaves the helm,
 * "ship-anchor" drops or weighs the anchor, "ship-sail-raise" /
 * "ship-sail-lower" set or take in a quarter of the canvas (the HUD says
 * when sailing is off or nothing is in reach).
 *
 * Returns: %TRUE when @action was one of them
 */
gboolean
lf_ui_sea_handle_action(
	LfUiManager *ui,
	const gchar *action
);

G_END_DECLS

#endif /* LF_UI_SEA_H */
