/*
 * lf-ui-pvp-window.h - the PvP windows: the queue, a match's scoreboard,
 * the season's ratings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Three panels of the "online" feature, built the first
 * time they open, showing what #LfOnlinePvp holds:
 *
 * - the PvP window (%LF_UI_WINDOW_KIND_PVP_QUEUE, the "pvp" action):
 *   what the player waits for, its match (mode, phase, time, scores),
 *   its duel; buttons queue for each mode (alone, or the whole party
 *   with "Party" on), leave the queue, desert, and open the other two;
 * - the scoreboard (%LF_UI_WINDOW_KIND_PVP_SCOREBOARD): every player of
 *   the match with side, kills, deaths, damage, healing, objectives,
 *   honour and the rating's change, the result; opened when a match
 *   ends;
 * - the ratings (%LF_UI_WINDOW_KIND_PVP_RATINGS): the season, the
 *   player's brackets, tally and titles, the season's best.
 *
 * See docs/manual/online.org and docs/online/pvp.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_PVP_WINDOW_H
#define LF_UI_PVP_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "ui/lf-ui-manager.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_UI_PVP_QUEUE_WINDOW_NAME:
 * The PvP window's root.  Its parts: "PvpWindowTitle",
 * "PvpWindowLine0" .. "PvpWindowLine5", the buttons
 * "PvpWindowQueue2v2", "...Queue3v3", "...Queue5v5", "...QueueFlags",
 * "...QueueWells", "...QueueSiege", "...Party", "...Leave",
 * "...Desert", "...Scoreboard", "...Ratings" and "...Close".
 */
#define LF_UI_PVP_QUEUE_WINDOW_NAME "PvpWindow"

/**
 * LF_UI_PVP_SCOREBOARD_WINDOW_NAME:
 * The scoreboard's root.  Its parts: "PvpScoreTitle",
 * "PvpScoreLine0" .. "PvpScoreLine11" and the button "PvpScoreClose".
 */
#define LF_UI_PVP_SCOREBOARD_WINDOW_NAME "PvpScore"

/**
 * LF_UI_PVP_RATINGS_WINDOW_NAME:
 * The ratings' root.  Its parts: "PvpRatingsTitle",
 * "PvpRatingsLine0" .. "PvpRatingsLine11" and the buttons
 * "PvpRatingsRefresh" and "PvpRatingsClose".
 */
#define LF_UI_PVP_RATINGS_WINDOW_NAME "PvpRatings"

/**
 * LF_UI_PVP_WINDOW_LINES:
 * The text lines of the scoreboard and the ratings.
 */
#define LF_UI_PVP_WINDOW_LINES (12)

/**
 * lf_ui_pvp_window_set_client:
 * @ui: the UI manager
 * @client: (nullable): the online feature's client
 *
 * What the windows show and drive (kept with a reference); the feature
 * hands it over when it activates and clears it when it stops (the
 * windows close).
 */
void
lf_ui_pvp_window_set_client(
	LfUiManager    *ui,
	LfOnlineClient *client
);

/**
 * lf_ui_pvp_window_open:
 * @ui: the UI manager (with the game's windows installed)
 * @kind: %LF_UI_WINDOW_KIND_PVP_QUEUE, %LF_UI_WINDOW_KIND_PVP_SCOREBOARD
 *   or %LF_UI_WINDOW_KIND_PVP_RATINGS
 *
 * Opens the window (built on first use) and asks the server for what it
 * shows (the state, the scoreboard, the ratings).
 *
 * Returns: %FALSE without a client or windows
 */
gboolean
lf_ui_pvp_window_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
);

/**
 * lf_ui_pvp_window_click:
 * @ui: the UI manager
 * @kind: one of the three window kinds
 * @part: a button part after the window name ("Queue2v2", "Close", ...)
 *
 * Clicks a shown button (scripts and tests).
 *
 * Returns: %FALSE when the window is closed or the part is no shown
 *   button
 */
gboolean
lf_ui_pvp_window_click(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *part
);

/**
 * lf_ui_pvp_window_describe:
 * @client: (nullable): a client
 * @kind: one of the three window kinds
 *
 * The lines the window shows (and the tests read).
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines
 */
gchar **
lf_ui_pvp_window_describe(
	LfOnlineClient *client,
	LfUiWindowKind  kind
);

G_END_DECLS

#endif /* LF_UI_PVP_WINDOW_H */
