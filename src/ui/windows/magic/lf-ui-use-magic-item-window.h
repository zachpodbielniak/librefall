/*
 * lf-ui-use-magic-item-window.h - the use magic item window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's DaggerfallUseMagicItemWindow (MIT License, Copyright
 * (C) 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org and docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_USE_MAGIC_ITEM_WINDOW_H
#define LF_UI_USE_MAGIC_ITEM_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_USE_MAGIC_ITEM_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_USE_MAGIC_ITEM_WINDOW_NAME "UseMagicItemWindow"

/**
 * lf_ui_use_magic_item_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the list of the player's usable magic items: potions
 * (lf_potion_drink()) and items with a used payload (lf_enchant_is_usable(),
 * lf_enchant_use_item()); choosing one closes the window and uses it.
 * Opened by the `use-magic-item` action (U, N).  The hidden frame tree
 * %LF_UI_USE_MAGIC_ITEM_WINDOW_NAME.  lf_ui_windows_install() calls it.
 * Frame names and behaviour: docs/ui/magic-windows.org.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_use_magic_item_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_USE_MAGIC_ITEM_WINDOW_H */
