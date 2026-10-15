/*
 * lf-ui-character-sheet.c - the classic character sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the root and its empty 320x200 panel are real so
 * lf_ui_windows_install() and lf_ui_windows_open() work; the layout is
 * a stub ("M4 contract stub: U4.3 implements it").  The window keeps
 * its view state in w->sheet_state (lf_ui_win_set_state()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M4 contract stub: U4.3 implements it (an empty dimmed panel) */
LfUiFrame *
lf_ui_character_sheet_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiWindows *w;
	LfUiFrame *panel;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_CHARACTER_SHEET_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_CHARACTER_SHEET_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	panel = NULL;
	return lf_ui_win_make_root(w, LF_UI_CHARACTER_SHEET_NAME, 0.5f, &panel, error);
}
