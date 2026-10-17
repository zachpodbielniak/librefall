/*
 * lf-ui-quest-log-window.h - the quest log window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2.  A quest log in the style of World of Warcraft's (our
 * own layout): zones as headers, the quests under them, the selected
 * quest's objectives with progress, deadline and latest journal step,
 * and buttons to track, abandon or reclaim, show on the travel map,
 * filter, sort, search, choose the character's guidance tier and
 * repair the active quests.  The model is #LfQuestGuidance.  See
 * docs/quests/quest-log.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_QUEST_LOG_WINDOW_H
#define LF_UI_QUEST_LOG_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "quest/lf-quest-guidance.h"

G_BEGIN_DECLS

/**
 * LF_UI_QUEST_LOG_WINDOW_NAME:
 *
 * Global name of the quest log's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_QUEST_LOG).
 */
#define LF_UI_QUEST_LOG_WINDOW_NAME "QuestLogWindow"

/**
 * LF_UI_QUEST_LOG_ROWS:
 *
 * Rows of the list (zone headers and quests) shown at once.
 */
#define LF_UI_QUEST_LOG_ROWS (14)

/**
 * lf_ui_quest_log_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the quest log hidden as the frame tree
 * %LF_UI_QUEST_LOG_WINDOW_NAME: the 320x200 panel
 * "QuestLogWindowPanel", the title "QuestLogWindowTitle", the list rows
 * "QuestLogWindowRow0" .. (each a button with "...Text" and "...Back"),
 * "QuestLogWindowDetails", "QuestLogWindowSearch" and the buttons
 * "QuestLogWindowTrack", "...Abandon", "...Map", "...Repair",
 * "...Filter", "...Sort", "...Guide", "...Close", "...Up", "...Down".
 * The guidance install calls it.
 *
 * Returns: (transfer none) (nullable): the root, %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_quest_log_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_quest_log_window_refresh:
 * @ui: the UI manager
 *
 * Reads the log again (the window refreshes itself on the guidance's
 * changes while it is open).
 *
 * Returns: %TRUE when the window exists
 */
gboolean
lf_ui_quest_log_window_refresh(LfUiManager *ui);

/**
 * lf_ui_quest_log_window_get_row_count:
 * @ui: the UI manager
 *
 * Returns: the rows of the list (headers and quests), all of them
 */
guint
lf_ui_quest_log_window_get_row_count(LfUiManager *ui);

/**
 * lf_ui_quest_log_window_get_selected:
 * @ui: the UI manager
 *
 * Returns: the selected quest run, 0 for none
 */
guint64
lf_ui_quest_log_window_get_selected(LfUiManager *ui);

/**
 * lf_ui_quest_log_window_select:
 * @ui: the UI manager
 * @uid: a quest run of the list
 *
 * Returns: %TRUE when @uid is listed and now selected
 */
gboolean
lf_ui_quest_log_window_select(
	LfUiManager *ui,
	guint64      uid
);

/**
 * lf_ui_quest_log_window_click:
 * @ui: the UI manager
 * @button: a button's short name: "Track", "Abandon", "Map", "Repair",
 *   "Filter", "Sort", "Guide", "Close", "Up", "Down", "Search"
 *
 * Clicks a button of the open window as the player would (scripts,
 * tests).
 *
 * Returns: %TRUE when the button exists
 */
gboolean
lf_ui_quest_log_window_click(
	LfUiManager *ui,
	const gchar *button
);

/**
 * lf_ui_quest_log_window_set_view:
 * @ui: the UI manager
 * @filter: which quests
 * @sort: their order
 * @search: (nullable): the search words, %NULL or "" for none
 *
 * Returns: %TRUE when the window exists
 */
gboolean
lf_ui_quest_log_window_set_view(
	LfUiManager      *ui,
	LfQuestLogFilter  filter,
	LfQuestLogSort    sort,
	const gchar      *search
);

/**
 * lf_ui_quest_log_window_get_details:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the details pane's text
 */
const gchar *
lf_ui_quest_log_window_get_details(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_QUEST_LOG_WINDOW_H */
