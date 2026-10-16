/*
 * lf-ui-credits-window.h - the end of the game after an ending
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.1 (m7-mainquest) laid it out.  With
 * `quests.after-ending` "credits", the ending cinematic is followed by
 * this window: the ending's name, who holds the Totem, the character's
 * name, class, level and days in the Iliac Bay, and librefall's credits
 * (its own text, no Bethesda text), over the classic dark backdrop; a
 * click or Escape closes it and the game goes on.  Classic Daggerfall
 * ends the program after its ending cinematics; Daggerfall Unity goes on
 * with no window.  The file also carries the main quest's other
 * presentation: `quests.after-ending` "title" (back to the front end's
 * title menu) and the "show text" actions' message boxes.  See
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
 * (strata fullscreen): "CreditsWindowPanel" with "CreditsWindowTitle",
 * "CreditsWindowText" and "CreditsWindowAnywhere" (a click closes).
 * lf_ui_windows_install() calls it.  With @session it also follows the
 * session's #LfMainQuest: #LfMainQuest::completed with
 * `quests.after-ending` "title" returns the front end (when the game
 * came from one) to its title menu; #LfMainQuest::text-shown queues a
 * message box (lf_ui_message_box_show()).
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
 * #LfMainQuest::completed): the title names the ending, the text who
 * holds the Totem, the character (name, class, level, days since the
 * classic start date) and the credits.
 */
void
lf_ui_credits_window_refresh(
	LfUiManager *ui,
	LfEnding     ending
);

G_END_DECLS

#endif /* LF_UI_CREDITS_WINDOW_H */
