/*
 * lf-ui-picker-window.h - a list to pick one row from, with buttons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G7 (U8.8).  A 320x200 window shared by what needs a list
 * with a choice: the bookshelf's titles (DFU's picker), the player's map
 * pins (choose, rename, remove).  A caller shows rows and up to four
 * buttons; the callback hears the selected row and the button, may change
 * the rows (lf_ui_picker_set_rows()) or ask for a typed line
 * (lf_ui_picker_edit()), and decides whether the window stays.  Built the
 * first time it opens.  See docs/ui/picker.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PICKER_WINDOW_H
#define LF_UI_PICKER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_PICKER_WINDOW_NAME:
 *
 * The window's root (%LF_UI_WINDOW_KIND_PICKER).  Its parts:
 * "PickerWindowTitle", "PickerWindowStatus", the rows "PickerWindowRow0"
 * .. (buttons with "...Text" and "...Back"), "PickerWindowUp",
 * "PickerWindowDown" and the buttons "PickerWindowButton0" .. 3.
 */
#define LF_UI_PICKER_WINDOW_NAME "PickerWindow"

/**
 * LF_UI_PICKER_WINDOW_ROWS:
 *
 * Rows shown at once.
 */
#define LF_UI_PICKER_WINDOW_ROWS (11)

/**
 * LF_UI_PICKER_WINDOW_BUTTONS:
 *
 * The most buttons a picker has.
 */
#define LF_UI_PICKER_WINDOW_BUTTONS (4)

/**
 * LF_UI_PICKER_CLOSED:
 *
 * The button the callback hears when the window closes without one.
 */
#define LF_UI_PICKER_CLOSED (-1)

/**
 * LF_UI_PICKER_EDITED:
 *
 * The button the callback hears when a typed line was kept with Enter
 * (lf_ui_picker_edit()); @text holds the line.
 */
#define LF_UI_PICKER_EDITED (-2)

/**
 * LfUiPickerFunc:
 * @ui: the UI manager
 * @row: the selected row, -1 for none
 * @button: the button pressed, %LF_UI_PICKER_EDITED after a typed line
 *   was kept or %LF_UI_PICKER_CLOSED when the window closed
 * @text: (nullable): the typed line after %LF_UI_PICKER_EDITED
 * @user_data: (closure): the data given to lf_ui_picker_show()
 *
 * Returns: %TRUE to keep the window open (it was changed with
 *   lf_ui_picker_set_rows() or asked for a line), %FALSE to close it.
 *   Ignored for %LF_UI_PICKER_CLOSED.
 */
typedef gboolean (*LfUiPickerFunc)(LfUiManager *ui,
                                   gint         row,
                                   gint         button,
                                   const gchar *text,
                                   gpointer     user_data);

/**
 * lf_ui_picker_show:
 * @ui: the UI manager (with the game's windows installed)
 * @title: the window's title
 * @rows: (array zero-terminated=1): the rows' text
 * @selected: the row selected at first, -1 for none
 * @buttons: (array zero-terminated=1): up to %LF_UI_PICKER_WINDOW_BUTTONS
 *   button labels
 * @func: (scope notified) (closure user_data) (destroy destroy): hears
 *   the buttons
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Opens the picker (replacing one that is open: its callback hears
 * %LF_UI_PICKER_CLOSED first).
 *
 * Returns: %TRUE when it opened
 */
gboolean
lf_ui_picker_show(
	LfUiManager         *ui,
	const gchar         *title,
	const gchar * const *rows,
	gint                 selected,
	const gchar * const *buttons,
	LfUiPickerFunc       func,
	gpointer             user_data,
	GDestroyNotify       destroy
);

/**
 * lf_ui_picker_set_rows:
 * @ui: the UI manager
 * @rows: (array zero-terminated=1): the new rows
 * @selected: the row to select, -1 for none
 *
 * Replaces the rows of the open picker (after a remove or a rename).
 */
void
lf_ui_picker_set_rows(
	LfUiManager         *ui,
	const gchar * const *rows,
	gint                 selected
);

/**
 * lf_ui_picker_edit:
 * @ui: the UI manager
 * @prompt: the prompt shown before the line ("Name")
 * @initial: (nullable): the line to start from
 *
 * Starts a typed line in the open picker: the keys type, Backspace
 * erases, Enter keeps it (the callback hears %LF_UI_PICKER_EDITED) and
 * Escape leaves it.
 */
void
lf_ui_picker_edit(
	LfUiManager *ui,
	const gchar *prompt,
	const gchar *initial
);

/**
 * lf_ui_picker_set_status:
 * @ui: the UI manager
 * @text: (nullable): the status line
 */
void
lf_ui_picker_set_status(
	LfUiManager *ui,
	const gchar *text
);

/**
 * lf_ui_picker_get_row_text:
 * @ui: the UI manager
 * @row: a row
 *
 * Returns: (transfer full) (nullable): the row's text, %NULL when the
 *   picker is not open or has no such row
 */
gchar *
lf_ui_picker_get_row_text(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_picker_get_selected:
 * @ui: the UI manager
 *
 * Returns: the selected row, -1 for none or when the picker is not open
 */
gint
lf_ui_picker_get_selected(LfUiManager *ui);

/**
 * lf_ui_picker_click:
 * @ui: the UI manager
 * @part: a part of the window ("Row3", "Button0", "Up", "Down")
 *
 * Presses a shown part (scripts and tests).
 *
 * Returns: %TRUE when the part was pressed
 */
gboolean
lf_ui_picker_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_picker_key:
 * @ui: the UI manager
 * @key: a key as the UI routes it
 *
 * Types into the line lf_ui_picker_edit() started (the window's own
 * OnKeyDown does).
 *
 * Returns: %TRUE when a line was being typed
 */
gboolean
lf_ui_picker_key(
	LfUiManager *ui,
	const gchar *key
);

G_END_DECLS

#endif /* LF_UI_PICKER_WINDOW_H */
