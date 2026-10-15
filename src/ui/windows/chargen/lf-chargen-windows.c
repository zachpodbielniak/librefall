/*
 * lf-chargen-windows.c - the classic character creation windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0) stubs; U4.2 (m4-chargen) builds the windows,
 * porting the layouts of Daggerfall Unity's CreateChar* windows (MIT).
 */

#include "librefall.h"

/* M4 contract stub: U4.2 implements it */
LfUiFrame *
lf_chargen_windows_install(
	LfUiManager  *ui,
	LfChargen    *chargen,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_CHARGEN(chargen), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_chargen_windows_install: M4 contract stub (U4.2)");
	return NULL;
}

/* M4 contract stub: U4.2 implements it */
void
lf_chargen_windows_uninstall(LfUiManager *ui)
{
	g_return_if_fail(LF_IS_UI_MANAGER(ui));
}
