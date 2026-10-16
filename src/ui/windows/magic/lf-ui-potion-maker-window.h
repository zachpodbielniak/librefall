/*
 * lf-ui-potion-maker-window.h - the potion maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's DaggerfallPotionMakerWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org and docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_POTION_MAKER_WINDOW_H
#define LF_UI_POTION_MAKER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_POTION_MAKER_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_POTION_MAKER_WINDOW_NAME "PotionMakerWindow"

/**
 * lf_ui_potion_maker_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the potion maker (MASK00I0.IMG layout, DFU's; MASK05I0.IMG is
 * the spellmaker's settings editor): the player's ingredients, the
 * cauldron (lf_potion_find_recipe() shows the potion when the mix
 * matches), the carried recipes, the gold, mixing (lf_potion_brew()).
 * Gated like the spellmaker (`debug.spellmaker-anywhere` until M6).  The
 * hidden frame tree %LF_UI_POTION_MAKER_WINDOW_NAME.
 * lf_ui_windows_install() calls it.  Frame names and behaviour:
 * docs/ui/magic-windows.org.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_potion_maker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_POTION_MAKER_WINDOW_H */
