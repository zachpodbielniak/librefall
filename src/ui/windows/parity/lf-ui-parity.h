/*
 * lf-ui-parity.h - the M7 parity windows, their keys and their hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Installs the windows and HUD parts the
 * Daggerfall Unity parity audit found missing (docs/design/dfu-parity.org)
 * next to the built-in windows, routes their keys and connects them to
 * the rest of the UI (the character sheet's history button, the
 * journal's notes, the dungeon exit's wagon prompt).  See
 * docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PARITY_H
#define LF_UI_PARITY_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_PARITY_ADD_NOTE_NAME:
 *
 * The button the parity windows add to the quest journal's panel
 * ("QuestJournalWindowPanel"): it asks for a note through the input box
 * and adds it to the notebook (DFU's notebook click).
 */
#define LF_UI_PARITY_ADD_NOTE_NAME "QuestJournalWindowAddNote"

/**
 * lf_ui_parity_install:
 * @ui: the UI manager
 * @session: the session the windows show
 * @error: return location for a #GError
 *
 * Builds, hidden, the book reader, the transport window, the player
 * history, the input box, the teleport popup and the HUD extras
 * (lf_ui_hud_extras_create()); then, when the built-in windows exist,
 * points the character sheet's "CharacterSheetHistory" button at the
 * history window and the pause menu's "PauseMenuControls" at the
 * options window's Keys page, adds %LF_UI_PARITY_ADD_NOTE_NAME to the journal,
 * gives the new windows' buttons their tooltips and connects the
 * dungeon exit's wagon prompt (%LF_HOOK_ACTIVATE).  lf_ui_windows_install()
 * calls it last; everything goes with the manager.
 *
 * Returns: %TRUE on success; a failure half way destroys what it built
 */
gboolean
lf_ui_parity_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_parity_handle_action:
 * @ui: the UI manager
 * @action: an input action that went down
 *
 * The parity windows' keys (lf_ui_windows_handle_action() asks first):
 *
 * - `transport` (T): toggles the transport window while no other
 *   window is open (DaggerfallUI's dfuiOpenTransportWindow);
 * - `notebook`: the quest journal on its notebook page (DFU NoteBook);
 * - `status`: the status line (DFU dfuiStatusInfo,
 *   lf_ui_parity_post_status()).
 *
 * Returns: %TRUE when the action was taken
 */
gboolean
lf_ui_parity_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_parity_post_status:
 * @ui: the UI manager
 *
 * DaggerfallUI's status info, in librefall's words: where the player
 * is and the date, on the HUD's message line.
 */
void
lf_ui_parity_post_status(LfUiManager *ui);

/**
 * lf_ui_parity_add_note:
 * @ui: the UI manager
 *
 * Asks for a note in the input box; the answer goes into the notebook
 * (lf_quest_session_world_add_note()) and the journal shows the
 * notebook page.
 *
 * Returns: %FALSE without the input box or the quest world
 */
gboolean
lf_ui_parity_add_note(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_PARITY_H */
