/*
 * lf-ui-inventory-window.c - the classic inventory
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
LfUiFrame *
lf_ui_inventory_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	(void)session;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_ui_inventory_window_create is not implemented yet (M3 unit U3.7)");
	return NULL;
}
