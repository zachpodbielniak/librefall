/*
 * lf-ui-talk-window.h - the talk window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.4 (m6-talk), porting Daggerfall
 * Unity's DaggerfallTalkWindow (the classic and the modern conversation
 * style, tones, topic lists, the portrait) (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop). See docs/talk/talk-window.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TALK_WINDOW_H
#define LF_UI_TALK_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

/**
 * LF_UI_TALK_WINDOW_NAME:
 *
 * Global name of the talk window root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_TALK).
 */
#define LF_UI_TALK_WINDOW_NAME "TalkWindow"

/**
 * lf_ui_talk_window_create:
 * @ui: the UI manager
 * @session: the session it serves (weak)
 * @error: return location for a #GError
 *
 * Builds the talk window hidden as the frame tree
 * %LF_UI_TALK_WINDOW_NAME (strata fullscreen, the classic 320x200 panel
 * "TalkWindowPanel" on TALK01I0.IMG with Daggerfall Unity's layout:
 * options, categories, topics, conversation, tones, portrait;
 * docs/talk/talk-window.org names every part).  lf_ui_windows_install()
 * calls it.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_talk_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_talk_window_open:
 * @ui: the UI manager
 * @npc: the person to talk to
 * @error: return location for a #GError
 *
 * Begins the conversation (lf_talk_manager_begin()) and opens the
 * window.  A person who refuses leaves it closed: the refusal (what the
 * person says) is the %LF_ERROR_NOT_ALLOWED error, which the windows'
 * NPC routing posts to the HUD.
 *
 * Returns: %TRUE when the window opened; the talk manager's errors
 */
gboolean
lf_ui_talk_window_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_TALK_WINDOW_H */
