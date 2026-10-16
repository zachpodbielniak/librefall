/*
 * lf-ui-use-magic-item-window.c - the use magic item window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0): the root and its empty 320x200 panel are real so
 * lf_ui_windows_install() and lf_ui_windows_open() work; the layout is
 * a stub ("M5 contract stub: U5.4 implements it").  The window keeps
 * its view state in its own slot of LfUiWindows (lf_ui_win_set_state()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M5 contract stub: U5.4 implements it (an empty dimmed panel) */
LfUiFrame *
lf_ui_use_magic_item_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiWindows *w;
	LfUiFrame *panel;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_USE_MAGIC_ITEM_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	panel = NULL;
	return lf_ui_win_make_root(w, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME, 0.5f, &panel, error);
}
