/*
 * lf-ui-loot-window.h - the inventory beside a container's items (take one
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.7 (windows).  See
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_LOOT_WINDOW_H
#define LF_UI_LOOT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_LOOT_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_LOOT_WINDOW_NAME "LootWindow"

/**
 * lf_ui_loot_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the inventory beside a container's items (take one, take all), DFU DaggerfallInventoryWindow in loot mode, as the hidden frame tree
 * %LF_UI_LOOT_WINDOW_NAME (strata fullscreen, classic 320x200 layout).
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_loot_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_LOOT_WINDOW_H */
