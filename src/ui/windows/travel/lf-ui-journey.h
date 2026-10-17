/*
 * lf-ui-journey.h - the Portal Stone's places and the carriage driver's fares
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.2.  The presentation of #LfPortalStone::use-requested
 * and #LfCarriages::fare-requested, in the message box (one place or
 * fare a page).  See docs/travel/portal-stone.org and
 * docs/travel/carriages.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_JOURNEY_H
#define LF_UI_JOURNEY_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_ui_journey_install:
 * @ui: the UI manager
 * @session: the session
 * @error: return location for a #GError
 * Connects the stone's and the drivers' requests to the menus
 * (lf_ui_windows_install() calls it).
 * Returns: %TRUE on success
 */
gboolean
lf_ui_journey_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_journey_show_portal:
 * @ui: the UI manager
 * @page: the bound place to show first
 * The Portal Stone's menu: the place, Go, Next, Bind here, Close.
 * Returns: %TRUE when the box was queued
 */
gboolean
lf_ui_journey_show_portal(
	LfUiManager *ui,
	guint        page
);

/**
 * lf_ui_journey_show_fares:
 * @ui: the UI manager
 * @page: the fare to show first
 * The driver's menu: the destination, the days and the gold; Ride (in
 * real time), Fast, Next, Close.
 * Returns: %TRUE when the box was queued
 */
gboolean
lf_ui_journey_show_fares(
	LfUiManager *ui,
	guint        page
);

G_END_DECLS

#endif /* LF_UI_JOURNEY_H */
