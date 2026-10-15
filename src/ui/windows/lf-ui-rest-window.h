/*
 * lf-ui-rest-window.h - the rest / loiter window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.3 (m4-progression), following
 * Daggerfall Unity's DaggerfallRestWindow (MIT).  See docs/design/m4-contract.org and
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_REST_WINDOW_H
#define LF_UI_REST_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_REST_WINDOW_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_REST_WINDOW_NAME "RestWindow"

/**
 * lf_ui_rest_window_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the rest window (REST00I0.IMG layout from the user's data: rest until healed, rest for hours, loiter for hours, the hours counter while resting, stop); its buttons call lf_rest_start() and lf_rest_cancel() of lf_session_get_rest() and show the refusal message on %LF_ERROR_NOT_ALLOWED; "for hours" and "loiter" ask for the hours in a prompt (digits, - and +, OK).  The window closes when the rest ends; closing it while resting stops the rest.  Opened by the `rest` action (R), as the hidden frame tree %LF_UI_REST_WINDOW_NAME (strata
 * fullscreen, classic 320x200 layout).  lf_ui_windows_install() calls
 * it.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_rest_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_REST_WINDOW_H */
