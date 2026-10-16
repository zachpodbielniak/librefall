/*
 * lf-ui-quest-offer-window.c - quest offers and the guild quest list
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the window's empty root is real and the
 * openers show it through the window stack; the layout and the window's
 * behaviour are stubs ("M6 contract stub: U6.7 implements it").  U6.7
 * owns this file and ports Daggerfall Unity's DaggerfallQuestOfferWindow and the guild quest list box of DaggerfallGuildServicePopupWindow here (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M6 contract stub: U6.7 implements the layout */
LfUiFrame *
lf_ui_quest_offer_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_ui_win_make_contract_root(ui, session, LF_UI_QUEST_OFFER_NAME, error);
}

/*
 * lf_ui_quest_offer_window_open:
 * M6 contract stub: U6.7 implements it.  Shows the empty root.
 */
gboolean
lf_ui_quest_offer_window_open(
	LfUiManager  *ui,
	LfNpc        *questor,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(questor), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)questor;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_OFFER)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_quest_offer_window_open: the window is not installed");
		return FALSE;
	}
	return TRUE;
}
