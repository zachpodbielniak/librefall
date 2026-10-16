/*
 * lf-ui-item-maker-window.h - the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's DaggerfallItemMakerWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org and docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ITEM_MAKER_WINDOW_H
#define LF_UI_ITEM_MAKER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_ITEM_MAKER_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_ITEM_MAKER_WINDOW_NAME "ItemMakerWindow"

/**
 * lf_ui_item_maker_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the item maker (ITEM00I0.IMG layout): the player's items that can
 * be enchanted, the powers and side effects lists
 * (lf_effect_registry_get_enchantment_templates() and their
 * lf_effect_get_enchantment_settings()), the chosen enchantments with
 * lf_enchant_get_settings_cost() against lf_enchant_get_capacity(), soul
 * gems' forced enchantments, the name, enchanting (lf_enchant_apply()) for
 * the gold price.  Gated like the spellmaker.  The hidden frame tree
 * %LF_UI_ITEM_MAKER_WINDOW_NAME.  lf_ui_windows_install() calls it.
 * Frame names and behaviour: docs/ui/magic-windows.org.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_item_maker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_ITEM_MAKER_WINDOW_H */
