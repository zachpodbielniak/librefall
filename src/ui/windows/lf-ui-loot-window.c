/*
 * lf-ui-loot-window.c - the inventory beside a container's items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity shows loot in DaggerfallInventoryWindow with a loot
 * target (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity); librefall builds the
 * same layout (lf-ui-inventory-window.c) a second time as LootWindow,
 * so addons can restyle looting apart from the inventory.  The remote
 * list holds the container of lf_ui_windows_open_loot(): a click takes
 * one stack, the container icon takes everything, the remove mode puts
 * items into the container.  See docs/ui/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

LfUiFrame *
lf_ui_loot_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	w = lf_ui_windows_state_ensure(ui, session);
	return lf_ui_inventory_window_build(w, LF_UI_LOOT_WINDOW_NAME, TRUE, error);
}
