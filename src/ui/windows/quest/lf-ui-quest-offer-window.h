/*
 * lf-ui-quest-offer-window.h - quest offers and the guild quest list
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implemented by U6.7 (m6-quests), porting
 * Daggerfall Unity's DaggerfallQuestOfferWindow and the guild quest list
 * box of DaggerfallGuildServicePopupWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop). See docs/quests/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_QUEST_OFFER_WINDOW_H
#define LF_UI_QUEST_OFFER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_QUEST_OFFER_NAME:
 *
 * Global name of the quest offer root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_QUEST_OFFER).
 */
#define LF_UI_QUEST_OFFER_NAME "QuestOfferWindow"

/**
 * lf_ui_quest_offer_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the quest offer hidden as the frame tree
 * %LF_UI_QUEST_OFFER_NAME (strata fullscreen, the classic 320x200 panel
 * "QuestOfferWindowPanel" with the guild quest list
 * "QuestOfferWindowList": "QuestOfferWindowTitle",
 * "QuestOfferWindowEntry0" .. 7, "...Up", "...Down", "...Cancel").
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_quest_offer_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_quest_offer_window_open:
 * @ui: the UI manager
 * @questor: the questor or guild member asked for work
 * @error: return location for a #GError
 *
 * Shows the offer (lf_quest_session_world_get_offer(), prepared with
 * lf_quest_session_world_prepare_offer()) as its QuestorOffer message
 * with Yes / No in the message box, or first the guild quest list with
 * `enhancements.guild-quest-list-box`; Yes starts the quest
 * (lf_quest_session_world_accept_offer()) and shows AcceptQuest, No
 * drops it and shows RefuseQuest.
 *
 * Returns: %TRUE when an offer showed; %LF_ERROR_NOT_FOUND without work
 */
gboolean
lf_ui_quest_offer_window_open(
	LfUiManager  *ui,
	LfNpc        *questor,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_QUEST_OFFER_WINDOW_H */
