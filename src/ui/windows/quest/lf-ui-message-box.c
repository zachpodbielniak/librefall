/*
 * lf-ui-message-box.c - the classic message box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the window's empty root is real and the
 * openers show it through the window stack; the layout and the window's
 * behaviour are stubs ("M6 contract stub: U6.7 implements it").  U6.7
 * owns this file and ports Daggerfall Unity's DaggerfallMessageBox here (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M6 contract stub: U6.7 implements the layout */
LfUiFrame *
lf_ui_message_box_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_ui_win_make_contract_root(ui, session, LF_UI_MESSAGE_BOX_NAME, error);
}

/*
 * lf_ui_message_box_show:
 * M6 contract stub: U6.7 implements it.  The box is not queued: @func
 * hears -1 (dismissed) at once and @user_data is freed.
 */
gboolean
lf_ui_message_box_show(
	LfUiManager        *ui,
	const gchar *const *lines,
	const gchar *const *buttons,
	LfUiMessageBoxFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(lines != NULL, FALSE);

	(void)buttons;
	if (func != NULL)
		func(-1, user_data);
	if (destroy != NULL)
		destroy(user_data);
	return FALSE;
}
