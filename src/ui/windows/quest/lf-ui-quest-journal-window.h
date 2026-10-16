/*
 * lf-ui-quest-journal-window.h - the quest journal
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implemented by U6.7 (m6-quests), porting
 * Daggerfall Unity's DaggerfallQuestJournalWindow (active quests,
 * finished quests, notes) (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop). See docs/quests/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_QUEST_JOURNAL_WINDOW_H
#define LF_UI_QUEST_JOURNAL_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_QUEST_JOURNAL_NAME:
 *
 * Global name of the quest journal root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_QUEST_JOURNAL).
 */
#define LF_UI_QUEST_JOURNAL_NAME "QuestJournalWindow"

/**
 * LfUiQuestJournalPage:
 * @LF_UI_QUEST_JOURNAL_PAGE_ACTIVE: the running quests' journal steps
 * @LF_UI_QUEST_JOURNAL_PAGE_FINISHED: the journals of finished quests
 * @LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK: notes (quests', "read map", the
 *   player's)
 * @LF_UI_QUEST_JOURNAL_PAGE_MESSAGES: quest message boxes shown
 *
 * The pages the journal's dialog button cycles through (Daggerfall
 * Unity's JournalDisplay).
 */
typedef enum {
	LF_UI_QUEST_JOURNAL_PAGE_ACTIVE,
	LF_UI_QUEST_JOURNAL_PAGE_FINISHED,
	LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK,
	LF_UI_QUEST_JOURNAL_PAGE_MESSAGES
} LfUiQuestJournalPage;

GType lf_ui_quest_journal_page_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_QUEST_JOURNAL_PAGE (lf_ui_quest_journal_page_get_type())

/**
 * lf_ui_quest_journal_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the quest journal hidden as the frame tree
 * %LF_UI_QUEST_JOURNAL_NAME (strata fullscreen, the classic 320x200
 * panel "QuestJournalWindowPanel" with the logbook art, the title
 * "QuestJournalWindowTitle", the text "QuestJournalWindowText" and the
 * buttons "QuestJournalWindowDialog", "...Up", "...Down" and "...Exit").
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_quest_journal_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_quest_journal_window_open:
 * @ui: the UI manager
 * @error: return location for a #GError
 *
 * Opens the journal on its active quests page (the `quest-journal`
 * action, L, toggles it).
 *
 * Returns: %TRUE when the journal opened
 */
gboolean
lf_ui_quest_journal_window_open(
	LfUiManager  *ui,
	GError      **error
);

/**
 * lf_ui_quest_journal_window_set_page:
 * @ui: the UI manager
 * @page: the page to show
 *
 * Switches the journal's page (the dialog button cycles them).
 *
 * Returns: %TRUE when the journal exists
 */
gboolean
lf_ui_quest_journal_window_set_page(
	LfUiManager          *ui,
	LfUiQuestJournalPage  page
);

/**
 * lf_ui_quest_journal_window_get_entry_count:
 * @ui: the UI manager
 *
 * Returns: the entries of the page shown (journal steps, notes ...)
 */
guint
lf_ui_quest_journal_window_get_entry_count(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_QUEST_JOURNAL_WINDOW_H */
