/*
 * lf-ui-roster-window.h - the roster window: who is online, friends and
 * ignored players
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  A 320x200 panel built on first use (the "roster"
 * action, the online window's Players button).  Two pages: Players (the
 * roster: name, guild tag, where, marks for friends, guests and staff)
 * and Friends (friends with their online state, requests both ways,
 * ignored players).  A name filter narrows either page; a row is chosen
 * by clicking it and the buttons act on it: Whisper (the input box),
 * Friend (ask, accept, or end), Ignore (or unignore), Report (the input
 * box for the reason).  Everything goes to the server through the
 * client's presence.  See docs/ui/roster-window.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ROSTER_WINDOW_H
#define LF_UI_ROSTER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_ROSTER_WINDOW_NAME:
 * The roster window's root frame.
 */
#define LF_UI_ROSTER_WINDOW_NAME "RosterWindow"

/**
 * LF_UI_ROSTER_WINDOW_ROWS:
 * Rows one page shows.
 */
#define LF_UI_ROSTER_WINDOW_ROWS (10)

/**
 * lf_ui_roster_window_open:
 * @ui: the UI manager with an online client
 *
 * Returns: %TRUE when open
 */
gboolean
lf_ui_roster_window_open(LfUiManager *ui);

/**
 * lf_ui_roster_window_show_friends:
 * @ui: the UI manager
 * @friends: %TRUE for the Friends page, %FALSE for Players
 */
void
lf_ui_roster_window_show_friends(
	LfUiManager *ui,
	gboolean     friends
);

/**
 * lf_ui_roster_window_set_filter:
 * @ui: the UI manager
 * @filter: (nullable): a part of the names to show (any case), %NULL or
 *   "" for all
 */
void
lf_ui_roster_window_set_filter(
	LfUiManager *ui,
	const gchar *filter
);

/**
 * lf_ui_roster_window_get_rows:
 * @ui: the UI manager
 *
 * Returns: (transfer full): the rows of the page shown, as drawn
 */
gchar **
lf_ui_roster_window_get_rows(LfUiManager *ui);

/**
 * lf_ui_roster_window_select:
 * @ui: the UI manager
 * @row: a row of the page, 0 .. %LF_UI_ROSTER_WINDOW_ROWS - 1
 *
 * Returns: %TRUE when the row holds a player (now chosen)
 */
gboolean
lf_ui_roster_window_select(
	LfUiManager *ui,
	guint        row
);

/**
 * lf_ui_roster_window_get_selected:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the chosen player's display name
 */
const gchar *
lf_ui_roster_window_get_selected(LfUiManager *ui);

/**
 * lf_ui_roster_window_click:
 * @ui: the UI manager
 * @part: a button's name without the window's ("Players", "Friends",
 *   "Filter", "Whisper", "Friend", "Ignore", "Report", "Previous",
 *   "Next", "Close", "Row0" ..)
 *
 * Returns: %TRUE when the button exists, is shown and was clicked
 */
gboolean
lf_ui_roster_window_click(
	LfUiManager *ui,
	const gchar *part
);

G_END_DECLS

#endif /* LF_UI_ROSTER_WINDOW_H */
