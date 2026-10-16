/*
 * lf-ui-court-window.h - the court window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.6 (m6-crime), porting Daggerfall
 * Unity's DaggerfallCourtWindow (the charge, the plea, the verdict,
 * prison and banishment) (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop). See docs/crime/court.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_COURT_WINDOW_H
#define LF_UI_COURT_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_COURT_WINDOW_NAME:
 *
 * Global name of the court window root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_COURT).
 */
#define LF_UI_COURT_WINDOW_NAME "CourtWindow"

/**
 * lf_ui_court_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the court window hidden as the frame tree
 * %LF_UI_COURT_WINDOW_NAME (strata fullscreen, the classic 320x200 panel
 * "CourtWindowPanel" with "CourtWindowImage", the court CORT01I0.IMG or
 * the prison PRIS00I0.IMG; "CourtWindowDays", the prison's days until
 * freedom; "CourtWindowMessage", the court's message box with
 * "CourtWindowMessageText" and the buttons "CourtWindowLeft" /
 * "CourtWindowRight": Guilty / Not Guilty, then Debate / Bribe; a click
 * on the box continues after a verdict).  Shown, it runs the court on the
 * crime the session's #LfCrimeSystem pursues: the guilds' rescue, the
 * charge, the plea, the verdict and the prison days, then
 * lf_court_apply().  lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_court_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_court_window_open:
 * @ui: the UI manager
 * @crime: the charge
 * @error: return location for a #GError
 *
 * Opens the court (the windows open it on #LfCrimeSystem::court).  The
 * court judges the crime the session's crime system pursues; closing
 * the window before a plea pleads guilty.
 *
 * Returns: %TRUE when the window opened (or was open)
 */
gboolean
lf_ui_court_window_open(
	LfUiManager  *ui,
	LfCrime       crime,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_COURT_WINDOW_H */
