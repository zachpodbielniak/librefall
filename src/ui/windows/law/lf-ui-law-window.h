/*
 * lf-ui-law-window.h - the visible-law page and the guards' challenge box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  A 320x200 page of lf_law_describe()'s
 * lines (each region's laws and fines, the player's standing, bounty
 * and banishment, the community service, the guild probations, the
 * stolen goods carried) with the services of the place: penance in
 * gold or by a deed, a pardon, the fence.  The law action opens it.
 * The installation also answers #LfLaw::challenged with a pay / come
 * quietly / resist box.  See docs/crime/law.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_LAW_WINDOW_H
#define LF_UI_LAW_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_UI_LAW_WINDOW_NAME:
 *
 * Global name of the law page's root frame (%LF_UI_WINDOW_KIND_LAW).
 * Parts: "LawWindowTitle", "LawWindowLine0" .. "LawWindowLine15",
 * "LawWindowStatus" and the buttons "LawWindowPenance",
 * "LawWindowDeed", "LawWindowPardon", "LawWindowFence",
 * "LawWindowPrevious", "LawWindowNext", "LawWindowClose".
 */
#define LF_UI_LAW_WINDOW_NAME "LawWindow"

/**
 * LF_UI_LAW_WINDOW_ROWS:
 *
 * Lines on one page.
 */
#define LF_UI_LAW_WINDOW_ROWS (16)

/**
 * lf_ui_law_window_install:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Connects the law's challenge to the windowed game's box (the page
 * itself is built the first time it opens).  lf_ui_windows_install()
 * calls it.
 *
 * Returns: %TRUE (a session without a law installs nothing)
 */
gboolean
lf_ui_law_window_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_law_window_open:
 * @ui: the UI manager
 *
 * Opens the page on its first page (built on first use).
 *
 * Returns: %FALSE without a session's law
 */
gboolean
lf_ui_law_window_open(LfUiManager *ui);

/**
 * lf_ui_law_window_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `law` toggles the page.
 *
 * Returns: %TRUE when the action was the law page's
 */
gboolean
lf_ui_law_window_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_law_window_click:
 * @ui: the UI manager
 * @part: a button's part name after "LawWindow" ("Penance", "Close")
 *
 * Returns: %TRUE when the open page had the shown button and it was
 *   clicked
 */
gboolean
lf_ui_law_window_click(
	LfUiManager *ui,
	const gchar *part
);

/**
 * lf_ui_law_window_get_line:
 * @ui: the UI manager
 * @row: a row of the shown page
 *
 * Returns: (transfer full) (nullable): the row's text, %NULL when the
 *   page is closed or the row empty
 */
gchar *
lf_ui_law_window_get_line(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_law_window_get_status:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the status line (what the last
 *   button did), %NULL when the page is closed
 */
const gchar *
lf_ui_law_window_get_status(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_LAW_WINDOW_H */
