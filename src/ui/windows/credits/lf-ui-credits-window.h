/*
 * lf-ui-credits-window.h - the end of the game after an ending
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.1 (m7-mainquest) lays it out.  With
 * `quests.after-ending` "credits", the ending cinematic is followed by
 * this window: the ending's name, the character's name, level and play
 * time, and librefall's credits (its own text, no Bethesda text), over
 * the classic dark backdrop; a click or a key closes it and the game
 * goes on.  Classic Daggerfall ends the program after its ending
 * cinematics; Daggerfall Unity goes on with no window.  See
 * docs/quests/main-quest.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_CREDITS_WINDOW_H
#define LF_UI_CREDITS_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_CREDITS_WINDOW_NAME:
 *
 * Global name of the credits root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_CREDITS).
 */
#define LF_UI_CREDITS_WINDOW_NAME "CreditsWindow"

/**
 * lf_ui_credits_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the window hidden as the frame tree %LF_UI_CREDITS_WINDOW_NAME
 * (strata fullscreen).  lf_ui_windows_install() calls it.  The
 * contract's root is empty; U7.1 adds "CreditsWindowTitle",
 * "CreditsWindowText" and the click to close.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_credits_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_credits_window_refresh:
 * @ui: the UI manager
 * @ending: the ending just completed
 *
 * Fills the window for @ending before it opens (the windows call it on
 * #LfMainQuest::completed).  (M7 contract stub: U7.1 implements it.)
 */
void
lf_ui_credits_window_refresh(
	LfUiManager *ui,
	LfEnding     ending
);

G_END_DECLS

#endif /* LF_UI_CREDITS_WINDOW_H */
