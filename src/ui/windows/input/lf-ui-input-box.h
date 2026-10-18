/*
 * lf-ui-input-box.h - the stand-alone text input box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallInputMessageBox
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop) as its own
 * window, for callers that are not a window with a prompt of their own
 * (the notebook's notes, scripts and addons).  See
 * docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_INPUT_BOX_H
#define LF_UI_INPUT_BOX_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_INPUT_BOX_NAME:
 *
 * Global name of the input box's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_INPUT_BOX).  Parts (the shared text prompt):
 * "InputBoxPrompt", "InputBoxPromptBox", "InputBoxPromptLabel",
 * "InputBoxPromptField", "InputBoxPromptText", "InputBoxPromptOk",
 * "InputBoxPromptCancel".
 */
#define LF_UI_INPUT_BOX_NAME "InputBox"

/**
 * LF_UI_INPUT_BOX_MAX_CHARS:
 *
 * The longest text the box takes when the caller gives no limit.
 */
#define LF_UI_INPUT_BOX_MAX_CHARS (64)

/**
 * LfUiInputBoxFunc:
 * @ui: the UI manager
 * @text: (nullable): the typed text without surrounding spaces, %NULL
 *   when the box was cancelled (Cancel, Escape, closed)
 * @user_data: (closure): the data given to lf_ui_input_box_open()
 *
 * The answer of the box; called once, after the box closed.
 */
typedef void (*LfUiInputBoxFunc) (LfUiManager *ui,
                                  const gchar *text,
                                  gpointer     user_data);

/**
 * lf_ui_input_box_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the box hidden (lf_ui_parity_install() calls it).
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_input_box_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_input_box_open:
 * @ui: the UI manager
 * @label: the question
 * @text: (nullable): the text typed already
 * @max_chars: the longest answer, 0 for %LF_UI_INPUT_BOX_MAX_CHARS
 * @func: (scope notified) (closure user_data) (destroy destroy)
 *   (nullable): the answer's receiver
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data after the answer
 *
 * Opens the box above the other windows with the keyboard focus on its
 * field.  A box already open is cancelled first.
 *
 * Returns: %FALSE when the box is not installed (@destroy runs at once)
 */
gboolean
lf_ui_input_box_open(
	LfUiManager      *ui,
	const gchar      *label,
	const gchar      *text,
	guint             max_chars,
	LfUiInputBoxFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_ui_input_box_get_text:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the text typed so far, %NULL
 *   while the box is closed
 */
const gchar *
lf_ui_input_box_get_text(LfUiManager *ui);

/**
 * lf_ui_input_box_submit:
 * @ui: the UI manager
 *
 * The OK button: closes the box and answers with the typed text.
 *
 * Returns: %FALSE when the box was not open
 */
gboolean
lf_ui_input_box_submit(LfUiManager *ui);

/**
 * lf_ui_input_box_cancel:
 * @ui: the UI manager
 *
 * The Cancel button: closes the box and answers %NULL.
 *
 * Returns: %FALSE when the box was not open
 */
gboolean
lf_ui_input_box_cancel(LfUiManager *ui);

/**
 * lf_ui_input_box_set_secret:
 * @ui: the UI manager
 * @secret: %TRUE to show the typed text as asterisks
 *
 * M16: makes the open box a password box (the online window's log-in);
 * its text is wiped from memory when the box closes.  Every
 * lf_ui_input_box_open() starts plain.
 *
 * Returns: %FALSE when the box is not open
 */
gboolean
lf_ui_input_box_set_secret(
	LfUiManager *ui,
	gboolean     secret
);

G_END_DECLS

#endif /* LF_UI_INPUT_BOX_H */
