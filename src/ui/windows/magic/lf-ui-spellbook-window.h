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
 * sellers arrives in M6.  lf_ui_windows_install() calls it.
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

G_END_DECLS

#endif /* LF_UI_SPELLBOOK_WINDOW_H */
