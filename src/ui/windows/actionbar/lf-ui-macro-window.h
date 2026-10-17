/*
 * lf-ui-macro-window.h - the macro window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  World of Warcraft's macro window on the classic panel
 * (both skins draw it): the character's and the account's macros in two
 * lists, and the editor of the selected one (its name, icon, runtime and
 * body, typed in place), with New, Save, Delete, Run and Place (onto an
 * action bar: the bars show above the window while it is open).  Kind
 * %LF_UI_WINDOW_KIND_MACROS, opened with the `macros` action (O).  See
 * docs/ui/macros.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MACRO_WINDOW_H
#define LF_UI_MACRO_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_MACRO_WINDOW_NAME:
 *
 * The root frame of the macro window; its parts are named
 * "MacroWindow<Part>" (Character, Account, Row0 .., Up, Down, Name, Icon,
 * Runtime, Body, New, Save, Delete, Run, Place, Close, Status).
 */
#define LF_UI_MACRO_WINDOW_NAME "MacroWindow"

/**
 * LF_UI_MACRO_WINDOW_ROWS:
 *
 * Rows of the macro list.
 */
#define LF_UI_MACRO_WINDOW_ROWS (10)

/**
 * lf_ui_macro_window_click:
 * @ui: the UI manager
 * @part: a part name without the prefix ("Save", "Row0", "Account")
 *
 * Clicks a part as the pointer would (scripts and tests).
 *
 * Returns: %FALSE when there is no such button
 */
gboolean
lf_ui_macro_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_macro_window_type:
 * @ui: the UI manager
 * @field: "name" or "body"
 * @text: what to type (each character as a key; "\n" is Enter)
 *
 * Starts typing into the field and types @text, as the keyboard would.
 *
 * Returns: %FALSE for an unknown field or a closed window
 */
gboolean
lf_ui_macro_window_type(
	LfUiManager *ui,
	const gchar *field,
	const gchar *text
);

/**
 * lf_ui_macro_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line (the last result
 *   or refusal)
 */
const gchar *
lf_ui_macro_window_get_status(LfUiManager *ui);

/**
 * lf_ui_macro_window_get_selected:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the id of the macro being edited,
 *   %NULL for a new one
 */
const gchar *
lf_ui_macro_window_get_selected(LfUiManager *ui);

/**
 * lf_ui_macro_window_select:
 * @ui: the UI manager
 * @id: (nullable): a macro id, %NULL for a new macro
 *
 * Returns: %FALSE for an unknown id
 */
gboolean
lf_ui_macro_window_select(
	LfUiManager *ui,
	const gchar *id
);

G_END_DECLS

#endif /* LF_UI_MACRO_WINDOW_H */
