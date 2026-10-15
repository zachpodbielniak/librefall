/*
 * lf-ui-windows.c - the built-in M3 windows and their routing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.7's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)session;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_ui_windows_install is not implemented yet (M3 unit U3.7)");
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)kind;
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_open_loot(
	LfUiManager *ui,
	LfContainer *container
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)container;
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_close(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)kind;
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_is_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)kind;
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_any_open(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.7 implements it */
gboolean
lf_ui_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)action;
	return FALSE;
}
