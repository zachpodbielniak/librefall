/*
 * lf-ui-death-screen.h - the death screen (DIE_00I0.IMG style art from the user's data) after the death fade; a click returns to the title menu (or opens the load window)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.7 (windows).  See
 * docs/ui/windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_DEATH_SCREEN_H
#define LF_UI_DEATH_SCREEN_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_DEATH_SCREEN_NAME:
 *
 * Global name of the window's root frame.
 */
#define LF_UI_DEATH_SCREEN_NAME "DeathScreen"

/**
 * lf_ui_death_screen_create:
 * @ui: the UI manager
 * @session: the session it shows
 * @error: return location for a #GError
 *
 * Builds the death screen (DIE_00I0.IMG style art from the user's data) after the death fade; once the art shows a click or Escape returns to the title menu of the front end that started the game (lf_front_end_return_to_title()), or without one opens the load window (with no save a new game starts), as the hidden frame tree
 * %LF_UI_DEATH_SCREEN_NAME (strata fullscreen, classic 320x200 layout).
 * lf_ui_windows_install() calls it.
 *
 * Returns: (transfer none) (nullable): the root frame, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_death_screen_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

G_END_DECLS

#endif /* LF_UI_DEATH_SCREEN_H */
