/*
 * lf-ui-character-sheet.h - the classic character sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.3 (m4-progression), following
 * Daggerfall Unity's DaggerfallCharacterSheetWindow (MIT).  See docs/design/m4-contract.org and
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CHARACTER_SHEET_H
#define LF_UI_CHARACTER_SHEET_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_CHARACTER_SHEET_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_CHARACTER_SHEET_NAME "CharacterSheetWindow"

/**
 * lf_ui_character_sheet_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the classic character sheet (INFO00I0.IMG layout from the user's data: name, race, class, level, gold, the eight attributes, the skill lists by primary/major/minor/misc, health, fatigue, encumbrance, the reflexes and the history button); with pending level-up bonus points (lf_progression_get_bonus_points()) it runs in level-up mode (a left click on an attribute adds a point, a right click takes it back, the exit button spends them through lf_progression_spend_bonus_points() once all are placed; closing the sheet otherwise keeps them pending).  The window opens itself on #LfProgression::level-up.  Opened by the `character-sheet` action (F7) and after a level up, as the hidden frame tree %LF_UI_CHARACTER_SHEET_NAME (strata
 * fullscreen, classic 320x200 layout).  lf_ui_windows_install() calls
 * it.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_character_sheet_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_CHARACTER_SHEET_H */
