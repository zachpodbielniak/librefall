/*
 * lf-ui-hud.c - the classic HUD frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0); U2.7 builds the frames.
 */

#include "librefall.h"

/* stub: U2.7 */
gboolean
lf_ui_hud_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.7)", G_STRFUNC);
	return FALSE;
}

/* stub: no HUD before U2.7 */
gboolean
lf_ui_hud_add_message(
	LfUiManager *ui,
	const gchar *text
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	return FALSE;
}
