/*
 * lf-ui-spellbook-window.h - the spellbook
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.4 (m5-windows), following
 * Daggerfall Unity's DaggerfallSpellBookWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall
 * Workshop).  See docs/design/m5-contract.org and docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_SPELLBOOK_WINDOW_H
#define LF_UI_SPELLBOOK_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_SPELLBOOK_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_SPELLBOOK_WINDOW_NAME "SpellbookWindow"

/**
 * lf_ui_spellbook_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the spellbook (SPBK00I0.IMG layout from the user's data): the
 * player's spells (lf_entity_get_spellbook()) in a scrolling list with their
 * icons, cost (lf_magic_total_costs()) and the effects of the selected one
 * (TEXT.RSC spellbook descriptions), sorting, deleting with a confirmation;
 * double click or the cast button readies the spell
 * (lf_effect_manager_set_ready_spell(); the refusal message shows) and
 * closes the window.  Opened by the `cast-spell` (Backspace) and `spellbook`
 * (B) actions, as the hidden frame tree %LF_UI_SPELLBOOK_WINDOW_NAME (strata
 * fullscreen, classic 320x200 layout).  The buying mode of guild spell
 * sellers (lf_ui_spellbook_window_set_buy_mode()) is ready for M6.
 * lf_ui_windows_install() calls it.  Frame names and behaviour:
 * docs/ui/magic-windows.org.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_spellbook_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_spellbook_window_set_buy_mode:
 * @ui: the UI manager holding the windows
 * @buy_mode: %TRUE for a guild's spell seller
 *
 * DFU `DaggerfallSpellBookWindow(buyMode: true)`: the window lists the
 * standard spells of the user's SPELLS.STD (without the internal "!"
 * ones, sorted by name) at four times their spell point cost, shows the
 * player's gold (SPBK01I0.IMG art) and its Buy button takes the gold and
 * adds the spell to the player's spellbook.  Set it before
 * lf_ui_windows_open() (an open window switches at once); closing the
 * window ends buy mode, so the spellbook keys always open the player's
 * own spells.  M6 opens it at the mages guild's spell seller.
 *
 * Returns: %FALSE when the windows are not installed
 */
gboolean
lf_ui_spellbook_window_set_buy_mode(
	LfUiManager *ui,
	gboolean     buy_mode
);

/**
 * lf_ui_spellbook_window_get_buy_mode:
 * @ui: the UI manager holding the windows
 *
 * Returns: %TRUE while the spellbook is in buy mode
 */
gboolean
lf_ui_spellbook_window_get_buy_mode(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_SPELLBOOK_WINDOW_H */
