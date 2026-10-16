/*
 * lf-ui-quest-journal-window.h - the quest journal
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.7 (m6-quests), porting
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
 * lf_ui_quest_journal_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the quest journal hidden as the frame tree
 * %LF_UI_QUEST_JOURNAL_NAME (strata fullscreen, the classic 320x200
 * panel "QuestJournalWindowPanel").  lf_ui_windows_install() calls it;
 * the M6 contract builds the empty root, U6.7 (m6-quests) its layout.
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
 * The `quest-journal` action (L) toggles it.
 *
 * Returns: %TRUE when the journal opened
 */
gboolean
lf_ui_quest_journal_window_open(
	LfUiManager  *ui,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_QUEST_JOURNAL_WINDOW_H */
