/*
 * lf-ui-merchant-window.c - the shopkeeper's services and the trade window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the window's empty root is real and the
 * openers show it through the window stack; the layout and the window's
 * behaviour are stubs ("M6 contract stub: U6.5 implements it").  U6.5
 * owns this file and ports Daggerfall Unity's DaggerfallMerchantServicePopupWindow and DaggerfallTradeWindow here (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M6 contract stub: U6.5 implements the layout */
LfUiFrame *
lf_ui_merchant_services_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_ui_win_make_contract_root(ui, session, LF_UI_MERCHANT_SERVICES_NAME, error);
}

/* M6 contract stub: U6.5 implements the layout */
LfUiFrame *
lf_ui_trade_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_ui_win_make_contract_root(ui, session, LF_UI_TRADE_WINDOW_NAME, error);
}

/*
 * lf_ui_merchant_services_open:
 * M6 contract stub: U6.5 implements it.  Shows the empty root.
 */
gboolean
lf_ui_merchant_services_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)npc;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_merchant_services_open: the window is not installed");
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_ui_trade_window_open:
 * M6 contract stub: U6.5 implements it.  Shows the empty root.
 */
gboolean
lf_ui_trade_window_open(
	LfUiManager  *ui,
	LfTradeMode   mode,
	gint          building_key,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)mode;
	(void)building_key;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TRADE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_trade_window_open: the window is not installed");
		return FALSE;
	}
	return TRUE;
}
