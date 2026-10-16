/*
 * lf-ui-credits-window.c - the end of the game after an ending
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0): the empty root.  U7.1 (m7-mainquest) implements
 * the layout and lf_ui_credits_window_refresh().
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

LfUiFrame *
lf_ui_credits_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_ui_win_make_contract_root(ui, session, LF_UI_CREDITS_WINDOW_NAME, error);
}

/*
 * lf_ui_credits_window_refresh:
 * M7 contract stub: U7.1 implements it.
 */
void
lf_ui_credits_window_refresh(
	LfUiManager *ui,
	LfEnding     ending
){
	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	(void)ending;
}
