/*
 * lf-ui-keybind-window.h - the key binding catalogue window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  Every rebindable action in its group (#LfKeyBindings:
 * movement, combat, interaction, magic, interface, camera, action bars,
 * gamepad, the mods' own, other) with two key columns; clicking a key
 * waits for the next key or gamepad button, and a key another action
 * holds asks first: replace, swap, keep both, or cancel.  "Quick bind"
 * hides the window and shows the action bars: point at a button, press
 * a key (the same question on a conflict), Delete clears it, Escape
 * ends.  Kind %LF_UI_WINDOW_KIND_KEYBINDINGS, opened with the
 * `keybindings` action (K).  The game hands it the keys it waits for
 * (lf_ui_keybind_window_key()).  See docs/ui/key-bindings.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_KEYBIND_WINDOW_H
#define LF_UI_KEYBIND_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_KEYBIND_WINDOW_NAME:
 *
 * The root frame of the window; its parts are named
 * "KeyBindWindow<Part>" (Previous, Next, Group, Row<N>, Row<N>Key1,
 * Row<N>Key2, Up, Down, Unbind, QuickBind, Replace, Swap, Keep, Cancel,
 * Close, Status).
 */
#define LF_UI_KEYBIND_WINDOW_NAME "KeyBindWindow"

/**
 * LF_UI_KEYBIND_WINDOW_ROWS:
 *
 * Rows of the action list.
 */
#define LF_UI_KEYBIND_WINDOW_ROWS (13)

/**
 * lf_ui_keybind_window_is_capturing:
 * @ui: the UI manager
 *
 * Returns: %TRUE while the window waits for a key (a key cell clicked,
 *   or quick-bind mode): the game hands it every key press then
 */
gboolean
lf_ui_keybind_window_is_capturing(LfUiManager *ui);

/**
 * lf_ui_keybind_window_key:
 * @ui: the UI manager
 * @key: a key name lf_input_parse_key() knows ("F", "Minus", "PadA",
 *   "Escape")
 *
 * A key pressed while the window waits for one: it is bound (or the
 * conflict question shows); Escape cancels the wait (or ends quick-bind
 * mode); in quick-bind mode Delete and Backspace clear the button under
 * the pointer.
 *
 * Returns: %TRUE when the key was taken
 */
gboolean
lf_ui_keybind_window_key(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_ui_keybind_window_click:
 * @ui: the UI manager
 * @part: a part name without the prefix ("Next", "Row2Key1", "Replace")
 *
 * Returns: %FALSE when there is no such button
 */
gboolean
lf_ui_keybind_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_keybind_window_show_group:
 * @ui: the UI manager
 * @group: a group id ("action-bars", "mods")
 *
 * Returns: %FALSE for an unknown group
 */
gboolean
lf_ui_keybind_window_show_group(
	LfUiManager *ui,
	const gchar *group
);

/**
 * lf_ui_keybind_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line
 */
const gchar *
lf_ui_keybind_window_get_status(LfUiManager *ui);

/**
 * lf_ui_keybind_window_get_quick_bind:
 * @ui: the UI manager
 *
 * Returns: %TRUE in quick-bind mode
 */
gboolean
lf_ui_keybind_window_get_quick_bind(LfUiManager *ui);

/**
 * lf_ui_keybind_window_set_quick_bind:
 * @ui: the UI manager
 * @on: start or end quick-bind mode (the window opens for it)
 *
 * Returns: %FALSE when the window could not open
 */
gboolean
lf_ui_keybind_window_set_quick_bind(
	LfUiManager *ui,
	gboolean     on
);

G_END_DECLS

#endif /* LF_UI_KEYBIND_WINDOW_H */
