/*
 * lf-ui-actionbar-private.h - what the action bar windows share
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  M8 unit U8.3: the HUD
 * (lf-ui-action-bars.c) builds the macro window and the key binding
 * window when it is installed.
 */

#ifndef LF_UI_ACTIONBAR_PRIVATE_H
#define LF_UI_ACTIONBAR_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* builds the macro window (hidden); NULL with @error set */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_macro_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/* builds the key binding window (hidden); NULL with @error set */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_keybind_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_ACTIONBAR_PRIVATE_H */
