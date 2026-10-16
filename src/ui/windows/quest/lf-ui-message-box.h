/*
 * lf-ui-message-box.h - the classic message box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implemented by U6.7 (m6-quests), porting
 * Daggerfall Unity's DaggerfallMessageBox (centred text lines, up to
 * four buttons, quest popups, letters and prompts) (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop). See
 * docs/quests/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MESSAGE_BOX_H
#define LF_UI_MESSAGE_BOX_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_MESSAGE_BOX_NAME:
 *
 * Global name of the message box root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_MESSAGE_BOX).
 */
#define LF_UI_MESSAGE_BOX_NAME "MessageBoxWindow"

/**
 * lf_ui_message_box_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the message box hidden as the frame tree
 * %LF_UI_MESSAGE_BOX_NAME (strata fullscreen, the classic 320x200 panel
 * "MessageBoxWindowPanel" with "MessageBoxWindowBox", its
 * "MessageBoxWindowText" and "MessageBoxWindowButton0" .. 3).
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_message_box_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * LfUiMessageBoxFunc:
 * @button: the index of the button pressed, -1 when dismissed
 * @user_data: the data given to lf_ui_message_box_show()
 *
 * Called once when the box closes.
 */
typedef void (*LfUiMessageBoxFunc)(gint     button,
                                   gpointer user_data);

/**
 * lf_ui_message_box_show:
 * @ui: the UI manager
 * @lines: (array zero-terminated=1): the text, one entry per line
 *   ("<ce>" centres a line, as quest messages mark them)
 * @buttons: (array zero-terminated=1) (nullable): button labels ("Yes",
 *   "No"); %NULL for a box any click dismisses
 * @func: (scope notified) (closure user_data) (destroy destroy)
 *   (nullable): told which button closed the box
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Queues a message box; boxes show one at a time in order.
 *
 * Returns: %TRUE when the box was queued
 */
gboolean
lf_ui_message_box_show(
	LfUiManager        *ui,
	const gchar *const *lines,
	const gchar *const *buttons,
	LfUiMessageBoxFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
);

/**
 * lf_ui_message_box_get_count:
 * @ui: the UI manager
 *
 * Returns: the boxes waiting, the one showing included
 */
guint
lf_ui_message_box_get_count(LfUiManager *ui);

/**
 * lf_ui_message_box_get_lines:
 * @ui: the UI manager
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   lines of the box showing, %NULL when none
 */
gchar **
lf_ui_message_box_get_lines(LfUiManager *ui);

/**
 * lf_ui_message_box_answer:
 * @ui: the UI manager
 * @button: a button index of the box showing, or -1 to dismiss it
 *
 * Answers the box showing as a click would (scripts, tests).
 *
 * Returns: %TRUE when a box took the answer
 */
gboolean
lf_ui_message_box_answer(
	LfUiManager *ui,
	gint         button
);

G_END_DECLS

#endif /* LF_UI_MESSAGE_BOX_H */
